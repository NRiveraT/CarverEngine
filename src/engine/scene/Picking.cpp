#include "Picking.h"
#include "MeshData.h"
#include <glm/gtx/intersect.hpp>

#include <algorithm>
#include <cmath>

namespace cave {

bool RaycastObjects(const Scene& scene, const glm::vec3& origin, const glm::vec3& direction,
                    float& tHit, uint32_t& id, size_t* firstIndex, std::vector<ObjectHit>* hits, uint32_t* solid)
{
  const auto geometry = scene.Geometry();
  float best = 1e30f;
  for (const auto* source : geometry->Solids(scene.objects)) {
    const auto& object = *source;
    const bool standalone = object.brushType == BrushType::Standalone;
    if (!standalone && !geometry->surfaces.contains(object.id)) continue;
    const auto inverse = standalone ? glm::inverse(ToMatrix(object.transform)) : glm::mat4(1);
    const glm::vec3 ro(inverse * glm::vec4(origin, 1)), rd(inverse * glm::vec4(direction, 0));
    const auto* asset=FindModel(scene,object.model);
    const auto* mesh = !standalone ? geometry->surfaces.at(object.id).get() :
        object.model.empty() ? &UnitMesh(object.shape) : asset ? asset->Geometry() : nullptr;
    if (!mesh) continue;
    float nearest=1e30f;
    uint32_t cut=0;
    for (size_t i = 0; i < mesh->indices.size(); i += 3) {
      auto point = [&](size_t j) { return mesh->vertices[mesh->indices[i + j]].position; };
      glm::vec2 uv;
      float t;
      if (glm::intersectRayTriangle(ro, rd, point(0), point(1), point(2), uv, t) && t > 0 && t < nearest) {
        nearest=t;
        cut=mesh->cutBy.empty() || !mesh->cutBy[i/3] ? object.id : mesh->cutBy[i/3];
        if (t>=best) continue;
        best = t;
        id = cut;
        if (solid) *solid=object.id;
        if (firstIndex) *firstIndex=i;
      }
    }
    if (hits && nearest<1e30f) hits->push_back({nearest,cut,object.id});
  }
  tHit = best;
  return best < 1e30f;
}

bool RayHitsSphere(const glm::vec3& center, float radius, const glm::vec3& ro, const glm::vec3& rd, float& tHit)
{
  const glm::vec3 oc = ro - center;
  // Orthographic rays can start kilometres away. Subtracting two squared
  // distances there loses the entire pick radius of a small light.
  const float b = glm::dot(oc, rd);
  const auto radial = oc - b * rd;
  const float disc = radius * radius - glm::dot(radial, radial);
  if (disc < 0.0f) return false;
  tHit = -b - std::sqrt(disc);
  return tHit > 0.0f;
}

bool RaycastScene(const Scene& scene, const glm::vec3& ro, const glm::vec3& rd, float& tHit)
{
  float best = 1e30f, t = 0.0f;
  for (const Light& l : scene.lights)
    if (RayHitsSphere(l.position, kLightPickRadius, ro, rd, t)) best = std::min(best, t);
  uint32_t id;
  if (RaycastObjects(scene, ro, rd, t, id)) best = std::min(best, t);
  tHit = best;
  return best < 1e30f;
}

}  // namespace cave
