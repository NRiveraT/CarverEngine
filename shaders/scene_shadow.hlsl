// Shadow depth for many records in one indirect call. Matches shadow.hlsl.
struct Record {
  float4x4 model,normal;
  float4 lo,hi;
  uint4 draw,group;
  float4 material[8];
};
[[vk::binding(0,0)]] StructuredBuffer<Record> scene : register(t0,space0);
[[vk::binding(0,1)]] cbuffer View : register(b0,space1) {
  float4x4 vp;
  float4 push;
};
struct VSIn {
  [[vk::location(0)]] float3 position : TEXCOORD0;
  [[vk::location(1)]] float3 normal : TEXCOORD1;
};
// Vulkan's instance index includes first_instance, which holds the slot.
float4 VSMain(VSIn v,uint slot : SV_InstanceID) : SV_Position
{
  float4x4 model=scene[slot].model;
  float4 clip=mul(vp,mul(model,float4(v.position,1)));
  clip.z-=push.x*dot(vp[2].xyz,mul((float3x3)model,v.normal));
  return clip;
}
