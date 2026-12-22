#pragma once
#include <carver/TerrainColumns.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <limits>
#include <semaphore>
#include <stdexcept>
#include <vector>

namespace cave::carver::terrain_detail {

// Coordinates here are relative to the padded chunk's first cell, so cell
// one starts at key*32. The extra brick on either side makes the decision for
// every shared sample independent of which worker or chunk computes it.
struct BrickMask {
  static_assert(kChunkCells%kBrick==0);
  static constexpr int side=kChunkCells/kBrick+2;
  std::array<bool,side*side*side> bits{};
  // Sculpt footprints are much smaller than most procedurally detailed
  // forms. Rasterize them once per chunk on a finer mask. Split() is also
  // called for the ghost cells on both sides of a chunk boundary.
  static constexpr int sculptStep=2, sculptSide=kChunkCells/sculptStep+2;
  static constexpr float sculptPadCells=sculptStep+3; // mask snap + halo + transition
  std::bitset<sculptSide*sculptSide*sculptSide> sculpt{};
  bool active=false, terrainActive=false, hasSculptMask=false, quarterActive=false;
  // One extra cell beyond the normal ghost ring lets neighbours agree on
  // which quarter samples lie on a half-resolution boundary.
  static constexpr int qSide=kChunkCells+3;
  std::bitset<qSide*qSide*qSide> quarter{};
  static int QIndex(glm::ivec3 b) {return ((b.z+1)*qSide+b.y+1)*qSide+b.x+1;}
  bool Quarter(glm::ivec3 cell) const {return quarterActive && quarter[QIndex(cell)];}

  static int SculptIndex(int x,int y,int z) { return (z*sculptSide+y)*sculptSide+x; }
  bool Edited(glm::ivec3 cell) const {
    if (!hasSculptMask) return false;
    const auto b=(cell+glm::ivec3(sculptStep-1))/sculptStep;
    return sculpt[SculptIndex(b.x,b.y,b.z)];
  }

  static int Index(int x,int y,int z) { return (z*side+y)*side+x; }
  bool Split(glm::ivec3 cell) const {
    const auto b=(cell+glm::ivec3(kBrick-1))/kBrick;
    return bits[Index(b.x,b.y,b.z)] || Edited(cell);
  }

  BrickMask(const CaveSdf* sdf,ChunkKey key,float v)
  {
    if (!sdf) return;
    AddTerrain(sdf->Land(),key,v);
    terrainActive=active;
    if (!sdf->HasSculpt()) return;

    // Quantize in global coordinates so negative keys and shared cells
    // make identical decisions. Include a full base cell around the
    // interpolation support before transitioning back to the coarse grid.
    const float stride=v*sculptStep;
    const auto start=glm::ivec3(key.x,key.y,key.z)*(kChunkCells/sculptStep)-glm::ivec3(1);
    const Aabb domain{glm::vec3(start)*stride,glm::vec3(start+glm::ivec3(sculptSide))*stride};
    // Reject distant chunks through the shared BVH. The slight extra
    // pad keeps this broad phase conservative at large coordinates.
    if (!sdf->SculptOverlaps(domain.Inflated(2.5f*v))) return;
    const glm::ivec3 origin=glm::ivec3(key.x,key.y,key.z)*kChunkCells-glm::ivec3(1);
    for (const auto& support:sdf->FineSculptBoxes()) {
      const auto box=support.Inflated(.25f*v);
      if (!domain.Overlaps(box)) continue;
      const auto lo=glm::max(glm::ivec3(-1),glm::ivec3(glm::floor(box.min/v))-origin);
      const auto hi=glm::min(glm::ivec3(kChunkCells+1),glm::ivec3(glm::floor(box.max/v))-origin);
      for (int z=lo.z;z<=hi.z;++z) for (int y=lo.y;y<=hi.y;++y) for (int x=lo.x;x<=hi.x;++x) {
        quarter.set(QIndex({x,y,z}));
        quarterActive=true;
      }
    }
    for (const auto& support:sdf->SculptBoxes()) {
      // A quarter cell can only touch other quarters or half-size cells.
      // Use the same padding for each block on both sides of a chunk seam.
      const auto box=support.Inflated(2.f*v);
      if (!domain.Overlaps(box)) continue;
      const auto lo=glm::max(glm::ivec3(0),glm::ivec3(glm::floor(box.min/stride))-start);
      const auto hi=glm::min(glm::ivec3(sculptSide-1),glm::ivec3(glm::floor(box.max/stride))-start);
      for (int z=lo.z;z<=hi.z;++z) for (int y=lo.y;y<=hi.y;++y) for (int x=lo.x;x<=hi.x;++x) {
        sculpt.set(SculptIndex(x,y,z));
        hasSculptMask=true;
        if (x<sculptSide-1 && y<sculptSide-1 && z<sculptSide-1) active=true;
      }
    }
  }

  void AddTerrain(const TerrainField* field,ChunkKey key,float v)
  {
    if (!field) return;
    const auto start=glm::ivec3(key.x,key.y,key.z)*kChunkCells-glm::ivec3(kBrick);
    const Aabb domain{glm::vec3(start)*v,glm::vec3(start+glm::ivec3(side*kBrick))*v};
    for (const auto& form:field->Forms()) {
      if (!form.settings.refine || !domain.Overlaps(form.bounds)) continue;
      const bool land=form.settings.kind==TerrainKind::Landmass;
      for (int z=0;z<side;++z) for (int x=0;x<side;++x) {
        const auto first=glm::ivec2(start.x,start.z)+glm::ivec2(x,z)*kBrick;
        const glm::vec2 lo=glm::vec2(first)*v, hi=glm::vec2(first+glm::ivec2(kBrick))*v;
        if (lo.x>form.bounds.max.x || hi.x<form.bounds.min.x ||
            lo.y>form.bounds.max.z || hi.y<form.bounds.min.z) continue;
        // Restrict mountain detail to the actual rock shell, avoiding the
        // tall empty box over its lower slopes and solid rock inside.
        TerrainColumn column{};
        if (land) column=TerrainColumn::MeasureRect(form,first,kBrick,v,true);
        for (int y=0;y<side;++y) {
          if (bits[Index(x,y,z)]) continue;
          const float low=float(start.y+y*kBrick)*v, high=float(start.y+(y+1)*kBrick)*v;
          const Aabb box{{lo.x,low,lo.y},{hi.x,high,hi.y}};
          if (!form.bounds.Overlaps(box)) continue;
          if (land) {
            if (column.EmptyRange(low,high)) continue;
          } else {
            // Use the banked tread and shoulders rather than the rectangle
            // enclosing the entire route.
            bool hit=false;
            for (size_t g=0;g<form.groups.size() && !hit;++g) {
              if (!form.groups[g].Overlaps(box)) continue;
              const auto begin=g*TerrainField::spanGroupSize;
              const auto end=std::min(form.spans.size(),begin+TerrainField::spanGroupSize);
              for (auto i=begin;i<end;++i)
                if (form.spans[i].bounds.Overlaps(box)) { hit=true; break; }
            }
            if (!hit) continue;
          }
          bits[Index(x,y,z)]=true;
          if (x<side-1 && y<side-1 && z<side-1) active=true;
        }
      }
    }
  }
};

// Two local splits can produce up to 64 leaves per base cell. Keep
// the raw contour bounded by the original chunk's maximum vertex/index counts
// as well as the existing aggregate byte limit. Retry as one coherent grid.
struct Limit : std::length_error {
  Limit() : std::length_error("Terrain detail exceeds the chunk budget.") {}
};

struct Lattice {
  static constexpr int cells=(kChunkCells+1)*2, samples=cells+1;
  static constexpr size_t maxVertices=(kChunkCells+1)*(kChunkCells+1)*(kChunkCells+1);
  static constexpr size_t maxIndices=18*kChunkCells*kChunkCells*kChunkCells;
  static int Sample(glm::ivec3 p) {return (p.z*samples+p.y)*samples+p.x;}
  static int Cell(glm::ivec3 p) {return (p.z*cells+p.y)*cells+p.x;}

  // A negative half-cell entry below -1 encodes a patch. Keep only
  // crossing patches. There is no dense 4x lattice, even for large edits.
  struct Patch {
    int vertex[8];
    uint32_t open=0;
    static int Corner(glm::ivec3 p) {return p.x+3*p.y+9*p.z;}
    bool Open(glm::ivec3 p) const {return (open & (1u<<Corner(p)))!=0;}
  };
  static constexpr size_t maxPatches=12288;
  // Bound extra scratch even on hosts with a very large worker pool. The
  // permit is acquired before allocating either buffer, including on failure.
  struct Permit {
    inline static std::counting_semaphore<4> available{4};
    inline static std::counting_semaphore<2> patches{2};
    bool fine;
    explicit Permit(bool quarter):fine(quarter) {
      if (fine) patches.acquire();
      available.acquire();
    }
    Permit(const Permit&)=delete;
    Permit& operator=(const Permit&)=delete;
    ~Permit() {available.release(); if (fine) patches.release();}
  } permit;
  static_assert((samples*samples*samples*sizeof(float)+cells*cells*cells*sizeof(int))*4 +
                maxPatches*sizeof(Patch)*2 < 10u*1024u*1024u);

  const BrickMask& mask;
  const CaveSdf& sdf;
  const std::vector<float>& coarse;
  glm::ivec3 base;
  float step;
  std::vector<float> values;
  std::vector<int> vertices;
  std::vector<Patch> patches;
  uint64_t evaluated=0, subdivided=0;

  Lattice(const BrickMask& m,const CaveSdf& s,const std::vector<float>& d,glm::ivec3 origin,float v)
      : permit(m.quarterActive),mask(m),sdf(s),coarse(d),base(origin*2),step(v*.5f),
        values(samples*samples*samples,std::numeric_limits<float>::quiet_NaN()),
        vertices(cells*cells*cells,-1) {
    if (m.quarterActive) patches.reserve(maxPatches);
  }

  glm::vec3 World(glm::ivec3 p) const {return glm::vec3(base+p)*step;}

  float QuarterGet(glm::ivec3 p)
  {
    const glm::ivec3 lo=p/2, hi=(p+glm::ivec3(1))/2;
    if (lo==hi) return Get(lo);
    // Every half cell in a marked parent splits. An odd quarter point
    // inside one parent can never be shared with an unsplit half cell.
    for (int z=hi.z-1;z<=lo.z;++z)
      for (int y=hi.y-1;y<=lo.y;++y)
        for (int x=hi.x-1;x<=lo.x;++x) {
          const auto parent=(glm::ivec3(x,y,z)+glm::ivec3(2))/2-glm::ivec3(1);
          if (mask.Quarter(parent)) continue;
          float sum=0;
          int count=0;
          for (int k=lo.z;k<=hi.z;++k)
            for (int j=lo.y;j<=hi.y;++j)
              for (int i=lo.x;i<=hi.x;++i) {
                sum+=Get({i,j,k});
                ++count;
              }
          return sum/count;
        }
    ++evaluated;
    return sdf.Eval(glm::vec3(base*2+p)*(.5f*step));
  }

  // A sample strictly inside the fine domain uses the original field. A
  // sample shared with even one coarse cell must agree with that cell's
  // trilinear field. Otherwise a coarse neighbour might have no crossing
  // vertex for a fine edge terminating on its face.
  float Get(glm::ivec3 p)
  {
    float& value=values[Sample(p)];
    if (!std::isnan(value)) return value;
    const glm::ivec3 lo=p/2, hi=(p+glm::ivec3(1))/2;
    constexpr int side=kChunkCells+2;
    if (lo==hi) return value=coarse[(lo.z*side+lo.y)*side+lo.x];

    bool interior=true;
    for (int z=hi.z-1;z<=lo.z;++z)
      for (int y=hi.y-1;y<=lo.y;++y)
        for (int x=hi.x-1;x<=lo.x;++x)
          if (!mask.Split({x,y,z})) interior=false;
    if (interior) {
      ++evaluated;
      return value=sdf.Eval(World(p));
    }
    // Odd components are exactly at midpoints, so the edge or face
    // interpolant is the equal-weight mean in a fixed global order.
    float sum=0;
    int count=0;
    for (int z=lo.z;z<=hi.z;++z)
      for (int y=lo.y;y<=hi.y;++y)
        for (int x=lo.x;x<=hi.x;++x) {
          sum+=coarse[(z*side+y)*side+x];
          ++count;
        }
    return value=sum/count;
  }
};
} // namespace cave::carver::terrain_detail
