#include "terrain_vertex.hlsli"
#include "rock_shell.hlsli"
#include "cluster_detail.hlsli"
// Matches mesh.hlsl VSOut. first_instance is zero, except in scene_multi.hlsl.
struct Record {
  float4x4 model,normal;
  float4 lo,hi;
  uint4 draw,group;
};
[[vk::binding(2,0)]] StructuredBuffer<Record> scene : register(t2,space0);
[[vk::binding(3,0)]] StructuredBuffer<uint> ids : register(t3,space0);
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
  float4 localPos : TEXCOORD4; // xyz local position, w signed shell displacement in metres
  nointerpolation uint objectId : TEXCOORD5;
  nointerpolation uint detail : TEXCOORD6;
  float4 anchorA : TEXCOORD7;
  float4 anchorB : TEXCOORD8;
  float2 traced : TEXCOORD9;
};
VSOut VSMain(VSIn v,uint instance:SV_InstanceID,uint vertex:SV_VertexID) {
#ifdef CARVER_MULTI
  uint packedId=instance;
#else
  uint packedId=ids[slot.x*16+instance];
#endif
  uint index=packedId & 0xffffu;
  VSOut o;
#ifdef CARVER_MULTI
  // Low bits as in scene_cull.hlsl.
  float depth=scene[index].hi.w;
  o.detail=depth>1 ? ClusterParentLevel(depth>2) : 0u;
#else
  o.detail=packedId >> 16;
#endif
  TerrainLight(vertex,scene[index].group.w>>2,slot.y,slot.z,o.anchorA,o.anchorB,o.traced);
  float4 wp=mul(scene[index].model,float4(v.position,1));
  o.pos=RockClip(vp,wp,v.normal,slot.w!=0,o.localPos.w);
  o.worldPos=wp.xyz;
  o.normal=mul((float3x3)scene[index].normal,v.normal);
  o.localNormal=v.normal;
  o.localPos.xyz=v.position;
  o.uv=v.uv;
  o.objectId=scene[index].group.z;
  return o;
}
