#pragma once
#include <engine/scene/Picking.h>
#include <game/Gameplay.h>
#include <glm/gtx/intersect.hpp>

namespace cave {
// Distances stay in world ray units, even when a parent scales a child.
// Pass the closest static surface as the upper bound.
inline bool PickActor(const Scene& scene,const std::vector<ActorAsset>& assets,
                      glm::vec3 origin,glm::vec3 direction,float& closest,uint32_t& id)
{
  bool hit=false;
  std::vector<ActorDraw> draws;
  for (const auto& placed:scene.actors) {
    if (!placed.enabled) continue;
    auto* asset=FindActorAsset(assets,placed.asset);
    if (!asset) continue;
    draws.clear();
    AppendActorDraws(*asset,ToMatrix(placed.transform),placed.id,draws);
    auto accept=[&](float t){
      if (t>0 && t<closest) { hit=true; closest=t; id=placed.id; }
    };
    for (const auto& draw:draws) {
      auto* model=FindModel(scene,draw.modelAsset);
      auto* mesh=draw.modelAsset.empty() ? &UnitMesh(draw.shape) : model ? model->Geometry() : nullptr;
      if (!mesh || std::abs(glm::determinant(draw.model))<1e-12f) continue;
      auto inv=glm::inverse(draw.model);
      const glm::vec3 ro(inv*glm::vec4(origin,1)),rd(inv*glm::vec4(direction,0));
      for (size_t j=0;j<mesh->indices.size();j+=3) {
        auto v=[&](int k){ return mesh->vertices[mesh->indices[j+k]].position; };
        float distance;
        glm::vec2 uv;
        if (glm::intersectRayTriangle(ro,rd,v(0),v(1),v(2),uv,distance)) accept(distance);
      }
    }
    if (draws.empty()) {
      float t;
      if (RayHitsSphere(placed.transform.position,kLightPickRadius,origin,direction,t)) accept(t);
      for (int j=0;j<int(asset->components.size());++j) {
        if (!std::holds_alternative<LightComponent>(asset->components[j])) continue;
        if (RayHitsSphere(NestedLight(asset->components,j,placed.transform).position,kLightPickRadius,origin,direction,t)) accept(t);
      }
    }
  }
  return hit;
}
}
