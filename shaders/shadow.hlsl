// Sun shadow map: depth only, from the sun's orthographic view.
//
// Shift only light-space depth on a cave shell. Offsetting XYZ can open
// cracks at split normals or displace the rim of a cut. The depth change
// is signed: back walls facing away from the sun move toward the light.
#include "common.hlsli"

[[vk::binding(0, 1)]] cbuffer Object : register(b0, space1) {
  float4x4 lightModel;  // lightViewProj * model (model: rigid, as for the cave chunks)
  float4 push;          // x: shell offset in metres. Local shadow passes set it to zero.
};

struct VSIn {
  [[vk::location(0)]] float3 position : TEXCOORD0;
  [[vk::location(1)]] float3 normal : TEXCOORD1;
};

float4 VSMain(VSIn v) : SV_Position
{
  float4 clip = mul(lightModel, float4(v.position, 1.0));
  clip.z -= push.x * dot(lightModel[2].xyz, v.normal);
  return clip;
}

void PSMain() {}
