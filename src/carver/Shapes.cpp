#include "Shapes.h"
#include <carver/Spline.h>

#include <carver/Surface.h>

#include <glm/gtx/euler_angles.hpp>

#include <algorithm>
#include <cmath>

namespace cave::carver {
namespace {

float SmoothMin(float a, float b, float k)
{
  if (k <= 0.0f) return std::min(a, b);
  const float h = std::max(k - std::abs(a - b), 0.0f) / k;
  return std::min(a, b) - h * h * k * 0.25f;
}
float SmoothMax(float a, float b, float k) { return -SmoothMin(-a, -b, k); }

float Dot2(const glm::vec2& v) { return glm::dot(v, v); }

uint64_t Fnv(const void* data, size_t n, uint64_t h)
{
  const auto* b = static_cast<const unsigned char*>(data);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}
template <class T>
uint64_t FnvOf(const T& v, uint64_t h)
{
  return Fnv(&v, sizeof(T), h);
}

}  // namespace

glm::mat3 RotationFromEulerDeg(const glm::vec3& d)
{
  return glm::mat3(glm::eulerAngleYXZ(glm::radians(d.y), glm::radians(d.x), glm::radians(d.z)));
}

glm::vec3 EulerDegFromRotation(const glm::mat3& r)
{
  float yaw = 0, pitch = 0, roll = 0;
  glm::extractEulerAngleYXZ(glm::mat4(r), yaw, pitch, roll);
  return glm::degrees(glm::vec3(pitch, yaw, roll));
}

float SdPrimitive(PrimitiveKind kind, const glm::vec3& sizeIn, float rounding, const glm::vec3& p)
{
  const glm::vec3 size = glm::max(sizeIn, glm::vec3(0.05f));
  switch (kind) {
  case PrimitiveKind::Sphere: return glm::length(p) - size.x;
  case PrimitiveKind::Box: {  // sdRoundBox: the rounding stays inside the half extents
    const float r = glm::clamp(rounding, 0.0f, std::min(size.x, std::min(size.y, size.z)));
    const glm::vec3 q = glm::abs(p) - size + r;
    return glm::length(glm::max(q, glm::vec3(0.0f))) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f) - r;
  }
  case PrimitiveKind::Capsule: {  // sdVerticalCapsule, centred
    glm::vec3 q = p;
    q.y -= glm::clamp(q.y, -size.y, size.y);
    return glm::length(q) - size.x;
  }
  case PrimitiveKind::Cylinder: {  // sdCappedCylinder with rounded edges, inside its extents
    const float r = glm::clamp(rounding, 0.0f, std::min(size.x, size.y));
    const glm::vec2 d = glm::vec2(glm::length(glm::vec2(p.x, p.z)), std::abs(p.y)) - glm::vec2(size.x - r, size.y - r);
    return std::min(std::max(d.x, d.y), 0.0f) + glm::length(glm::max(d, glm::vec2(0.0f))) - r;
  }
  case PrimitiveKind::Cone: {  // sdCappedCone(p, h, r1 bottom, r2 top)
    const float h = size.y, r1 = std::max(sizeIn.x, 0.0f), r2 = std::max(sizeIn.z, 0.0f);  // a radius may be 0 (a point)
    const glm::vec2 q(glm::length(glm::vec2(p.x, p.z)), p.y);
    const glm::vec2 k1(r2, h), k2(r2 - r1, 2.0f * h);
    const glm::vec2 ca(q.x - std::min(q.x, q.y < 0.0f ? r1 : r2), std::abs(q.y) - h);
    const glm::vec2 cb = q - k1 + k2 * glm::clamp(glm::dot(k1 - q, k2) / Dot2(k2), 0.0f, 1.0f);
    const float s = (cb.x < 0.0f && ca.y < 0.0f) ? -1.0f : 1.0f;
    return s * std::sqrt(std::min(Dot2(ca), Dot2(cb)));
  }
  case PrimitiveKind::Ellipsoid: {
    // (|p / r| - 1) * min(r): the exact surface, never steeper than 1 (so a
    // lower bound everywhere); exact for a sphere, an underestimate along the
    // longer axes. Inigo Quilez's sdEllipsoid bound is closer but measured
    // up to 26x too steep for a thin disc, which brick culling can't take.
    return (glm::length(p / size) - 1.0f) * std::min(size.x, std::min(size.y, size.z));
  }
  case PrimitiveKind::Torus: {
    const glm::vec2 q(glm::length(glm::vec2(p.x, p.z)) - size.x, p.y);
    return glm::length(q) - size.y;
  }
  }
  return 1e9f;
}

glm::vec3 PrimitiveExtent(PrimitiveKind kind, const glm::vec3& sizeIn)
{
  const glm::vec3 s = glm::max(sizeIn, glm::vec3(0.05f));
  switch (kind) {
  case PrimitiveKind::Sphere: return glm::vec3(s.x);
  case PrimitiveKind::Box: return s;
  case PrimitiveKind::Capsule: return {s.x, s.y + s.x, s.x};
  case PrimitiveKind::Cylinder: return {s.x, s.y, s.x};
  case PrimitiveKind::Cone: {
    const float r = std::max(std::max(sizeIn.x, sizeIn.z), 0.05f);
    return {r, s.y, r};
  }
  case PrimitiveKind::Ellipsoid: return s;
  case PrimitiveKind::Torus: return {s.x + s.y, s.y, s.x + s.y};
  }
  return s;
}

bool ShapeAttachFrame(const Layout& layout, const Shape& s, ShapeFrame& out)
{
  out = {};
  if (s.attach.kind == AttachKind::None) return true;
  SurfaceSample smp;
  if (!SurfaceAt(layout, s.attach, s.aroundDeg, smp)) return false;
  const glm::vec3 up = glm::normalize(smp.up);
  glm::vec3 x, y, z;
  if (s.alignToNormal) {
    // y along the normal; x along the surface, level (across the slope).
    y = glm::normalize(smp.normal);
    x = glm::cross(up, y);
    if (glm::length(x) < 1e-3f) x = glm::cross(up, smp.outward);  // on top of a dome: still level
    x = glm::normalize(x);
    z = glm::cross(x, y);
  } else {
    // y = up; z into the rock, level.
    y = up;
    z = smp.normal - up * glm::dot(smp.normal, up);
    if (glm::length(z) < 1e-3f) z = smp.outward - up * glm::dot(smp.outward, up);
    z = glm::normalize(z);
    x = glm::cross(y, z);
  }
  out.origin = smp.point;
  out.rot = glm::mat3(x, y, z);
  return true;
}

bool ShapeFrameOf(const Layout& layout, const Shape& s, ShapeFrame& out)
{
  ShapeFrame a;
  if (!ShapeAttachFrame(layout, s, a)) return false;
  out.origin = a.ToWorld(s.pos);
  out.rot = a.rot * RotationFromEulerDeg(s.rotationDeg);
  return true;
}

void SetShapeWorldFrame(Shape& s, const ShapeFrame& attach, const ShapeFrame& world)
{
  s.pos = attach.ToLocal(world.origin);
  s.rotationDeg = EulerDegFromRotation(glm::transpose(attach.rot) * world.rot);
}

ShapeFrame PrimitiveFrame(const Primitive& p)
{
  ShapeFrame f;
  f.origin = p.pos;
  f.rot = RotationFromEulerDeg(p.rotationDeg);
  return f;
}

std::vector<CompiledPrimitive> CompilePrimitives(const std::vector<Primitive>& prims)
{
  std::vector<CompiledPrimitive> out;
  out.reserve(prims.size());
  for (const Primitive& p : prims)
    out.push_back({p.kind, p.op, std::max(p.smooth, 0.0f), glm::transpose(RotationFromEulerDeg(p.rotationDeg)), p.pos, p.size,
                   std::max(p.rounding, 0.0f)});
  return out;
}

float EvalPrimitives(const std::vector<CompiledPrimitive>& prims, const glm::vec3& local)
{
  float d = 1e9f;  // empty
  for (const CompiledPrimitive& c : prims) {
    const float pd = SdPrimitive(c.kind, c.size, c.rounding, c.toPrim * (local - c.pos));
    switch (c.op) {
    case CombineOp::Union: d = SmoothMin(d, pd, c.smooth); break;
    case CombineOp::Subtract: d = SmoothMax(d, -pd, c.smooth); break;
    case CombineOp::Intersect: d = SmoothMax(d, pd, c.smooth); break;
    }
  }
  return d;
}

float EvalShape(const ShapeFrame& frame, const std::vector<CompiledPrimitive>& prims, bool floorCut, const glm::vec3& world)
{
  const glm::vec3 local = frame.ToLocal(world);
  const float d = EvalPrimitives(prims, local);
  return floorCut ? std::max(d, -local.y) : d;
}

Aabb ShapeBounds(const ShapeFrame& frame, const std::vector<Primitive>& prims)
{
  Aabb b;
  for (const Primitive& p : prims) {
    if (p.op != CombineOp::Union) continue;
    const glm::vec3 e = PrimitiveExtent(p.kind, p.size) + glm::vec3(std::max(p.smooth, 0.0f) * 0.25f);
    const glm::mat3 r = frame.rot * RotationFromEulerDeg(p.rotationDeg);
    const glm::vec3 c = frame.ToWorld(p.pos);
    // Oriented box -> world AABB: half extents |R| e.
    const glm::vec3 h = glm::abs(r[0]) * e.x + glm::abs(r[1]) * e.y + glm::abs(r[2]) * e.z;
    b.Expand(c - h);
    b.Expand(c + h);
  }
  return b;
}

uint64_t ShapeKey(const Shape& s, const ShapeFrame& frame)
{
  uint64_t h = 1469598103934665603ull;
  h = FnvOf(frame.origin, h);
  h = FnvOf(frame.rot, h);
  h = FnvOf(s.mode, h);
  h = FnvOf(s.floorCut, h);
  h = FnvOf(s.blend, h);
  h = FnvOf(s.pathRadius, h);
  h = FnvOf(s.closedPath, h);
  for (const auto& point : s.pathPoints) h = FnvOf(point, h);
  for (const Primitive& p : s.primitives) {
    h = FnvOf(p.kind, h);
    h = FnvOf(p.op, h);
    h = FnvOf(p.smooth, h);
    h = FnvOf(p.pos, h);
    h = FnvOf(p.rotationDeg, h);
    h = FnvOf(p.size, h);
    h = FnvOf(p.rounding, h);
  }
  return h;
}

// Sweep a circular section along the editable spline. Reuse the existing
// capsule evaluator so bounds, picking and meshing all see the same path.
std::vector<Primitive> PathSegments(const Shape& shape)
{
  std::vector<Primitive> segments;
  const auto& points = shape.pathPoints;
  const int count = int(points.size());
  if (count < 2) return segments;
  const bool closed = shape.closedPath && count > 2;
  auto point = [&](int i) {
    if (closed) return points[(i + count) % count];
    if (i < 0) return 2.f * points[0] - points[1];
    if (i >= count) return 2.f * points.back() - points[count - 2];
    return points[i];
  };
  for (int i = 0; i < (closed ? count : count - 1); ++i) {
    auto a = point(i);
    const int samples = count == 2 ? 1 : 6;
    for (int j = 1; j <= samples; ++j) {
      const auto b = CatmullRom(point(i - 1), point(i), point(i + 1), point(i + 2), float(j) / samples);
      const float length = glm::distance(a, b);
      if (length < .001f) continue;
      const auto y = (b - a) / length;
      const auto reference = std::abs(y.z) < .95f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
      const auto x = glm::normalize(glm::cross(y, reference));
      Primitive p;
      p.kind = PrimitiveKind::Capsule;
      p.op = CombineOp::Union;
      p.smooth = 0;
      p.pos = (a + b) * .5f;
      p.size = {std::max(.1f, shape.pathRadius), length * .5f, 0};
      p.rotationDeg = EulerDegFromRotation(glm::mat3(x, y, glm::cross(x, y)));
      segments.push_back(p);
      a = b;
    }
  }
  return segments;
}

const char* ShapePresetName(ShapePreset preset)
{
  switch (preset) {
  case ShapePreset::Skylight: return "Skylight";
  case ShapePreset::Alcove: return "Alcove";
  case ShapePreset::Room: return "Lobed room";
  case ShapePreset::Shaft: return "Shaft";
  case ShapePreset::Pillar: return "Pillar";
  case ShapePreset::Boulder: return "Boulder";
  case ShapePreset::Arch: return "Arch";
  case ShapePreset::Empty: return "Empty";
  case ShapePreset::Box: return "Box";
  case ShapePreset::Sphere: return "Sphere";
  case ShapePreset::Cylinder: return "Cylinder";
  case ShapePreset::Capsule: return "Capsule";
  case ShapePreset::Cone: return "Cone";
  case ShapePreset::Ellipsoid: return "Ellipsoid";
  case ShapePreset::Torus: return "Torus";
  case ShapePreset::Path: return "Path";
  }
  return "Shape";
}

Shape MakeShapePreset(ShapePreset preset)
{
  Shape s;
  s.name = ShapePresetName(preset);
  auto prim = [](PrimitiveKind k, glm::vec3 pos, glm::vec3 size, CombineOp op = CombineOp::Union, float smooth = 0.3f) {
    Primitive p;
    p.kind = k;
    p.pos = pos;
    p.size = size;
    p.op = op;
    p.smooth = smooth;
    return p;
  };
  switch (preset) {
  case ShapePreset::Skylight:  // up the surface normal, from 1 m inside to well past the ground
    s.floorCut = false;
    s.alignToNormal = true;
    s.primitives = {prim(PrimitiveKind::Cylinder, {0, 7, 0}, {1.5f, 8, 0})};
    break;
  case ShapePreset::Alcove:  // a niche in a wall, level floor at the attach height
    s.alignToNormal = false;
    s.primitives = {prim(PrimitiveKind::Ellipsoid, {0, 0, 0.8f}, {1.8f, 2.2f, 1.8f})};
    break;
  case ShapePreset::Room:
    s.primitives = {prim(PrimitiveKind::Sphere, {0, 0, 0}, {5, 0, 0}), prim(PrimitiveKind::Sphere, {5.5f, 0, 1}, {3.5f, 0, 0}, CombineOp::Union, 2.0f)};
    break;
  case ShapePreset::Shaft:
    s.floorCut = false;
    s.primitives = {prim(PrimitiveKind::Box, {0, 5, 0}, {1.5f, 6, 1.5f})};
    s.primitives[0].rounding = 0.4f;
    break;
  case ShapePreset::Pillar:
    s.mode = ShapeMode::Fill;
    s.blend = 1.0f;  // flares into the floor and ceiling
    s.primitives = {prim(PrimitiveKind::Cylinder, {0, 5, 0}, {1.0f, 6, 0})};
    break;
  case ShapePreset::Boulder:
    s.mode = ShapeMode::Fill;
    s.blend = 0.4f;
    s.primitives = {prim(PrimitiveKind::Ellipsoid, {0, 0.6f, 0}, {1.6f, 1.1f, 1.3f})};
    break;
  case ShapePreset::Arch: {  // rock: a block with a round-topped opening through it
    s.mode = ShapeMode::Fill;
    s.primitives = {prim(PrimitiveKind::Box, {0, 2.5f, 0}, {3, 2.5f, 0.75f}),
                    prim(PrimitiveKind::Cylinder, {0, 2, 0}, {1.8f, 1.5f, 0}, CombineOp::Subtract, 0.2f),
                    prim(PrimitiveKind::Box, {0, 0.5f, 0}, {1.8f, 1.5f, 1.5f}, CombineOp::Subtract, 0.0f)};
    s.primitives[0].rounding = 0.3f;
    s.primitives[1].rotationDeg = {90, 0, 0};  // its axis through the block
    break;
  }
  case ShapePreset::Empty: break;
  case ShapePreset::Box: s.primitives = {prim(PrimitiveKind::Box, {}, {1.5f, 1.5f, 1.5f})}; break;
  case ShapePreset::Sphere: s.primitives = {prim(PrimitiveKind::Sphere, {}, {2, 0, 0})}; break;
  case ShapePreset::Cylinder: s.primitives = {prim(PrimitiveKind::Cylinder, {0, 2, 0}, {1.6f, 3, 0})}; break;
  case ShapePreset::Capsule: s.primitives = {prim(PrimitiveKind::Capsule, {}, {1.5f, 2, 0})}; break;
  case ShapePreset::Cone: s.primitives = {prim(PrimitiveKind::Cone, {}, {2, 2, .5f})}; break;
  case ShapePreset::Ellipsoid: s.primitives = {prim(PrimitiveKind::Ellipsoid, {}, {2, 1, 1.5f})}; break;
  case ShapePreset::Torus: s.primitives = {prim(PrimitiveKind::Torus, {}, {2, .6f, 0})}; break;
  case ShapePreset::Path: s.pathPoints = {{0, -1, 0}, {0, 2, 0}, {0, 6, 0}}; break;
  }
  if (preset >= ShapePreset::Box) s.floorCut = false;
  return s;
}

}  // namespace cave::carver
