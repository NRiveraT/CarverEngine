// What the GPU knows about clusters, and the rule that picks them. ClusterTree.h explains the
// idea and declares ClusterRow, ClusterScene.h the rest. tests/test_cluster_tree.cpp runs the
// rule on the CPU, so keep to what HLSL and GLM share.
#ifndef CARVER_CLUSTERS
#define CARVER_CLUSTERS

#ifndef __cplusplus
struct ClusterRow {
  float4 own,above;    // spheres from which the two errors are seen
  float3 lo;
  uint first;
  float3 hi;
  uint count;
  float error,aboveError; // metres
  uint level,state;
};
// Up to 32 rows of one draw item, and where its mesh starts in the index buffer. Their answers fill one word.
struct ClusterWork {uint slot,row,count,index;};
// Works that one indirect call draws, and its commands: the first and room for how many.
struct ClusterList {uint work,works,command,room;};
#endif

static const uint ClusterDead=1u;          // stands for something this frame does not hold
static const uint ClusterAboveDead=4u;     // the same for the group above
static const uint ClusterDisplaced=16u;    // rock near the eye. Its shadow is drawn on its own
static const uint ClusterNear=1u;          // shift of the first two where that rock is displaced

// How many pixels an error covers, seen from the nearest point of a sphere. "eye.w" is 0 for
// a view without perspective, where "scale" is pixels for each metre anywhere.
inline float ClusterPixels(float3 centre,float radius,float error,float4 eye,float scale)
{
  if (error<=0.f) return 0.f;
  const float3 away=centre-float3(eye.x,eye.y,eye.z);
  const float distance=eye.w>0.f ? max(sqrt(dot(away,away))-radius,1e-3f) : 1.f;
  return error*scale/distance;
}

// The most that a matrix stretches a length: exact for a move, turn and scale, more for a shear.
inline float ClusterStretch(float3 x,float3 y,float3 z)
{
  const float a=abs(dot(x,x))+abs(dot(x,y))+abs(dot(x,z));
  const float b=abs(dot(y,x))+abs(dot(y,y))+abs(dot(y,z));
  const float c=abs(dot(z,x))+abs(dot(z,y))+abs(dot(z,z));
  return sqrt(max(a,max(b,c)));
}

// "own" and "above" are ClusterPixels of the two errors of a row. Of all clusters that show the same
// ground this picks one, because the above of one level is the own of the next. "near" is for a view
// in which the rock around the eye is displaced.
inline bool ClusterPicked(uint state,bool near,float own,float above,float allowed)
{
  const uint shift=near ? ClusterNear : 0u;
  if ((state & (ClusterDead<<shift))!=0u || own>allowed) return false;
  return (state & (ClusterAboveDead<<shift))!=0u || above>allowed;
}

// first_instance of a cluster: the slot of its item, its level and a few bits to tell it
// from its neighbours in the cluster view. Zero above the slot means an ordinary draw.
static const uint ClusterSlotMask=0xffffu;
inline uint ClusterInstance(uint slot,uint level,uint row)
{
  return slot | (min(level,14u)+1u)<<16u | (row*2654435761u>>20u)<<20u;
}
#endif
