#pragma once
#include <engine/scene/MeshData.h>
#include <meshoptimizer.h>
#include <algorithm>
#include <cmath>

namespace cave {
// Original indices and vertices never change. This keeps paint, collision
// and bake triangle identities intact. Only append alternate index ranges.
struct ClusterRange {
  glm::vec3 lo,hi;
  uint32_t first,count,coarseFirst=0,coarseCount=0;
  float error=0;
};
struct ClusterLod {
  static constexpr uint32_t span=256*3, limit=4096;
  static constexpr size_t indexBudget=4*1024*1024;
  std::vector<ClusterRange> ranges;
  std::vector<uint32_t> extra;
  void Build(const MeshData& mesh,size_t budget) {
    ranges.clear();
    extra.clear();
    if (mesh.indices.size()<span || mesh.indices.size()>64*span ||
        mesh.vertices.empty() || mesh.vertices.size()>65536 || mesh.indices.size()%3) return;
    for(auto index:mesh.indices) if(index>=mesh.vertices.size()) return;
    // Carver has already ordered triangles for vertex locality. Restrict
    // simplification to each range and lock all cut and outer edges.
    for(uint32_t first=0;first<mesh.indices.size();first+=span) {
      auto count=std::min(span,uint32_t(mesh.indices.size())-first);
      auto* src=mesh.indices.data()+first;
      ClusterRange r{glm::vec3(1e30f),glm::vec3(-1e30f),first,count};
      for(uint32_t i=0;i<count;++i) {
        const auto p=mesh.vertices[src[i]].position;
        r.lo=glm::min(r.lo,p);
        r.hi=glm::max(r.hi,p);
      }
      if(count>=192 && budget>=384) {
        uint32_t dst[span];
        float error=0;
        auto n=meshopt_simplify(dst,src,count,&mesh.vertices.front().position.x,
          mesh.vertices.size(),sizeof(Vertex),count/2,.15f,
          meshopt_SimplifyLockBorder|meshopt_SimplifyErrorAbsolute|meshopt_SimplifySparse,&error);
        if(n && n%3==0 && n*5<=count*4 && n*4<=budget && std::isfinite(error)) {
          r.coarseFirst=uint32_t(mesh.indices.size()+extra.size());
          r.coarseCount=uint32_t(n);
          r.error=std::max(error,.001f);
          extra.insert(extra.end(),dst,dst+n);
          budget-=n*4;
        }
      }
      ranges.push_back(r);
    }
  }
};
} // namespace cave
