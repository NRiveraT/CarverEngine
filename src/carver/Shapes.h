#pragma once
// Free shapes: primitive signed distances (Inigo Quilez, "distance
// functions"), their combination, and where a shape sits.
//
// Every primitive is 1-Lipschitz (the ellipsoid is a scaled sphere, see
// SdPrimitive), and so are min/max and the polynomial smooth
// min/max (their weights are >= 0 and sum to 1), so a combined shape never
// overestimates the distance to its own surface: brick culling needs no extra
// margin. Subtract and intersect underestimate, which is safe.

#include <carver/Aabb.h>
#include <carver/Layout.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace cave::carver {

// R = yaw (y) * pitch (x) * roll (z), as the scene's transforms.
glm::mat3 RotationFromEulerDeg(const glm::vec3& deg);
glm::vec3 EulerDegFromRotation(const glm::mat3& r);

// Primitive in its own frame (y = its axis).
float SdPrimitive(PrimitiveKind kind, const glm::vec3& size, float rounding, const glm::vec3& q);
// Half extents of the primitive in its own frame.
glm::vec3 PrimitiveExtent(PrimitiveKind kind, const glm::vec3& size);

glm::vec3 PrimitiveStretch(const Primitive& p);
inline glm::vec3 PrimitiveExtent(const Primitive& p) {
  return PrimitiveExtent(p.kind,p.size)*PrimitiveStretch(p);
}

// Rigid frame: columns of rot are the local x, y, z axes in world.
struct ShapeFrame {
  glm::vec3 origin{0.0f};
  glm::mat3 rot{1.0f};
  glm::vec3 ToLocal(const glm::vec3& p) const { return glm::transpose(rot) * (p - origin); }
  glm::vec3 ToWorld(const glm::vec3& l) const { return origin + rot * l; }
};

// Where an attached shape's surface frame is (before its own pos/rotation);
// an unattached shape's is the world frame. False when the chamber or passage
// it is attached to is gone.
bool ShapeAttachFrame(const Layout& layout, const Shape& s, ShapeFrame& out);
// The shape's frame: the attach frame, then its pos and rotation.
bool ShapeFrameOf(const Layout& layout, const Shape& s, ShapeFrame& out);
// pos/rotationDeg that put the shape at `world` in `attach` (inverse of the above).
void SetShapeWorldFrame(Shape& s, const ShapeFrame& attach, const ShapeFrame& world);
// A primitive's frame inside its shape.
ShapeFrame PrimitiveFrame(const Primitive& p);

// A half-space containing the entire solid. A zero normal disables the
// plane constraint for curved features, bevels and ambiguous composites.
struct TopPlane {
  glm::vec3 normal{};
  float height = 0;
  bool Valid() const { return normal != glm::vec3(0); }
  TopPlane Transformed(const ShapeFrame& frame) const;
};

// Positive inside rock. Carry support through the same fold as the field.
struct FillFold {
  TopPlane top;
  float Add(float rock, float field, float blend, const TopPlane& next, glm::vec3 p);
  void Cut(float rock, float cut, float blend) {
    if (cut < rock + blend) top = {};
  }
};

struct CompiledPrimitive {
  PrimitiveKind kind;
  CombineOp op;
  float smooth;
  glm::mat3 toPrim;  // shape frame -> primitive frame (inverse rotation)
  glm::vec3 pos, size;
  float rounding;
  struct Cut {
    glm::vec3 sides; // zero for unculled single-plane chamfers
    uint16_t begin, end;
  };
  std::vector<glm::vec4> bevelPlanes;
  std::vector<Cut> cuts;
  TopPlane top{};
  glm::vec3 stretch{1},half{0};
  float distanceScale=1.f;
  bool stretched=false;
  std::shared_ptr<const SolidMesh> mesh;
  static constexpr size_t groupSize=8;
  float groupReach=0; // optional sphere union bound stored at group heads
};
std::vector<CompiledPrimitive> CompilePrimitives(const std::vector<Primitive>& prims);
// Outside its bounds a shape's field is nowhere below scale * (distance to them) - slack.
struct FieldFloor { float scale = 1, slack = 0; };
FieldFloor FloorOf(const std::vector<CompiledPrimitive>& prims);
// Convert a signed offset from the original primitive metric after resizing.
float PrimitiveSculptGain(const CompiledPrimitive& c,glm::vec3 point,glm::vec3 ratio,float delta);
// The combined primitives at a point in the shape's frame (1e9 when empty).
float EvalPrimitives(const std::vector<CompiledPrimitive>& prims, const glm::vec3& local);
// The shape's own field at a world point, with its floor cut when it has one
// (no blending with the cave). For tests, picking and finding openings.
float EvalShape(const ShapeFrame& frame, const std::vector<CompiledPrimitive>& prims, bool floorCut, const glm::vec3& world);

// World bounds of what the shape can carve or fill: its union primitives
// (subtract and intersect only take away), grown by their smooth radii.
Aabb ShapeBounds(const ShapeFrame& frame, const std::vector<Primitive>& prims);

// A hash of everything the shape's field depends on.
uint64_t ShapeKey(const Shape& s, const ShapeFrame& frame);

// Ready-made shapes, in their own frame (pos/attach set by the caller).
enum class ShapePreset { Skylight, Alcove, Room, Shaft, Pillar, Boulder, Arch, Empty, Box, Sphere, Cylinder, Capsule, Cone, Ellipsoid, Torus, Path, Landmass, SurfacePath };
std::vector<Primitive> PathSegments(const Shape& shape);
Shape MakeShapePreset(ShapePreset preset);
const char* ShapePresetName(ShapePreset preset);

}  // namespace cave::carver
