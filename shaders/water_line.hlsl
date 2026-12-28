// The line where the surface of the water crosses the lens. Water climbs up the
// glass a little and bends light away, which looks like a soft dark band with a
// bright edge.
#include "water_block.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2DArray<float4> fields : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState fieldState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float2> groundMap : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState groundState : register(s1,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float4> sheetMap : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState sheetState : register(s2,space2);
#include "water_height.hlsli"
[[vk::binding(0,3)]] cbuffer Line : register(b0,space3) {
  float4x4 invViewProj;
  float4 view;  // corner of the view, 1/size
  float4 light; // rgb brightness around the lens
  WaterBlock water;
};
float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const float2 uv=(pos.xy-view.xy)*view.zw;
  const float4 p=mul(invViewProj,float4(uv*float2(2,-2)+float2(-1,1),1,1));
  const float3 lens=p.xyz/p.w;
  if(!Within(water,lens.xz)) discard;
  const float above=lens.y-SurfaceHeight(water,lens.xz);
  const float2 change=float2(ddx(lens.y),ddy(lens.y));
  const float t=above/max(length(change),1e-7)*view.w*130; // 1 is a 130th of the picture's height
  const float dark=exp(-t*t*.8),edge=exp(-(t-1.6)*(t-1.6)*3);
  const float share=saturate(.72*dark+.24*edge);
  if(share<.01) discard;
  const float3 color=light.rgb*lerp(water.deep.rgb*1.2,.75,edge/(dark+edge+1e-4));
  return float4(color,share);
}
