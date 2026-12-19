// Matches mesh.hlsl VSOut. first_instance stays zero on every backend.
struct Record {
  float4x4 model,normal;
  float4 lo,hi;
  uint4 draw,group;
  float4 material[8];
};
[[vk::binding(0,0)]] StructuredBuffer<Record> scene : register(t0,space0);
[[vk::binding(1,0)]] StructuredBuffer<uint> ids : register(t1,space0);
[[vk::binding(0,1)]] cbuffer Camera : register(b0,space1) {float4x4 vp; uint4 slot;};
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
  float3 localPos : TEXCOORD4;
  nointerpolation uint objectId : TEXCOORD5;
};
VSOut VSMain(VSIn v,uint instance:SV_InstanceID) {
  uint index=ids[slot.x*16+instance];
  VSOut o;
  float4 wp=mul(scene[index].model,float4(v.position,1));
  o.pos=mul(vp,wp);
  o.worldPos=wp.xyz;
  o.normal=mul((float3x3)scene[index].normal,v.normal);
  o.localNormal=v.normal;
  o.localPos=v.position;
  o.uv=v.uv;
  o.objectId=scene[index].group.z;
  return o;
}
