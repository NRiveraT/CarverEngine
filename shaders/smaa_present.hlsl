// The finished image into the display target, dithered once at the end.
#include "common.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> colorIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState colorState : register(s0,space2);
float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  return float4(DitherDisplay(colorIn.Load(int3(int2(pos.xy),0)).rgb,pos.xy),1);
}
