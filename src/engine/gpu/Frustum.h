#pragma once
// View frustum from a view-projection matrix (Gribb & Hartmann, "Fast
// extraction of viewing frustum planes"), for clip space with 0 <= z <= w
// (SDL GPU / D3D convention; reverse-Z only swaps which of the two z planes
// is near). Box test with the "positive vertex" method.

#include <glm/glm.hpp>

#include <cmath>

namespace cave {

struct Frustum {
  glm::vec4 planes[6];  // xyz = inward normal, w = distance; inside when dot(n, p) + w >= 0

  static Frustum FromViewProjection(const glm::mat4& m)
  {
    auto row = [&](int i) { return glm::vec4(m[0][i], m[1][i], m[2][i], m[3][i]); };
    const glm::vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
    Frustum f;
    f.planes[0] = r3 + r0;  // left
    f.planes[1] = r3 - r0;  // right
    f.planes[2] = r3 + r1;  // bottom
    f.planes[3] = r3 - r1;  // top
    f.planes[4] = r2;       // z >= 0
    f.planes[5] = r3 - r2;  // z <= w
    for (glm::vec4& p : f.planes) p /= glm::length(glm::vec3(p));
    return f;
  }

  bool Intersects(const glm::vec3& min, const glm::vec3& max) const
  {
    for (const glm::vec4& p : planes) {
      const glm::vec3 positive(p.x >= 0 ? max.x : min.x, p.y >= 0 ? max.y : min.y, p.z >= 0 ? max.z : min.z);
      if (glm::dot(glm::vec3(p), positive) + p.w < 0.0f) return false;
    }
    return true;
  }
};

// World AABB of a local AABB under a transform (Arvo's method).
inline void TransformAabb(const glm::mat4& m, const glm::vec3& min, const glm::vec3& max, glm::vec3& outMin, glm::vec3& outMax)
{
  const glm::vec3 c = (min + max) * 0.5f, e = (max - min) * 0.5f;
  const glm::vec3 wc = glm::vec3(m * glm::vec4(c, 1.0f));
  const glm::mat3 a(m);
  const glm::vec3 we(std::abs(a[0][0]) * e.x + std::abs(a[1][0]) * e.y + std::abs(a[2][0]) * e.z,
                     std::abs(a[0][1]) * e.x + std::abs(a[1][1]) * e.y + std::abs(a[2][1]) * e.z,
                     std::abs(a[0][2]) * e.x + std::abs(a[1][2]) * e.y + std::abs(a[2][2]) * e.z);
  outMin = wc - we;
  outMax = wc + we;
}

}  // namespace cave
