#pragma once
#include <engine/App.h>
#include <engine/gpu/Frustum.h>
#include <engine/scene/Model.h>
#include <engine/scene/Scatter.h>
#include <algorithm>
#include <vector>

namespace cave {
// A single pass shares the draw and index budget across every rule.
// Scratch contains borrowed GPU handles only while the pass is alive.
class TerrainScatterDraw {
  App& app;
  std::vector<DrawItem>& items;
  std::vector<DrawItem>& prototype;
  Frustum frustum;
  glm::vec3 eye;
  size_t indices=0, ranges=0;
public:
  unsigned drawn=0, limited=0;

  TerrainScatterDraw(App& source,std::vector<DrawItem>& out,std::vector<DrawItem>& scratch)
    : app(source), items(out), prototype(scratch),
      frustum(Frustum::FromViewProjection(source.ViewProjection())),
      eye(source.camera.Orthographic()?source.camera.orthoCenter:source.camera.position)
  {
    prototype.reserve(16);
  }
  ~TerrainScatterDraw() { prototype.clear(); }

  template<class Placements>
  void Add(const ScatterRule& rule,const Placements& placements) {
    if (placements.empty()) return;
    prototype.clear();
    DrawItem base;
    base.staticSurface=false;
    base.albedo=rule.tint;
    base.materialName=rule.material;
    if (rule.model.empty()) {
      base.mesh=&app.PrimitiveMesh(PrimitiveShape::Sphere);
      base.primitive=int(PrimitiveShape::Sphere);
      if (base.mesh->indexCount) prototype.push_back(base);
    } else {
      const auto* asset=FindModel(app.scene,rule.model);
      if (!asset || (!rule.modelId.empty() && rule.modelId!=asset->assetId) ||
          asset->slots.empty() || asset->slots.size()>16 || !asset->Geometry() || asset->Geometry()->skin ||
          asset->Geometry()->indices.size()>ScatterData::maxIndices ||
          std::any_of(asset->slots.begin(),asset->slots.end(),[](const auto& s){return s.material.size()>256;})) {
        ++limited;
        return;
      }
      app.DecorationDraws(prototype,base,rule.model);
    }
    if (prototype.empty()) return;
    size_t cost=0;
    for (const auto& item:prototype) cost+=item.IndexCount();
    if (!cost) return;
    for (const auto& p:placements) {
      const float d=glm::distance(eye,p.base)/rule.distance;
      if (d>=1 || p.thinning<glm::smoothstep(.65f,1.f,d)) continue;
      glm::vec3 lo,hi;
      const auto& mesh=*prototype.front().mesh;
      TransformAabb(p.model,mesh.boundsMin,mesh.boundsMax,lo,hi);
      // One just outside the picture still throws its shadow into it.
      const auto shade=glm::vec3(3*(hi.y-lo.y));
      if (!frustum.Intersects(lo-shade,hi+shade)) continue;
      if (drawn>=ScatterData::maxInstances || ranges+prototype.size()>ScatterData::maxRanges ||
          cost>ScatterData::maxIndices-indices) { ++limited; continue; }
      for (auto& item:prototype) {
        item.model=p.model;
        items.push_back(item);
      }
      ++drawn;
      ranges+=prototype.size();
      indices+=cost;
    }
  }
};
} // namespace cave
