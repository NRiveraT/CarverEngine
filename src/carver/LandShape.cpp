#include "LandShape.h"
#include "LandmassResize.h"
#include "Mountain.h"
#include "Terrain.h"

#include <cmath>
#include <stdexcept>

namespace cave::carver {

const std::vector<LandChoice>& LandChoices()
{
  static const std::vector<LandChoice> all = [] {
    std::vector<LandChoice> list{{"Drawn outline", "Land inside the outline you draw. Edges, a rock set and a ridge shape it"}};
    for (const auto& p : land::Presets()) list.push_back({p.name, p.help, &p});
    return list;
  }();
  return all;
}

int ChoiceOf(const Shape& land)
{
  if (ShapeOf(land.terrain) == LandShape::Drawn) return 0;
  static const std::vector<land::LandPlan> ready = [] {
    std::vector<land::LandPlan> plans;
    for (const auto& p : land::Presets()) plans.push_back(land::LandPlan::Read(p.text));
    return plans;
  }();
  land::LandPlan mine;
  try { mine = land::LandPlan::Read(land.terrain.relief.plan); }
  catch (const std::invalid_argument&) { return -1; }
  // Its values may have been changed. The lines make it this land.
  for (size_t i = 0; i < ready.size(); ++i)
    if (mine.size == ready[i].size && mine.lines == ready[i].lines) return int(i) + 1;
  return -1;
}

namespace {
// What keeps the terrain of a level from building this land: the one builder of terrain says it, here for the land
// alone. An empty text when nothing does. Its heights are left out, they are made later.
std::string Unbuildable(const Layout& level, const Shape& land)
{
  auto alone = NewWorld();
  alone.params = level.params;
  auto& s = alone.shapes.emplace_back(land);
  s.layer.enabled = true;
  s.sculpt = {};
  s.terrain.relief.enabled = false;
  try { (void)TerrainField(alone); }
  catch (const std::invalid_argument& e) { return e.what(); }
  return {};
}
} // namespace

std::string SetLandShape(Scene& scene, Layout& layout, Shape& land, const LandChoice& choice, std::string& news)
{
  news.clear();
  if (!land.Editable()) return "This layer is hidden or locked.";
  if (land.terrain.kind != TerrainKind::Landmass || land.attach.kind != AttachKind::None) return "Select a free Landmass.";
  if (const int now = ChoiceOf(land); now >= 0 && LandChoices()[size_t(now)].solved == choice.solved) return {};
  if (!choice.solved) {
    land.terrain.relief = {};  // the outline stays, and everything else
    return {};
  }
  // As ResizeLandmass says it: such a land has no footprint to stand a mountain on.
  if (!(std::abs(RotationFromEulerDeg(land.rotationDeg)[1].y) > TerrainField::minPlanDeterminant))
    return "The footprint is edge-on to the ground.";
  const Shape mountain = MakeMountain(*choice.solved, land.pos);
  Shape next = land;
  const auto middle = MeasureLandmass(land).center;
  next.pathPoints = mountain.pathPoints;
  for (auto& p : next.pathPoints) p += middle;
  next.closedPath = true;
  next.terrain.overrides.clear();  // edges of the points that are gone
  auto& relief = next.terrain.relief;
  relief = mountain.terrain.relief;
  if (ShapeOf(land.terrain) == LandShape::Solved) relief.land = land.terrain.relief.land;
  // The heights are made in the land's own frame, as if the mountain had been placed here and turned afterwards.
  next.terrain.domainLocked = true;
  next.terrain.domainOrigin = {land.pos.x, land.pos.z};
  next.terrain.domainRotation = glm::vec3(0);
  next.terrain.domainScale = glm::vec3(1);
  if (auto reason = Unbuildable(layout, next); !reason.empty()) return reason;
  news = DressLevel(scene, layout, *choice.solved, &land);
  land = std::move(next);
  return {};
}

} // namespace cave::carver
