// The grid of a water surface. There is no mesh: squares of 32 x 32 quads are
// laid out around the camera (WaterPass.inl), each twice as coarse as the ones
// inside it. The waves move the vertices.
#include "water_block.hlsli"
#include "water_point.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2DArray<float4> fields : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState fieldState : register(s0,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] Texture2D<float2> groundMap : register(t1,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] SamplerState groundState : register(s1,space0);
[[vk::combinedImageSampler]][[vk::binding(2,0)]] Texture2D<float4> sheetMap : register(t2,space0);
[[vk::combinedImageSampler]][[vk::binding(2,0)]] SamplerState sheetState : register(s2,space0);
#include "water_height.hlsli"
[[vk::binding(0,1)]] cbuffer Grid : register(b0,space1) {
  float4x4 viewProj;
  float4 eye;   // camera x z in the water's own axes, height above it, metres where the far stretch begins
  float4 reach; // metres to the edge of the grid, metres to the horizon
  WaterBlock water;
};
[[vk::binding(1,1)]] cbuffer Blocks : register(b1,space1) {
  float4 blocks[256]; // corner x z, metres between vertices, metres where this size ends
};
static const uint Side=32;

WaterPoint VSMain(uint vertex : SV_VertexID,uint block : SV_InstanceID) {
  const float4 b=blocks[block];
  const float2 cell=float2(vertex%(Side+1),vertex/(Side+1));
  float2 p=b.xy+cell*b.z;
  // Every other vertex slides onto its neighbour before the coarser size
  // begins, so the sizes meet without a gap.
  const float2 off=abs(p-eye.xy);
  const float morph=saturate((max(max(off.x,off.y),eye.z)/b.w-.85)/.14);
  p-=frac(cell*.5)*2*b.z*morph;
  float spacing=b.z*(1+morph);
  if(water.extent.w>0) {
    // The outer squares stretch to the horizon.
    const float2 away=p-eye.xy;
    const float r=max(abs(away.x),abs(away.y)),t=saturate((r-eye.w)/(reach.x-eye.w));
    const float wider=t>0 ? eye.w*pow(reach.y/eye.w,t)/r : 1;
    p=eye.xy+away*wider;
    spacing*=wider;
  } else p=clamp(p,-water.extent.xy,water.extent.xy);

  WaterPoint o;
  o.at=FromWater(water,p);
  o.world=float3(o.at.x,water.extent.z,o.at.y)+SurfaceShift(water,o.at,spacing);
  o.pos=mul(viewProj,float4(o.world,1));
  // The far plane is nearer than the horizon.
  o.pos.z=max(o.pos.z,0);
  return o;
}
