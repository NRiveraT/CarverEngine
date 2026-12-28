// A copy of the scene for the water shader, taken before anything transparent:
// colour, with metres from the eye plane in alpha, 0 where nothing was drawn.
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> color : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState colorState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float> depth : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState depthState : register(s1,space2);
[[vk::binding(0,3)]] cbuffer Copy : register(b0,space3) {float4 lens;}; // near, far
float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const int3 at=int3(pos.xy,0);
  const float z=depth.Load(at);
  const float metres=z>0 ? min(lens.x*lens.y/lerp(lens.x,lens.y,z),59000) : 0;
  return float4(min(color.Load(at).rgb,60000),metres);
}
