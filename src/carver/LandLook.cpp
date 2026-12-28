#include "LandLook.h"
#include "Mountain.h"
#include "LandmassResize.h"
#include "Shapes.h"
#include <engine/scene/Scene.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace cave::carver {
namespace {

// Everything of a land that a look gives it.
struct Dress {
  RockSet set;
  float edges = 0, join = 0, base = 0, noise = 0, frequency = .12f;
  bool exact = true, fine = false;
  MountainRelief relief;
  std::string top;
  PlantCover plants;
  bool operator==(const Dress&) const = default;
};

Dress DressOf(const Shape& land)
{
  const auto& t = land.terrain;
  return {t.set, land.blend, t.join, t.skirt, t.noise, t.frequency, land.exact, t.refine, t.relief, t.material, t.plants};
}

// Blocks and a ridge need rock samples of a quarter metre. A coarser level gets them on this land only.
constexpr float kFineVoxel = .25f;

Dress DressFor(const LandLook& look, float depth, float voxel)
{
  if (look.outline.empty()) {
    static const auto plain = DressOf(MakeShapePreset(ShapePreset::Landmass));
    return plain;
  }
  Dress d;
  d.edges = look.edges;
  d.join = look.join;
  if (look.pattern != RockPattern::None) {
    // Large round blocks with a soft foot: a block is a little more than half as high as the rock and never finer than
    // ten rock samples. Its depth, the edges and the join are shares of that size.
    d.set.pattern = look.pattern;
    d.set.size = std::clamp(.58f * depth, 10 * std::min(voxel, kFineVoxel), 20.f);
    d.set.depth = std::clamp(.45f * d.set.size, .1f, 6.f);
    d.set.tilt = look.tilt;
    d.edges = .07f * d.set.size;
    d.join = .38f * d.set.size;
  }
  d.base = look.base;
  d.noise = look.noise;
  d.frequency = look.frequency;
  d.fine = (look.pattern != RockPattern::None || look.relief.enabled) && voxel > kFineVoxel + .01f;
  d.relief = look.relief;
  d.top = look.top;
  d.plants = look.plants;
  return d;
}

std::vector<glm::vec2> Outline(std::initializer_list<glm::vec2> points, float by)
{
  std::vector<glm::vec2> out;
  for (const auto p : points) out.push_back(p * by);
  return out;
}

std::vector<LandLook> Looks()
{
  PlantCover meadow;
  meadow.preset = "Meadow";
  meadow.height = 1.9f;
  meadow.dry = .1f;
  meadow.steepest = 42;
  meadow.seed = 7;
  PlantCover none;
  none.preset = "None";

  LandLook cliff;
  cliff.name = "Grassy cliff";
  cliff.help = "Broken rock with a meadow on top";
  cliff.outline = Outline({{-6, -4}, {-1, -5}, {5.5f, -4}, {6.5f, .5f}, {4, 3.6f}, {-1.5f, 4.6f}, {-6, 3.4f}}, 1.6f);
  cliff.rise = 7.5f;
  cliff.below = 1;
  cliff.pattern = RockPattern::Blocks;
  cliff.tilt = 8;
  cliff.base = .9f;
  cliff.noise = .1f;
  cliff.frequency = .35f;
  cliff.top = kMeadowRock;
  cliff.plants = meadow;

  LandLook bare = cliff;
  bare.name = "Bare rock";
  bare.help = "Broken rock without plants";
  bare.top = kLandRock;
  bare.plants = none;

  LandLook hill;
  hill.name = "Green hill";
  hill.help = "A rounded hill under a meadow";
  hill.outline = Outline({{8.7f, 0}, {7.8f, 3.9f}, {4.1f, 7}, {0, 7.6f}, {-4.2f, 7.2f}, {-7.5f, 4.4f}, {-8.4f, 0}, {-7.3f, -4.4f},
                          {-4.1f, -7.6f}, {0, -8.4f}, {4.6f, -6.8f}, {7.2f, -4.2f}}, 1.5f);
  hill.rise = -.6f;  // its rim lies in the ground
  hill.below = 5.6f;
  hill.join = 1.5f;
  hill.relief.enabled = true;
  hill.relief.height = 6.4f;
  hill.relief.scale = 14;
  hill.relief.azimuth = 35;
  hill.relief.ridge = 1;
  hill.relief.fracture = .35f;
  hill.relief.erosion = .4f;
  hill.relief.strata = 0;
  hill.relief.seed = 4;
  hill.top = kMeadowRock;
  hill.plants = meadow;

  LandLook peak;
  peak.name = "Rocky peak";
  peak.help = "A steep ridge of layered rock";
  peak.outline = Outline({{-17, -9}, {-6, -15}, {9, -14}, {17, -3}, {13, 11}, {-2, 15}, {-15, 8}}, 1);
  peak.rise = .4f;
  peak.below = 3.6f;
  peak.edges = .65f;
  peak.join = 1;
  peak.base = .6f;
  peak.relief.enabled = true;
  peak.relief.height = 16.5f;
  peak.relief.scale = 8;
  peak.relief.azimuth = 9;
  peak.relief.ridge = .63f;
  peak.relief.fracture = .64f;
  peak.relief.erosion = .62f;
  peak.relief.strata = .95f;
  peak.relief.seed = 68;
  peak.top = kLandRock;
  peak.plants = none;

  LandLook ground;
  ground.name = "Flat ground";
  ground.help = "Level meadow to build on";
  ground.outline = Outline({{-30, -30}, {30, -30}, {30, 30}, {-30, 30}}, 1);
  ground.rise = .25f;
  ground.below = 2.75f;
  ground.edges = kNewEdges;
  ground.top = kMeadowRock;
  ground.plants = meadow;

  LandLook plain;
  plain.name = "Default";
  plain.help = "Plain land with the level material and plants";
  return {plain, cliff, bare, hill, peak, ground};
}

// Use the builder's own source footprint and shared relief budget before
// changing either document. File-backed mountains spend no procedural
// samples, and opening their files here could interrupt a solve in progress.
std::string CheckLandBuild(const Layout& level,const Shape& land,const Shape& next)
{
  auto trial=NewWorld();
  trial.params=level.params;
  trial.nextId=level.nextId;
  for (const auto& other:level.shapes) {
    const auto& r=other.terrain.relief;
    if (!next.terrain.relief.enabled || &other==&land || !other.Active() || other.terrain.kind!=TerrainKind::Landmass ||
        !r.enabled || !r.land.empty()) continue;
    trial.shapes.push_back(other);
  }
  auto& candidate=trial.shapes.emplace_back(next);
  if (!candidate.id) candidate.id=trial.NewId();
  candidate.layer.enabled=true;
  candidate.layer.strength=1;
  try { (void)TerrainField(trial); }
  catch (const std::invalid_argument& e) { return e.what(); }
  catch (const std::length_error& e) { return e.what(); }
  return {};
}

void ApplyLook(Shape& land, const LandLook& look, float voxel)
{
  auto& t = land.terrain;
  auto d = DressFor(look, t.depth, voxel);
  t.set = d.set;
  land.blend = d.edges;
  land.exact = d.exact;
  t.join = d.join;
  t.skirt = d.base;
  t.noise = d.noise;
  t.frequency = d.frequency;
  t.refine = d.fine;
  t.relief = std::move(d.relief);
  t.material = std::move(d.top);
  t.plants = d.plants;
}

} // namespace

const std::vector<LandLook>& LandLooks()
{
  static const std::vector<LandLook> looks = Looks();
  return looks;
}

bool CanUseLandLook(const Shape& s)
{
  // A legacy file-backed mountain can have a land file without an embedded plan.
  return s.terrain.kind==TerrainKind::Landmass && s.terrain.relief.plan.empty() && s.terrain.relief.land.empty();
}

int LookOf(const Shape& s,float voxel)
{
  if (!CanUseLandLook(s)) return -1;
  const auto current=DressOf(s);
  const auto& looks=LandLooks();
  for (size_t i=0;i<looks.size();++i)
    if (current==DressFor(looks[i],s.terrain.depth,voxel)) return int(i);
  return -1;
}

const char* LandLookName(const Shape& s,float voxel)
{
  const int i=LookOf(s,voxel);
  return i<0 ? "Custom" : LandLooks()[size_t(i)].name;
}

Shape MakeLand(const LandLook& look,glm::vec3 ground,float voxel)
{
  auto s=MakeShapePreset(ShapePreset::Landmass);
  s.pos=ground;
  if (look.outline.empty()) return s;
  s.pathPoints.clear();
  for (const auto p:look.outline) s.pathPoints.push_back({p.x,0,p.y});
  const auto center=MeasureLandmass(s).center;
  for (auto& p:s.pathPoints) p-=center; // exact placement uses the top center
  s.pos.y+=look.rise;
  s.terrain.depth=look.rise+look.below;
  ApplyLook(s,look,voxel);
  return s;
}

std::string SetLandLook(Scene& scene,const Layout& layout,Shape& land,const LandLook& look)
{
  if (!land.Editable()) return "This layer is hidden or locked.";
  if (land.attach.kind!=AttachKind::None || !land.closedPath || land.pathPoints.size()<3 ||
      !CanUseLandLook(land)) return "Choose a Landmass with a drawn outline.";
  const float voxel=layout.params.voxelSize;
  if (!std::isfinite(voxel) || voxel<=0) return "Invalid terrain spacing.";
  Shape next=land;
  ApplyLook(next,look,voxel);
  // The new noise may put the lowest point below the existing base.
  if (auto error=ResizeLandmass(next,MeasureLandmass(next).size)) return error;
  if (auto error=CheckLandBuild(layout,land,next); !error.empty()) return error;
  if (!look.outline.empty()) AddLandSurface(scene,next.terrain.material);
  land=std::move(next);
  return {};
}

} // namespace cave::carver
