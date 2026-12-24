#pragma once
#include "Renderer.h"
#include <algorithm>
#include <functional>
#include <cmath>

namespace cave {
// The vertex shaders use arrays of 16 entries. Each draw starts at zero.
constexpr unsigned instanceLimit=16;
inline uint32_t FirstIndex(const DrawItem& item) {
  return item.mesh->pageFirst+item.firstIndex;
}
inline bool SameBuffers(const DrawItem& a,const DrawItem& b) {
  return a.mesh==b.mesh || (a.mesh->page && a.mesh->page==b.mesh->page);
}
inline bool SameSurface(const DrawItem& a,const DrawItem& b) {
  const bool sameCoats=a.terrainCoats==b.terrainCoats ||
      (a.terrainCoats && b.terrainCoats && *a.terrainCoats==*b.terrainCoats);
  return sameCoats && a.terrainBase==b.terrainBase && a.materialName==b.materialName && a.albedo==b.albedo &&
    a.projection==b.projection && a.primitive==b.primitive &&
    (!a.terrainVolume && !b.terrainVolume || a.mesh==b.mesh) &&
    a.cover==b.cover && a.grid==b.grid && a.unlit==b.unlit &&
    a.sealedRock==b.sealedRock && a.staticSurface==b.staticSurface &&
    a.solidBehind==b.solidBehind && a.castShadows==b.castShadows && !a.wireframe && !b.wireframe;
}
struct DrawBatch {
  const DrawItem* first;
  uint32_t count;
  size_t start=0;
  unsigned instances=1;

  bool AppendOpaque(const DrawItem& next,bool shadow=false,bool requireOwner=true) {
    const auto& a=*first;
    if (instances!=1 || !SameBuffers(a,next) || FirstIndex(a)+count!=FirstIndex(next) ||
        !next.IndexCount() || count%3 || next.IndexCount()%3 || a.model!=next.model ||
        a.solidBehind!=next.solidBehind) return false;
    if (!shadow && ((requireOwner && a.surfaceOwner!=next.surfaceOwner) || !SameSurface(a,next))) return false;
    count+=next.IndexCount();
    return true;
  }

  bool Instance(const DrawItem& next,bool shadow=false) {
    if (instances>=instanceLimit || first->mesh!=next.mesh ||
        first->firstIndex!=next.firstIndex || count!=first->IndexCount() ||
        count!=next.IndexCount() || !count || count%3) return false;
    if (!shadow && (!SameSurface(*first,next) || first->unlit)) return false;
    ++instances;
    return true;
  }
};

struct DrawCandidate {
  float distance;
  const DrawItem* item;
  bool masked=false;
  bool refined=false;
  unsigned Bucket() const {
    // Squared camera distance. Preserve coarse front-to-back rejection.
    return unsigned(std::min(65535.f,std::sqrt(std::max(0.f,distance))/8.f));
  }
};
inline bool GeometryOrder(const DrawItem& a,const DrawItem& b) {
  if (!SameBuffers(a,b)) {
    if (a.mesh->vertexBuffer!=b.mesh->vertexBuffer)
      return std::less<SDL_GPUBuffer*>{}(a.mesh->vertexBuffer,b.mesh->vertexBuffer);
    return std::less<const GpuMesh*>{}(a.mesh,b.mesh);
  }
  return FirstIndex(a)<FirstIndex(b);
}
inline bool ClusterCandidate(const DrawItem& item,bool imports) {
  return item.mesh->clusters && ((imports && item.staticImport) ||
          (item.solidBehind && item.staticSurface && item.model==glm::mat4(1)));
}
inline void PlanVisible(std::vector<DrawCandidate>& solid,std::vector<DrawBatch>& out,BatchStats& stats,bool requireOwner=true,bool preserveClusters=false,bool imports=true) {
  std::stable_sort(solid.begin(),solid.end(),[](auto& a,auto& b) {
    if (a.Bucket()!=b.Bucket()) return a.Bucket()<b.Bucket();
    if (a.masked!=b.masked) return a.masked<b.masked;
    if (a.item->materialName!=b.item->materialName)
      return a.item->materialName<b.item->materialName;
    return GeometryOrder(*a.item,*b.item);
  });
  for (size_t i=0;i<solid.size();++i) {
    const auto& entry=solid[i];
    const auto& item=*entry.item;
    ++stats.visible;
    if (entry.masked) ++stats.masks;
    else if (i && !solid[i-1].masked) {
      auto& batch=out.back();
      if (entry.Bucket()!=solid[i-1].Bucket()) ++stats.bucket;
      else if (entry.refined || solid[batch.start].refined) ++stats.geometry;
      else if (preserveClusters && (ClusterCandidate(item,imports) || ClusterCandidate(*batch.first,imports))) ++stats.geometry;
      else if (batch.AppendOpaque(item,false,requireOwner)) {++stats.merged; continue;}
      else if (batch.Instance(item)) {
        ++stats.instances;
        if (batch.instances==2) ++stats.groups;
        continue;
      } else if (!SameSurface(*batch.first,item)) ++stats.state;
      else if (!SameBuffers(*batch.first,item)) ++stats.geometry;
      else if (batch.instances==instanceLimit && batch.first->mesh==item.mesh &&
               batch.first->firstIndex==item.firstIndex && batch.count==item.IndexCount()) ++stats.full;
      else if (requireOwner && batch.first->surfaceOwner!=item.surfaceOwner &&
               FirstIndex(*batch.first)+batch.count==FirstIndex(item)) ++stats.state;
      else ++stats.geometry;
    }
    out.push_back({&item,item.IndexCount(),i});
  }
}
}
