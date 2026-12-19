// One group owns a 32x32 block. All tiles align to this boundary.
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2D<float> atlas : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState depthSampler : register(s0,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<float2> ranges : register(u0,space1);
[[vk::binding(0,2)]] cbuffer Tile : register(b0,space2) { uint4 region; };
groupshared float2 values[64];

[numthreads(8,8,1)]
void CSMain(uint3 group:SV_GroupID,uint3 tid:SV_GroupThreadID,uint lane:SV_GroupIndex) {
  uint2 p=region.xy+group.xy*32+tid.xy*4;
  float2 range=float2(1,0);
  [unroll] for(uint y=0;y<4;++y) [unroll] for(uint x=0;x<4;++x) {
    float z=atlas.Load(int3(p+uint2(x,y),0));
    range=float2(min(range.x,z),max(range.y,z));
  }
  values[lane]=range;
  ranges[p.x/4+512*(p.y/4)]=range;
  uint base=0, width=512;
  [unroll] for(uint step=1;step<=4;step*=2) {
    GroupMemoryBarrierWithGroupSync();
    base+=width*width;
    width/=2;
    if(all((tid.xy&(step*2-1))==0)) {
      float2 a=values[lane+step], b=values[lane+8*step], c=values[lane+9*step];
      range=float2(min(min(range.x,a.x),min(b.x,c.x)),max(max(range.y,a.y),max(b.y,c.y)));
      values[lane]=range;
      ranges[base+p.x/(8*step)+width*(p.y/(8*step))]=range;
    }
  }
}
