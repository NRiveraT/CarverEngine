#pragma once
// The cave as a signed distance field of OPEN SPACE: negative inside the cave,
// positive in rock. Built ("compiled") once per regeneration from the layout,
// then evaluated many times from worker threads (Eval is const and thread-safe).
//
// Chamber: in the chamber frame, e = signed 2D distance to the footprint
// outline (negative inside) and h = height above the floor. The wall profile is
// a 2D shape in (e, h): a vertical wall up to domeStart, then a quarter ellipse
// reaching `height` at the outline's deepest point. Every wall point gets the
// same profile; a circle gives the exact hemisphere. Floor rule: max(F, -h).
//
// Passage: centripetal Catmull-Rom path with rotation-minimising frames; an
// elliptical cross-section (half-width, height) cut at half in the local frame.
//
// Elements are joined with a polynomial smooth-min (Inigo Quilez). Optional
// FastNoiseLite fBm, reduced near floors.
//
// Free shapes (carver/Shapes.h), in their own frame: carve shapes with the
// floor cut join the union above (their floor is their frame's y = 0); the
// others are smooth-unioned in after the floor cut, so they may cut floors.
// Then the air above the exterior terrain, but only within
// Exterior::meshRadius of each opening (a carve shape that reaches above the
// ground), so the outside surface is generated just around the openings. The
// sphere that limits it is not a real surface: BuildChunk drops its triangles
// (OnExteriorCutoff). Without openings there is no exterior term at all.
// Old buried worlds apply fills last. Ordered layouts combine free brushes
// in authored order. Legacy shape-only scenes pin their background on opt-in.

#include <carver/Aabb.h>
#include <engine/scene/SunCover.h>
#include <carver/Layout.h>
#include <carver/Shapes.h>
#include <carver/Terrain.h>
#include <carver/PassageSection.h>
#include <carver/Profile.h>

#include <FastNoiseLite.h>

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace cave::carver {

class TerrainGrid;

struct SdfElement {
  uint32_t id = 0;
  Aabb bounds;    // geometric bounds of the element's surface
  Aabb inflated;  // bounds + blend + noise + margin: outside it, the element can't change the field
  float cullMargin = 0.0f;  // how much the field may overestimate inside `inflated` (see ProfileField::Spread)
  // Shapes and exterior patches: a hash of everything the element's field
  // depends on (CaveMesher rebuilds its region when it changes). 0 for
  // chambers and passages, which CaveMesher keys itself.
  uint64_t key = 0;
};
// Element id of an opening's exterior patch (the shape itself uses its id).
constexpr uint32_t kExteriorIdBit = 0x80000000u;
// Centre of an exterior patch: where the shape comes out, snapped to a 4 m
// grid, so the patch (and its chunks) stays put while it moves a little.
glm::vec3 ExteriorPatchCenter(const glm::vec3& exit);

// Signed distance to a closed polygon (Inigo Quilez, sdPolygon); negative inside.
float SdPolygon(const std::vector<glm::vec2>& poly, const glm::vec2& p);
// Closed centripetal Catmull-Rom outline through the points, as a polyline.
std::vector<glm::vec2> SampleClosedCurve(const std::vector<glm::vec2>& points, int samplesPerSpan);

// The 2D signed distance to a footprint outline, sampled on a grid (cell =
// half a voxel) and read back bilinearly: one lookup instead of a loop over
// every outline segment. Covers the footprint plus the element's inflation,
// i.e. everywhere the chamber is ever evaluated.
struct DistanceGrid2D {
  glm::vec2 origin{0.0f};
  float cell = 1.0f;
  int nx = 0, ny = 0;
  std::vector<float> values;
  // Position along the outline (0..1) of the closest outline point, stored as
  // the angle 2*pi*s (cos, sin) so interpolation is right where s wraps.
  std::vector<float> cosS, sinS;
  float maxDepth = 0.0f;  // deepest interior point (inradius)
  float perimeter = 0.0f;

  bool Contains(const glm::vec2& p) const;
  float Sample(const glm::vec2& p) const;   // bilinear; caller checks Contains
  float SampleS(const glm::vec2& p) const;  // outline position 0..1
};

// Closed outline helpers (polyline from SampleClosedCurve).
float OutlineLength(const std::vector<glm::vec2>& outline);
// Deepest point inside the outline (the inradius), searched coarse to fine:
// a 16 x 16 sample, then two finer 5 x 5 passes around the best. Cheap enough
// to call per frame; the SDF takes its value from the distance grid instead
// (the reference), and the two agree to a few centimetres.
float FootprintInradius(const std::vector<glm::vec2>& outline);
// Outline position 0..1 (by arc length) of the closest outline point.
float OutlineParam(const std::vector<glm::vec2>& outline, const glm::vec2& p);
// Point and outward normal at outline position s.
void OutlineAt(const std::vector<glm::vec2>& outline, float s, glm::vec2& point, glm::vec2& outward);

// A chamber's outline as a polyline: the sampled curve, or 128 points on the circle.
std::vector<glm::vec2> ChamberOutline(const Chamber& c);

// Grids reused across rebuilds while their footprint is unchanged. Owned by
// the caller (CaveMesher), so dragging one chamber only rebuilds its grid.
struct SdfCache {
  std::string landKey;
  std::shared_ptr<const TerrainField> land;
  std::unordered_map<uint64_t, std::shared_ptr<const DistanceGrid2D>> grids;
  std::unordered_map<size_t, std::shared_ptr<const ProfileField>> profileFields;
  std::unordered_map<size_t, std::shared_ptr<const PassageSectionField>> sectionFields;
  std::string terrainKey;  // the terrain is rebuilt when this changes
  std::shared_ptr<const TerrainGrid> terrain;
};

class CaveSdf {
public:
  explicit CaveSdf(const Layout& layout, SdfCache* cache = nullptr);

  float Eval(const glm::vec3& p) const;
  // First surface along the ray (rd normalised), seen from the open side:
  // starting in rock, the ray passes through it into the cave first (rock
  // faces are not drawn). False if nothing within maxT.
  bool Raycast(const glm::vec3& ro, const glm::vec3& rd, float maxT, float& tHit, const SculptDraft* draft = nullptr) const;
  bool HasSculpt() const { return !sculpt_.Empty(); }
  const std::vector<Aabb>& SculptBoxes() const { return sculpt_.Boxes(); }
  const std::vector<Aabb>& FineSculptBoxes() const { return sculpt_.FineBoxes(); }
  bool SculptOverlaps(const Aabb& box) const { return sculpt_.Overlaps(box); }
  void SculptDirty(const CaveSdf* previous,std::vector<Aabb>& dirty,float pad) const {
    sculpt_.Dirty(previous?&previous->sculpt_:nullptr,dirty,pad);
  }
  bool SculptFrame(uint32_t id,ShapeFrame& frame) const;
  float EvalDraft(glm::vec3 p,const SculptDraft* draft,uint32_t* owner = nullptr) const;
  // Read the chosen operand before its neighbours affect the brush filter.
  float SculptValue(glm::vec3 local,const SculptDraft& draft) const;
  // The chamber, passage or shape whose own shape (before the union and the
  // floor cut) reaches deepest around p, or a fill shape whose surface is
  // there; 0 if none is near. For picking. fills = false: only the elements
  // that carve (which one made this open space).
  uint32_t ElementAt(const glm::vec3& p, bool fills = true, const SculptDraft* draft = nullptr) const;
  // Central differences; points from rock towards open space is -Gradient.
  glm::vec3 Gradient(const glm::vec3& p, float step) const;

  const std::vector<SdfElement>& Elements() const { return elements_; }
  Aabb Bounds() const;  // union of inflated element bounds
  // Extra brick-culling margin needed in this region: the largest cullMargin
  // of the elements overlapping it.
  float ExtraCullMargin(const Aabb& region) const;
  void ExpandSmoothDirty(std::vector<Aabb>& dirty) const;

  // For the editor: a chamber's profile setup as built (inradius, dome start).
  struct ChamberInfo {
    float inradius = 0.0f, domeStart = 0.0f, perimeter = 0.0f;
  };
  bool FindChamber(uint32_t id, ChamberInfo& info) const;

  // Small immutable snapshot for lighting. The compiled centerline is a
  // proposal only. The final geometry still determines which sites fit.
  struct PassageSite {
    static constexpr unsigned limit=48;
    glm::vec3 p;
    float yaw,metres;
    unsigned route;
  };
  std::vector<PassageSite> PassageSites() const;

  // Conservative enclosure test. A possible connection still needs PCSS.
  bool SealedRock(const Aabb& bounds) const;
  bool SealedAir(glm::vec3 p) const;
  const SunCover& Cover() const { return cover_; }
  bool EmptyWorld() const { return emptyWorld_; }
  bool HasShells() const { return hybrid_; }
  bool StandaloneSolids() const { return standalone_; }
  bool HasLandmass() const { return land_ && land_->HasLandmass(); }
  // Compiled terrain forms can also consist solely of solid paths.
  const TerrainField* Land() const { return land_.get(); }
  const std::string& TerrainMaterial(glm::vec3 p) const;
  bool ExteriorAir(const glm::vec3& p) const;

  // The exterior terrain (null when there are no carve shapes).
  const TerrainGrid* Terrain() const { return terrain_.get(); }
  // A shape as compiled: its frame, and where it comes out above the
  // ground (opens = false: it stays under it).
  struct ShapeInfo {
    ShapeFrame frame;
    bool opens = false;
    glm::vec3 exit{0.0f};         // centroid of its open part above the ground, dropped to the ground
    glm::vec3 patchCenter{0.0f};
  };
  bool FindShape(uint32_t id, ShapeInfo& info) const;
  // True on the sphere that limits an exterior patch, above the ground:
  // the artificial part of the surface, which BuildChunk drops.
  bool OnExteriorCutoff(const glm::vec3& p, float tolerance) const;

private:
  SculptStack sculpt_;
  SunCover cover_{};
  void BuildSunCover(float thickness);
  std::vector<Aabb> sunRegions_;
  struct CompiledChamber {
    RockShell shell;
    float outerTop = 0, bulge = 0;
    uint32_t id = 0;
    glm::vec3 pos, up, x, z;
    float circleRadius = 0;           // > 0: circle footprint
    std::vector<glm::vec2> outline;   // otherwise: sampled closed outline
    std::shared_ptr<const DistanceGrid2D> grid;  // cached distance to the outline
    float profileWidth = 0;           // deepest point of the footprint (inradius)
    float height = 0, domeStart = 0, perimeter = 0;
    ChamberProfiles profiles;         // wall paths (exact default profile when there are none)
    std::shared_ptr<const ProfileField> field;  // with wall paths: distance to the blended profile
    size_t element = 0;
  };
  struct PathSample {
    glm::vec3 p, t, n, b;  // position, tangent, up, side
    float halfWidth, height;
    float dist;            // metres along the passage
  };
  // Path segments bucketed in a uniform 3D grid: a cell lists every segment
  // within `reach` of it, so the closest segment is always among them for
  // points where the passage matters.
  struct CompiledPassage {
    RockShell shell;
    float bulge = 0;
    std::vector<PathSample> samples;
    glm::vec3 gridOrigin{0.0f};
    glm::ivec3 gridSize{0};
    float gridCell = 2.0f;
    float reach = 0.0f;
    float farBound = 0.0f;  // lower bound of the field beyond reach
    std::vector<uint32_t> cellStart;  // per cell: [cellStart[i], cellStart[i+1]) into cellSegments
    std::vector<uint32_t> cellSegments;
    std::shared_ptr<const PassageSectionField> sections;  // wall paths, where they act
    size_t element = 0;
  };

  struct SmoothStroke {
    struct Dab { glm::vec3 center,axis; glm::mat3 toLocal; };
    static constexpr size_t group=8;
    ShapeFrame frame;
    uint32_t id=0;
    size_t element=0;
    float strength=1,reach=0;
    std::vector<Aabb> boxes;
    std::vector<Dab> dabs;
    std::vector<uint32_t> samples;
  };
  std::vector<SmoothStroke> smooth_;
  size_t smoothDabs_=0;
  void CompileSmooth(const Layout& layout,const Shape& shape);
  glm::vec3 SmoothPoint(glm::vec3 p) const;

  friend struct SculptRead;
  float SculptGain(uint32_t id,const ShapeFrame& frame,glm::vec3 p,const glm::mat3& a,float delta) const;
  struct CompiledShape {
    uint32_t id = 0;
    ShapeMode mode = ShapeMode::Carve;
    bool floorCut = false;
    bool joinsRoom = false;
    float blend = 0.5f;
    ShapeFrame frame;
    std::vector<CompiledPrimitive> prims;
    TopPlane top;
    bool opens = false;
    glm::vec3 exit{0.0f}, patchCenter{0.0f};
    size_t element = 0, airElement = 0;
  };

  float EvalChamber(const CompiledChamber& c, const glm::vec3& p, float& hFloor, float* envelope = nullptr) const;
  float EvalPassage(const CompiledPassage& c, const glm::vec3& p, float& hFloor, float* envelope = nullptr) const;

  bool emptyWorld_ = false;
  bool hybrid_ = false;
  bool standalone_ = false;
  bool orderedShapes_ = false;
  float Evaluate(const glm::vec3& p, uint32_t* owner, SculptRead edits) const;
  float ApplyBrushes(const glm::vec3& p, float rock, bool includeCuts, uint32_t* owner, SculptRead edits) const;
  float StandaloneField(const glm::vec3& p, bool includeCuts, uint32_t* owner, SculptRead edits) const;
  std::shared_ptr<const TerrainField> land_;
  float ShellAir(const glm::vec3& p, uint32_t* owner, bool includeFills, SculptRead edits) const;
  CarverParams params_;
  std::vector<SdfElement> elements_;
  std::vector<CompiledChamber> chambers_;
  std::vector<CompiledPassage> passages_;
  std::vector<CompiledShape> shapes_;
  std::shared_ptr<const TerrainGrid> terrain_;
  float exteriorRadius_ = 0.0f;
  FastNoiseLite noise_;
};

}  // namespace cave::carver
