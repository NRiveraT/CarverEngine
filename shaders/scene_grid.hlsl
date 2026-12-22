// Same packed lamps and 2 m / 8 m sphere/cell intersection as ForwardGrid.
[[vk::binding(0,0)]] StructuredBuffer<uint4> lamps : register(t0,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<uint4> outputGrid : register(u0,space1);
[[vk::binding(0,2)]] cbuffer Grid : register(b0,space2) {
  float4 eyeCount, distantOrigin, distantScale;
};
[numthreads(64,1,1)]
void CSMain(uint3 tid:SV_DispatchThreadID) {
  uint i=tid.x,count=uint(eyeCount.w);
  if(i<count*4) outputGrid[i]=lamps[i];
  // Three extra groups cover the entire light domain, 64 bins per
  // axis. Each lane owns one 256-bit mask, just like the near grids.
  if(i>=8192) {
    uint axis=(i-8192)/64;
    float bin=float(i%64);
    uint words[8]={0,0,0,0,0,0,0,0};
    for(uint j=0;j<count;++j) {
      float4 s=asfloat(lamps[j*4]);
      float c=(s[axis]-distantOrigin[axis])*distantScale[axis];
      float r=s.w*distantScale[axis]+.001;
      if(s.w>0 && c+r>=bin && c-r<bin+1 && asfloat(lamps[j*4+1].w)>0)
        words[j/32]|=1u<<(j%32);
    }
    outputGrid[4*count+2*i]=uint4(words[0],words[1],words[2],words[3]);
    outputGrid[4*count+2*i+1]=uint4(words[4],words[5],words[6],words[7]);
    return;
  }
  float scale=i<4096 ? .5 : .125;
  float3 lo=float3(i%16,(i/16)%16,(i/256)%16);
  uint bits[8]={0,0,0,0,0,0,0,0};
  for(uint light=0;light<count;++light) {
    float4 s=asfloat(lamps[light*4]);
    float3 c=(s.xyz-eyeCount.xyz)*scale+8;
    float3 d=c-clamp(c,lo,lo+1);
    float radius=s.w*scale+.001;
    if(s.w<=0 || dot(d,d)>radius*radius || asfloat(lamps[light*4+1].w)<=0) continue;
    float4 cone=asfloat(lamps[light*4+2]);
    if(cone.w>0) {
      float3 offset=lo+.5-c;
      float axis=dot(offset,cone.xyz);
      float lateral=sqrt(max(0,dot(offset,offset)-axis*axis));
      if(axis<-.868 || lateral*cone.w-axis*sqrt(saturate(1-cone.w*cone.w))>.868) continue;
    }
    bits[light/32]|=1u<<(light%32);
  }
  outputGrid[4*count+2*i]=uint4(bits[0],bits[1],bits[2],bits[3]);
  outputGrid[4*count+2*i+1]=uint4(bits[4],bits[5],bits[6],bits[7]);
}
