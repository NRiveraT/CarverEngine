// Screen motion of moving objects, in pixels, current minus previous. Static
// surfaces are not drawn: smaa_temporal finds their motion from depth.
[[vk::binding(0,1)]] cbuffer Object : register(b0,space1) {
  float4x4 raster; // with this frame's jitter
  float4x4 now;
  float4x4 before;
};
[[vk::binding(0,3)]] cbuffer View : register(b0,space3) {
  float4 view; // size in pixels
};
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);

struct VSOut {
  float4 pos : SV_Position;
  float3 current : TEXCOORD0;
  float3 previous : TEXCOORD1;
};
// The second stream holds last frame's skinned vertices, or the same ones.
VSOut VSMain([[vk::location(0)]] float3 position : POSITION0,[[vk::location(1)]] float3 last : POSITION1) {
  VSOut o;
  o.pos=mul(raster,float4(position,1));
  o.current=mul(now,float4(position,1)).xyw;
  o.previous=mul(before,float4(last,1)).xyw;
  return o;
}
float2 PSMain(VSOut i):SV_Target0 {
  // Only the visible surface counts, including through cutout holes.
  const float depth=depthIn.Load(int3(int2(i.pos.xy),0));
  if(abs(depth-i.pos.z)>.002*max(depth,i.pos.z)) discard;
  if(i.previous.z<=0) return 0;
  return (i.current.xy/i.current.z-i.previous.xy/i.previous.z)*float2(.5,-.5)*view.xy;
}
