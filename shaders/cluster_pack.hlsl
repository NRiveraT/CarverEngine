// Turns the answers of cluster_cull.hlsl into draw commands without gaps, in a fixed order,
// so equal depths resolve the same way in every frame. A thread group takes one list, a
// thread one of its works.
#include "clusters.hlsli"
[[vk::binding(0,0)]] StructuredBuffer<ClusterRow> rows : register(t0,space0);
[[vk::binding(1,0)]] StructuredBuffer<ClusterWork> works : register(t1,space0);
[[vk::binding(2,0)]] StructuredBuffer<ClusterList> lists : register(t2,space0);
[[vk::binding(3,0)]] StructuredBuffer<uint> masks : register(t3,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<uint> commands : register(u0,space1);
[[vk::binding(1,1)]] RWStructuredBuffer<uint> counts : register(u1,space1);
[[vk::binding(2,1)]] RWStructuredBuffer<uint> totals : register(u2,space1);
[[vk::binding(0,2)]] cbuffer Pack : register(b0,space2) {
  uint4 from;  // lists, first list, first mask, width of the dispatch
  uint4 to;    // first command, first count, 1 to clear the commands left over, where totals go or all ones
};
groupshared uint found[64];
groupshared uint indices;

[numthreads(64,1,1)]
void CSMain(uint3 group:SV_GroupID,uint lane:SV_GroupIndex) {
  const uint index=group.y*from.w+group.x;
  if(index>=from.x) return;
  const ClusterList list=lists[from.y+index];
  uint mask=lane<list.works ? masks[from.z+list.work+lane] : 0u;
  found[lane]=countbits(mask);
  if(lane==0) indices=0;
  GroupMemoryBarrierWithGroupSync();
  uint at=0,total=0;
  [loop] for(uint k=0;k<64;++k) {
    if(k<lane) at+=found[k];
    total+=found[k];
  }
  if(mask!=0) {
    const ClusterWork work=works[list.work+lane];
    uint sum=0,before;
    [loop] while(mask!=0 && at<list.room) {
      const uint row=work.row+firstbitlow(mask);
      mask&=mask-1;
      const uint word=(to.x+list.command+at)*5;
      commands[word]=rows[row].count;
      commands[word+1]=1;
      commands[word+2]=rows[row].first+work.index;
      commands[word+3]=0;
      commands[word+4]=ClusterInstance(work.slot,rows[row].level,row);
      sum+=rows[row].count;
      ++at;
    }
    InterlockedAdd(indices,sum,before);
  }
  // A backend without counted draws submits the whole room.
  if(to.z!=0) [loop] for(uint k=min(total,list.room)+lane;k<list.room;k+=64) commands[(to.x+list.command+k)*5+1]=0;
  GroupMemoryBarrierWithGroupSync();
  if(lane==0) {
    counts[to.y+index]=min(total,list.room);
    if(to.w!=0xffffffffu) {
      uint before;
      InterlockedAdd(totals[to.w+1],total,before);
      InterlockedAdd(totals[to.w+2],indices/3,before);
    }
  }
}
