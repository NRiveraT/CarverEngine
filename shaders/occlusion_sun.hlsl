// The sun's shadow maps, filtered for every opaque pixel. Inside mesh.hlsl the
// same filter costs registers and time also where the sun never shines.
#define FAST_SHADOWS
#include "common.hlsli"
#include "occlusion.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2DArray<float> sunMap : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState sunSampler : register(s1,space2);
#ifndef HALF_RESOLUTION
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float2> halfIn : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState halfState : register(s2,space2);
#endif
#include "occlusion_depth.hlsli"
// Mirrors Renderer::RunSunMask.
[[vk::binding(1,3)]] cbuffer Sun : register(b1,space3) {
  float4x4 world;   // from the axes above
  float4 settings;  // unused, fewer samples, half resolution first, depth tolerance
};
[[vk::binding(2,3)]] cbuffer Frame : register(b2,space3) { FrameUniforms frame; };
[[vk::binding(3,3)]] cbuffer Ground : register(b3,space3) { float4 coverGround[256]; };
#include "sun_cover.hlsli"
#include "sun_maps.hlsli"

// For a surface that casts a shadow itself, and for one that does not.
typedef float2 ShadowValue;
bool HalfFirst() {return settings.z>0;}
float2 Shadows(int2 pixel,float2 wanted,out float2 width) {
  width=0;
  const float3 P=At(pixel);
  const float3 p=mul(world,float4(P,1)).xyz;
  // Inside the rock no map is needed. The raw view shows what the maps say there.
  if (frame.shadow.w<1.5 && Contained(p,frame.sunDir.xyz,frame.sunFilter.w)) return 0;
  const float3 n=normalize(mul((float3x3)world,Normal(pixel,P)));
  // A facet turned well away gets no sun whatever its shading normal says.
  // mesh.hlsl decides about the ones near the edge.
  if (dot(n,frame.sunDir.xyz)<-.5) return 0;
  const float spacing=SampleWidth(P);
  const ShadowEdge edge=SunShadow(FrameSun(),SunSurface(p,n,n),ShadowNoise(p,n,spacing),settings.y>0 ? 8 : 16);
  width=edge.width/spacing;
  return float2(edge.lit,edge.open);
}
#include "shadow_image.hlsli"
