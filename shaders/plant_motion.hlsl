// How far each blade moved on the screen since the last frame, for smaa_temporal.hlsl. Without it the
// wind would leave smears. See smaa_motion.hlsl.
[[vk::binding(1,0)]] StructuredBuffer<uint4> cover : register(t1,space0);
#include "plant.hlsli"
[[vk::binding(0,0)]] StructuredBuffer<PlantRecord> plants : register(t0,space0);
[[vk::binding(0,1)]] cbuffer Motion : register(b0,space1) {
  float4x4 raster; // with this frame's jitter
  float4x4 now;
  float4x4 before;
  float4 eye;      // as in plant.hlsl
  uint4 list;
  float4 size;     // metres a pixel covers one metre away
};
[[vk::binding(0,3)]] cbuffer View : register(b0,space3) { float4 view; }; // size in pixels
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);

struct VSOut {
  precise float4 pos : SV_Position;
  float3 current : TEXCOORD0;
  float3 previous : TEXCOORD1;
};
VSOut VSMain(uint vertex:SV_VertexID,uint instance:SV_InstanceID)
{
  const PlantRecord plant=plants[list.x+instance*PlantGroup+vertex/list.y];
  const uint corner=vertex%list.y,kind=KindOf(plant);
  const uint form0=IsBloom(kind) ? uint(ReadPlantStyle(LookOf(plant)).flower[kind-PlantBloom].w) : 0u;
  const float4 p=float4(PlantCorner(plant,form0,corner,list.z,UnpackHalves(plant.lean),eye.xyz,eye.w,size.x).world,1);
  const float4 q=float4(PlantCorner(plant,form0,corner,list.z,UnpackHalves(plant.before),eye.xyz,eye.w,size.x).world,1);
  VSOut o;
  o.pos=mul(raster,p);
  o.current=mul(now,p).xyw;
  o.previous=mul(before,q).xyw;
  return o;
}
float2 PSMain(VSOut i):SV_Target0
{
  const float depth=depthIn.Load(int3(int2(i.pos.xy),0));
  if(abs(depth-i.pos.z)>.002*max(depth,i.pos.z)) discard;
  if(i.previous.z<=0) return 0;
  return (i.current.xy/i.current.z-i.previous.xy/i.previous.z)*float2(.5,-.5)*view.xy;
}
