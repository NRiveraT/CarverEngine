// Depth-only cutouts for local lights, sun cascades and fog.
[[vk::binding(0, 1)]] cbuffer Object : register(b0, space1) {
  float4x4 viewProj, model, normalMatrix;
  float4 push;
};
[[vk::binding(0, 3)]] cbuffer Material : register(b0, space3) {
  float4 matTint, matPbr, matEmit, matUV, matFloor, matDamp, matVariation;
  int4 matLayers;
  float4x4 matInverse;
};
[[vk::combinedImageSampler]][[vk::binding(0, 2)]] Texture2DArray<float4> colorPages : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]] SamplerState colorSampler : register(s0, space2);
struct VSIn {
  [[vk::location(0)]] float3 position : TEXCOORD0;
  [[vk::location(1)]] float3 normal : TEXCOORD1;
  [[vk::location(2)]] float2 uv : TEXCOORD2;
};
struct VSOut {
  float4 pos : SV_Position;
  float3 worldPos : TEXCOORD0;
  float3 normal : TEXCOORD1;
  float3 localNormal : TEXCOORD2;
  float2 uv : TEXCOORD3;
};

VSOut VSMain(VSIn v)
{
  VSOut o;
  float4 wp = mul(model, float4(v.position, 1.0));
  o.worldPos = wp.xyz;
  o.localNormal = v.normal;
  o.uv = v.uv;
  o.normal = mul((float3x3)normalMatrix, v.normal);
  o.pos = mul(viewProj, wp);

  o.pos.z-=push.x*dot(viewProj[2].xyz,mul((float3x3)model,v.normal));
  return o;
}
#include "coverage.hlsli"
