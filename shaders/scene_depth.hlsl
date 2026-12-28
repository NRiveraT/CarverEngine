// Builds the pyramid of depth_pyramid.hlsli in two passes of three levels. The first reads
// the depth image, the second the last level of the first.
#include "depth_pyramid.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2D<float> source : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState pointDepth : register(s0,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<float> pyramid : register(u0,space1);
[[vk::binding(0,2)]] cbuffer Region : register(b0,space2) {
  uint4 region; // the view in the image: first pixel, size
  uint next;    // the first level to make
};
groupshared float farthest[64];

// Half a cell of the finest level. What lies outside the view has no say.
float Pixels(uint2 at) {
  float z=1;
  [unroll] for(uint y=0;y<4;++y) [unroll] for(uint x=0;x<4;++x) {
    const uint2 p=at*4+uint2(x,y);
    if(all(p<region.zw)) z=min(z,source.Load(int3(region.xy+p,0)));
  }
  return z;
}
float Cell(uint level,uint2 at) {
  const uint2 size=PyramidSize(region.zw,level);
  return all(at<size) ? pyramid[PyramidStart(region.zw,level)+at.y*size.x+at.x] : 1;
}

[numthreads(8,8,1)]
void CSMain(uint3 cell:SV_DispatchThreadID,uint3 local:SV_GroupThreadID,uint lane:SV_GroupIndex) {
  farthest[lane]=next==0 ? Pixels(cell.xy) : Cell(next-1,cell.xy);
  [unroll] for(uint k=0;k<3;++k) {
    GroupMemoryBarrierWithGroupSync();
    const uint step=1u<<k;
    if(all((local.xy&(2*step-1))==0)) {
      const float z=min(min(farthest[lane],farthest[lane+step]),min(farthest[lane+8*step],farthest[lane+9*step]));
      farthest[lane]=z;
      const uint level=next+k;
      const uint2 at=cell.xy/(2*step),size=PyramidSize(region.zw,level);
      if(all(at<size)) pyramid[PyramidStart(region.zw,level)+at.y*size.x+at.x]=z;
    }
  }
}
