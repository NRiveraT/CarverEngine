#pragma once
// Ray picking against scene elements (rd normalised; t in world units along the ray).

#include <engine/scene/Scene.h>

#include <glm/glm.hpp>

namespace cave {

// Pick the visible triangle and return its source object. Lights use a small sphere.
constexpr float kLightPickRadius = 0.35f;
bool RaycastObjects(const Scene& scene, const glm::vec3& origin, const glm::vec3& direction,
                    float& tHit, uint32_t& id, size_t* firstIndex=nullptr, std::vector<std::pair<float,uint32_t>>* hits=nullptr);
bool RayHitsSphere(const glm::vec3& center, float radius, const glm::vec3& ro, const glm::vec3& rd, float& tHit);
// Nearest object or light on the ray; false if none.
bool RaycastScene(const Scene& scene, const glm::vec3& ro, const glm::vec3& rd, float& tHit);

}  // namespace cave
