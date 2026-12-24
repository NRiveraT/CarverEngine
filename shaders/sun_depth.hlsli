// The sun as fog and coloured glass see it. Needs transmission and transmitSampler
// on top of what sun_maps.hlsli asks for.
#include "sun_maps.hlsli"

// Receiver depth, stored depth, visibility and whether there are maps at all.
// Air has no plane to follow and nothing to step off, so one texel decides.
float AirDepth(SunMaps maps,int layer,float2 across)
{
  const float2 texel=SunTexel(maps,frame.sunLayers[layer],across);
  return InSunMap(maps,texel) ? sunMap.SampleLevel(sunSampler,float3(texel/maps.size,layer),0) : 1;
}
float AirSeen(SunMaps maps,int layer,float depth,float stored)
{
  return stored>=1 ? 1 : FogVisibility(depth,stored,frame.sunLayers[layer].w/maps.span);
}
float4 AirShadow(float3 p)
{
  if(frame.shadow.x<.5) return 0;
  const SunMaps maps=FrameSun();
  const float3 at=SunAt(p);
  const SunPick pick=PickSunLayer(maps,at.xy);
  const float stored=AirDepth(maps,pick.layer,at.xy);
  float lit=AirSeen(maps,pick.layer,at.z,stored);
  [branch] if(pick.next>0)
    lit=lerp(lit,AirSeen(maps,pick.layer+1,at.z,AirDepth(maps,pick.layer+1,at.xy)),pick.next);
  return float4(at.z,stored,lit,1);
}

float4 ReadPane(float2 texel) {return transmission.Load(int3(texel,0));}
#include "sun_tint.hlsli"

SunPanes FramePanes()
{
  SunPanes panes;
  panes.size=frame.transmit.x;
  panes.bias=frame.transmit.y;
  panes.close=int(frame.transmit.z);
  return panes;
}
float3 SunTint(SunReceiver r)
{
  if(frame.transmit.x<=0) return 1;
  return LightThroughPanes(FrameSun(),FramePanes(),r);
}
float3 AirTint(float3 p)
{
  if(frame.transmit.x<=0) return 1;
  return AirThroughPanes(FrameSun(),FramePanes(),SunAt(p));
}

float3 FogRay(float2 uv)
{
  float4 world=mul(frame.invViewProj,float4(uv*float2(2,-2)+float2(-1,1),.5,1));
  return normalize(world.xyz/world.w-frame.cameraPos.xyz);
}
