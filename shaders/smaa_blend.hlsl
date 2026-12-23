// SMAA 3 of 3: blend each pixel with its neighbours by the weights.
#include "smaa.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> colorIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState colorState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float4> weightsIn : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState weightsState : register(s1,space2);

float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  const float2 uv=pos.xy*metrics.xy;
  float4 offset;
  SMAANeighborhoodBlendingVS(uv,offset);
  return float4(SMAANeighborhoodBlendingPS(uv,offset,Bound(colorIn,colorState),Bound(weightsIn,weightsState)).rgb,1);
}
