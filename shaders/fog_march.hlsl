#include "fog_light.hlsli"
[[vk::combinedImageSampler]][[vk::binding(2,0)]] Texture2D<float> sceneDepth : register(t2,space0);
[[vk::combinedImageSampler]][[vk::binding(2,0)]] SamplerState depthFilter : register(s2,space0);

// Distance is kept separately from transmittance for history and edge tests.
// The additional two channels preserve the winning full-resolution pixel.
[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  uint2 size=uint2(round(1/frame.fogViewport.zw));
  uint2 base=id.xy*2;
  if(any(base>=size)) return;
  uint2 pixel=base;
  float depth=0;
  [unroll] for(uint n=0;n<4;n++) {
    uint2 at=min(base+uint2(n&1,n>>1),size-1);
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
           lamp.colorIntensity.w*frame.params.x*frame.fogTuning.z>4*(1+d2)) {refine=true;break;}
      }
    }
  }
  uint steps=min(64u,(uint)frame.fogTuning.x*(refine && frame.fogTuning.y>0 ? 2u : 1u));
  [loop] for(uint k=0;k<steps && through>.001 && end>start;++k) {
    float next=MarchDistance(start,end,float(k+1)/steps);
    float dt=next-begin;
    float3 p=eye+dir*MarchDistance(start,end,(k+jitter)/steps);
    float4 m=SampleMedium(p,saturate((next-frame.fogHeight.z)/max(dt,1e-6)));
    begin=next;
    if(m.a<=1e-6) continue;
    float3 light=saturate(frame.params.y)*sky[min(3u,(uint)(sqrt((k+jitter)/steps)*4))];
    if(settings.z>0 && frame.shadow.x>.5) light+=sun*SunTint(p)*SunVis(p,float2(sw,sh));
    uint4 cell=FogCell(p);
    [loop] for(uint j=0;j<min(12u,cell.x);++j) light+=LampShaft(CellLight(cell,j),p,dir);
    float opacity=1-exp(-m.a*dt);
    sum+=through*opacity*(m.rgb/m.a)*light;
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
  lighting[uint3(id.xy,1)]=float4(min(distanceM,60000.),float2(pixel-base),depth==0 ? 1 : 0);
}
