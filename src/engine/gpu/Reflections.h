#pragma once
#include <glm/glm.hpp>
#include <vector>
#include <array>
#include <memory>
#include <cmath>
#include "../../../shaders/reflection_layout.hlsli"
namespace cave {
// Four float4s per capture (position, three world-to-box rows), then
// six independent mip chains. Mirror alpha stores first-hit distance. See REFLECTION_MEAN_INDEX.
struct ReflectionField {
  static constexpr unsigned limit=REFLECTION_CAPACITY, side=32, faceSize=REFLECTION_FACE_SIZE;
  static constexpr unsigned header=REFLECTION_HEADER, stride=REFLECTION_STRIDE;
  static constexpr float autoSpacing=6.f;
  static constexpr unsigned maxBytes=(header+limit*stride+REFLECTION_GRID_ROWS)*sizeof(glm::vec4);
  // Placement metadata is CPU-only. The upload appends a spatial index
  // to data[] for larger fields, preserving the CPU capture layout.
  enum class Space { Placed, Open, Room, Passage };
  struct Placement { Space type=Space::Placed; unsigned region=0,added=0,glossy=0; };
  std::array<Placement,limit> placement{};
  unsigned rockChunks=0, coveredChunks=0, gridCandidates=0, gridPlaced=0;
  unsigned candidates=0, rejected=0, regions=0, demand=0, covered=0;
  unsigned passageAttempted=0, passageValid=0, passageCovered=0;
  unsigned count=0, relocated=0;
  std::array<unsigned,limit> excludedOwner{}, probeId{}, carverHits{};
  unsigned reused=0;
  std::vector<glm::vec4> data;
  bool UsesGrid() const {return count>REFLECTION_DIRECT_COUNT;}
  unsigned UploadBytes() const {
    return (header+count*stride+(UsesGrid()?REFLECTION_GRID_ROWS:0u))*sizeof(glm::vec4);
  }
  bool Valid() const {
    return count && count<=limit && data.size()==header+count*stride;
  }
};
static_assert(sizeof(glm::vec4)==16 && sizeof(glm::uvec4)==16);
static_assert(ReflectionField::limit<=128 && REFLECTION_DIRECT_COUNT<32);
static_assert(ReflectionField::maxBytes<=REFLECTION_BUDGET);
static_assert(ReflectionField::maxBytes+16*(4+ReflectionField::stride)>REFLECTION_BUDGET);

// Build once per publication. Each cell includes every intersecting
// influence bound. Clamp off-grid queries to the nearest cell and let
// the shader perform the exact sphere or oriented-box test.
struct ReflectionGrid {
  glm::vec4 origin{}, scale{};
  std::vector<glm::uvec4> masks;
  glm::uvec3 Coordinates(glm::vec3 p) const {
    return glm::uvec3(glm::clamp((p-glm::vec3(origin))*glm::vec3(scale),
                                0.f,float(REFLECTION_GRID_SIDE-1)));
  }
  static unsigned Index(unsigned x,unsigned y,unsigned z) {
    return x+REFLECTION_GRID_SIDE*(y+REFLECTION_GRID_SIDE*z);
  }
  unsigned Cell(glm::vec3 p) const {
    const auto c=Coordinates(p);
    return Index(c.x,c.y,c.z);
  }
  bool Build(const ReflectionField& field) {
    masks.clear();
    if(!field.Valid()) return false;
    if(!field.UsesGrid()) return true;
    using V=glm::vec3;
    const auto finite=[](V p) {return !glm::any(glm::isnan(p)) && !glm::any(glm::isinf(p));};
    struct Bounds {V lo,hi;};
    std::vector<Bounds> bounds(field.count);
    V lo{},hi{};
    for(unsigned i=0;i<field.count;++i) {
      const auto* rows=field.data.data()+4*i;
      V center(rows[0]), extent(-rows[0].w);
      if(!finite(center) || !std::isfinite(rows[0].w)) return false;
      if(rows[0].w>=0) {
        center=V(rows[1].w,rows[2].w,rows[3].w);
        extent=V(0);
        // The orthogonal projection axes store unit axis / half extent.
        for(unsigned axis=1;axis<=3;++axis) {
          V row(rows[axis]);
          float norm=glm::dot(row,row);
          if(!(norm>0) || !std::isfinite(norm)) return false;
          extent+=glm::abs(row)/norm;
        }
      }
      // Pad against roundoff in world coordinates and rotated bounds.
      extent+=.0001f*(extent+1.f)+.000001f*glm::abs(center);
      const Bounds b{center-extent,center+extent};
      if(!finite(b.lo) || !finite(b.hi)) return false;
      bounds[i]=b;
      lo=i ? glm::min(lo,b.lo) : b.lo;
      hi=i ? glm::max(hi,b.hi) : b.hi;
    }
    if(!finite(hi-lo)) return false;
    origin=glm::vec4(lo,0);
    scale=glm::vec4(float(REFLECTION_GRID_SIDE)/glm::max(hi-lo,V(.001f)),0);
    masks.resize(REFLECTION_GRID_CELLS,glm::uvec4(0));
    for(unsigned i=0;i<field.count;++i) {
      const auto a=Coordinates(bounds[i].lo), b=Coordinates(bounds[i].hi);
      for(unsigned z=a.z;z<=b.z;++z)
        for(unsigned y=a.y;y<=b.y;++y)
          for(unsigned x=a.x;x<=b.x;++x)
            masks[Index(x,y,z)][i/32]|=1u<<(i%32);
    }
    return true;
  }
};
}
