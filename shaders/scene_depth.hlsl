// Current-frame reverse-Z. A hole in any child makes its parent conservative.
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2D<float> source : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState pointDepth : register(s0,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<float> pyramid : register(u0,space1);
[[vk::binding(0,2)]] cbuffer Region : register(b0,space2) { uint4 viewport; };
groupshared float minimumZ[64];
[numthreads(8,8,1)]
void CSMain(uint3 block:SV_GroupID,uint3 tid:SV_GroupThreadID,uint lane:SV_GroupIndex) {
  uint2 origin=block.xy*32+tid.xy*4;
  float z=1;
  [unroll] for(uint y=0;y<4;++y) [unroll] for(uint x=0;x<4;++x) {
    uint2 p=origin+uint2(x,y);
    uint2 at=viewport.xy+min(p,viewport.zw-1);
    z=min(z,all(p<viewport.zw)?source.Load(int3(at,0)):0);
  }
  minimumZ[lane]=z;
  GroupMemoryBarrierWithGroupSync();
  if ((tid.x&1)==0 && (tid.y&1)==0) {
    float m=min(min(minimumZ[lane],minimumZ[lane+1]),min(minimumZ[lane+8],minimumZ[lane+9]));
    uint2 t=origin/8;
    pyramid[t.y*480+t.x]=m;
  }
  if (!lane) {
    float coarse=1;
    [unroll] for(uint i=0;i<64;i++) coarse=min(coarse,minimumZ[i]);
    pyramid[480*272+block.y*120+block.x]=coarse;
  }
}
