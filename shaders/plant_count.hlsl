// Turns the number of plants in each list into draws: whole groups of 64, then the rest of one.
[[vk::binding(0,1)]] RWStructuredBuffer<uint> counts : register(u0,space1);
[[vk::binding(1,1)]] RWStructuredBuffer<uint> draws : register(u1,space1);
[[vk::binding(0,2)]] cbuffer Shapes : register(b0,space2) {
  uint4 indices; // of one plant, per list
  uint4 firsts;  // where a list's indices start
};
[numthreads(1,1,1)]
void CSMain()
{
  for(uint k=0;k<4;++k) {
    const uint count=counts[k],whole=count/64u,rest=count%64u;
    const uint at=10u*k;
    draws[at]=64u*indices[k];
    draws[at+1u]=whole;
    draws[at+2u]=firsts[k];
    draws[at+3u]=0u;
    draws[at+4u]=0u;
    draws[at+5u]=rest*indices[k];
    draws[at+6u]=rest!=0u ? 1u : 0u;
    draws[at+7u]=firsts[k];
    draws[at+8u]=0u;
    draws[at+9u]=whole;
  }
}
