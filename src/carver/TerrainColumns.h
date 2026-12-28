#pragma once
#include <carver/CaveMesh.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace cave::carver {

// The exact same signed sample interval is used for scheduling current
// surfaces and retiring old chunks. A boundary sample belongs to both.
struct TerrainChunkSpan {
  glm::ivec3 lo, hi;

  static TerrainChunkSpan From(const Aabb& box, float v) {
    if (!glm::all(glm::lessThan(glm::max(glm::abs(box.min),glm::abs(box.max))/v,glm::vec3(1e8f))))
      throw std::out_of_range("Carver edit is outside the voxel coordinate range.");
    const glm::ivec3 first(glm::floor(box.min/v)), last(glm::ceil(box.max/v));
    auto floorDiv=[](int a) {
      return a>=0 ? a/kChunkCells : -((-a+kChunkCells-1)/kChunkCells);
    };
    TerrainChunkSpan result{};
    // c*32-1 <= g <= c*32+32
    for (int axis=0;axis<3;++axis) {
      result.lo[axis]=floorDiv(first[axis]-1);
      result.hi[axis]=floorDiv(last[axis]+1);
    }
    return result;
  }
  bool Contains(ChunkKey k) const {
    return k.x>=lo.x && k.x<=hi.x && k.y>=lo.y && k.y<=hi.y && k.z>=lo.z && k.z<=hi.z;
  }
};

// A column encloses the actual padded sample lattice of BuildChunk. Terrain
// is not a signed distance field: one center height cannot bound a ridge.
struct TerrainColumn {
  float low, high, bottom, solidBase;
  bool outside, inside;
  bool usable = true;

  static TerrainColumn Measure(const TerrainField::Form& form, int x, int z, float v, bool refine = false) {
    return MeasureRect(form,glm::ivec2(x,z)*kChunkCells-glm::ivec2(1),kChunkCells+1,v,refine);
  }

  // A half-cell peak can fall between all the base samples. Scheduling and
  // local refinement both bound the finest lattice they might publish.
  static TerrainColumn MeasureRect(const TerrainField::Form& form, glm::ivec2 first, int cells, float v, bool refine) {
    const glm::vec2 lo = glm::vec2(first)*v, hi = glm::vec2(first+glm::ivec2(cells))*v;
    const auto center = (lo+hi)*.5f;
    const float guard = 2*v + .125f; // border derivatives and world coordinate roundoff
    const float side = SdPolygon(form.outline, form.Domain(center));
    if (!std::isfinite(side)) return {0,0,0,0,false,false,false};
    const auto half=(hi-lo)*.5f;
    const auto x=form.toDomain[0]*(half.x+guard), z=form.toDomain[1]*(half.y+guard);
    const float radius = form.settings.domainLocked ? std::max(glm::length(x+z),glm::length(x-z))
                                                     : glm::length(half)+guard;
    // Skirt is multiplied by a clamped factor. Blending removes at most
    // rim/4; each bevel lowers rock by at most the width of its cut.
    float rounding = form.edge>=0 ? form.bend : form.rim*.25f;
    for (const auto& cut : form.rimCuts) rounding += cut.width;
    rounding += form.blocks.Depth();
    // Leaning walls with exact edges meet in a point, farther out than each of them.
    const bool outside = side-radius > std::max(form.settings.skirt,0.f)*form.mitre;
    const bool inside = side+radius+rounding < std::min(form.settings.skirt,0.f);
    rounding*=form.settings.domainScale.y;
    const float base = form.bounds.min.y;
    if (outside) return {base,base,base,base,true,false};

    float lower = form.Top(lo), upper = lower;
    if (!std::isfinite(lower)) return {0,0,0,0,false,false,false};
    if (!form.flat || form.settings.noise > 0 || !form.mountain.Empty()) {
      // No extra height atlas or per-voxel cache. Reuse the authoring
      // field and evaluate each horizontal sample once for all Y chunks.
      const int scale=refine ? 2 : 1;
      for (int j=0;j<=cells*scale;++j) for (int i=0;i<=cells*scale;++i) {
        const float h = form.Top(glm::vec2(first*scale+glm::ivec2(i,j))*(v/scale));
        if (!std::isfinite(h)) return {0,0,0,0,false,false,false};
        lower = std::min(lower,h);
        upper = std::max(upper,h);
      }
      if (form.mountain.land && form.flat && form.settings.noise<=0) { // a finer grid has peaks between these samples
        glm::vec2 a(1e9f), b(-1e9f);
        for (const auto corner : {lo,glm::vec2(hi.x,lo.y),glm::vec2(lo.x,hi.y),hi}) {
          const auto q=form.Domain(corner)-form.mountain.origin;
          a=glm::min(a,q); b=glm::max(b,q);
        }
        const auto r=form.mountain.land->Range(a,b)*form.settings.domainScale.y;
        const float ground=form.Top(center)-form.settings.domainScale.y*form.mountain.land->Sample(form.Domain(center)-form.mountain.origin);
        lower=std::min(lower,ground+r.x);
        upper=std::max(upper,ground+r.y);
      }
    }
    return {lower-guard-rounding,upper+guard,base-guard,base+guard+rounding,outside,inside};
  }

  bool Empty(int y, float v) const {
    const float lo = float(y*kChunkCells-1)*v;
    const float hi = float((y+1)*kChunkCells)*v;
    return EmptyRange(lo,hi);
  }

  bool EmptyRange(float lo, float hi) const {
    return usable && (outside || lo>high || hi<bottom || (inside && lo>solidBase && hi<low));
  }
};

} // namespace cave::carver
