#include "NewLevel.h"
#include "Layout.h"
#include "LevelFiles.h"
#include <engine/Paths.h>
#include <engine/scene/Scene.h>

#include <filesystem>

namespace cave::carver {
namespace {
// Light of a clear day from behind the left shoulder of somebody who looks along -Z, as in the test yard (tools/template_level.py).
void DayLight(RenderSettings& r)
{
  r.sun.azimuthDeg = -38;
  r.sun.elevationDeg = 40;
  r.sun.sunColor.rgb = {1, .93f, .82f};
  r.sun.sunIntensity = 2.4f;
  r.sun.skyTop.rgb = {.15f, .32f, .62f};
  r.sun.skyHorizon.rgb = {.64f, .75f, .87f};
  r.sun.ground.rgb = {.42f, .46f, .5f};
  r.ambient = .8f;
  r.exposure = .62f;
  r.skyAmbientFloor = .4f;
  // Seen at once, without waiting for baked light.
  r.lightingMode = LightingMode::Approximate;
  r.hybridLighting = r.autoBakeProbes = r.autoReflections = false;
}

void EmptyLevel(Scene& scene, Layout& layout)
{
  scene = {};
  layout = NewWorld();
  DayLight(scene.render);
  SurfaceMaterial grid;
  grid.name = "Grid floor";
  grid.assetId = "yard-grid-floor";
  grid.baseColor.rgb = {.3f, .31f, .32f};
  grid.baseMap = "yard/grid.png";
  grid.tilesPerMeter = .5f;  // the picture has 2 x 2 fields
  grid.roughness = .85f;
  scene.materials.entries.push_back(grid);
  Object floor;
  floor.id = scene.NewId();
  floor.name = "Floor";
  floor.order = 1;
  floor.transform.position = {0, -1.5f, 0};
  floor.transform.scale = {40, 3, 40};  // thick enough to cut a pool or a cellar into it
  floor.material = grid.name;
  scene.objects.push_back(floor);
  scene.playerStart = {0, .02f, 11};
}
}  // namespace

std::string TemplateLevel() { return (ProjectRoot() / "levels" / "Template").string(); }

std::string MakeNewLevel(NewLevel kind, const std::string& player, Scene& scene, Layout& layout, const std::string& yard)
{
  std::string wrong;
  if (kind == NewLevel::Yard && !LevelFiles{yard + ".scene.json", yard + ".carver.json"}.Load(scene, layout, wrong)) {
    wrong = "The test yard is missing, this level begins empty. " + wrong;
    kind = NewLevel::Empty;
  }
  if (kind == NewLevel::Empty) EmptyLevel(scene, layout);
  scene.playerActor = player;
  return wrong;
}
}  // namespace cave::carver
