// Full-screen sky: gradient + sun disk, from the view ray of each pixel.
#include "common.hlsli"

[[vk::binding(0, 3)]] cbuffer Frame : register(b0, space3) { FrameUniforms frame; };

[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture3D<float4> fogField : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState fogSampler : register(s0,space2);
[[vk::binding(1,3)]] cbuffer CloudView : register(b1,space3) { float4 cloudLayer,cloudGrid,cloudFootprint; };
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture3D<float4> cloudField : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState cloudSampler : register(s1,space2);
#include "fog_read.hlsli"
#include "cloud_read.hlsli"
struct VSOut {
  float4 pos : SV_Position;
  float2 ndc : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
  float2 p = float2((id << 1) & 2, id & 2) * 2.0 - 1.0;  // (-1,-1) (3,-1) (-1,3)
  VSOut o;
  o.pos = float4(p, 0.0, 1.0);
  o.ndc = p;
  return o;
}

// The sun is .53 degrees wide and darker towards its rim. Its colour is that of the light it sends here.
float3 SunDisc(float3 dir)
{
  const float off=length(dir-frame.sunDir.xyz)/.00465;
  const float soft=max(fwidth(off),.001);
  const float rim=sqrt(saturate(1-off*off));
  const float seen=saturate((1-off)/soft+.5)*smoothstep(-.0008,.0008,dir.y-(frame.ground.w-2));
  return frame.sunColor.rgb*frame.sunDir.w*(seen*46000*(.4+.6*rim));
}

float4 PSMain(VSOut i) : SV_Target0
{
  float4 world = mul(frame.invViewProj, float4(i.ndc, 0.5, 1.0));
  float3 dir = normalize(world.xyz / world.w - frame.cameraPos.xyz);
  float d=frame.fogHeight.w;
  float3 color=frame.ground.w>0 ? AirSky(dir)+SunDisc(dir) : SkyColor(dir,frame);
  color=LocalFog(color,dir,d>0 ? d : frame.fogVolume.x,i.pos.xy);
  color=ThroughClouds(color,dir,cloudLayer.z,i.pos.xy);
  return float4((frame.shadow.w>0 || frame.skyParams.z>0 || frame.lightAudit.x>0 || frame.fogVolume.y>0) ? DisplayPixel(color,frame.params.x,i.pos.xy) : clamp(color,0,60000),1.0);
}
