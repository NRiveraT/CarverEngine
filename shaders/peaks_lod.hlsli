// How large the triangles of the mountains are at which distance, and how their corners slide from one size to the next.
// Filip Strugar, "Continuous Distance-Dependent Level of Detail for Rendering Heightmaps", Journal of Graphics, GPU and
// Game Tools 14(4), 2009: every level is a grid of its own, tiles of it reach to twice the distance of the level below,
// and before a level ends its corners have slid onto the grid of the next one. So nothing pops and no edge is open.
//
// The CPU lists the tiles with this file (src/peaks/Tiles.h), peaks.hlsl moves their corners, and the tests run both.
// Keep to what HLSL and GLM share. The includer provides
//   float PeaksGround(float2 cell)   height in metres at a place of the grid, in points from the middle of the land
#ifndef PEAKS_LOD
#define PEAKS_LOD

static const int PeaksQuads=16;       // along one side of a tile
static const int PeaksHalvings=3;     // a grid may be 8 times finer than the points of the land
static const int PeaksUnits=8;        // 1 << PeaksHalvings: corners of tiles are counted in these parts of a point distance
static const float PeaksStay=.72f;    // corners stay on their grid up to this share of the distance a level reaches
static const float PeaksGone=.98f;    // and are on the next grid from here on

// Metres that a level reaches when level 0, whose quads are as wide as the points are apart, reaches "reach".
inline float PeaksReach(float reach,int level) {return reach*exp2(float(level));}

// 0 on the grid of the level, 1 on that of the next one.
inline float PeaksSlide(float reach,int level,float away)
{
  return clamp((away/PeaksReach(reach,level)-PeaksStay)/(PeaksGone-PeaksStay),0.f,1.f);
}
// Metres from the middle of the land. Point 0 lies half a step beside it: values stand in the middle of their cells.
inline float3 PeaksPlace(float2 cell,float spacing)
{
  return float3((cell.x+.5f)*spacing,PeaksGround(cell),(cell.y+.5f)*spacing);
}
// Where a corner of the grid ends up, in points from the middle. "corner" is counted in PeaksUnits parts.
inline float2 PeaksCorner(int2 corner,int level,float spacing,float reach,float3 eye)
{
  const int shift=level+PeaksHalvings;
  const float part=1.f/float(PeaksUnits);
  float2 cell=float2(corner)*part;
  float slide=PeaksSlide(reach,level,distance(PeaksPlace(cell,spacing),eye));
  if (slide<=0.f) return cell;
  int2 odd=int2((corner.x>>shift)&1,(corner.y>>shift)&1);
  if (slide<1.f) return cell-float2(odd)*(part*float(1<<shift)*slide);
  // On the grid of its neighbour. Where the land is steep that one may be sliding already, and it has to go along.
  const int2 next=corner-odd*(1<<shift);
  cell=float2(next)*part;
  slide=PeaksSlide(reach,level+1,distance(PeaksPlace(cell,spacing),eye));
  odd=int2((next.x>>(shift+1))&1,(next.y>>(shift+1))&1);
  return cell-float2(odd)*(part*float(2<<shift)*slide);
}
#endif
