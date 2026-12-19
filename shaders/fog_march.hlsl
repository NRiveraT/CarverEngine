#include "fog_light.hlsli"
[[vk::combinedImageSampler]][[vk::binding(2,0)]] Texture2D<float> sceneDepth : register(t2,space0);
[[vk::combinedImageSampler]][[vk::binding(2,0)]] SamplerState depthFilter : register(s2,space0);

// Distance is kept separately from transmittance for history and edge tests.
// Metadata stores endpoint, packed winning pixel, scattering distance and sky flag.
[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  uint2 size=uint2(round(1/frame.fogViewport.zw));
  uint stride=uint(frame.fogVolume.w);
  uint2 base=id.xy*stride;
  if(any(base>=size)) return;
  uint2 pixel=base;
  float depth=0;
  [loop] for(uint n=0;n<stride*stride;n++) {
    uint2 at=min(base+uint2(n%stride,n/stride),size-1);
    float z=sceneDepth.Load(int3(uint2(frame.fogViewport.xy)+at,0));
    if(z>depth) { pixel=at; depth=z; }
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
  float jitter=SliceOffset(id);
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
    if(frame.fogTuning.y>0 && !refine) {
      uint4 cell=FogCell(samplePos);
      [loop] for(uint j=0;j<min(12u,cell.x);++j) {
        Lamp lamp=CellLight(cell,j);
        float3 delta=lamp.positionRange.xyz-eye;
        float3 closest=delta-dir*clamp(dot(dir,delta),start,end);
        float d2=dot(closest,closest);
        if(d2<lamp.positionRange.w*lamp.positionRange.w &&
           lamp.colorIntensity.w*frame.params.x*frame.fogTuning.z>4*(1+d2)) {
          // Enclose the segment inside the range sphere in a smaller ball.
          float t=dot(dir,delta);
          float h=sqrt(max(0,lamp.positionRange.w*lamp.positionRange.w-dot(delta-dir*t,delta-dir*t)))+.001;
          float a=max(start,t-h), b=min(end,t+h);
          float3 v=dir*((a+b)*.5)-delta;
          float axis=dot(v,lamp.direction.xyz), c=lamp.direction.w;
          if(c>0 && length(v-axis*lamp.direction.xyz)*c-axis*sqrt(saturate(1-c*c))>(b-a)*.5+.002) continue;
          refine=true;
          break;
        }
      }
    }
  }
  uint steps=FogRaySteps(int(frame.fogTuning.x),int(enclosure.y),end-start,
                         frame.fogTuning.y>0,refine,settings.x>0);
  // Stratify visibility independently of lamp and density samples.
  // Extra work samples only sun visibility. Density and lamps stay on
  // the original march and the transition budget is shared by the ray.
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
    float4 m=SegmentMedium(eye+dir*begin,dir*dt,
                           saturate((next-frame.fogHeight.z)/max(dt,1e-6)),anchor);
    float sampleDistance=begin+dt*anchor;
    float3 p=eye+dir*sampleDistance;
    begin=next;
    if(m.a<=1e-6) continue;
    float3 light=saturate(frame.params.y)*sky[min(3u,(uint)((k+jitter)*4/steps))];
    float opacity=1-exp(-m.a*dt);
    float3 scatter=through*opacity*(m.rgb/m.a);
    if(traceSun) {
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
        float v=SunVis(eye+dir*d,dims);
        lit+=v;
        litDistance+=v*d;
      }
      if(lit>0) {
        float centre=litDistance/lit;
        float3 beam=sun*SunTint(eye+dir*centre)*(lit/taps);
        float w=dot(scatter*beam,float3(.2126,.7152,.0722));
        energy+=w;
        moment+=w*centre;
        light+=beam;
      }
    }
    uint4 cell=FogCell(p);
    float3 local=0;
    [loop] for(uint j=0;j<min(12u,cell.x);++j) local+=LampShaft(cell,j,p,dir);
    // Reproject local scattering at its own depth, not the wall behind it.
    float importance=dot(scatter*local,float3(.2126,.7152,.0722));
    if(settings.x>0) importance+=through*opacity*saturate(1-frame.fog.a/max(m.a,1e-6));
    moment+=importance*sampleDistance;
    energy+=importance;
    sum+=scatter*(light+local);
    through*=1-opacity;
  }
  if(distanceM>end) {
    float3 from=eye+dir*end;
    float tail=FogThrough(distanceM-end,from.y,eye.y+dir.y*distanceM,frame.fog.a,
      frame.fogHeight.x,frame.fogHeight.y,max(0,frame.fogHeight.z-end));
    float3 ambient=saturate(frame.params.y)*sky[3];
    if(settings.z>0 && frame.shadow.x>.5)
      {
        float3 tailPoint=from+dir*min(200.,.5*(distanceM-end));
        ambient+=sun*SunTint(tailPoint)*SunVis(tailPoint,float2(sw,sh));
      }
    sum+=through*(1-tail)*frame.fog.rgb*ambient;
    through*=tail;
  }
  lighting[id]=float4(clamp(sum,0,60000),through);
  lighting[uint3(id.xy,1)]=float4(min(distanceM,60000.),(pixel.x-base.x)+stride*(pixel.y-base.y),ShaftAnchor(moment,energy,end),depth==0 ? 1 : 0);
}
