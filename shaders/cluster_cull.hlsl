// One answer for every cluster: draw it in this view or not. A thread group takes the 32
// clusters of a work and writes one word.
#include "clusters.hlsli"
#include "depth_pyramid.hlsli"
struct Record {
  float4x4 model,normal;
  float4 lo,hi;
  uint4 draw,group;
};
[[vk::binding(0,0)]] StructuredBuffer<Record> scene : register(t0,space0);
[[vk::binding(1,0)]] StructuredBuffer<ClusterRow> rows : register(t1,space0);
[[vk::binding(2,0)]] StructuredBuffer<ClusterWork> works : register(t2,space0);
[[vk::binding(3,0)]] StructuredBuffer<float> pyramid : register(t3,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<uint> masks : register(u0,space1);
[[vk::binding(0,2)]] cbuffer View : register(b0,space2) {
  float4x4 vp;
  float4 eye;      // w is 0 without perspective
  uint4 control;   // works, first mask, flags, width of the dispatch
  float4 screen;   // size, pixels a metre covers one metre away, pixels an error may cover
};
static const uint Hidden=1u;   // ask the depth pyramid
static const uint Near=2u;     // rock is displaced around the eye
static const uint Shadow=4u;

groupshared uint answer;

bool Drawn(ClusterRow row,Record item,float stretch) {
  const bool near=(control.z&Near)!=0;
  if((row.state&ClusterDisplaced)!=0 && near && (control.z&Shadow)!=0) return false;
  // Whether anyone can see it is asked only after the pick: a hidden cluster must not bring
  // back its finer parts.
  const float own=ClusterPixels(mul(item.model,float4(row.own.xyz,1)).xyz,row.own.w*stretch,row.error*stretch,eye,screen.z);
  const float above=ClusterPixels(mul(item.model,float4(row.above.xyz,1)).xyz,row.above.w*stretch,row.aboveError*stretch,eye,screen.z);
  if(!ClusterPicked(row.state,near,own,above,item.hi.w>1 ? 0 : screen.w)) return false;
  // lo.w is how far the vertex shader may move a point of this item.
  const BoxView box=SeeBox(mul(vp,item.model),row.lo-item.lo.w,row.hi+item.lo.w);
  if(box.outside) return false;
  return (control.z&Hidden)==0 || !box.whole || !BehindDepth(pyramid,uint2(screen.xy),box);
}

[numthreads(32,1,1)]
void CSMain(uint3 group:SV_GroupID,uint lane:SV_GroupIndex) {
  if(lane==0) answer=0;
  GroupMemoryBarrierWithGroupSync();
  const uint index=group.y*control.w+group.x;
  if(index<control.x) {
    const ClusterWork work=works[index];
    if(lane<work.count) {
      const Record item=scene[work.slot];
      const float3x3 m=transpose((float3x3)item.model);
      if(Drawn(rows[work.row+lane],item,ClusterStretch(m[0],m[1],m[2]))) {
        uint before;
        InterlockedOr(answer,1u<<lane,before);
      }
    }
  }
  GroupMemoryBarrierWithGroupSync();
  if(lane==0 && index<control.x) masks[control.y+index]=answer;
}
