// Depth-only path for opaque terrain stored in world coordinates. The
// displacement field is evaluated with the camera eye and resident pages,
// even when the projection belongs to a lamp or a directional shadow.
#include "rock_shell.hlsli"

struct Caster {
  float4x4 lightModel;
  float4 push;
};
[[vk::binding(0, 1)]] cbuffer Object : register(b0, space1) {
  Caster casters[16];
};

struct VSIn {
  [[vk::location(0)]] float3 position : TEXCOORD0;
  [[vk::location(1)]] float3 normal : TEXCOORD1;
};

float4 VSMain(VSIn v,uint id : SV_InstanceID) : SV_Position
{
  float4 wp=float4(v.position,1);
  float movement;
  float4 clip=RockClip(casters[id].lightModel,wp,v.normal,true,movement);
  // Preserve the depth-only bias from shadow.hlsl after shell projection.
  clip.z-=casters[id].push.x*dot(casters[id].lightModel[2].xyz,v.normal);
  return clip;
}
