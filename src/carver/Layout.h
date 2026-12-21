#pragma once
// Carver's layout document: chambers, passages and generation parameters.
// Plain described structs: JSON and the inspector come from reflection.

#include <engine/reflect/Reflect.h>
#include <engine/scene/Bevel.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace cave::carver {

// The reflection-based JSON functions live in namespace cave; argument-
// dependent lookup only searches a type's own namespace, so bring them here.
using cave::from_json;
using cave::to_json;

// A wall profile placed on a chamber's footprint. The profile is a curve in
// the wall's vertical plane: (height above the floor, inward offset from the
// footprint outline). Offset > 0 leans in, < 0 bulges out or overhangs. Above
// its last point the wall turns into the dome. Profiles are functions of
// height (one offset per height).
//
// One wall path is the profile of the whole chamber. With several, each owns
// the wall around it, and neighbours blend smoothly where they meet (halfway
// between them, over `blend` metres of outline).
struct WallPath {
  uint32_t id = 0;
  float s = 0.0f;                   // position along the footprint outline, 0..1
  std::vector<glm::vec2> profile;   // (height, inward offset), ascending height
  float height = 0.0f;              // local ceiling; 0 = the chamber's height
  float blend = 4.0f;               // width of the transition where this profile meets a neighbour, metres
};
BOOST_DESCRIBE_STRUCT(WallPath, (), (id, s, profile, height, blend))

enum class RockMode { Buried, Exposed };
BOOST_DESCRIBE_ENUM(RockMode, Buried, Exposed)

struct RockShell {
  RockMode mode = RockMode::Buried;
  float wall = 3, ceiling = 6, floor = 4;
  float variation = 0.5f, blend = 1;
  bool Exposed() const { return mode == RockMode::Exposed; }
  float Reach() const { return Exposed() ? glm::max(glm::max(wall, floor), ceiling) + variation + blend : 0; }
};
BOOST_DESCRIBE_STRUCT(RockShell, (), (mode, wall, ceiling, floor, variation, blend))

struct Chamber {
  uint32_t id = 0;
  std::string name = "Chamber";
  glm::vec3 pos{0.0f};         // centre of the floor
  glm::vec3 up{0.0f, 1.0f, 0.0f};
  float yawDeg = 0.0f;         // rotation of the footprint about `up`
  float radius = 8.0f;         // circle footprint radius; also the dome's reference size
  float height = 8.0f;         // floor to top of the dome
  // Walls rise straight up to the dome start, then the dome curves. Auto: just
  // above the highest passage opening into this chamber.
  bool autoDomeStart = true;
  float domeStart = 0.0f;      // used when autoDomeStart is off
  // Closed outline in the floor plane (local x, z), metres. Empty = circle.
  std::vector<glm::vec2> footprint;
  std::vector<WallPath> wallPaths;
  RockShell shell;
};
BOOST_DESCRIBE_STRUCT(Chamber, (), (id, name, pos, up, yawDeg, radius, height, autoDomeStart, domeStart, footprint, wallPaths, shell))

struct PassagePoint {
  glm::vec3 pos{0.0f};  // on the passage floor (the centreline of the cut capsule)
  float width = 3.0f;
  float height = 3.0f;
};
BOOST_DESCRIBE_STRUCT(PassagePoint, (), (pos, width, height))

// Where a passage end connects: a chamber's wall (s = position along its
// footprint outline 0..1, height = above its floor) or another passage
// (s = distance in metres along it, height = above its floor). The end's
// geometry (mouth, level lead-in, a point inside for blending) is generated
// from this, so it follows the chamber or passage it is attached to.
enum class AttachKind { None, Chamber, Passage };
BOOST_DESCRIBE_ENUM(AttachKind, None, Chamber, Passage)

struct Attach {
  AttachKind kind = AttachKind::None;
  uint32_t id = 0;
  float s = 0.0f;
  float height = 0.0f;
};
BOOST_DESCRIBE_STRUCT(Attach, (), (kind, id, s, height))

// A local reshaping of a passage's cross-section at a distance along it: a
// profile across one side (left wall, right wall or ceiling) giving how far
// the surface moves inward (> 0) or outward (< 0: bulge, niche, overhang).
// `across` runs 0..1: floor edge to shoulder for the walls, right shoulder to
// left shoulder for the ceiling. The effect fades back to the normal
// cross-section over `falloff` metres either side; overlapping wall paths
// blend into each other.
enum class PassageSide { Left, Right, Ceiling };
BOOST_DESCRIBE_ENUM(PassageSide, Left, Right, Ceiling)

struct PassageWallPath {
  uint32_t id = 0;
  float dist = 0.0f;               // metres along the passage
  PassageSide side = PassageSide::Left;
  std::vector<glm::vec2> profile;  // (across 0..1, inward offset m)
  float falloff = 2.0f;            // metres either side
};
BOOST_DESCRIBE_STRUCT(PassageWallPath, (), (id, dist, side, profile, falloff))

struct Passage {
  uint32_t id = 0;
  std::string name = "Passage";
  uint32_t from = 0, to = 0;  // chamber ids (kept in step with the attaches; 0 for a passage attach)
  Attach fromAttach, toAttach;
  // Control points between the two generated ends (or the whole path when
  // the passage has no attaches).
  std::vector<PassagePoint> points;
  float width = 3.0f, height = 3.0f;  // at the ends when there are no control points
  std::vector<PassageWallPath> wallPaths;
  RockShell shell;
};
BOOST_DESCRIBE_STRUCT(Passage, (), (id, name, from, to, fromAttach, toAttach, points, width, height, wallPaths, shell))

enum class MesherKind { SurfaceNets, DualContouring };
BOOST_DESCRIBE_ENUM(MesherKind, SurfaceNets, DualContouring)

// meshoptimizer's triangle-shape regularisation during simplification.
enum class Regularize { Off, Light, Full };
BOOST_DESCRIBE_ENUM(Regularize, Off, Light, Full)

struct CarverParams {
  float voxelSize = 0.25f;
  float blend = 0.5f;          // smooth-union radius between elements, metres
  float floorFillet = 0.4f;    // rounds the floor/wall crease (cove), metres; 0 = sharp
  float domeClearance = 0.5f;  // auto dome start: this far above the highest passage opening
  float noiseAmp = 0.0f;       // metres
  float noiseFreq = 0.12f;     // per metre
  int noiseOctaves = 3;
  float floorNoise = 0.1f;     // fraction of noiseAmp kept on floors
  int seed = 1234;
  MesherKind mesher = MesherKind::SurfaceNets;
  bool simplify = true;
  float simplifyError = 0.5f;  // in voxels
  Regularize simplifyRegularize = Regularize::Full;  // spike: 1.6% slivers vs 25% with Light, ~2.7x the triangles
};
BOOST_DESCRIBE_STRUCT(CarverParams, (), (voxelSize, blend, floorFillet, domeClearance, noiseAmp, noiseFreq, noiseOctaves, floorNoise, seed, mesher, simplify, simplifyError, simplifyRegularize))

// The rock mass above and around the cave, which shapes can open through. Its top
// is a terrain that hugs the cave: at least rockThickness above every chamber
// and passage, falling away at slopeDeg around them (down to baseHeight when
// useBaseHeight). Free shapes don't raise it. It is only generated near
// openings (meshRadius around where each shape comes out), enough to look
// right from inside.
struct Exterior {
  float rockThickness = 6.0f;  // metres of rock above the cave's highest points
  float slopeDeg = 40.0f;      // how steeply the ground falls away from the cave
  bool useBaseHeight = false;  // flat ground below the mound
  float baseHeight = 0.0f;
  float noiseAmp = 1.5f;       // terrain bumps, added on top (cover never drops below rockThickness)
  float noiseFreq = 0.03f;     // per metre
  float meshRadius = 25.0f;    // outside surface generated this far around each opening
};
BOOST_DESCRIBE_STRUCT(Exterior, (), (rockThickness, slopeDeg, useBaseHeight, baseHeight, noiseAmp, noiseFreq, meshRadius))

// Free shapes: carve open space (or fill rock) anywhere, built from simple
// primitives combined in list order. Openings to the outside are carve shapes
// that reach above the ground; nothing else is special about them.
enum class ShapeMode { Carve, Fill };
BOOST_DESCRIBE_ENUM(ShapeMode, Carve, Fill)

// Sizes per kind (all metres, in the primitive's own frame, y = its axis):
//   Sphere    size.x = radius
//   Box       size = half extents; rounding = edge radius
//   Capsule   size.x = radius, size.y = half length of the axis segment (caps beyond it)
//   Cylinder  size.x = radius, size.y = half height; rounding = edge radius
//   Cone      size.x = radius at the bottom, size.z = radius at the top, size.y = half height
//   Ellipsoid size = radii
//   Torus     size.x = ring radius (in the xz plane), size.y = tube radius
enum class PrimitiveKind { Sphere, Box, Capsule, Cylinder, Cone, Ellipsoid, Torus };
BOOST_DESCRIBE_ENUM(PrimitiveKind, Sphere, Box, Capsule, Cylinder, Cone, Ellipsoid, Torus)

// How a primitive combines with the primitives before it in the list.
enum class CombineOp { Union, Subtract, Intersect };
BOOST_DESCRIBE_ENUM(CombineOp, Union, Subtract, Intersect)

struct Primitive {
  PrimitiveKind kind = PrimitiveKind::Sphere;
  CombineOp op = CombineOp::Union;
  float smooth = 0.3f;              // blend radius with what comes before, metres; 0 = sharp
  glm::vec3 pos{0.0f};              // in the shape's frame
  glm::vec3 rotationDeg{0.0f};      // pitch (x), yaw (y), roll (z), applied yaw * pitch * roll
  glm::vec3 size{1.0f};             // see PrimitiveKind
  float rounding = 0.0f;
  Bevels bevels;
  // Local deformation of radial profiles. Older files omit this field.
  glm::vec3 stretch{1.f};
};
BOOST_DESCRIBE_STRUCT(Primitive, (), (kind, op, smooth, pos, rotationDeg, size, rounding, bevels, stretch))

enum class TerrainKind { None, Landmass, SurfacePath };
BOOST_DESCRIBE_ENUM(TerrainKind, None, Landmass, SurfacePath)
enum class Grading { Both, Cut, Fill };
BOOST_DESCRIBE_ENUM(Grading, Both, Cut, Fill)

struct TrailProfile {
  float width = 4, left = 2, right = 2, bankDeg = 0;
};
BOOST_DESCRIBE_STRUCT(TrailProfile, (), (width, left, right, bankDeg))
struct TrailOverride {
  bool enabled = false;
  TrailProfile profile;
  float corner = 0, rim = 0; // metres at point, and along outgoing landmass edge
  int cornerSegments = 1, rimSegments = 1;
};
BOOST_DESCRIBE_STRUCT(TrailOverride, (), (enabled, profile, corner, rim, cornerSegments, rimSegments))

// Both tools share Shape's stable ID, local control points and edit history.
// A landmass uses a simple closed boundary. Positive skirt extends the base.
struct TerrainSettings {
  TerrainKind kind = TerrainKind::None;
  float depth = 6, skirt = 0, noise = 0, frequency = .12f;
  Grading grading = Grading::Both;
  float reach = 4;  // metres above and below the banked tread
  bool relative = false;
  bool solidPath = false;  // finite tread instead of grading existing terrain
  TrailProfile profile;
  std::vector<TrailOverride> overrides;
  std::string material;
};
BOOST_DESCRIBE_STRUCT(TerrainSettings, (), (kind, depth, skirt, noise, frequency, grading, reach, relative, solidPath, profile, overrides, material))

struct Shape {
  uint32_t id = 0;
  std::string name = "Shape";
  ShapeMode mode = ShapeMode::Carve;
  // Carve only. On: the shape is cut at its frame's y = 0 (the floor rule:
  // a sphere at the origin is a hemisphere) and joins the chambers and
  // passages before their floor cut, so floors meet with the same cove.
  // Off: it cuts through floors too (shafts, openings, holes in the floor).
  bool floorCut = true;
  float blend = 0.5f;  // how smoothly it joins the cave, metres
  // Optional: sits on a chamber's or passage's surface and follows it
  // (as a passage end does; aroundDeg for passages, 90 = ceiling). The frame
  // there: y = the surface normal, into the rock (alignToNormal: skylights,
  // shafts), or y = the chamber's / passage's up and z into the rock
  // (alcoves, niches: their floor stays level). pos and rotationDeg are then
  // relative to that frame.
  Attach attach;
  float aroundDeg = 90.0f;
  bool alignToNormal = true;
  glm::vec3 pos{0.0f};
  glm::vec3 rotationDeg{0.0f};
  std::vector<Primitive> primitives;
  std::vector<glm::vec3> pathPoints;
  float pathRadius = 1.6f;
  bool closedPath = false;
  TerrainSettings terrain;
  bool IsTerrain() const { return terrain.kind != TerrainKind::None; }
  // An attached floor joins the host's shared floor and fillet pass.
  bool JoinsRoom() const { return mode == ShapeMode::Carve && floorCut && attach.kind != AttachKind::None; }
  bool OrderedBrush() const { return !IsTerrain() && !JoinsRoom(); }
};
BOOST_DESCRIBE_STRUCT(Shape, (), (id, name, mode, floorCut, blend, attach, aroundDeg, alignToNormal, pos, rotationDeg, primitives, pathPoints, pathRadius, closedPath, terrain))

// Legacy is a compatibility policy for existing cave, fill-first and
// landmass scenes. New editor levels explicitly opt into Empty.
enum class Background { Legacy, Empty, Rock };
BOOST_DESCRIBE_ENUM(Background, Legacy, Empty, Rock)

struct Layout {
  int version = 3;  // In-memory legacy data. Version 4 saves an explicit background.
  Background background=Background::Legacy;
  // Absent in older files. Preserve their evaluation rule until an explicit edit.
  bool orderedShapes = false;
  bool standaloneBase = false;  // pin the inferred Legacy shape-only background
  void EnableShapeOrder();
  std::vector<Chamber> chambers;
  std::vector<Passage> passages;
  std::vector<Shape> shapes;
  Exterior exterior;
  CarverParams params;
  uint32_t nextId = 1;

  uint32_t NewId() { return nextId++; }
  Chamber* FindChamber(uint32_t id);
  const Chamber* FindChamber(uint32_t id) const;
  const Passage* FindPassage(uint32_t id) const;
  Shape* FindShape(uint32_t id);
  const Shape* FindShape(uint32_t id) const;
};
BOOST_DESCRIBE_STRUCT(Layout, (), (version, chambers, passages, shapes, exterior, params, nextId, background, orderedShapes, standaloneBase))

inline Layout NewWorld()
{
  Layout layout;
  layout.version=4;
  layout.background=Background::Empty;
  layout.orderedShapes=true;
  return layout;
}

// Orthonormal basis for a chamber: x, z span the floor plane (rotated by
// yawDeg about up), y = up. Footprint points are (x, z) coordinates in it.
void ChamberBasis(const glm::vec3& up, float yawDeg, glm::vec3& x, glm::vec3& z);
inline void ChamberBasis(const Chamber& c, glm::vec3& x, glm::vec3& z) { ChamberBasis(c.up, c.yawDeg, x, z); }

glm::vec3 FootprintToWorld(const Chamber& c, const glm::vec2& local);
glm::vec2 WorldToFootprint(const Chamber& c, const glm::vec3& world);  // projected onto the floor plane

// The dome start in effect: the manual value, or (auto) the top of the highest
// passage opening into the chamber (end point height above the floor + the
// passage's height there) plus the clearance; below the chamber's height.
float EffectiveDomeStart(const Layout& layout, const Chamber& c);

// Replaces a circle footprint with n points on the same circle.
void FootprintToPoints(Chamber& c, int n);

// A passage between two chambers, attached at the wall points facing each
// other, on the floor, with no control points (straight). Route it with
// RoutePassage (carver/Route.h).
Passage MakePassage(Layout& layout, const Chamber& a, const Chamber& b);

// Two chambers 36 m apart joined by a passage (the spike layout).
Layout MakeSpikeLayout();

bool LoadLayout(const std::string& path, Layout& out, std::string* error = nullptr);
bool SaveLayout(const std::string& path, const Layout& layout, std::string* error = nullptr);

}  // namespace cave::carver
