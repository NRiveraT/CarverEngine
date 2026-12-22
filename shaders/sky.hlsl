// Full-screen sky: gradient + sun disk, from the view ray of each pixel.
#include "common.hlsli"

[[vk::binding(0, 3)]] cbuffer Frame : register(b0, space3) { FrameUniforms frame; };

[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture3D<float4> fogField : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState fogSampler : register(s0,space2);
#include "fog_read.hlsli"
[[vk::binding(1,3)]] cbuffer CloudView : register(b1,space3) { float4 cloudLayer,cloudGrid,cloudFootprint; };
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture3D<float4> cloudField : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState cloudSampler : register(s1,space2);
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

float4 PSMain(VSOut i) : SV_Target0
{
  float4 world = mul(frame.invViewProj, float4(i.ndc, 0.5, 1.0));
  float3 dir = normalize(world.xyz / world.w - frame.cameraPos.xyz);
  float d=frame.fogHeight.w;
  float3 color=Fogged(SkyColor(dir,frame),dir,d>0 ? d : frame.fogVolume.x,i.pos.xy);
  color=ThroughClouds(color,dir,cloudLayer.z,i.pos.xy);
  return float4((frame.shadow.w>0 || frame.skyParams.z>0 || frame.lightAudit.x>0 || frame.fogVolume.y>0) ? DisplayPixel(color,frame.params.x,i.pos.xy) : clamp(color,0,60000),1.0);
}
