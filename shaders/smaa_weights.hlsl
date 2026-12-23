// SMAA 2 of 3: how far each edge runs and the shape of its ends give how much
// of a pixel the other side covers. The area table has a row per jitter.
#include "smaa.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> edgesIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState edgesState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float4> areaIn : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState areaState : register(s1,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float4> searchIn : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState searchState : register(s2,space2);

float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  const float2 uv=pos.xy*metrics.xy;
  float2 pixel;
  float4 offset[3];
  SMAABlendingWeightCalculationVS(uv,pixel,offset);
  return SMAABlendingWeightCalculationPS(uv,pixel,offset,Bound(edgesIn,edgesState),Bound(areaIn,areaState),
                                         Bound(searchIn,searchState),float4(options.zzz,0));
}
