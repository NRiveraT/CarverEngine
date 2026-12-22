// Inject scattering and extinction per cell before integrating along each ray.
#include "common.hlsli"
#include "fog_interval.hlsli"
[[vk::binding(0,2)]] cbuffer Frame : register(b0,space2) { FrameUniforms frame; };
[[vk::binding(3,2)]] cbuffer Ground : register(b3,space2) { float4 coverGround[256]; };
#include "sun_cover.hlsli"

struct Lamp { float4 positionRange, colorIntensity, direction, extra; };
struct Zone {
  float4x4 inverseBox;
  float4 tintDensity, profile, wind;
};
[[vk::binding(1,2)]] cbuffer LocalMaps : register(b1,space2) { float4x4 projections[52]; };
[[vk::binding(2,2)]] cbuffer Medium : register(b2,space2) {
  float4 settings; // zone count, local count, sun gain, lamps changed

  Zone zones[4];
  float4 lowerFloors[128];
  float4x4 previousVP;
  float4 previousEye;
  float4 temporal; // frame, valid history, sun g, lamp g
  float4 enclosure; // x: eye inside sealed Carver air, y: device step ceiling
  float4 region; // half-open froxel bounds
};
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2D<float> shadowMap : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState shadowSampler : register(s0,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] Texture2D<float> atlas : register(t1,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] SamplerState atlasSampler : register(s1,space0);
[[vk::combinedImageSampler]][[vk::binding(3,0)]] Texture3D<float4> skyGrid : register(t3,space0);
[[vk::combinedImageSampler]][[vk::binding(3,0)]] SamplerState skyFilter : register(s3,space0);
[[vk::image_format("rgba16f")]][[vk::binding(0,1)]] RWTexture3D<float4> lighting : register(u0,space1);

// The first 1024 words are 256 lights. The remaining words are cell lists.
[[vk::combinedImageSampler]][[vk::binding(5,0)]] Texture2D<float4> transmission : register(t5,space0);
[[vk::combinedImageSampler]][[vk::binding(5,0)]] SamplerState transmitSampler : register(s5,space0);
[[vk::binding(6,0)]] StructuredBuffer<uint4> gridData : register(t6,space0);
uint4 FogCell(float3 p)
{
  int3 c=int3(floor((p-frame.fogGrid.xyz)*frame.fogGrid.w));
  if(settings.y==0 || any(c<0) || any(c>=16)) return 0;
  return gridData[1024+c.x+16*(c.y+16*c.z)];
}
uint LampBase(uint4 cell,uint slot)
{
  return ((cell[1+slot/4]>>(8*(slot%4)))&255)*4;
}
Lamp CellLight(uint4 cell,uint slot)
{
  uint base=LampBase(cell,slot);
  Lamp l;
  l.positionRange=asfloat(gridData[base]);
  l.colorIntensity=asfloat(gridData[base+1]);
  l.direction=asfloat(gridData[base+2]);
  l.extra=asfloat(gridData[base+3]);
  return l;
}
float Hash(float3 p)
{
  p=frac(p*float3(.1031,.1030,.0973));
  p+=dot(p,p.yzx+33.33);
  return frac((p.x+p.y)*p.z);
}
float MistNoise(float3 p)
{
  float3 q=floor(p),t=frac(p);
  t=t*t*(3-2*t);
  float2 rows;
  [unroll] for(int k=0;k<2;++k) {
    float3 v=q+float3(0,0,k);
    rows[k]=lerp(lerp(Hash(v),Hash(v+float3(1,0,0)),t.x),
                 lerp(Hash(v+float3(0,1,0)),Hash(v+float3(1,1,0)),t.x),t.y);
  }
  return lerp(rows.x,rows.y,t.z);
}
float Height(uint z,uint k)
{
  uint row=(z%2)*64+k/4;
  return z<2 ? lowerFloors[row][k%4] : frame.upperFloors[row][k%4];
}
float FloorAt(uint z,float2 uv)
{
  float2 pixel=saturate(uv)*15;
  uint2 corner=min(uint2(pixel),14u);
  float2 f=pixel-corner;
  uint k=16*corner.y+corner.x;
  return lerp(lerp(Height(z,k),Height(z,k+1),f.x),lerp(Height(z,k+16),Height(z,k+17),f.x),f.y);
}
// Integrate extinction over the actual segment. Sampling the entire
// interval at one random point makes thin banks blink on camera motion.
// Store the support of each medium separately. A lamp can cover only
// part of the step, or miss a bank of mist inside it entirely.
struct FogSupport {
  float2 bounds;
  float hazeStart,hazeSlope,hazeMass;
  float4 zoneStart,zoneScale,zoneMass,zoneSlope;
};

float4 SegmentMedium(float3 start,float3 ray,float hazeFraction,uint zoneMask,
                     out float anchor,out FogSupport support)
{
  support=(FogSupport)0;
  support.hazeStart=1-hazeFraction;
  support.hazeSlope=ray.y*hazeFraction*frame.fogHeight.y;
  float density=hazeFraction*frame.fog.a;
  [branch] if(frame.fogHeight.y!=0) {
    float lowY=start.y+min(ray.y*support.hazeStart,ray.y);
    density=density*exp(clamp((frame.fogHeight.x-lowY)*frame.fogHeight.y,-20.,20.))
            *MistAverage(0,abs(support.hazeSlope));
  }
  support.bounds=density>0 ? float2(support.hazeStart,1) : float2(1,0);
  float4 medium=float4(frame.fog.rgb,1)*density;
  float moment=(1-.5*hazeFraction)*density;
  // Keep floor indices and accumulation order even when the ray misses
  // an earlier zone. Each froxel passes all enabled zones.
  [loop] while(zoneMask!=0) {
    uint i=firstbitlow(zoneMask);
    zoneMask&=zoneMask-1;
    float3 origin=mul(zones[i].inverseBox,float4(start,1)).xyz+.5;
    float3 delta=mul(zones[i].inverseBox,float4(ray,0)).xyz;
    if(any(abs(origin+.5*delta-.5)>.5+.5*abs(delta))) continue;
    float3 inv=1/((2*step(0,delta)-1)*max(abs(delta),1e-8));
    float3 a=-origin*inv,b=(1-origin)*inv;
    float3 lo=min(a,b),hi=max(a,b);
    float left=max(0,max(lo.x,max(lo.y,lo.z)));
    float right=min(1,min(hi.x,min(hi.y,hi.z)));
    if(right<=left) continue;
    float4 profile=zones[i].profile;
    float falloff=1;
    if(profile.y>0) {
      float3 l=origin+delta*left,r=origin+delta*right;
      float h0=(l.y-FloorAt(i,l.xz))*profile.y;
      float h1=(r.y-FloorAt(i,r.xz))*profile.y;
      if(max(h0,h1)<0) continue;
      if(h0<0) left=lerp(left,right,-h0/(h1-h0));
      else if(h1<0) right=lerp(left,right,h0/(h0-h1));
      falloff=MistAverage(max(0,h0),max(0,h1));
      // Beyond eight e-folds the discarded tail is under 0.04%.
      float fraction=min(1,8/max(.001,abs(max(0,h1)-max(0,h0))));
      support.zoneSlope[i]=clamp(max(0,h1)-max(0,h0),-8,8);
      falloff*=right-left;
      if(h0<h1) right=lerp(left,right,fraction);
      else left=lerp(right,left,fraction);
    } else falloff=right-left;
    float span=right-left;
    float frequency=length(ray)*span*profile.w;
    float noise=profile.z*(1-smoothstep(1,3,frequency));
    float4 tint=zones[i].tintDensity;
    float mass=0;
    [unroll] for(int j=0;j<2;++j) {
      float t=left+span*(.25+.5*j);
      float3 local=origin+t*delta;
      float3 edge=min(local,1-local);
      float amount=smoothstep(0,profile.x,min(edge.y,min(edge.x,edge.z)));
      if(noise>0)
        amount*=lerp(1,2*MistNoise((start+t*ray-zones[i].wind.xyz*frame.cameraPos.w)*profile.w),noise);
      float w=.5*tint.a*amount*falloff;
      medium+=float4(tint.rgb,1)*w;
      moment+=t*w;
      mass+=w;
    }
    if(mass>0) {
      support.bounds=float2(min(left,support.bounds.x),max(right,support.bounds.y));
      support.zoneStart[i]=left;
      support.zoneScale[i]=1/max(1e-8,span);
      support.zoneMass[i]=mass;
    }
  }
  float norm=rcp(max(medium.a,1e-8));
  support.zoneMass*=norm;
  support.hazeMass=density*norm;
  anchor=saturate(moment*norm);
  return medium;
}
[[vk::combinedImageSampler]][[vk::binding(4,0)]] Texture2D<float> nearSun : register(t4,space0);
[[vk::combinedImageSampler]][[vk::binding(4,0)]] SamplerState nearSampler : register(s4,space0);
#include "sun_depth.hlsli"
float SunVis(float3 p,float2 size)
{
  if (Contained(p,frame.sunDir.xyz,frame.sunFilter.w)) return 0;
  return AirShadow(p,size).z;
}
// Optical fraction along a single slice. The column is flat in clear
// air, even when a step begins before the authored fog start or crosses
// disjoint mist volumes. Heights use the same exponential as extinction.
float ColumnFraction(FogSupport support,float t)
{
  float f=saturate((t-support.hazeStart)/max(1e-8,1-support.hazeStart));
  float column=FogCumulative(f,support.hazeSlope)*support.hazeMass;
  [branch] if(support.hazeMass<1) {
    float4 local=(t-support.zoneStart)*support.zoneScale;
    [unroll] for(int i=0;i<4;++i) if(support.zoneMass[i]>0)
      column+=support.zoneMass[i]*FogCumulative(local[i],support.zoneSlope[i]);
  }
  return saturate(column);
}

struct Beam {
  float3 radial;       // lamp to closest approach
  float centre,perp2;
  float2 limits;       // signed metres relative to closest approach
};

bool ClipLamp(float4 sphere,float4 direction,float3 ray,float2 bounds,out Beam beam)
{
  float3 delta=frame.cameraPos.xyz-sphere.xyz;
  beam.centre=-dot(delta,ray);
  beam.radial=delta+ray*beam.centre;
  beam.perp2=dot(beam.radial,beam.radial);
  float chord=sqrt(max(0,sphere.w*sphere.w-beam.perp2));
  beam.limits=bounds-beam.centre;
  beam.limits=float2(max(beam.limits.x,-chord),min(beam.limits.y,chord));
  if(beam.limits.y<=beam.limits.x) return false;
  if(direction.w>0)
    beam.limits=FogConeInterval(beam.limits,beam.perp2,dot(beam.radial,direction.xyz),
                                dot(ray,direction.xyz),direction.w);
  return beam.limits.y>beam.limits.x;
}

float LampVisibility(Lamp light,float3 delta)
{
  if(light.extra.y<0) return 1;
  if(light.extra.y<1) return 0; // No atlas face for this shadow caster.
  uint index=uint(light.extra.y)-1;
  if(light.direction.w<-1) {
    float3 a=abs(delta);
    if(a.x>=a.y && a.x>=a.z) index+=delta.x>=0 ? 0 : 1;
    else if(a.y>=a.z) index+=delta.y>=0 ? 2 : 3;
    else index+=delta.z>=0 ? 4 : 5;
  }
  if(index>=52) return 0;
  float4 clip=mul(projections[index],float4(light.positionRange.xyz+delta,1));
  if(clip.w<=0 || any(abs(clip.xy)>clip.w) || clip.z<0 || clip.z>clip.w) return 0;
  float4 tile=frame.localTiles[index];
  float2 uv=clip.xy/clip.w*float2(.5,-.5)+.5;
  float2 pixel=tile.xy+clamp(floor(uv*tile.z),0,tile.z-1)+.5;
  return FogVisibility(clip.z/clip.w,atlas.SampleLevel(atlasSampler,pixel/2048.,0),light.extra.z);
}

// Importance sample the engine's 1/(1+d^2) law. In angle coordinates
// that term integrates exactly, including for a ray through the emitter.
// Source is normalized to the whole slice. Beer opacity is applied once
// by the front-to-back compositor. Alpha carries a luminance moment.
float4 IntegrateLamp(Lamp light,Beam beam,float3 ray,float begin,float dt,
                     float density,FogSupport support,float jitter)
{
  float invScale=rsqrt(1+beam.perp2);
  float2 phi=atan(beam.limits*invScale);
  float2 inner=0;
  bool spot=light.direction.w>0;
  if(spot && light.extra.x<1) {
    float2 core=FogConeInterval(beam.limits,beam.perp2,dot(beam.radial,light.direction.xyz),
                                dot(ray,light.direction.xyz),light.extra.x);
    if(core.y>core.x) inner=atan(core*invScale);
  }
  float r2=light.positionRange.w*light.positionRange.w;
  float sum=0,moment=0;
  // A short, fully covered interval far from the lamp is smooth. Keep
  // stratification on the shoulders even for sub-cell spotlights.
  bool covered=!spot || (inner.x<=phi.x && inner.y>=phi.y && inner.y>inner.x);
  int taps=covered && phi.y-phi.x<.035 && beam.limits.y-beam.limits.x<.1*light.positionRange.w ? 1 : 4;
  // Consecutive strata share the exact same endpoint, including the
  // zero-width shoulders. Evaluate each optical column only once.
  float edge=beam.limits.x;
  float column=ColumnFraction(support,(edge+(beam.centre-begin))/dt);
  [loop] for(int i=0;i<taps;++i) {
    float2 ends=taps==1 ? phi : FogBeamAngles(phi,inner,i);
    if(ends.y<=ends.x) continue;
    float2 interval=float2(edge,beam.limits.y);
    if(ends.y<phi.y)
      interval.y=clamp(tan(ends.y)/invScale,beam.limits.x,beam.limits.y);
    float a=column;
    float b=ColumnFraction(support,(interval.y+(beam.centre-begin))/dt);
    edge=interval.y;
    column=b;
    float weight=FogBeamWeight(a,b,density*dt,1);
    if(weight<=0) continue;
    float x=taps==1 ? .5*(interval.x+interval.y) :
            clamp(tan(.5*(ends.x+ends.y))/invScale,interval.x,interval.y);
    float3 delta=beam.radial+x*ray;
    float d2=beam.perp2+x*x;
    float3 unit=delta*rsqrt(max(d2,1e-10));
    float cone=spot ? smoothstep(light.direction.w,light.extra.x,dot(unit,light.direction.xyz)) : 1;
    float ratio=saturate(d2/r2);
    float falloff=1-ratio*ratio;
    float attenuation=taps==1 || ends.y-ends.x<1e-5 ? rcp(1+d2) :
                      (ends.y-ends.x)*invScale/max(1e-8,interval.y-interval.x);
    // Stratify shadow visibility independently of the smooth kernel.
    float shadowX=lerp(interval.x,interval.y,jitter);
    float vis=lerp(1.,LampVisibility(light,beam.radial+ray*shadowX),LocalShadowStrength(light.extra.y));
    float mass=vis*weight*cone*falloff*falloff*min(1,attenuation)*FogPhase(dot(ray,-unit),temporal.w);
    sum+=mass;
    moment+=mass*(beam.centre+x);
  }
  float3 scale=frame.fogTuning.z*light.colorIntensity.rgb*light.colorIntensity.w;
  return float4(scale*sum,dot(scale,float3(.2126,.7152,.0722))*moment);
}

// The camera is the centre of the 16^3 list grid. Split at every crossed
// plane, so a lamp in the first or last sliver cannot be skipped or counted
// twice. Reach is at most eight cells along the ray (<=13 plane crossings).
struct LightWalk {
  float3 stepM, next;
  float t;
};
LightWalk BeginWalk(float3 ray,float start)
{
  LightWalk walk;
  float3 rate=abs(ray)*frame.fogGrid.w;
  walk.stepM=rcp(max(rate,1e-12));
  walk.next=(floor(rate*start)+1)*walk.stepM;
  walk.t=start;
  return walk;
}
uint4 NextCell(inout LightWalk walk,float3 ray,float end,out float2 span)
{
  float boundary=min(end,min(walk.next.x,min(walk.next.y,walk.next.z)));
  span=float2(walk.t,max(walk.t,boundary));
  walk.t=span.y;
  walk.next+=step(walk.next,boundary.xxx)*walk.stepM;
  if(span.y<=span.x) return 0;
  return FogCell(frame.cameraPos.xyz+ray*(.5*(span.x+span.y)));
}

// Decide refinement once from the actual clipped intersections. Jitter
// changes the visibility estimates but never changes the step budget.
bool BrightLampOnRay(float3 ray,float start,float end)
{
  // A short uniform ray can still have room to refine even when the
  // authored count equals the hardware cap.
  if(settings.y==0 || FogRaySteps(int(frame.fogTuning.x),int(enclosure.y),end-start,
      true,false,settings.x>0)>=int(enclosure.y)) return false;
  LightWalk walk=BeginWalk(ray,start);
  [loop] for(int n=0;n<16 && walk.t<end;++n) {
    float2 span;
    uint4 cell=NextCell(walk,ray,end,span);
    [loop] for(uint j=0;j<min(12u,cell.x);++j) {
      Lamp lamp=CellLight(cell,j);
      if(lamp.colorIntensity.w*frame.params.x*frame.fogTuning.z<=4) continue;
      Beam beam;
      if(!ClipLamp(lamp.positionRange,lamp.direction,ray,span,beam)) continue;
      float x=clamp(0,beam.limits.x,beam.limits.y);
      if(lamp.colorIntensity.w*frame.params.x*frame.fogTuning.z>4*(1+beam.perp2+x*x)) return true;
    }
  }
  return false;
}

float4 SegmentLamps(float3 ray,float begin,float dt,float density,FogSupport support,float jitter)
{
  if(settings.y==0) return 0;
  float2 bounds=begin+dt*support.bounds;
  LightWalk walk=BeginWalk(ray,bounds.x);
  float4 result=0;
  [loop] for(int n=0;n<16 && walk.t<bounds.y;++n) {
    float2 span;
    uint4 cell=NextCell(walk,ray,bounds.y,span);
    [loop] for(uint j=0;j<min(12u,cell.x);++j) {
      Lamp light=CellLight(cell,j);
      Beam beam;
      if(ClipLamp(light.positionRange,light.direction,ray,span,beam)) {
        float offset=frame.fogVolume.y==0 ? frac(jitter+.618033989*(LampBase(cell,j)/4)) : .5;
        result+=IntegrateLamp(light,beam,ray,begin,dt,density,support,offset);
      }
    }
  }
  return result;
}

// First slab carries sky visibility premultiplied by probe validity.
// This influences ambient haze only. Direct shafts use shadow maps.
float AmbientSky(float3 p)
{
  if(enclosure.x>0) return frame.skyParams.x;
  float layers=frame.skyVolumeMin.w;
  float3 uv=(p-frame.skyVolumeMin.xyz)*frame.skyVolumeScale.xyz;
  if(layers<.5 || any(uv<0) || any(uv>1)) return 1;
  uint w,h,d;
  skyGrid.GetDimensions(w,h,d);
  float inset=.5*layers/d;
  uv.z=clamp(uv.z,inset,1-inset)/layers;
  float4 v=skyGrid.SampleLevel(skyFilter,uv,0);
  return max(frame.skyParams.x,saturate(v.r/max(v.a,.001)));
}

float SliceOffset(uint3 id)
{
  float2 xy=float2(id.xy)+5.588238*temporal.x;
  return frac(52.9829189*frac(dot(xy,float2(.06711056,.00583715)))+.618034*id.z);
}
