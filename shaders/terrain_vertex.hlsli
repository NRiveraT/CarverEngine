#include "tile_depth.hlsli"

// Packed RGB is logarithmic. Recover light before any spatial weighting,
// including the rasterizer's interpolation across a triangle. A higher
// precision diagnostic splits ONE quantity across the two texture slabs.
void LinearTile(uint transfer,inout float4 a,inout float4 b) {
  if(transfer==TILE_LINEAR_RGB) {
    a.rgb=(exp2(TILE_LOG_STOPS*a.rgb)-1)/TILE_LOG_SCALE;
    b.rgb=(exp2(TILE_LOG_STOPS*b.rgb)-1)/TILE_LOG_SCALE;
  } else if(transfer==TILE_LINEAR_WORD) {
    float3 value=(256*a.rgb+b.rgb)/257;
    a.rgb=(exp2(TILE_LOG_STOPS*value)-1)/TILE_LOG_SCALE;
    b.rgb=0;
  }
}

// Same two packed bands as the pixel shader, addressed by original vertex.
// A half-empty triangle interpolates premultiplied values and validity.
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture3D<float4> terrainMap : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState terrainSampler : register(s0,space0);
void TerrainLight(uint vertex,uint code,uint base,uint stride,out float4 first,out float4 second,out float2 traced) {
  first=second=0;
  traced=0;
  uint transfer=stride & (TILE_LINEAR_RGB|TILE_LINEAR_WORD);
  stride &= TILE_STRIDE_MASK;
  [branch] if(code!=0 && stride!=0) {
    uint pixel=base+code+vertex-16777217u;
    uint3 pos=uint3(pixel%120,(pixel/120)%120,8+pixel/14400);
    first=terrainMap.Load(int4(pos,0));
    // Both traced tags use the same endpoints at every LOD. Tag 253
    // already includes any accepted page contribution from the baker.
    uint tag=uint(round(first.a*255));
    traced=float2(tag==254 ? 1 : 0,tag==253 ? 1 : 0);
    first.a=first.a>0 ? 1 : 0;
    second=terrainMap.Load(int4(pos+uint3(0,0,stride/14400),0));
    LinearTile(transfer,first,second);
  }
}
