#ifndef CARVER_TILE_DEPTH_INCLUDED
#define CARVER_TILE_DEPTH_INCLUDED
// Shared CPU and shader constants. Depth is measured in sample spacings.
// Empty taps are zero. Two padding cells plus a slope margin on both sides.
#define TILE_DEPTH_MIN (-3.0f)
#define TILE_DEPTH_STEP (14.0f / 2039.0f)
#define TILE_DEPTH_BIAS 8u
#define TILE_SUPPORT_MIN 0.01f
#define TILE_FULL_SUPPORT 0.25f
#define TILE_PRIMARY 1u
#define TILE_PARTIAL 2u
#define TILE_DETAIL 3u
#define TILE_NEIGHBOUR 4u
#define TILE_REJECTED 5u
#define TILE_MISSING 6u
#define TILE_VERTEX 7u
// V26 keeps ~64 linear units per band, extending low-light precision.
// Legacy tiled data and preview volumes retain their original transfer.
#define TILE_LOG_SCALE 65536.f
#define TILE_LOG_STOPS 22.f
#define TILE_LOD_PITCH 16.f

// Both vertex paths have the same stride word. 60 layers fit in 20 bits.
// Pass the sample encoding above the address, below the ordinary draw LOD bit.
#define TILE_STRIDE_MASK 0xfffffu
#define TILE_LINEAR_RGB 0x100000u
#define TILE_LINEAR_WORD 0x200000u
#ifdef __cplusplus
inline unsigned TileTransfer(bool preciseCurve,float view)
#else
uint TileTransfer(bool preciseCurve,float view)
#endif
{
  // Older lightmaps retain their original reconstruction. Coverage, loss
  // colours, occupancy and geometry inspectors do not contain radiance.
  if(!preciseCurve) return 0;
  if(view==10 || view==11 || view==15) return TILE_LINEAR_WORD; // raw, filtered, variance
  if(view==0 || view==2 || view==12 || view==13 || view==18) return TILE_LINEAR_RGB;
  return 0;
}

// At a 45-degree tie raster derivatives can flip the dominant axis every
// other pixel. Use a stable priority, and allow a missing page to fall
// through only to another near-equal projection of this same receiver.
#ifdef __cplusplus
inline unsigned TileAxes(float x,float y,float z) {
#else
uint TileAxes(float x,float y,float z) {
#endif
  float m=x>y ? x:y;
  m=(m>z ? m:z)-.001f;
  return (x>=m ? 1u:0u) | (y>=m ? 2u:0u) | (z>=m ? 4u:0u);
}
#ifdef __cplusplus
inline unsigned TileAxis(unsigned axes) {
#else
uint TileAxis(uint axes) {
#endif
  return axes>=4u ? 2u : axes>=2u ? 1u : 0u;
}

// The CPU reader and fragment shader use the same coverage for both bands.
// A black sample is still a valid sample.
inline float TileSmooth(float x) {
  x=x<0 ? 0 : (x>1 ? 1 : x);
  return x*x*(3.f-2.f*x);
}
inline float TilePrimaryWeight(float support) {
  return TileSmooth(support/TILE_FULL_SUPPORT);
}
inline float TileFillWeight(float primary,float detail) {
  return (1.f-primary)*detail;
}
// A surviving plane-compatible tap can carry the surface on its own.
// Keep the wider .25 ramp for color when a detail estimate is available.
// Coverage must never decrease as the neighbour fades in.
inline float TileReliability(float support) {
  return TileSmooth(support/.035f);
}
inline float TileCoverage(float reliable,float confidence) {
  return reliable+(1.f-reliable)*confidence;
}
inline float TilePrimaryShare(float reliable,float primary,float confidence) {
  return reliable*(1.f-confidence)+primary*confidence;
}
inline float TileReciprocal(float support) {
  return support>0.f ? 1.f/support : 0.f;
}
#ifdef __cplusplus
inline unsigned TileClass
#else
uint TileClass
#endif
(float primary,float fill,bool neighbour,bool rejected) {
  if(primary>=1.f) return TILE_PRIMARY;
  if(fill>0.f) return neighbour ? TILE_NEIGHBOUR : TILE_DETAIL;
  if(primary>0.f) return TILE_PARTIAL;
  return rejected ? TILE_REJECTED : TILE_MISSING;
}

// Page IDs never exceed 8640. Flagged pages reserve one of the five AO
// bits for taps whose footprint was checked against neighbouring geometry.
#define TILE_SHEET_FLAG 32768u
#define TILE_SHEET_TAP 16u
#define TILE_SHEET_LIMIT 0.16f
// Packed depths round by up to half a step. Keep a small slope and
// derivative margin, then taper to zero. Only proven sheets may bend.
inline float TilePlaneWeight(float residual,float slopeSum,float distanceSq,bool sheet) {
  float core=.5f*TILE_DEPTH_STEP+.0015f+.0005f*slopeSum;
  float limit=core+.004f+(sheet ? .24f*distanceSq : 0.f);
  limit=limit<TILE_SHEET_LIMIT ? limit : TILE_SHEET_LIMIT;
  if(residual>=limit) return 0.f;
  float fade=(limit-core)*.25f;
  return TileSmooth((limit-residual)/(fade>.004f ? fade : .004f));
}
inline float TileTapWeight(float dx,float dy,float plane) {
  return (1.f-dx)*(1.f-dy)*plane;
}

// Spare capacity in the two existing slabs. Slots have three words per slab.
#define TILE_DETAIL_COUNT 104000u
#define TILE_DETAIL_LIMIT 65536u
#define TILE_DETAIL_SCALE 4.0f
#define TILE_DETAIL_DOT 0.80f
#define TILE_DETAIL_DISTANCE 0.025f
#define TILE_DETAIL_STEPS 4u
#ifdef __cplusplus
inline unsigned TileDetailHash(unsigned xy,unsigned z,unsigned owner)
#else
uint TileDetailHash(uint xy,uint z,uint owner)
#endif
{
  xy ^= (z*0x9e3779b9u) ^ (owner*0x85ebca6bu);
  xy=(xy^(xy>>16))*0x7feb352du;
  xy=(xy^(xy>>15))*0x846ca68bu;
  return xy^(xy>>16);
}

// Across a tangential cell boundary both sides choose the same pair.
// Fade before switching axes at the diagonal. Never fetch a third cell.
inline float TileNeighbour(float nearFace,float otherFace) {
  if(nearFace>=.25f || otherFace<=nearFace) return 0.f;
  return TileSmooth(1.f-4.f*nearFace)*TileSmooth((otherFace-nearFace)/otherFace);
}
inline bool TileDetailFits(float cosine,float chord,float plane,float distanceSq,bool adjacent) {
  if(cosine<TILE_DETAIL_DOT || chord>TILE_DETAIL_DISTANCE) return false;
  return !adjacent || (cosine>=.94f && chord<=.020f && plane<=.14f && distanceSq<=1.82f);
}
inline float TileDonorShare(bool own,float edge) {
  return own ? .5f*edge : 1.f;
}
inline float TileDonorConfidence(bool own,float edge) {
  return own ? 1.f : edge;
}

#endif
