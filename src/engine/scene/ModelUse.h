#pragma once
#include "Scene.h"
#include <engine/physics/Physics.h>

namespace cave {
// Keep the separate scene admission limit. ModelCollision still expands each
// placement even when the lighting snapshot shares its local geometry. What
// stops nobody, like people who only stand there and move, is never expanded.
inline bool ModelPlacementsFit(const Scene& scene,const ModelAsset* replacement=nullptr,
                               const Object* extra=nullptr)
{
  size_t indices=0,vertices=0;
  auto add=[&](const Object& o) {
    if (o.model.empty() || o.brushType!=BrushType::Standalone || !o.collides) return true;
    const auto* model=replacement && o.model==replacement->name ? replacement : FindModel(scene,o.model);
    const auto* mesh=model ? model->Geometry() : nullptr;
    if (!mesh) return true; // A missing revision is dormant until repaired.
    indices+=mesh->indices.size();
    vertices+=mesh->vertices.size();
    return indices<=1500000 && vertices<=1500000;
  };
  for (const auto& o:scene.objects) if (!add(o)) return false;
  return !extra || add(*extra);
}

inline bool ModelCollision(const Scene& scene,const Object& object,StaticMesh& mesh)
{
  if (!object.collides || object.brushType!=BrushType::Standalone) return false;
  const auto* model=FindModel(scene,object.model);
  const auto* geometry=model ? model->Geometry() : nullptr;
  if (!geometry) return false;
  const auto matrix=ToMatrix(object.transform);
  mesh.positions.clear();
  mesh.positions.reserve(geometry->vertices.size());
  for (const auto& v:geometry->vertices)
    mesh.positions.emplace_back(matrix*glm::vec4(v.position,1));
  mesh.indices=geometry->indices;
  if (glm::determinant(glm::mat3(matrix))<0)
    for(size_t i=0;i<mesh.indices.size();i+=3) std::swap(mesh.indices[i+1],mesh.indices[i+2]);
  return true;
}
} // namespace cave
