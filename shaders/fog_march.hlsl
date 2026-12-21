#include "fog_light.hlsli"
[[vk::combinedImageSampler]][[vk::binding(2,0)]] Texture2D<float> sceneDepth : register(t2,space0);
[[vk::combinedImageSampler]][[vk::binding(2,0)]] SamplerState depthFilter : register(s2,space0);

// A screen ray can miss every local volume even in a scene with mist.
// Cull against the whole segment in box space before entering the march.
// Pad for cancellation in large world coordinates. Per-step clipping and
// the authored zone count used by the sampling policy remain unchanged.
uint RayZones(float3 origin,float3 ray)
{
  uint mask=0;
  [loop] for(uint i=0;i<uint(settings.x);++i) {
    float4x4 box=zones[i].inverseBox;
    float3 p=mul(box,float4(origin,1)).xyz;
    float3 d=mul(box,float4(ray,0)).xyz;
    float3 pad=1e-5*(1+mul(abs(box),float4(abs(origin)+abs(ray),1)).xyz);
    if(all(abs(p+.5*d)<=.5+.5*abs(d)+pad)) mask|=1u<<i;
  }
  return mask;
}

// For short light lists, project the range spheres once. Segments
// outside this conservative span cannot touch a lamp. Within it keep
// the original grid splits, cell priority, cone clipping and jitter.
float2 RayLampSpan(float3 dir,float start,float end,out bool canRefine)
{
  canRefine=true;
  // settings.y counts active lamps. The actual upload includes disabled
  // slots, and frame.params.z counts those too.
  uint lamps=uint(frame.params.z);
  if(lamps>4) return float2(start,end);
  float2 span=float2(1e30,-1e30);
  canRefine=false;
  [loop] for(uint i=0;i<lamps;++i) {
    float4 sphere=asfloat(gridData[i*4]);
    float power=asfloat(gridData[i*4+1].w);
    if(power<=0) continue;
    // Clip by closest approach as in ClipLamp. A distant lamp beside
    // the ray must not stretch the active interval across the hallway.
    float3 delta=frame.cameraPos.xyz-sphere.xyz;
    float t=-dot(delta,dir);
    float pad=1e-5*(1+abs(t)+sphere.w+end);
    float range=sphere.w+pad;
    if(t+range<start || t-range>end) continue;
    float3 radial=delta+t*dir;
    float chord2=range*range-dot(radial,radial);
    if(chord2<=0) continue;
    float extent=sqrt(chord2)+pad;
    span.x=min(span.x,t-extent);
    span.y=max(span.y,t+extent);
    if(power*frame.params.x*frame.fogTuning.z>4) canRefine=true;
  }
  return span;
}

// Distance is kept separately from transmittance for history and edge tests.
// Metadata stores endpoint, packed winning pixel, scattering distance and sky flag.
[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  uint2 size=uint2(round(1/frame.fogViewport.zw));
  uint stride=uint(frame.fogVolume.w);
  uint2 base=id.xy*stride;
  if(any(base>=size)) return;
  uint2 pixel=base,farPixel=base;
  float depth=0,farDepth=1;
  [loop] for(uint n=0;n<stride*stride;n++) {
    uint2 at=min(base+uint2(n%stride,n/stride),size-1);
    float z=sceneDepth.Load(int3(uint2(frame.fogViewport.xy)+at,0));
    if(z>depth) { pixel=at; depth=z; }
    if(z<farDepth) { farPixel=at; farDepth=z; }
  }
  // Retain both layers around silhouettes without another render target.
  // Reverse Z. A stable checkerboard gives depth-aware upsampling a
  // background ray where all-nearest selection would erase a light shaft.
  if(((id.x+id.y)&1)!=0 && farDepth<.94*depth) {
    pixel=farPixel;
    depth=farDepth;
  }
  float2 uv=(float2(pixel)+.5)/size;
  float3 eye=frame.cameraPos.xyz;
  float3 dir=FogRay(uv);
  float distanceM=frame.fogHeight.w>0 ? frame.fogHeight.w : frame.fogVolume.x;
  if(depth>0) {
    float4 hit=mul(frame.invViewProj,float4(uv*float2(2,-2)+float2(-1,1),depth,1));
    distanceM=min(length(hit.xyz/hit.w-eye),60000.);
  }
  float start=settings.x>0 ? 0 : min(frame.fogHeight.z,distanceM);
  float end=min(distanceM,start+frame.fogVolume.x);
  uint mode=uint(frame.fogVolume.y);
  float jitter=mode==0 ? SliceOffset(id) : .5;
  uint sw,sh;
  shadowMap.GetDimensions(sw,sh);
  float phase=frame.fogTuning.z*FogPhase(dot(dir,frame.sunDir.xyz),temporal.z);
  float3 sun=frame.sunColor.rgb*(frame.sunDir.w*settings.z*phase);
  float3 sum=0;
  float through=1;
  float begin=start;
  float moment=0,energy=0;
  // Concentrate extra work on bright sun and rays crossing a bright lamp.
  bool refine=max(sun.x,max(sun.y,sun.z))*frame.params.x>4 && frame.shadow.x>.5;
  float sky[4];
  [unroll] for(int i=0;i<4;++i) {
    float3 samplePos=eye+dir*MarchDistance(start,end,(i+jitter)/4.);
    sky[i]=AmbientSky(samplePos);
  }
  uint zoneMask=RayZones(eye+dir*start,dir*(end-start));
  bool canRefine=false;
  float2 lampSpan=float2(1e30,-1e30);
  if(settings.y>0) lampSpan=RayLampSpan(dir,start,end,canRefine);
  if(frame.fogTuning.y>0 && !refine && canRefine) refine=BrightLampOnRay(dir,start,end);
  uint steps=FogRaySteps(int(frame.fogTuning.x),int(enclosure.y),end-start,
                         frame.fogTuning.y>0,refine,settings.x>0);
  // The sun visibility budget is independent of local lamp quadrature.
  bool traceSun=settings.z>0 && frame.shadow.x>.5;
  bool edges=traceSun && frame.fogTuning.y>0 && end>start;
  float2 dims=float2(sw,sh);
  float spatial=frac(52.9829189*frac(dot(float2(id.xy),float2(.06711056,.00583715))));
  float rotation=frac(spatial+ShaftPhase(int(temporal.x)));
  int budget=8;
  [loop] for(uint k=0;k<steps && through>.001 && end>start;++k) {
    float next=MarchDistance(start,end,float(k+1)/steps);
    float dt=next-begin;
    float phaseInCell=frac(jitter+k*.618033989);
    float anchor;
    FogSupport support;
    float4 m=SegmentMedium(eye+dir*begin,dir*dt,
                           saturate((next-frame.fogHeight.z)/max(dt,1e-6)),zoneMask,anchor,support);
    float sampleDistance=begin+dt*anchor;
    begin=next;
    if(m.a<=1e-6) continue;
    float3 light=saturate(frame.params.y)*sky[min(3u,(uint)((k+jitter)*4/steps))];
    float opacity=FogBeamOpacity(m.a*dt);
    float3 scatter=through*opacity*(m.rgb/m.a);
    if(mode>=2 && mode<=4) light=0;
    if(traceSun && mode!=3) {
      // Choose strata before reading visibility. Refining only successful
      // hits systematically underweights small openings. Keep the original
      // two taps per segment plus at most eight extra per ray.
      int taps=edges ? ShaftSamples(dt,budget) : 1;
      if(edges) budget-=taps-2;
      float lit=0,litDistance=0;
      float offset=frac(rotation+.618033989*k);
      [loop] for(int j=0;j<taps;++j) {
        float t=edges ? (j+offset)/taps : phaseInCell;
        float d=next-dt*(1-t);
        float v=mode==5 && uv.x<.5 ? 1 : SunVis(eye+dir*d,dims);
        lit+=v;
        litDistance+=v*d;
      }
      if(mode==4) {
        light=float3(1-lit/taps,lit/taps,0);
        scatter=(through*opacity).xxx;
      } else if(lit>0) {
        float centre=litDistance/lit;
        float3 beam=sun*SunTint(eye+dir*centre)*(lit/taps);
        float w=dot(scatter*beam,float3(.2126,.7152,.0722));
        energy+=w;
        moment+=w*centre;
        light+=beam;
      }
    }
    float4 local=0;
    [branch] if(mode!=2 && mode!=4 && next>=lampSpan.x && next-dt<=lampSpan.y)
      local=SegmentLamps(dir,next-dt,dt,m.a,support,mode==0 ? frac(rotation+.618033989*k) : .5);
    // Use the actual centroid of the intercepted light. The mist itself
    // contributes a separate depth moment when there is no bright shaft.
    float importance=dot(scatter*local.rgb,float3(.2126,.7152,.0722));
    float localLuma=dot(local.rgb,float3(.2126,.7152,.0722));
    float mist=through*opacity*(1-support.hazeMass);
    moment+=importance*(local.a/max(localLuma,1e-12))+mist*sampleDistance;
    energy+=importance+mist;
    sum+=scatter*(light+local.rgb);
    through*=1-opacity;
  }
  if(distanceM>end) {
    float3 from=eye+dir*end;
    float tail=FogThrough(distanceM-end,from.y,eye.y+dir.y*distanceM,frame.fog.a,
      frame.fogHeight.x,frame.fogHeight.y,max(0,frame.fogHeight.z-end));
    float3 ambient=mode>=2 && mode<=4 ? 0 : saturate(frame.params.y)*sky[3];
    if(traceSun && mode!=3 && mode!=4) {
      // Bound work beyond the volume. One visibility test for the entire
      // tail would turn distant fog on and off at each shadow boundary.
      float extent=min(400.,distanceM-end);
      [unroll] for(int sampleIndex=0;sampleIndex<3;++sampleIndex) {
        float3 tailPoint=from+dir*(extent*((sampleIndex+jitter)/3));
        float v=mode==5 && uv.x<.5 ? 1 : SunVis(tailPoint,dims);
        ambient+=sun*SunTint(tailPoint)*(v/3);
      }
    }
    sum+=through*(1-tail)*frame.fog.rgb*ambient;
    through*=tail;
  }
  lighting[id]=float4(clamp(sum,0,60000),through);
  lighting[uint3(id.xy,1)]=float4(min(distanceM,60000.),(pixel.x-base.x)+stride*(pixel.y-base.y),ShaftAnchor(moment,energy,end),depth==0 ? 1 : 0);
}
