#pragma once
#include <engine/scene/MeshData.h>
#include <algorithm>
#include <numeric>

namespace cave {
// The caller keeps its mesh order. Only upload order and offsets change.
struct StaticLayout {
  static constexpr size_t pageLimit=256*1024, poolLimit=8*1024*1024;
  struct Part { uint32_t vStart=0,iStart=0,vSize=0,iSize=0; };
  std::vector<Part> parts;
  std::vector<size_t> order;

  StaticLayout(const std::vector<const MeshData*>& meshes,bool pack,size_t live,const std::vector<uint8_t>& privateIndices={})
      :parts(meshes.size()),order(meshes.size()) {
    std::iota(order.begin(),order.end(),size_t(0));
    if (!pack || live>=poolLimit) return;
    auto cell=[&](size_t i) {
      const auto& vertices=meshes[i]->vertices;
      if (vertices.empty()) return glm::vec3(0);
      auto p=glm::floor(vertices.front().position/32.f);
      return glm::all(glm::lessThan(glm::abs(p),glm::vec3(1e20f))) ? p : glm::vec3(0);
    };
    std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b) {
      auto p=cell(a),q=cell(b);
      if (p.x!=q.x) return p.x<q.x;
      if (p.y!=q.y) return p.y<q.y;
      return p.z<q.z;
    });
    for (size_t i=0;i<order.size();) {
      const auto key=cell(order[i]);
      size_t end=i,v=0,t=0;
      while (end<order.size() && end-i<8) {
        const auto& m=*meshes[order[end]];
        if (order[end]<privateIndices.size() && privateIndices[order[end]]) break;
        if (m.vertices.empty() || m.indices.empty() || m.indices.size()%3 || cell(order[end])!=key) break;
        size_t nv=v+m.vertices.size()*sizeof(Vertex),nt=t+m.indices.size()*sizeof(uint32_t);
        if (nv+nt>pageLimit || live+nv+nt>poolLimit) break;
        v=nv; t=nt; ++end;
      }
      if (end<=i+1) {++i; continue;}
      live+=v+t;
      uint32_t vo=0,io=0;
      for (;i<end;++i) {
        auto index=order[i];
        parts[index]={vo,io,uint32_t(v),uint32_t(t)};
        vo+=uint32_t(meshes[index]->vertices.size()*sizeof(Vertex));
        io+=uint32_t(meshes[index]->indices.size()*sizeof(uint32_t));
      }
    }
  }

  bool Rebase(size_t i,const MeshData& mesh,uint32_t* dest) const {
    const auto base=uint32_t(parts[i].vStart/sizeof(Vertex));
    for (auto index:mesh.indices) {
      if (index>=mesh.vertices.size()) return false;
      *dest++=index+base;
    }
    return true;
  }
};
} // namespace cave
