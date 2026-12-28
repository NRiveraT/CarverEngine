#pragma once

#include <glm/glm.hpp>

namespace cave::carver {

struct Aabb {
  glm::vec3 min{1e30f}, max{-1e30f};
  void Expand(const glm::vec3& p)
  {
    min = glm::min(min, p);
    max = glm::max(max, p);
  }
  void Expand(const Aabb& b)
  {
    min = glm::min(min, b.min);
    max = glm::max(max, b.max);
  }
  Aabb Inflated(float r) const { return {min - glm::vec3(r), max + glm::vec3(r)}; }
  bool Valid() const { return min.x <= max.x; }
  bool Contains(const glm::vec3& p) const { return glm::all(glm::lessThanEqual(min, p)) && glm::all(glm::lessThanEqual(p, max)); }
  bool Overlaps(const Aabb& b) const { return glm::all(glm::lessThanEqual(min, b.max)) && glm::all(glm::lessThanEqual(b.min, max)); }
  float Distance(const Aabb& b) const { return glm::length(glm::max(glm::max(min - b.max, b.min - max), glm::vec3(0.0f))); }
  float Distance(const glm::vec3& p) const { return glm::length(glm::max(glm::max(min - p, p - max), glm::vec3(0.0f))); }
};

}  // namespace cave::carver
