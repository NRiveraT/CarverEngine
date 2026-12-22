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

// Only the sole primitive owns the complete shape surface. Moving a
// component of a compound is a Boolean edit, not a transform of its siblings.
inline void FollowPrimitive(Shape& s,const Primitive& before,Primitive& after)
{
  if (s.sculpt.blocks.empty() || s.primitives.size()!=1 || !s.pathPoints.empty() ||
      s.IsTerrain() || before.kind!=after.kind) return;
  const auto ratio=PrimitiveExtent(after)/PrimitiveExtent(before);
  const auto a=RotationFromEulerDeg(before.rotationDeg);
  const auto b=RotationFromEulerDeg(after.rotationDeg);
  glm::mat3 stretch(1.f);
  if (before.rotationDeg==after.rotationDeg) {
    if (ratio==glm::vec3(1) && before.pos==after.pos) return;
    // Exact identity on untouched axes, even over many small gizmo steps.
    for (int i=0;i<3;++i) stretch+=glm::outerProduct(a[i],a[i])*(ratio[i]-1.f);
  } else stretch=glm::mat3(b[0]*ratio.x,b[1]*ratio.y,b[2]*ratio.z)*glm::transpose(a);
  if (!s.sculpt.Transform(stretch,after.pos-stretch*before.pos)) after=before;
}

inline void ResizePrimitive(Shape& s,Primitive& p,glm::vec3 half)
{
  const auto before=p;
  SetPrimitiveExtents(p,half);
  FollowPrimitive(s,before,p);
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
  if (!s.sculpt.Scale(glm::vec3(factor))) return;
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
  if (s.primitives.size()==1) {
    auto& p=s.primitives.front();
    const auto before=p;
    p.pos*=factor;
    SetPrimitiveExtents(p,PrimitiveExtent(p)*factor);
    FollowPrimitive(s,before,p);
    return;
  }
  if (!s.sculpt.Scale(factor)) return;
  for (auto& p:s.primitives) {
    p.pos*=factor;
    SetPrimitiveExtents(p,PrimitiveExtent(p)*factor);
  }
}
} // namespace cave::carver
