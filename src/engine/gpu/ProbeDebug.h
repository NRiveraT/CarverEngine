#pragma once
#include <engine/gpu/SkyVolume.h>
#include <cmath>

namespace cave {

// Decode the exact stored texel, before trilinear interpolation or scene lighting.
struct ProbeDebug {
  glm::vec3 position{}, reflected{}, tint{}, face{}, normal{};
  float sky = 0, sun = 0, weight = 0, coherence = 0, distance = 0;
  ProbeState state = ProbeState::Untraced;
  bool valid = false;

  static bool Available(const SkyVolume& v)
  {
    if (!(v.cell > 0) || !std::isfinite(v.cell) || glm::any(glm::lessThanEqual(v.dims, glm::ivec3(0))) ||
        glm::any(glm::greaterThan(v.dims, glm::ivec3(1024)))) return false;
    const size_t n = size_t(v.dims.x) * v.dims.y * v.dims.z;
    return v.probes.size() == n && v.texels.size() == n * SkyVolume::worldStride;
  }

  static ProbeDebug Read(const SkyVolume& v, glm::ivec3 q)
  {
    ProbeDebug p;
    if (!Available(v) || glm::any(glm::lessThan(q, glm::ivec3(0))) ||
        glm::any(glm::greaterThanEqual(q, v.dims))) return p;
    const size_t i = (size_t(q.z) * v.dims.y + q.y) * v.dims.x + q.x;
    p.position = v.origin + (glm::vec3(q) + 0.5f) * v.cell;
    p.state = v.probes[i].state;
    const auto* t = v.texels.data() + 4*i;
    p.valid = t[3] != 0;
    if (!p.valid) return p;
    p.face = v.probes[i].Face();
    const size_t slab = 4 * v.probes.size();
    auto rgb = [](const uint8_t* a) { return glm::vec3(a[0], a[1], a[2]) / 255.f; };
    p.sky = (256u*t[0]+t[3*slab+3]) / 65535.f;
    p.sun = t[1] / 255.f;
    p.reflected = rgb(t + slab);
    p.tint = rgb(t + 2*slab);
    p.weight = t[2*slab+3] / 255.f;
    if (p.weight >= 0.015f) {
      const auto mean = 2.f * rgb(t + 3*slab) / p.weight - 1.f;
      p.coherence = glm::length(mean);
      if (p.coherence >= 0.25f) p.normal = mean / p.coherence;
      p.distance = 3.f * v.cell * glm::clamp(t[slab+3] / (255.f * p.weight), 0.f, 1.f);
    }
    return p;
  }
};
}  // namespace cave
