// The depth pyramid: for every patch of the view the farthest depth in it, so a few reads
// tell whether a whole box lies behind what is already there. This file says where the
// cells are and what they decide. scene_depth.hlsl fills them, scene_cull.hlsl asks them,
// src/engine/gpu/DepthPyramid.h sizes the buffer, and tests/test_depth_pyramid.cpp runs
// the same code on the CPU. Keep to what HLSL and GLM share: no vector comparisons, float
// literals.
//
// Greene, Kass and Miller, Hierarchical Z-Buffer Visibility (1993).
//
// Depth is reversed: 1 at the near plane, 0 far away. Cells start at the corner of the
// view, whatever part of the window that is. A cell of the finest level is 8 pixels a side,
// and each level doubles that, up to 256. A cell at the right or lower edge holds only
// pixels that exist.
#ifndef CARVER_DEPTH_PYRAMID
#define CARVER_DEPTH_PYRAMID
#ifndef __cplusplus
#define PyramidCells StructuredBuffer<float>
#endif

static const uint PyramidShift=3u;   // the finest cells are 8 pixels a side
static const uint PyramidLevels=6u;  // three from each of the two passes that fill them
static const uint PyramidReach=8u;   // cells a side that answer for a box

inline uint2 PyramidSize(uint2 view,uint level)
{
  return ((view-1u)>>(PyramidShift+level))+1u;
}
// The levels follow each other in one buffer, finest first.
inline uint PyramidStart(uint2 view,uint level)
{
  uint start=0u;
  for (uint k=0u;k<level;++k) {
    const uint2 size=PyramidSize(view,k);
    start+=size.x*size.y;
  }
  return start;
}

// A world box as a camera sees it.
struct BoxView {
  float2 low,high;  // its rectangle in normalized device coordinates
  float nearest;    // the depth of its nearest corner
  bool outside;     // no part of it can be in the view
  bool whole;       // it lies between the near and far planes, so it has a rectangle
};
inline BoxView SeeBox(float4x4 vp,float3 a,float3 b)
{
  BoxView box;
  box.low=float2(1e30f,1e30f);
  box.high=float2(-1e30f,-1e30f);
  box.nearest=0.f;
  box.outside=false;
  box.whole=true;
  float beyond=-1e30f,behind=-1e30f;
  for (uint i=0u;i<8u;++i) {
    const float4 q=mul(vp,float4((i&1u)!=0u ? b.x : a.x,(i&2u)!=0u ? b.y : a.y,(i&4u)!=0u ? b.z : a.z,1.f));
    if (!all(isfinite(q))) {
      box.whole=false;
      return box;
    }
    beyond=max(beyond,q.z);
    behind=max(behind,q.w-q.z);
    if (!(q.w>.0001f && q.z>0.f && q.z<q.w)) box.whole=false;
    const float w=max(q.w,.0001f);
    box.low=min(box.low,float2(q.x/w,q.y/w));
    box.high=max(box.high,float2(q.x/w,q.y/w));
    box.nearest=max(box.nearest,q.z/w);
  }
  // A box behind the eye is outside. One that reaches through the near plane has no
  // rectangle and stays.
  box.outside=beyond<-1e-5f || behind<-1e-5f ||
    (box.whole && (box.low.x>1.0001f || box.low.y>1.0001f || box.high.x<-1.0001f || box.high.y<-1.0001f));
  return box;
}

// Whether every pixel that a box can touch already shows something nearer. Only the part
// inside the view counts, nobody sees the rest. One level answers, the finest on which the
// box reaches over no more than eight cells a side, so a box of any size costs few reads.
// Its cells are at most a third as long as the box.
inline bool BehindDepth(PyramidCells cells,uint2 view,BoxView box)
{
  // The depth image places the same corner with other arithmetic. Leave a pixel around the
  // box and a thousandth of its distance before it.
  const float2 size=float2(view),none=float2(0.f,0.f);
  const float2 low=(float2(box.low.x,-box.high.y)*.5f+.5f)*size-1.f;
  const float2 high=(float2(box.high.x,-box.low.y)*.5f+.5f)*size+1.f;
  uint2 first=uint2(min(max(low,none),size-1.f))>>PyramidShift;
  uint2 last=uint2(min(max(high,none),size-1.f))>>PyramidShift;
  uint level=0u;
  while (level+1u<PyramidLevels && max(last.x-first.x,last.y-first.y)>=PyramidReach) {
    first=first>>1u;
    last=last>>1u;
    ++level;
  }
  const uint start=PyramidStart(view,level),pitch=PyramidSize(view,level).x;
  float farthest=1.f;
  // Four reads at a time. The GPU waits for memory once, however many it asked for.
  for (uint y=first.y;y<=last.y;y+=2u) for (uint x=first.x;x<=last.x;x+=2u) {
    const uint at=start+y*pitch+x,right=x<last.x ? 1u : 0u,below=y<last.y ? pitch : 0u;
    const float4 z=float4(cells[at],cells[at+right],cells[at+below],cells[at+below+right]);
    farthest=min(farthest,min(min(z.x,z.y),min(z.z,z.w)));
  }
  return box.nearest*1.001f+2e-7f<farthest;
}
#endif
