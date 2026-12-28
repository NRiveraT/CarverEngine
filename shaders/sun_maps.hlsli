// The frame's sun maps and a surface under them. sunMap and sunSampler come from
// the includer, the filter from sun_filter.hlsli. Depth is conventional, 0 nearest to the sun:
// the camera's reverse-Z convention never applies to these textures.
float4 SunLayer(int i) {return frame.sunLayers[i];}
float4 ReadSunMap(float2 corner,int layer)
{
  return sunMap.GatherRed(sunSampler,float3(corner/frame.sunFilter.x,layer));
}
#include "sun_filter.hlsli"

SunMaps FrameSun()
{
  SunMaps maps;
  maps.size=frame.sunFilter.x;
  maps.count=int(frame.sunFilter.y);
  maps.span=frame.sunFilter.z;
  maps.tangent=frame.sunFilter.w;
  maps.widest=frame.shadow.y;
  maps.lift=frame.shadow.z;
  maps.fadeStart=frame.shadowMaps.x;
  maps.fadeEnd=frame.shadowMaps.y;
  maps.rough=frame.lightAudit.y;
  return maps;
}
// Position and direction along the light's axes: right, up, toward the sun.
float3 SunAt(float3 p) {return mul(frame.sunView,float4(p,1)).xyz;}
float3 SunAxes(float3 n)
{
  return float3(dot(n,frame.sunView[0].xyz),dot(n,frame.sunView[1].xyz),dot(n,frame.sunDir.xyz));
}
// "plane" is the triangle's normal, "lift" the smooth one to step off the surface along.
SunReceiver SunSurface(float3 p,float3 plane,float3 lift)
{
  SunReceiver r;
  r.at=SunAt(p);
  r.plane=SunAxes(plane);
  if(r.plane.z<0) r.plane=-r.plane;
  r.lift=SunAxes(lift);
  r.slack=CopyError(frame,p);
  return r;
}
