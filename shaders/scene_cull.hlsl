#include "depth_pyramid.hlsli"
// One command per draw item or instance group. CPU supplies a bounded count.
// Invisible entries have zero instances. No readback and no global allocator.
// Items in clusters keep their record here, cluster_cull.hlsl reads their matrix from it.
struct Record {
  float4x4 model,normal;
  float4 lo,hi;
  uint4 draw,group;
};
[[vk::binding(0,0)]] StructuredBuffer<Record> scene : register(t0,space0);
[[vk::binding(1,0)]] StructuredBuffer<float> pyramid : register(t1,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<uint> args : register(u0,space1);
[[vk::binding(1,1)]] RWStructuredBuffer<uint> ids : register(u1,space1);
// One command per record, never grouped, with first_instance = slot. Whole
// ranges of these go to a single indirect call for depth and shadows.
// After the views: the camera's late commands, then one visibility word per
// slot kept from the last frame. Stale words only move a draw between the two
// depth passes, so slots may change owner freely.
static const uint lateView=13,countBlocks=lateView+2;
// Draw counts: one block of runs per view, then the camera's segments. The map
// gives each slot its run and segment as index<<16 | place, or all ones. Last the
// camera's totals. Offsets follow the slot count, as in DrivenScene::Layout.
[[vk::binding(2,1)]] RWStructuredBuffer<uint> multi : register(u2,space1);
[[vk::binding(0,2)]] cbuffer Camera : register(b0,space2) {
  float4x4 vp;
  // count, view, phase, rock is displaced in this shadow map. Phase 1 uses depth, 2 draws
  // last frame's survivors first, 3 and 4 zero the camera's or all draw counts.
  uint4 control;
  float4 screen; // dimensions
  uint4 counting; // write draw counts, slots in the table
};
uint slots() {return counting.y;}
uint seenAt() {return (lateView+1)*slots()*5;}
uint countAt() {return seenAt()+slots();}
uint mapAt() {return countAt()+countBlocks*slots();}
uint totalsAt() {return mapAt()+2*slots();}

bool visible(uint index) {
  const BoxView box=SeeBox(vp,scene[index].lo.xyz,scene[index].hi.xyz);
  if(box.outside) return false;
  // Only the second look at the camera's draws has a depth image to compare with.
  return control.y!=0 || control.z!=1 || !box.whole || !BehindDepth(pyramid,uint2(screen.xy),box);
}
// Objects, clusters and triangles that the camera draws. The first three words hold what
// lies in its view, the next three what the depth test left. The renderer reads them back.
// cluster_pack.hlsl counts the clusters.
static const uint inView=0,kept=3,totals=6;
void total(uint stage,uint slot,uint indices) {
  if(scene[slot].hi.w>0) return;
  const uint at=totalsAt()+stage;
  InterlockedAdd(multi[at],1);
  InterlockedAdd(multi[at+2],indices/3);
}
// A range ends after its last visible record. Hidden ones before that keep
// zero instances, so equal depths still resolve in the original order.
void tally(uint view,uint slot) {
  if(!counting.x || !multi[(view*slots()+slot)*5+1]) return;
  uint run=multi[mapAt()+slot*2];
  if(run!=0xffffffff) InterlockedMax(multi[countAt()+view*slots()+(run>>16)],(run&0xffff)+1);
  if(view) return;
  uint segment=multi[mapAt()+slot*2+1];
  if(segment!=0xffffffff) InterlockedMax(multi[countAt()+(countBlocks-1)*slots()+(segment>>16)],(segment&0xffff)+1);
}

[numthreads(64,1,1)]
void CSMain(uint3 tid:SV_DispatchThreadID) {
  uint slot=tid.x;
  if(control.z>=3) {
    if(control.z==4 && slot<totals) multi[totalsAt()+slot]=0;
    [loop] for(uint block=0;block<countBlocks;++block)
      if(control.z==4 || block==0 || block>=lateView) multi[countAt()+block*slots()+slot]=0;
    return;
  }
  if(slot>=control.x) return;
  uint at=(control.y*slots()+slot)*5;
  uint late=(lateView*slots()+slot)*5;
  bool shown=visible(slot);
  uint4 span=scene[slot].draw;
  multi[at]=span.y;
  if(control.y) multi[at+1]=shown?1:0;
  else if(control.z==1) {
    multi[at+1]=shown?1:0;
    if(!shown) multi[late+1]=0;
    multi[seenAt()+slot]=shown?1:0;
  } else {
    bool wait=control.z==2 && shown && multi[seenAt()+slot]!=1;
    multi[at+1]=shown && !wait?1:0;
    multi[late]=span.y;
    multi[late+1]=wait?1:0;
    multi[late+2]=span.x;
    multi[late+3]=0;
    multi[late+4]=slot;
  }
  multi[at+2]=span.x;
  multi[at+3]=0;
  multi[at+4]=slot;
  tally(control.y,slot);
  if(!control.y && control.z) tally(lateView,slot);
  // Terrain close to the camera draws its refined triangles.
  if(!control.y && shown) total(control.z==1 ? kept : inView,slot,span.w!=0 ? span.w : span.y);
  uint count=control.y?1:((scene[slot].group.w&1u)?scene[slot].group.x:0);
  uint live=0,index=slot;
  [loop] for(uint i=0;i<min(count,16u);++i) {
    if(index>=control.x) break;
    if(visible(index)) {
      if(!control.y && count>1) ids[slot*16+live]=index;
      ++live;
    }
    index=scene[index].group.y;
  }
  uint4 range=scene[slot].draw;
  // The camera and displaced shadow draws bind the same alternate page.
  // A distant sun map still binds the source.
  bool refined=(!control.y || control.w!=0) && range.w!=0;
  if(!control.y && count==1 && live==1) ids[slot*16]=slot;
  args[at]=refined?range.w:range.y;
  args[at+1]=live;
  args[at+2]=refined?range.z:range.x;
  args[at+3]=0;
  args[at+4]=0;
}
