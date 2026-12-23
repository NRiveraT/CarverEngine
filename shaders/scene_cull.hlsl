#include "cluster_detail.hlsli"
// One command per range or instance group. CPU supplies a bounded count.
// Invisible entries have zero instances. No readback and no global allocator.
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
static const uint lateView=9,countBlocks=lateView+2;
// Draw counts: one block of runs per view, then the camera's segments. The map
// gives each slot its run and segment as index<<16 | place, or all ones.
// Offsets follow the slot count, as in DrivenScene::Layout.
[[vk::binding(2,1)]] RWStructuredBuffer<uint> multi : register(u2,space1);
[[vk::binding(0,2)]] cbuffer Camera : register(b0,space2) {
  float4x4 vp;
  // count, view, phase, camera LOD or shadow shell. Phase 1 uses depth, 2 draws
  // last frame's survivors first, 3 and 4 zero the camera's or all draw counts.
  uint4 control;
  float4 screen; // dimensions, projection scale, pixel threshold
  uint4 counting; // write draw counts, slots in the table
};
uint slots() {return counting.y;}
uint seenAt() {return (lateView+1)*slots()*5;}
uint countAt() {return seenAt()+slots();}
uint mapAt() {return countAt()+countBlocks*slots();}

// Identical parent inputs on both sides of a cut. Visibility never selects
// the cut: a rejected parent must not resurrect its hidden children.
bool acceptParent(uint index) {
  float3 a=scene[index].lo.xyz,b=scene[index].hi.xyz;
  float nearW=1e30;
  [unroll] for(uint i=0;i<8;++i) {
    float4 q=mul(vp,float4((i&1)?b.x:a.x,(i&2)?b.y:a.y,(i&4)?b.z:a.z,1));
    if(!(q.w>.0001 && q.z>0 && q.z<q.w) || !all(isfinite(q))) return false;
    nearW=min(nearW,q.w);
  }
  return scene[index].lo.w*screen.z<=nearW*screen.w;
}

bool visible(uint index,out bool coarse) {
  float3 a=scene[index].lo.xyz,b=scene[index].hi.xyz;
  coarse=false;
  if(control.z!=1 && scene[index].hi.w>0) {
    bool parent=scene[index].hi.w>1;
    // Unmapped baked surfaces still need the original projection planes.
    // The entire hierarchy shares this decision, including in the prepass.
    if(control.y || !control.w || (scene[index].group.w&2u)!=0) {
      if(parent) return false; // all shadow views use full resolution leaves
    } else {
      if(parent && !acceptParent(index)) return false;
      uint next=scene[index].group.y;
      if(next && next<=control.x && acceptParent(next-1)) return false;
      coarse=parent;
    }
  }
  float2 low=1e30,high=-1e30;
  float nearest=0;
  float2 depthPlanes=-1e30;
  bool crossing=false;
  [unroll] for(uint i=0;i<8;++i) {
    float4 q=mul(vp,float4((i&1)?b.x:a.x,(i&2)?b.y:a.y,(i&4)?b.z:a.z,1));
    if(!all(isfinite(q))) return true;
    depthPlanes=max(depthPlanes,float2(q.z,q.w-q.z));
    crossing=crossing || !(q.w>.0001 && q.z>0 && q.z<q.w);
    float3 p=q.xyz/max(q.w,.0001);
    low=min(low,p.xy); high=max(high,p.xy);
    nearest=max(nearest,p.z);
  }
  // Entire regions behind the eye can be culled. A partial crossing
  // keeps its full-resolution leaves and bypasses the depth pyramid.
  if(any(depthPlanes< -1e-5)) return false;
  if(crossing) return true;
  if(any(low>1.0001)||any(high< -1.0001)) return false;
  if(control.y!=0) return true;
  if(control.z!=1) return true;
  float2 l=(float2(low.x,-high.y)*.5+.5)*screen.xy-2;
  float2 h=(float2(high.x,-low.y)*.5+.5)*screen.xy+2;
  if(any(l<0)||any(h>=screen.xy)) return true;
  bool large=any(h-l>24);
  uint size=large?32:8;
  uint2 first=uint2(l)/size,last=uint2(h)/size;
  if(any(last-first>4)) return true;
  [loop] for(uint y=first.y;y<=last.y;++y)
    [loop] for(uint x=first.x;x<=last.x;++x) {
      float z=pyramid[large?480*272+y*120+x:y*480+x];
      if(!(nearest+0.00001<z)) return true;
    }
  return false;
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
    [loop] for(uint block=0;block<countBlocks;++block)
      if(control.z==4 || block==0 || block>=lateView) multi[countAt()+block*slots()+slot]=0;
    return;
  }
  if(slot>=control.x) return;
  uint at=(control.y*slots()+slot)*5;
  // Current-frame depth was produced by these exact commands. Keep the
  // selected index range and remap. HiZ can only suppress a live cluster.
  uint late=(lateView*slots()+slot)*5;
  if(control.z==1 && scene[slot].hi.w>0) {
    bool unused;
    bool keep=(args[at+1]|multi[at+1]|multi[late+1])!=0 && visible(slot,unused);
    if(!keep) args[at+1]=0;
    multi[at+1]=keep?1:0;
    if(!keep) multi[late+1]=0;
    multi[seenAt()+slot]=keep?1:0;
    tally(0,slot);
    tally(lateView,slot);
    return;
  }
  bool low;
  bool shown=visible(slot,low);
  uint4 span=scene[slot].draw;
  multi[at]=low?span.w:span.y;
  if(control.y) multi[at+1]=shown?1:0;
  else if(control.z==1) {
    multi[at+1]=shown?1:0;
    if(!shown) multi[late+1]=0;
    multi[seenAt()+slot]=shown?1:0;
  } else {
    bool wait=control.z==2 && shown && multi[seenAt()+slot]!=1;
    multi[at+1]=shown && !wait?1:0;
    multi[late]=low?span.w:span.y;
    multi[late+1]=wait?1:0;
    multi[late+2]=low?span.z:span.x;
    multi[late+3]=0;
    multi[late+4]=slot;
  }
  multi[at+2]=low?span.z:span.x;
  multi[at+3]=0;
  multi[at+4]=slot;
  tally(control.y,slot);
  if(!control.y && control.z) tally(lateView,slot);
  uint count=control.y?1:((scene[slot].group.w&1u)?scene[slot].group.x:0);
  uint live=0,index=slot;
  bool coarse=false;
  [loop] for(uint i=0;i<min(count,16u);++i) {
    if(index>=control.x) break;
    bool useLow;
    if(visible(index,useLow)) {
      if(!control.y && count>1) ids[slot*16+live]=index;
      ++live;
      coarse=useLow;
    }
    index=scene[index].group.y;
  }
  uint4 range=scene[slot].draw;
  // The camera and displaced shadow draws bind the same alternate page.
  // A distant sun map still binds the source. Shadow clusters stay at LOD0.
  bool refined=(!control.y || control.w!=0) && scene[slot].hi.w==0 && range.w!=0;
  bool lod=(coarse || refined) && count==1 && range.w!=0;
  // A scene slot fits 16 bits. Use the rest to report the actual
  // camera draw. Shadow commands never change the remap. Batches bypass LOD.
  if(!control.y && count==1 && live==1) {
    uint detail=0;
    if(scene[slot].hi.w>0) {
      uint level=lod ? ClusterParentLevel(scene[slot].hi.w>2) : (scene[slot].group.y?1u:3u);
      detail=level | (slot<<3);
    }
    ids[slot*16]=slot | (detail<<16);
  }
  args[at]=lod?range.w:range.y;
  args[at+1]=live;
  args[at+2]=lod?range.z:range.x;
  args[at+3]=0;
  args[at+4]=0;
}
