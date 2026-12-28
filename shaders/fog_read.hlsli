#include "air_read.hlsli"

float4 ScreenFog(float2 pixel,float3 dir,float distanceM)
{
  int stride=int(frame.fogVolume.w);
  int2 size=(int2(round(1/frame.fogViewport.zw))+stride-1)/stride;
  float2 at=(pixel-frame.fogViewport.xy)/stride-.5;
  float2 f=frac(at);
  float total=0,closest=1e30,to=0;
  float4 sum=0,best=float4(0,0,0,1);
  [unroll] for(int i=0;i<4;++i) {
    int2 corner=int2(i&1,i>>1);
    int2 cell=clamp(int2(floor(at))+corner,0,size-1);
    float d=fogField.Load(int4(cell,1,0)).x;
    float4 value=fogField.Load(int4(cell,0,0));
    float off=abs(d-distanceM);
    if(off<closest) { closest=off; to=d; best=value; }
    if(!FogSameSurface(d,distanceM)) continue;
    float2 w=lerp(1-f,f,float2(corner));
    float weight=w.x*w.y+.0001;
    total+=weight;
    sum+=weight*value;
  }
  if(total>0) return sum/total;
  // No depth match at a thin silhouette. Carry the closest ray analytically.
  float eye=frame.cameraPos.y;
  float4 h=frame.fogHeight;
  float a=FogThrough(to,eye,eye+dir.y*to,frame.fog.a,h.x,h.y,h.z);
  float b=FogThrough(distanceM,eye,eye+dir.y*distanceM,frame.fog.a,h.x,h.y,h.z);
  float opacity=distanceM>=to ? 1-best.a*saturate(b/max(a,.00001)) :
    (1-best.a)*(a<.9999 ? saturate((1-b)/(1-a)) : saturate(distanceM/max(to,.001)));
  float3 mean=best.a<.9999 ? best.rgb/(1-best.a) : frame.fog.rgb*saturate(frame.params.y);
  return float4(mean*opacity,1-opacity);
}

// Only the fog of the level itself: the zones and the layer of World Settings.
float3 LocalFog(float3 color,float3 dir,float distanceM,float2 pixel)
{
  if (frame.fogVolume.y==6) return 0; // Sky has no raster shadow binding.
  float eye=frame.cameraPos.y;
  float endY=eye+dir.y*distanceM;
  float reach=frame.fogVolume.x;
  if (reach<=0) return ApplyFog(color,distanceM,eye,endY,frame.fog,frame.fogHeight);
  float2 uv=(pixel-frame.fogViewport.xy)*frame.fogViewport.zw;
  float slice=FogSliceCoordinate(distanceM,reach);
  bool screen=frame.fogVolume.w>0;
  float4 fog;
  if(screen) fog=ScreenFog(pixel,dir,distanceM);
  else fog=fogField.SampleLevel(fogSampler,float3(uv,slice),0);
  if (frame.fogVolume.y==5 && abs(uv.x-.5)<frame.fogViewport.z) return float3(1,1,1);
  // Clamp-to-edge returns the first full cell right at the eye.
  if (!screen && slice<.5/64.) fog=lerp(float4(0,0,0,1),fog,saturate(slice*64.+.5));
  if (frame.fogVolume.y>1.5 && frame.fogVolume.y<4.5) return fog.rgb;
  if (frame.fogVolume.y==1) return (1.0-saturate(fog.a)).xxx;
  if (!screen && distanceM>reach) {
    float4 h=frame.fogHeight;
    h.z=max(0,h.z-reach);
    float4 tail=frame.fog;
    tail.rgb*=saturate(frame.params.y);
    color=ApplyFog(color,distanceM-reach,eye+dir.y*reach,endY,tail,h);
  }
  return color*fog.a+fog.rgb;
}

// What the eye gets of a colour that is this far away: first the air of the atmosphere, then the fog.
float3 Fogged(float3 color,float3 dir,float distanceM,float2 pixel)
{
  [branch] if(frame.ground.w>0) color=ThroughAir(color,distanceM,pixel);
  return LocalFog(color,dir,distanceM,pixel);
}
