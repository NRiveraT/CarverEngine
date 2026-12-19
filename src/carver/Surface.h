#pragma once
// Points on a chamber's or passage's surface, from the same wall profiles
// and sections the SDF uses: where attached shapes sit.

#include <carver/Layout.h>

#include <glm/glm.hpp>

namespace cave::carver {

struct SurfaceSample {
  glm::vec3 point{0.0f};
  glm::vec3 normal{0.0f, 1.0f, 0.0f};   // outward, into the rock
  glm::vec3 up{0.0f, 1.0f, 0.0f};       // the chamber's up, or the passage's (its frame's n)
  glm::vec3 outward{1.0f, 0.0f, 0.0f};  // across the surface, perpendicular to up (chamber: from the outline; passage: its side)
};

// Chamber: outline position s and height above its floor (at or above its
// height: the top of the dome, normal = up). Passage: s = metres along it,
// aroundDeg = angle around the section (0 = right floor edge, 90 = top).
bool SurfaceAt(const Layout& layout, const Attach& attach, float aroundDeg, SurfaceSample& out);
inline bool SurfacePoint(const Layout& layout, const Attach& attach, float aroundDeg, glm::vec3& point, glm::vec3& normal)
{
  SurfaceSample s;
  if (!SurfaceAt(layout, attach, aroundDeg, s)) return false;
  point = s.point;
  normal = s.normal;
  return true;
}

// The attach (and aroundDeg for passages) of a world point near a chamber's
// or passage's surface. The inverse of SurfaceAt.
Attach SurfaceAttach(const Layout& layout, AttachKind kind, uint32_t id, const glm::vec3& world, float& aroundDeg);

}  // namespace cave::carver
