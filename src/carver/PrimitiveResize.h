#pragma once
#include <carver/Shapes.h>
#include <algorithm>
#include <cmath>

namespace cave::carver {

// All handles edit local half extents. The radius, cone profile, cap
// length and ring shape remain authored in the undeformed profile.
inline void SetPrimitiveExtent(Primitive& p, int axis, float extent)
{
  if (axis<0 || axis>=3 || !std::isfinite(extent)) return;
  const float e=std::clamp(extent,.05f,500.f);
  if (p.kind==PrimitiveKind::Box || p.kind==PrimitiveKind::Ellipsoid) {
    p.size[axis]=e;
    p.stretch=glm::vec3(1);
    return;
  }
  if (p.kind==PrimitiveKind::Cone && p.size.x<=0 && p.size.z<=0) p.size.x=.05f;
  p.stretch[axis]=e/PrimitiveExtent(p.kind,p.size)[axis];
}

inline void SetPrimitiveExtents(Primitive& p, glm::vec3 half)
{
  const auto before=PrimitiveExtent(p);
  for (int i=0;i<3;++i) if (half[i]!=before[i]) SetPrimitiveExtent(p,i,half[i]);
}

inline Primitive DragPrimitiveFace(Primitive start, int axis, float sign, float travel, bool mirrored)
{
  const float old = PrimitiveExtent(start)[axis];
  SetPrimitiveExtent(start, axis, old + travel * (mirrored ? 1.f : .5f));
  if (!mirrored) {
    const float shift = PrimitiveExtent(start)[axis] - old;
    start.pos += RotationFromEulerDeg(start.rotationDeg)[axis] * (sign * shift);
  }
  return start;
}

inline void ResizeCompound(Shape& s, float factor)
{
  if (!std::isfinite(factor) || factor <= 0 || s.IsTerrain() || !s.pathPoints.empty()) return;
  for (auto& p : s.primitives) {
    p.pos *= factor;
    p.size *= factor;
    p.rounding *= factor;
    for (auto& w : p.bevels.width) w *= factor;
    p.smooth *= factor;
  }
}

inline void ResizeCompound(Shape& s, glm::vec3 factor)
{
  if (s.IsTerrain() || !s.pathPoints.empty()) return;
  for (int i=0;i<3;++i) if (!std::isfinite(factor[i]) || factor[i]<=0) return;
  if (factor.x==factor.y && factor.y==factor.z) return ResizeCompound(s,factor.x);
  for (auto& p:s.primitives) {
    p.pos*=factor;
    SetPrimitiveExtents(p,PrimitiveExtent(p)*factor);
  }
}
} // namespace cave::carver
