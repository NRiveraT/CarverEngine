#include "fog_light.hlsli"
[[vk::combinedImageSampler]][[vk::binding(2,0)]] Texture3D<float4> history : register(t2,space0);
[[vk::combinedImageSampler]][[vk::binding(2,0)]] SamplerState historySampler : register(s2,space0);
float4 Reproject(float3 centre,float4 current,float localPeak)
{
  float4 clip=mul(previousVP,float4(centre,1));
  float distanceM=length(centre-previousEye.xyz);
  if(temporal.y==0 || clip.w<=0 || any(abs(clip.xy)>=clip.w) ||
     distanceM>=frame.fogVolume.x) return current;
  float3 uv=float3(SunUV(clip.xy/clip.w),FogIndex(distanceM,frame.fogVolume.x)/64.);
  // Cropped history is valid only inside the previous filtered footprint.
  // Region changes also invalidate the history signature on the CPU.
  uint w,h,d;
  history.GetDimensions(w,h,d);
  float2 prior=uv.xy*float2(w,h);
  if(any(prior<region.xy+.5) || any(prior>region.zw-.5)) return current;
  float4 old=history.SampleLevel(historySampler,uv,0);
  if(abs(old.a-current.a)>.2*max(current.a,.00001)) return current;
  // Fast response at moving light edges, including when a beam leaves.
  float update=1-frame.fogTuning.w;
  if(settings.w==0) return lerp(old,current,update);
  float peak=max(current.r,max(current.g,current.b));
  float oldPeak=max(old.r,max(old.g,old.b));
  float change=abs(oldPeak-peak)/max(.01,max(oldPeak,peak));
  // A departing beam may leave no current contribution. Only accelerate
  // decay within a lamp radius, preserving sunlight convergence elsewhere.
  float nearLamp=0;
  uint4 nearby=FogCell(centre);
  [loop] for(uint j=0;j<min(12u,nearby.x);++j) {
    float4 sphere=CellLight(nearby,j).positionRange;
    if(distance(centre,sphere.xyz)<sphere.w) nearLamp=1;
  }
  float reactive=max(saturate(localPeak/max(.01,peak)),nearLamp*saturate(change*2-1));
  return lerp(old,current,max(update,.85*reactive));
}

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  uint w,h,d;
  lighting.GetDimensions(w,h,d);
  id.xy+=uint2(region.xy);
  if(any(id.xy>=uint2(region.zw)) || id.x>=w || id.y>=h || id.z>=d) return;
  float2 uv=(float2(id.xy)+.5)/float2(w,h);
  float3 dir=FogRay(uv);
  uint sw,sh;
  shadowMap.GetDimensions(sw,sh);
  uint mode=(uint)frame.fogVolume.y;
  if(mode==6) {
    lighting[id]=id.z==0 ? AirShadow(frame.cameraPos.xyz+dir*frame.fogVolume.z,float2(sw,sh)) : 0;
    return;
  }
  float reach=frame.fogVolume.x;
  float begin=FogSlice(id.z,reach), end=FogSlice(id.z+1,reach);
  float offset=mode==0 ? SliceOffset(id) : .5;
  float3 p=frame.cameraPos.xyz+dir*FogSlice(id.z+offset,reach);
  float anchor;
  FogSupport support;
  float4 m=SegmentMedium(frame.cameraPos.xyz+dir*begin,dir*(end-begin),
                         saturate((end-frame.fogHeight.z)/(end-begin)),(1u<<uint(settings.x))-1u,anchor,support);
  float3 lampPoint=frame.cameraPos.xyz+dir*lerp(begin,end,anchor);
  if(m.a<=1e-6) { lighting[id]=0; return; }
  float3 tint=m.rgb/m.a;
  bool sunActive=settings.z>0 && frame.shadow.x>.5;
  float visible=sunActive ? SunVis(p,float2(sw,sh)) : 0;
  if((mode==0 || mode==2) && sunActive && frame.fogTuning.y>0) {
    // The second stratum catches visibility changes inside a deep slice.
    float3 other=frame.cameraPos.xyz+dir*FogSlice(id.z+frac(offset+.5),reach);
    float v=SunVis(other,float2(sw,sh));
    if(abs(v-visible)>.5) {
      float middle=SunVis(frame.cameraPos.xyz+dir*FogSlice(id.z+.5,reach),float2(sw,sh));
      visible=(visible+v+middle)/3;
    } else visible=.5*(visible+v);
  }
  if(mode==5 && uv.x<.5 && sunActive) visible=1;
  float phase=frame.fogTuning.z*FogPhase(dot(dir,frame.sunDir.xyz),temporal.z);
  float3 sun=SunTint(p)*frame.sunColor.rgb*(frame.sunDir.w*settings.z*phase*visible);
  float3 local=SegmentLamps(dir,begin,end-begin,m.a,support,offset).rgb;
  float3 source=tint*(saturate(frame.params.y)*AmbientSky(lampPoint)+sun+local);
  if(mode==2) source=tint*sun;
  if(mode==3) source=tint*local;
  if(mode==4) source=sunActive ? float3(1-visible,visible,0) : 0;
  float4 cell=clamp(float4(source,m.a),0,60000.);
  float3 centre=frame.cameraPos.xyz+dir*FogSlice(id.z+.5,reach);
  lighting[id]=Reproject(centre,cell,max(local.r,max(local.g,local.b)));
}
