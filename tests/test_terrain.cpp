#include <doctest/doctest.h>
#include <carver/CaveMesh.h>
#include <carver/Checks.h>
#include <carver/PrimitiveResize.h>
#include <carver/WorldLighting.h>
#include <engine/gpu/Renderer.h>
#include <engine/physics/Physics.h>
#include <engine/gpu/ClusterLod.h>
#include <carver/WorldLighting.h>
#include <cstdlib>
#include <carver/LightTiles.h>
#include <engine/scene/BakeFile.h>
#include "../shaders/tile_depth.hlsli"
#include <chrono>
#include <algorithm>
#include <bit>
#include <limits>
#include <map>
#include <set>
#include <cstring>

using namespace cave;
using namespace cave::carver;

namespace {
Layout Ground()
{
  Layout l;
  l.params.voxelSize = .5f;
  auto land = MakeShapePreset(ShapePreset::Landmass);
  land.id = l.NewId();
  land.terrain.depth = 10;
  land.terrain.material = "rock";
  l.shapes.push_back(land);
  return l;
}

Shape& Trail(Layout& l, float y)
{
  Shape path = MakeShapePreset(ShapePreset::SurfacePath);
  path.id = l.NewId();
  path.pos.y = y;
  path.terrain.material = "dirt";
  l.shapes.push_back(path);
  return l.shapes.back();
}

uint64_t Signature(const ChunkMesh& chunk)
{
  uint64_t hash = 1469598103934665603ull;
  auto add = [&](uint32_t bits) { hash = (hash ^ bits) * 1099511628211ull; };
  for (const auto& v : chunk.mesh.vertices)
    for (auto vec : {v.position, v.normal})
      for (int i = 0; i < 3; ++i) add(std::bit_cast<uint32_t>(vec[i]));
  for (auto i : chunk.mesh.indices) add(i);
  for (const auto& run : chunk.terrainSlots) {
    add(run.first);
    add(run.count);
    for (auto ch : run.slot) add(ch);
  }
  return hash;
}

auto Snapshot(const ChunkMap& chunks)
{
  std::map<std::array<int, 3>, uint64_t> result;
  for (auto& [k, m] : chunks) result[{k.x, k.y, k.z}] = Signature(m);
  return result;
}
} // namespace

TEST_CASE("Standalone Carver box flips from a room to a pickable outdoor solid and back")
{
  Layout l;
  auto box = MakeShapePreset(ShapePreset::Box);
  box.id = l.NewId();
  l.shapes.push_back(box);
  CaveMesher m;
  m.Update(l);
  REQUIRE(m.Error().empty());
  const auto room = Snapshot(m.Chunks());
  REQUIRE_FALSE(room.empty());
  CHECK(m.LastSdf()->Eval({0, 0, 0}) < 0);
  CHECK(m.LastSdf()->Eval({3, 0, 0}) > 0);
  l.shapes[0].mode = ShapeMode::Fill;
  m.Update(l);
  REQUIRE(m.Error().empty());
  REQUIRE(m.FullBuild());
  REQUIRE_FALSE(m.Chunks().empty());
  const auto sdf = m.LastSdf();
  CHECK(sdf->StandaloneSolids());
  CHECK_FALSE(sdf->Terrain());
  CHECK_FALSE(sdf->HasShells());
  CHECK(sdf->Eval({0, 0, 0}) > 0);
  CHECK_FALSE(sdf->ExteriorAir({0, 0, 0}));
  CHECK(sdf->ExteriorAir({3, 0, 0}));
  CHECK_FALSE(sdf->SealedRock(sdf->Bounds()));
  CHECK_FALSE(sdf->SealedAir({3, 0, 0}));
  CHECK(sdf->ElementAt({1.5f, 0, 0}) == box.id);
  for (float x : {1.75f, 2.501f, 137.f}) {
    const float d = sdf->Eval({x, 0, 0});
    CHECK(d < 0);
    CHECK(-d <= x - 1.5f + .001f);
    float t = 0;
    REQUIRE(sdf->Raycast({x, 0, 0}, {-1, 0, 0}, 200, t));
    CHECK(std::abs(x - t - 1.5f) < .02f);
  }
  for (const auto& [key, chunk] : m.Chunks()) {
    CHECK(Signature(chunk) == Signature(BuildChunk(*sdf, l.params, key, nullptr, false, false)));
    for (const auto& v : chunk.mesh.vertices) REQUIRE(glm::dot(v.normal, v.position) > 0);
  }
  CheckInput input;
  input.layout = l;
  input.sdf = sdf;
  input.playerStart = {10, 0, 0};
  CHECK(RunChecks(input).issues.empty());
  SkyVisibilitySettings settings;
  settings.cell = .5f;
  settings.rays = 4;
  settings.maxCells = 4096;
  SkyVisibilityStats stats;
  SkyUpdate update;
  REQUIRE(BakeSkyVisibility(*sdf, {0, 1, 0}, settings, nullptr, &stats, &update));
  CHECK(stats.traced > 0);
  CHECK(stats.cells <= settings.maxCells);
  bool sun = false, shade = false;
  for (const auto& sample : update.next->samples) {
    sun |= sample.sun > .99f;
    shade |= sample.sky >= 0 && sample.sun == 0 && sample.rays.Valid();
  }
  CHECK(sun);
  CHECK(shade);
  l.shapes[0].mode = ShapeMode::Carve;
  m.Update(l);
  CHECK(m.FullBuild());
  CHECK(Snapshot(m.Chunks()) == room);
}

TEST_CASE("Standalone fills and bores respect order and ignore empty placeholders")
{
  Layout l;
  auto empty = MakeShapePreset(ShapePreset::Empty);
  empty.id = l.NewId();
  auto block = MakeShapePreset(ShapePreset::Box);
  block.mode = ShapeMode::Fill;
  block.id = l.NewId();
  block.primitives[0].size = {4, 2, 4};
  auto bore = MakeShapePreset(ShapePreset::Cylinder);
  bore.id = l.NewId();
  bore.primitives[0].pos.y = 0;
  bore.primitives[0].size.x = 1;
  l.shapes = {empty, block, bore};
  CaveMesher m;
  m.Update(l);
  REQUIRE(m.LastSdf()->StandaloneSolids());
  CHECK(m.LastSdf()->Eval({0, 0, 0}) < 0);
  CHECK(m.LastSdf()->Eval({2, 0, 0}) > 0);
  CHECK_FALSE(m.LastSdf()->ExteriorAir({0, 0, 0}));
  CHECK(m.LastSdf()->ElementAt({1, 0, 0}) == bore.id);
  float t = 0;
  CHECK_FALSE(m.LastSdf()->Raycast({0, 20, 0}, {0, -1, 0}, 40, t));
  auto plug = block;
  plug.id = l.NewId();
  plug.primitives[0].size = {2, .5f, 2};
  l.shapes.push_back(plug);
  m.Update(l);
  CHECK(m.LastSdf()->Eval({0, 0, 0}) > 0);
  std::swap(l.shapes[2], l.shapes[3]);
  m.Update(l);
  CHECK(m.LastSdf()->Eval({0, 0, 0}) < 0);
  const auto cut = Snapshot(m.Chunks());
  m.Clear();
  m.Update(l);
  CHECK(Snapshot(m.Chunks()) == cut);

  // A carve-first cave with a fill pillar retains its enclosing rock.
  block.mode = ShapeMode::Carve;
  bore.mode = ShapeMode::Fill;
  l.shapes = {block, bore};
  m.Update(l);
  REQUIRE(m.FullBuild());
  CHECK_FALSE(m.LastSdf()->StandaloneSolids());
  CHECK(m.LastSdf()->Eval({0, 0, 0}) > 0);
  CHECK(m.LastSdf()->Eval({2, 0, 0}) < 0);
  CHECK(m.LastSdf()->Eval({20, 0, 0}) > 0);
}

TEST_CASE("Surface Path drop in empty space builds a closed, lit and cuttable tread")
{
  Layout l;
  auto path = SurfacePathAt({0, 0, 0}, nullptr, false, l.params.voxelSize);
  REQUIRE(path.terrain.solidPath);
  path.id = l.NewId();
  path.terrain.material = "trail";
  l.shapes.push_back(path);
  CaveMesher m;
  m.Update(l);
  REQUIRE(m.Error().empty());
  REQUIRE_FALSE(m.Chunks().empty());
  const auto sdf = m.LastSdf();
  REQUIRE(sdf->StandaloneSolids());
  CHECK_FALSE(sdf->HasLandmass());
  CHECK_FALSE(sdf->Terrain());
  CHECK(sdf->Eval({0, -.5f, 0}) > 0);
  CHECK(sdf->Eval({0, .5f, 0}) < 0);
  CHECK(sdf->Eval({0, -1.2f, 0}) < 0);
  CHECK(sdf->Eval({2.5f, -.5f, 0}) > 0);
  CHECK(sdf->Eval({3.5f, -.5f, 0}) < 0);
  CHECK(sdf->Eval({0, -.5f, 9}) < 0);
  CHECK(sdf->TerrainMaterial({.1f, 0, .1f}) == "trail");
  CHECK(sdf->ElementAt({0, 0, 0}) == path.id);
  float t = 0;
  REQUIRE(sdf->Raycast({0, 200, 0}, {0, -1, 0}, 300, t));
  CHECK(std::abs(t - 200) < .02f);
  REQUIRE(sdf->Raycast({0, -30, 0}, {0, 1, 0}, 40, t));
  CHECK(std::abs(t - 29) < .02f);
  bool material = false;
  for (const auto& [key, chunk] : m.Chunks()) {
    for (const auto& run : chunk.terrainSlots) material |= run.slot == "trail";
    CHECK(Signature(chunk) == Signature(BuildChunk(*sdf, l.params, key, nullptr, false, false)));
  }
  CHECK(material);

  auto hole = MakeShapePreset(ShapePreset::Cylinder);
  hole.id = l.NewId();
  hole.pos.y = -2;
  hole.primitives[0].size.x = .7f;
  l.shapes.push_back(hole);
  m.Update(l);
  CHECK(m.LastSdf()->Eval({0, -.5f, 0}) < 0);
  CHECK(m.LastSdf()->Eval({1.5f, -.5f, 0}) > 0);
  CHECK_FALSE(m.LastSdf()->Raycast({0, 30, 0}, {0, -1, 0}, 60, t));
  l.shapes[0].pos.x = 32;
  l.shapes[0].pathPoints.back().y = 2;
  l.shapes[0].terrain.profile.bankDeg = 10;
  m.Update(l);
  REQUIRE(m.Error().empty());
  CHECK_FALSE(m.FullBuild());
  CHECK(m.LastSdf()->Eval({1.5f, -.5f, 0}) < 0);
  CHECK(m.LastSdf()->Eval({32, 1.5f, 5}) > 0);
  CHECK(m.LastSdf()->Eval({31, 0, 0}) > 0);
  CHECK(m.LastSdf()->Eval({33, 0, 0}) < 0);
  const auto edited = Snapshot(m.Chunks());
  m.Clear();
  m.Update(json(l).get<Layout>());
  CHECK(Snapshot(m.Chunks()) == edited);
}

TEST_CASE("Surface Path drop chooses a visible grade or solid once and preserves saved terrain")
{
  auto l = Ground();
  CaveSdf ground(l);
  auto path = SurfacePathAt({0, 0, 0}, ground.Land(), true, l.params.voxelSize);
  REQUIRE_FALSE(path.terrain.solidPath);
  path.id = l.NewId();
  l.shapes.push_back(path);
  CHECK(CaveSdf(l).Eval({0, .3f, 0}) > 0);
  auto saved = json(l);
  saved["shapes"][1]["terrain"].erase("solidPath");
  const auto legacy = saved.get<Layout>();
  CHECK_FALSE(legacy.shapes.back().terrain.solidPath);
  CaveMesher m;
  m.Update(l);
  const auto grade = Snapshot(m.Chunks());
  m.Clear();
  m.Update(legacy);
  CHECK(Snapshot(m.Chunks()) == grade);
  l.shapes[0].pos.x = 40;
  CHECK(CaveSdf(l).Eval({0, .3f, 0}) < 0);
  auto unsupported = SurfacePathAt({40, 0, 0}, ground.Land(), true, l.params.voxelSize);
  CHECK(unsupported.terrain.solidPath);

  l.shapes.clear();
  auto box = MakeShapePreset(ShapePreset::Box);
  box.id = l.NewId();
  box.mode = ShapeMode::Fill;
  l.shapes.push_back(box);
  auto onBox = SurfacePathAt({0, 1.5f, 0}, nullptr, true, l.params.voxelSize);
  onBox.id = l.NewId();
  REQUIRE(onBox.terrain.solidPath);
  l.shapes.push_back(onBox);
  CaveSdf raised(l);
  CHECK(raised.Eval({0, 0, 0}) > 0);
  CHECK(raised.Eval({0, 2, 0}) > 0);
  CHECK(raised.Eval({0, 2, 4}) > 0);
  CHECK(raised.ElementAt({0, onBox.pos.y, 0}) == onBox.id);
}

TEST_CASE("A solid tread in a chamber leaves the enclosing rock and legacy cave intact")
{
  Layout l;
  l.params.voxelSize = .5f;
  Chamber chamber;
  chamber.id = l.NewId();
  l.chambers.push_back(chamber);
  CaveMesher m;
  m.Update(l);
  const auto before = Snapshot(m.Chunks());
  REQUIRE_FALSE(before.empty());
  auto path = SurfacePathAt({0, 0, 0}, nullptr, true, l.params.voxelSize);
  path.id = l.NewId();
  l.shapes.push_back(path);
  m.Update(l);
  const auto sdf = m.LastSdf();
  CHECK_FALSE(sdf->StandaloneSolids());
  CHECK_FALSE(sdf->HasShells());
  CHECK(sdf->SealedRock(sdf->Bounds()));
  CHECK(sdf->Eval({0, .5f, 0}) > 0);
  CHECK(sdf->Eval({0, 2, 0}) < 0);
  CHECK(sdf->Eval({20, 2, 0}) > 0);
  auto shaft = MakeShapePreset(ShapePreset::Cylinder);
  shaft.id = l.NewId();
  shaft.pos.x = 5;
  l.shapes.push_back(shaft);  // also generates the procedural ground
  l.shapes[0].terrain.material = "basalt";
  for (auto mode : {RockMode::Buried, RockMode::Exposed}) {
    l.chambers[0].shell.mode = mode;
    CaveSdf cave(l);
    CHECK(cave.Eval({0, .5f, 0}) > 0);
    CHECK(cave.Eval({0, 2.f, 0}) < 0);
    CHECK(cave.ElementAt({0, 1, 0}) == path.id);
    CHECK(cave.TerrainMaterial({0, 1, 0}) == "basalt");
  }
  l.chambers[0].shell.mode = RockMode::Buried;
  l.shapes.clear();
  m.Update(l);
  CHECK(Snapshot(m.Chunks()) == before);
}

TEST_CASE("Solid Surface Path separates close spiral turns and supports long picking rays")
{
  Layout l;
  auto path = SurfacePathAt({}, nullptr, false, l.params.voxelSize);
  path.id = l.NewId();
  path.pathPoints.clear();
  // The upper turn is 40 cm farther out and its underside clears the
  // lower top by 50 cm, inside the span broad-phase margin.
  for (int i = 0; i <= 24; ++i) {
    const float turn = i / 12.f;
    const float r = 6.f + .4f * turn;
    const float angle = glm::radians(360.f * turn);
    path.pathPoints.push_back({r * std::cos(angle), 1.5f * turn, r * std::sin(angle)});
  }
  l.shapes.push_back(path);
  CaveSdf spiral(l);
  for (int i = 1; i < 12; ++i) {
    auto lower = path.pathPoints[i], upper = path.pathPoints[i + 12];
    CHECK(spiral.Eval({upper.x, lower.y - .1f, upper.z}) > 0);
    CHECK(spiral.Eval({lower.x, lower.y + .25f, lower.z}) < 0);
    CHECK(spiral.Eval({lower.x, upper.y - .9f, lower.z}) > 0);
  }
  l.shapes[0].pathPoints = {{0, 0, 0}, {0, 0, 250}};
  auto block = MakeShapePreset(ShapePreset::Box);
  block.mode = ShapeMode::Fill;
  block.id = l.NewId();
  block.pos = {3.9f, 0, 210};
  l.shapes.push_back(block);
  CaveSdf longPath(l);
  float t = 0;
  REQUIRE(longPath.Raycast({3.9f, -.2f, 0}, {0, 0, 1}, 240, t));
  CHECK(std::abs(t - 208.5f) < .02f);
}

TEST_CASE("Solid Surface Path keeps one tread along a ramp and moves the physics surface")
{
  Layout l;
  auto path = SurfacePathAt({}, nullptr, false, l.params.voxelSize);
  path.id = l.NewId();
  path.pathPoints = {{0, -3, -5}, {0, 0, 0}, {0, 3, 5}};
  l.shapes.push_back(path);
  CaveMesher m;
  Physics physics;
  REQUIRE(physics.Init());
  for (float x : {0.f, 24.f}) {
    l.shapes[0].pos.x = x;
    m.Update(l);
    REQUIRE(m.Error().empty());
    std::vector<StaticMesh> meshes;
    for (const auto& [key, chunk] : m.Chunks()) {
      auto& mesh = meshes.emplace_back();
      for (const auto& v : chunk.mesh.vertices) mesh.positions.push_back(v.position);
      mesh.indices = chunk.CollisionIndices();
    }
    physics.SetStaticMeshes(meshes);
    RayHit hit;
    for (int i = -8; i <= 8; ++i) {
      const float z = i * .5f, y = z * .6f;
      const glm::vec3 p(x + .1f, y, z);
      const auto sdf = m.LastSdf();
      CHECK(sdf->Eval(p + glm::vec3(0, .2f, 0)) < 0);
      CHECK(sdf->Eval(p - glm::vec3(0, .5f, 0)) > 0);
      CHECK(sdf->Eval(p - glm::vec3(0, 1.2f, 0)) < 0);
      REQUIRE(physics.Raycast({p.x, 10, z}, {0, -1, 0}, 20, hit, true));
      CHECK(std::abs(hit.position.y - y) < .15f);
    }
    if (x > 0) CHECK_FALSE(physics.Raycast({.1f, 10, 0}, {0, -1, 0}, 20, hit, true));
  }
  physics.Shutdown();
}

TEST_CASE("34A landmass stands alone and accepts top heights, taper and either winding")
{
  auto l = Ground();
  auto& shape = l.shapes.front();
  CaveSdf sdf(l);
  REQUIRE(sdf.Land());
  CHECK(sdf.Eval({0, -2, 0}) > 0);
  CHECK(sdf.ExteriorAir({0, .2f, 0}));
  CHECK(sdf.ExteriorAir({0, -11, 0}));
  CHECK(sdf.ElementAt({0, .1f, 0}) == shape.id);
  CHECK_FALSE(sdf.SealedAir({0, 1, 0}));
  float t = 0;
  REQUIRE(sdf.Raycast({0, 4, 0}, {0, -1, 0}, 10, t));
  CHECK(t == doctest::Approx(4).epsilon(.005));
  std::reverse(shape.pathPoints.begin(), shape.pathPoints.end());
  shape.terrain.skirt = -4;
  shape.pathPoints.front().y = 2;
  CaveSdf tapered(l);
  CHECK(tapered.Eval({-9, 1, 9}) > 0);
  CHECK(tapered.Eval({-9, -7, 9}) < 0);
  CHECK(tapered.Eval({9, 1, -9}) < 0);
  CHECK(json(json(l).get<Layout>()) == json(l));
}

TEST_CASE("34A trail shoulders, cut, fill, bank and vertical limits")
{
  auto l = Ground();
  auto& path = Trail(l, 1);
  path.terrain.profile = {4, 0, 2, 0};
  CaveSdf both(l);
  CHECK(both.Eval({0, .5f, 0}) > 0);
  CHECK(both.Eval({0, 1.25f, 0}) < 0);
  CHECK(both.Eval({3, .15f, 0}) < 0);
  CHECK(both.Eval({-3, .15f, 0}) > 0);
  CHECK(both.ElementAt({0, 1.1f, 0}) == path.id);
  CHECK(both.TerrainMaterial({0, 1, 0}) == "dirt");
  CHECK(both.TerrainMaterial({6, 0, 0}) == "rock");
  CHECK(both.Eval({0, -6, 0}) == CaveSdf(Ground()).Eval({0, -6, 0}));
  path.terrain.grading = Grading::Cut;
  CHECK(CaveSdf(l).Eval({0, .5f, 0}) < 0);
  path.pos.y = -1;
  CHECK(CaveSdf(l).Eval({0, -.5f, 0}) < 0);
  path.terrain.grading = Grading::Fill;
  CHECK(CaveSdf(l).Eval({0, -.5f, 0}) > 0);
  path.terrain.grading = Grading::Both;
  path.pos.y = 0;
  path.terrain.overrides.resize(3);
  path.terrain.overrides[1] = {true, {6, 1, 1, 20}};
  CaveSdf bank(l);
  CHECK(bank.Eval({-1, .15f, 0}) > 0);
  CHECK(bank.Eval({1, -.15f, 0}) < 0);
  CHECK(bank.Eval({-2.75f, .1f, 0}) > 0);
  CHECK(json(json(l).get<Layout>()) == json(l));
}

TEST_CASE("34A chambers and passages survive grading and explicit cuts reach daylight")
{
  auto l = Ground();
  auto& path = Trail(l, 1);
  path.terrain.reach = 9;
  Chamber room;
  room.id = l.NewId();
  room.pos = {0, -5, 0};
  room.radius = 2;
  room.height = 2.5f;
  l.chambers.push_back(room);
  Passage tunnel;
  tunnel.id = l.NewId();
  tunnel.points = {{{0, -5, 0}, 2, 2}, {{12, -5, 0}, 2, 2}};
  l.passages.push_back(tunnel);
  CaveSdf sdf(l);
  CHECK(sdf.Eval({0, -4, 0}) < 0);
  CHECK(sdf.Eval({7, -4, 0}) < 0);
  CHECK(sdf.Eval({10, -4, 0}) < 0);
  CHECK(sdf.Eval({0, -1, 0}) > 0);
  CHECK(sdf.Eval({0, .5f, 0}) > 0);
  auto shaft = MakeShapePreset(ShapePreset::Cylinder);
  shaft.id = l.NewId();
  shaft.pos = {0, -4, 0};
  shaft.primitives[0].size = {1, 5, 0};
  l.shapes.push_back(shaft);
  CaveSdf opened(l);
  CHECK(opened.Eval({0, 0, 0}) < 0);
  CaveSdf::ShapeInfo info;
  REQUIRE(opened.FindShape(shaft.id, info));
  CHECK(info.opens);
}

TEST_CASE("34A order of grading operations is stable and lower switchbacks are protected")
{
  auto l = Ground();
  Trail(l, -1);
  Trail(l, .5f);
  CHECK(CaveSdf(l).Eval({0, 0, 0}) > 0);
  std::swap(l.shapes[1], l.shapes[2]);
  CHECK(CaveSdf(l).Eval({0, 0, 0}) < 0);
  auto& upper = Trail(l, 5);
  upper.terrain.reach = 2;
  CHECK(CaveSdf(l).Eval({0, 0, 0}) < 0);
  CHECK(CaveSdf(l).Eval({0, 4.75f, 0}) < 0);
  upper.pos.y = -5;
  CHECK(CaveSdf(l).Eval({0, -4.75f, 0}) > 0);
  upper.pos = {40, 0, 0};
  CHECK(CaveSdf(l).Eval({40, -.5f, 0}) < 0);
}

TEST_CASE("34A incremental edits, material runs and brick boundaries match a clean build")
{
  auto l = Ground();
  Trail(l, 1).terrain.relative = true;
  l.shapes.push_back(l.shapes.front());
  l.shapes.back().id = l.NewId();
  l.shapes.back().pos.x = 64;
  CaveMesher m;
  m.Update(l);
  REQUIRE(m.Error().empty());
  REQUIRE_FALSE(m.Chunks().empty());
  const auto fullCount = m.Changed().size();
  bool dirt = false;
  for (auto& [key, chunk] : m.Chunks()) {
    for (const auto& r : chunk.terrainSlots) dirt |= r.slot == "dirt";
    CHECK(Signature(chunk) == Signature(BuildChunk(*m.LastSdf(), l.params, key, nullptr, false, false)));
    CHECK(PaintRuns(chunk.mesh, PaintField{}, chunk.terrainSlots).size() == chunk.terrainSlots.size());
  }
  CHECK(dirt);
  l.shapes[1].pathPoints[1].x += 2;
  m.Update(l);
  CHECK_FALSE(m.FullBuild());
  CHECK(m.Changed().size() < fullCount);
  l.shapes[0].pos.y = 2;
  m.Update(l);
  REQUIRE(m.Error().empty());
  CHECK(m.LastSdf()->Eval({2, 2.75f, 0}) > 0);
  const auto incremental = Snapshot(m.Chunks());
  m.Clear();
  m.Update(l);
  CHECK(Snapshot(m.Chunks()) == incremental);
  l.shapes.clear();
  m.Update(l);
  CHECK(m.FullBuild());
  CHECK(m.Chunks().empty());
}

TEST_CASE("34A invalid edits and chunk overflows preserve the last good build")
{
  auto l = Ground();
  CaveMesher m;
  m.Update(l);
  const auto before = Snapshot(m.Chunks());
  const auto sdf = m.LastSdf();
  REQUIRE_FALSE(before.empty());
  for (int i = 0; i < 5; ++i) {
    auto bad = l;
    auto& points = bad.shapes[0].pathPoints;
    if (i == 0) std::swap(points[0], points[1]);
    if (i == 1) points[0] = points[1];
    if (i == 2) points[0].x = std::numeric_limits<float>::quiet_NaN();
    if (i == 3) points.resize(129);
    if (i == 4) bad.params.voxelSize = .01f;
    m.Update(bad);
    CHECK_FALSE(m.Error().empty());
    CHECK(m.LastSdf() == sdf);
    CHECK(m.Changed().empty());
    CHECK(Snapshot(m.Chunks()) == before);
  }
  l.shapes[0].pos.y = 2;
  m.Update(l);
  CHECK(m.Error().empty());
  CHECK(Snapshot(m.Chunks()) != before);
}

TEST_CASE("34A v2 compound and capsule paths round trip with identical legacy geometry")
{
  Layout l;
  l.params.voxelSize = .5f;
  Chamber room;
  room.id = l.NewId();
  room.shell.mode = RockMode::Exposed;
  l.chambers.push_back(room);
  for (auto preset : {ShapePreset::Arch, ShapePreset::Path}) {
    auto s = MakeShapePreset(preset);
    s.id = l.NewId();
    l.shapes.push_back(s);
  }
  json old = l;
  old["version"] = 2;
  for (auto& s : old["shapes"]) s.erase("terrain");
  const auto loaded = old.get<Layout>();
  REQUIRE(loaded.shapes.size() == 2);
  CHECK(json(loaded.shapes[0].primitives) == old["shapes"][0]["primitives"]);
  CHECK_FALSE(loaded.shapes[1].IsTerrain());
  CHECK_FALSE(PathSegments(loaded.shapes[1]).empty());
  CaveMesher m;
  m.Update(loaded);
  auto legacy = Snapshot(m.Chunks());
  REQUIRE_FALSE(legacy.empty());
  m.Clear();
  m.Update(l);
  CHECK(Snapshot(m.Chunks()) == legacy);
}

TEST_CASE("34A rotated primitive faces anchor their opposite side and respect Alt")
{
  const auto outer = RotationFromEulerDeg({10, 32, 14});
  for (auto kind : {PrimitiveKind::Box, PrimitiveKind::Sphere, PrimitiveKind::Cylinder, PrimitiveKind::Capsule,
                    PrimitiveKind::Ellipsoid, PrimitiveKind::Cone, PrimitiveKind::Torus}) {
    Primitive p;
    p.kind = kind;
    p.size = {2, 1, .5f};
    p.smooth = 0;
    p.pos = {2, 3, 4};
    p.rotationDeg = {23, 47, 51};
    for (int axis = 0; axis < 3; ++axis)
      for (float sign : {-1.f, 1.f}) {
        CAPTURE(int(kind));
        CAPTURE(axis);
        CAPTURE(sign);
        auto before = PrimitiveExtent(p);
        auto normal = RotationFromEulerDeg(p.rotationDeg)[axis] * sign;
        auto moved = DragPrimitiveFace(p, axis, sign, .6f, false);
        auto after = PrimitiveExtent(moved);
        CHECK(glm::distance(outer * (p.pos - normal * before[axis]), outer * (moved.pos - normal * after[axis])) < 1e-5f);
        CHECK(after[axis] == doctest::Approx(before[axis] + .3f));
        auto mirror = DragPrimitiveFace(p, axis, sign, .6f, true);
        CHECK(mirror.pos == p.pos);
        CHECK(PrimitiveExtent(mirror)[axis] == doctest::Approx(before[axis] + .6f));
        for(int j=0;j<3;++j) if(j!=axis) {
          CHECK(after[j] == doctest::Approx(before[j]));
          CHECK(PrimitiveExtent(mirror)[j] == doctest::Approx(before[j]));
        }

        // Check the actual field in the rotated frame. At mid-height
        // a tapered cone has its mean radius. A torus reaches its top
        // above the ring centre, away from the hole.
        const ShapeFrame frame{{-4,1,7},outer};
        const auto local=PrimitiveFrame(moved);
        const auto compiled=CompilePrimitives({moved});
        glm::vec3 surface(0);
        surface[axis]=sign*after[axis];
        if(kind==PrimitiveKind::Cone && axis!=1) surface[axis]*=.625f;
        if(kind==PrimitiveKind::Torus && axis==1) surface.x=p.size.x;
        const auto point=local.ToWorld(surface);
        CHECK(std::abs(EvalPrimitives(compiled,point))<1e-5f);
        CHECK(EvalPrimitives(compiled,point-.02f*normal)<0);
        CHECK(EvalPrimitives(compiled,point+.02f*normal)>0);
        const auto bounds=ShapeBounds(frame,{moved});
        const auto rotation=outer*local.rot;
        const auto h=glm::abs(rotation[0])*after.x + glm::abs(rotation[1])*after.y + glm::abs(rotation[2])*after.z;
        CHECK(glm::distance(bounds.min,frame.ToWorld(moved.pos)-h)<1e-5f);
        CHECK(glm::distance(bounds.max,frame.ToWorld(moved.pos)+h)<1e-5f);
        auto tiny = DragPrimitiveFace(p, axis, sign, -500, false);
        CHECK(PrimitiveExtent(tiny)[axis] >= .05f-1e-6f);
        CHECK(glm::distance(p.pos-normal*before[axis],tiny.pos-normal*PrimitiveExtent(tiny)[axis])<1e-5f);
      }
  }
  Shape arch = MakeShapePreset(ShapePreset::Arch);
  auto old = arch;
  ResizeCompound(arch, 2);
  for (size_t i = 0; i < arch.primitives.size(); ++i) {
    CHECK(arch.primitives[i].pos == old.primitives[i].pos * 2.f);
    CHECK(arch.primitives[i].size == old.primitives[i].size * 2.f);
    CHECK(arch.primitives[i].smooth == old.primitives[i].smooth * 2.f);
    CHECK(arch.primitives[i].rounding == old.primitives[i].rounding * 2.f);
  }
}

TEST_CASE("34A independent primitive scales survive save and preserve unstretched shape keys")
{
  Shape legacy;
  legacy.primitives.emplace_back();
  // Pre-stretch FNV signature of a default sphere in an identity frame.
  if constexpr(sizeof(glm::vec3)==12 && sizeof(glm::mat3)==36)
    CHECK(ShapeKey(legacy,{})==0x5d9cce5936038f6bull);
  const glm::vec3 scale(1.5f,.75f,2.f);
  for(auto kind:{PrimitiveKind::Box,PrimitiveKind::Sphere,PrimitiveKind::Cylinder,
                 PrimitiveKind::Capsule,PrimitiveKind::Ellipsoid,PrimitiveKind::Cone,PrimitiveKind::Torus}) {
    CAPTURE(int(kind));
    auto& p=legacy.primitives.front();
    p.kind=kind;
    p.pos={-1,3,2};
    p.size={2,1,.5f};
    const auto key=ShapeKey(legacy,{});
    json old=legacy;
    old["primitives"][0].erase("stretch");
    const auto loaded=old.get<Shape>();
    REQUIRE(loaded.primitives.size()==1);
    CHECK(PrimitiveStretch(loaded.primitives.front())==glm::vec3(1));
    CHECK(ShapeKey(loaded,{})==key);
    const auto expected=PrimitiveExtent(p)*scale;
    Shape resized=loaded;
    ResizeCompound(resized,scale);
    CHECK(glm::distance(resized.primitives.front().pos,p.pos*scale)<1e-5f);
    CHECK(glm::distance(PrimitiveExtent(resized.primitives.front()),expected)<1e-5f);
    auto direct=loaded;
    SetPrimitiveExtents(direct.primitives.front(),expected);
    CHECK(ShapeKey(direct,{})!=key);
    auto restored=json(direct).get<Shape>();
    REQUIRE(restored.primitives.size()==1);
    CHECK(ShapeKey(restored,{})==ShapeKey(direct,{}));
    CHECK(glm::distance(PrimitiveExtent(restored.primitives.front()),expected)<1e-5f);
    CHECK(PrimitiveStretch(restored.primitives.front())==PrimitiveStretch(direct.primitives.front()));
  }
}

TEST_CASE("34A lighting snapshot reads terrain slots and tread elevation")
{
  auto l = Ground();
  Trail(l, 1);
  CaveMesher m;
  m.Update(l);
  REQUIRE(m.Error().empty());
  Scene scene;
  for (auto name : {"rock", "dirt"}) {
    auto& material = scene.materials.entries.emplace_back();
    material.name = name;
    material.baseColor.rgb = material.name == "dirt" ? glm::vec3(.9f, .1f, .1f) : glm::vec3(.1f, .1f, .9f);
  }
  WorldLighting world(scene, m.Chunks());
  SkyVisibilitySettings settings;
  settings.cell = 2;
  settings.maxCells = 4096;
  SkyUpdate update;
  SkyVisibilityStats stats;
  REQUIRE(world.Bake({0, 1, 0}, settings, nullptr, stats, update));
  for (float x : {.25f, 7.f}) {
    glm::vec3 normal{}, color{};
    float distance = 10;
    REQUIRE(world.ClosestSurface({x, 4, .3f}, {0, -1, 0}, distance, normal, color));
    CHECK(normal.y > .95f);
    CHECK(distance == doctest::Approx(x < 1 ? 3.f : 4.f).epsilon(.05));
    CHECK((color.r > color.b) == (x < 1));
  }
}

TEST_CASE("34A character collision follows an edited bank of terrain across a chunk seam")
{
  auto l = Ground();
  auto& path = Trail(l, 1);
  path.pathPoints = {{0, 0, -7}, {0, 0, 7}};
  CaveMesher m;
  Physics physics;
  physics.Init();
  PlayerDims dims;
  for (float y : {1.f, -1.f}) {
    path.pos.y = y;
    m.Update(l);
    REQUIRE(m.Error().empty());
    std::vector<StaticMesh> meshes;
    for (const auto& [key, chunk] : m.Chunks()) {
      auto& collider = meshes.emplace_back();
      for (const auto& v : chunk.mesh.vertices) collider.positions.push_back(v.position);
      collider.indices = chunk.CollisionIndices();
    }
    physics.SetStaticMeshes(meshes);
    physics.CreateCharacter(dims, {.2f, y + .06f, 2});
    for (int frame = 0; frame < 60; ++frame) physics.UpdateCharacter(1.f / 60.f, {0, 0, -dims.walkSpeed}, false, dims);
    CHECK(physics.CharacterFeet().y == doctest::Approx(y).epsilon(.12));
    CHECK(physics.CharacterFeet().z < -.4f);
  }
  physics.Shutdown();
}

TEST_CASE("35G Surface Path Alt-drag copies one point and its profile or cancels cleanly")
{
  auto l = Ground();
  auto& s = Trail(l, 1);
  s.pathPoints = {{0,0,0},{2,0,0},{4,0,1}};
  s.terrain.overrides = {{true,{3,2,1,5}},{true,{4,1,2,-4}}};
  const auto before = json(s);
  const ShapeFrame frame;
  for (int i : {0,1,2}) {
    SurfacePathDrag drag;
    REQUIRE(drag.Begin(l, s, i));
    const auto p = s.pathPoints[i];
    CHECK(drag.Move(s, frame, p + glm::vec3(0,1,0)) == i);
    CHECK(json(s) == before);
    const int at = i == 0 ? 0 : i + 1;
    CHECK(drag.Move(s, frame, p + glm::vec3(0,0,2)) == at);
    CHECK(drag.Move(s, frame, p + glm::vec3(0,0,3)) == at);
    REQUIRE(s.pathPoints.size() == 4);
    CHECK(s.pathPoints[i == 0 ? 1 : i] == p);
    REQUIRE(s.terrain.overrides.size() == 4);
    CHECK(json(s.terrain.overrides[at]) == json(i < 2 ? drag.overrides[i] : TrailOverride{}));
    CHECK(s.terrain.overrides[i == 0 ? 2 : 1].profile.bankDeg == -4);
    CHECK_NOTHROW(TerrainField{l});
    CHECK(drag.Restore(s) == i);
    CHECK(json(s) == before);
  }
  s.terrain.overrides.clear();
  s.closedPath = true;
  SurfacePathDrag drag;
  REQUIRE(drag.Begin(l, s, 0));
  CHECK(drag.Move(s, frame, {1,0,1}) == 1);
  CHECK(s.terrain.overrides.empty());
  CHECK(drag.Move(s, frame, {0,0,0}) == 0);
  CHECK(s.pathPoints.size() == 3);
  s.pathPoints.resize(TerrainField::maxPoints);
  CHECK_FALSE(drag.Begin(l, s, 1));
  auto copy = s;
  l.shapes.assign(TerrainField::maxTotalPoints / TerrainField::maxPoints, copy);
  copy.pathPoints.resize(2);
  l.shapes.push_back(copy);
  CHECK_FALSE(drag.Begin(l, l.shapes.back(), 1));
}

TEST_CASE("35G Carver bevels change only the chosen features before the shape combine")
{
  auto s = MakeShapePreset(ShapePreset::Box);
  auto& p = s.primitives[0];
  p.size = {1,1,1};
  p.smooth = 0;
  auto sample = [&](glm::vec3 at) { return EvalPrimitives(CompilePrimitives(s.primitives),at); };
  const auto original = ShapeKey(s,{});
  p.bevels.width[3] = .5f;
  CHECK(ShapeKey(s,{}) != original);
  CHECK(sample({0,.9f,.9f}) > 0);
  CHECK(sample({0,.9f,-.9f}) < 0);
  p.bevels = {};
  p.bevels.width[19] = .5f;
  CHECK(sample({.9f,.9f,.9f}) > 0);
  CHECK(sample({-.9f,.9f,.9f}) < 0);
  p.kind = PrimitiveKind::Cylinder;
  p.bevels.width[21] = .5f;
  CHECK(sample({.9f,.9f,0}) > 0);
  CHECK(sample({.9f,-.9f,0}) < 0);
  CHECK(json(s).get<Shape>().primitives.front().bevels == p.bevels);
}

TEST_CASE("35G Terrain bevels follow authored boundary order and carry bend profiles")
{
  auto l = Ground();
  auto& s = l.shapes.front();
  s.pos = {};
  s.blend = 0;
  s.pathPoints = {{-5,0,-5},{5,0,-5},{5,0,5},{-5,0,5}};
  for (int winding : {1,-1}) {
    s.terrain.overrides.resize(4);
    s.terrain.overrides[0].corner = 2;
    s.terrain.overrides[0].rim = 1;
    TerrainField terrain(l);
    const auto& form = terrain.Forms().front();
    CHECK(form.points.size() == 4);
    CHECK(form.outline.size() == 5);
    CHECK(form.Rock({-4.75f,-2,-4.75f}) < 0);
    CHECK(form.Rock({4.75f,-2,4.75f}) > 0);
    CHECK(form.Rock({0,-.1f,-4.9f}) * winding < 0);
    CHECK(form.Rock({-4.9f,-.1f,0}) * winding > 0);
    std::swap(s.pathPoints[1],s.pathPoints[3]);
  }
  auto& path = Trail(l, 2);
  path.pathPoints = {{-3,0,0},{0,1,0},{0,0,3}};
  path.terrain.overrides.resize(2);
  path.terrain.overrides[1] = {true,{2,1,1,5},1};
  TerrainField terrain(l);
  const auto& form = *terrain.Find(path.id);
  REQUIRE(form.points.size() == 4);
  CHECK(form.settings.overrides[1].profile.bankDeg == 5);
  CHECK(form.settings.overrides[2].profile.bankDeg == 5);
  CHECK(form.points[1].x == doctest::Approx(-1.f));
  CHECK(form.points[2].z == doctest::Approx(1.f));
  CHECK(path.pathPoints.size() == 3);
}

TEST_CASE("35G Surface Path copies survive save, undo snapshots, rotation and relative height")
{
  auto l = Ground();
  auto& s = Trail(l, 2);
  s.terrain.relative = true;
  s.rotationDeg.y = 90;
  s.terrain.overrides.resize(3);
  s.terrain.overrides[1] = {true,{3,1,2,4},.6f};
  const auto before = json(l);
  SurfacePathDrag drag;
  const ShapeFrame frame{s.pos,RotationFromEulerDeg(s.rotationDeg)};
  REQUIRE(drag.Begin(l,s,1));
  const auto at = frame.ToLocal(frame.ToWorld(s.pathPoints[1])+glm::vec3(0,0,3));
  REQUIRE(drag.Move(s,frame,at) == 2);
  const auto after = json(l);
  const auto saved = after.get<Layout>();
  REQUIRE(saved.shapes.back().pathPoints.size() == 4);
  CHECK(saved.shapes.back().terrain.overrides[2].corner == .6f);
  CHECK_NOTHROW(TerrainField{saved});
  CHECK(json(before.get<Layout>()) == before);
  CHECK(json(saved) == after);
}

TEST_CASE("35H Carver chord planes and keys change with segments, independent of other widths")
{
  for (int index : {3,19,20,21}) {
    auto shape = MakeShapePreset(index<20 ? ShapePreset::Box : ShapePreset::Cylinder);
    auto& p = shape.primitives[0];
    p.size = {1,1,1};
    p.pos = {};
    p.smooth = 0;
    p.bevels.width[index] = .5f;
    const auto flat = CompilePrimitives(shape.primitives);
    const auto key = ShapeKey(shape,{});
    p.bevels.segments[index] = 4;
    CHECK(ShapeKey(shape,{}) != key);
    const auto round = CompilePrimitives(shape.primitives);
    const auto q = index==19 ? glm::vec3(.85f) : index==3 ? glm::vec3(0,.8f,.8f) :
                   glm::vec3(.8f,index==20 ? -.8f : .8f,0);
    CHECK(EvalPrimitives(flat,q) > 0);
    CHECK(EvalPrimitives(round,q) < 0);
    CHECK(EvalPrimitives(round,-q) == EvalPrimitives(flat,-q));
    CHECK(json(shape).get<Shape>().primitives[0].bevels == p.bevels);
  }
}

TEST_CASE("35H segmented landmass and path cuts stay within terrain limits")
{
  auto layout = Ground();
  auto& land = layout.shapes.front();
  land.blend = 0;
  land.terrain.overrides.resize(1);
  land.terrain.overrides[0].corner = 2;
  land.terrain.overrides[0].rim = 1;
  auto flat = TerrainField(layout);
  land.terrain.overrides[0].cornerSegments = 4;
  land.terrain.overrides[0].rimSegments = 5;
  const auto round = TerrainField(layout);
  const auto& form = round.Forms().front();
  CHECK(form.outline.size()==8);
  CHECK(form.points.size()==4);
  CHECK(form.rimCuts.front().chords.size()==5);
  CHECK(flat.Land({0,-.4f,-9.6f})<0);
  CHECK(round.Land({0,-.4f,-9.6f})>0);
  CHECK(round.Land({0,-.4f,9.6f})==flat.Land({0,-.4f,9.6f}));
  auto& s = Trail(layout,2);
  s.pathPoints = {{-5,0,0},{0,0,0},{0,0,5}};
  s.terrain.overrides.resize(2);
  s.terrain.overrides[1] = {true,{2,1,1,5},2,0,4};
  const auto trail = TerrainField(layout);
  const auto& curve = *trail.Find(s.id);
  REQUIRE(curve.points.size()==7);
  CHECK(curve.points[3].x == doctest::Approx(-.5857864f));
  for (int i=1;i<=5;++i) CHECK(curve.settings.overrides[i].profile.bankDeg == 5);
  s.closedPath = true;
  s.pathPoints.clear();
  s.terrain.overrides.clear();
  for (size_t i=0;i<TerrainField::maxPoints;++i) {
    const float a = float(i)*6.2831853f/float(TerrainField::maxPoints);
    s.pathPoints.push_back({20*std::cos(a),0,20*std::sin(a)});
    s.terrain.overrides.push_back({false,{},.25f,0,999});
  }
  const auto dense = TerrainField(layout);
  REQUIRE(dense.Find(s.id));
  CHECK(dense.Find(s.id)->points.size()==2*TerrainField::maxPoints);
}

TEST_CASE("35I ordered free operations rebuild the same mesh incrementally and from scratch")
{
  auto l = NewWorld();
  l.params.voxelSize = .35f;
  l.params.noiseAmp = 0;
  auto block = MakeShapePreset(ShapePreset::Box);
  block.id = l.NewId();
  block.mode = ShapeMode::Fill;
  block.blend = 0;
  block.primitives.front().size = {3,2,3};
  auto bore = MakeShapePreset(ShapePreset::Cylinder);
  bore.id = l.NewId();
  bore.blend = 0;
  bore.primitives.front().pos = {};
  bore.primitives.front().size = {1,4,0};
  auto plug = block;
  plug.id = l.NewId();
  plug.primitives.front().size = {1.2f,.6f,1.2f};
  l.shapes = {block,bore,plug};
  CaveMesher m;
  m.Update(l);
  REQUIRE(m.Error().empty());
  REQUIRE_FALSE(m.Chunks().empty());
  CHECK(m.LastSdf()->Eval({0,0,0}) > 0);
  CHECK(m.LastSdf()->ElementAt({0,.6f,0}) == plug.id);
  const auto plugged = Snapshot(m.Chunks());
  std::swap(l.shapes[1],l.shapes[2]);
  m.Update(l);
  REQUIRE(m.Error().empty());
  CHECK_FALSE(m.FullBuild());
  CHECK(m.LastSdf()->Eval({0,0,0}) < 0);
  CHECK_FALSE(m.LastSdf()->ExteriorAir({0,0,0}));
  CHECK(m.LastSdf()->ElementAt({1,0,0}) == bore.id);
  const auto open = Snapshot(m.Chunks());
  CHECK(open != plugged);
  m.Clear();
  m.Update(l);
  CHECK(Snapshot(m.Chunks()) == open);

  // Switching operation in place changes the field without moving the row.
  l.shapes.back().mode = ShapeMode::Fill;
  m.Update(l);
  CHECK(m.LastSdf()->Eval({0,0,0}) > 0);
  CHECK(m.LastSdf()->ElementAt({1,3,0}) == bore.id);
  l.shapes.back().mode = ShapeMode::Carve;
  m.Update(l);
  CHECK(Snapshot(m.Chunks()) == open);

  // A through-cut before the first solid still sees the full uncut hull.
  std::rotate(l.shapes.begin(), l.shapes.end()-1, l.shapes.end());
  CaveSdf first(l);
  CaveSdf::ShapeInfo info;
  REQUIRE(first.FindShape(bore.id, info));
  CHECK(info.opens);
  CHECK(first.Eval({0,0,0}) > 0);
  CHECK(first.Eval({30,0,0}) < 0);
}

TEST_CASE("35I floor-clipped free shapes follow order in air, rock and on land")
{
  for (auto world : {NewWorld(),Ground()}) {
    world.EnableShapeOrder();
    world.params.noiseAmp = 0;
    auto solid = MakeShapePreset(ShapePreset::Box);
    solid.mode = ShapeMode::Fill;
    solid.id = world.NewId();
    solid.blend = 0;
    auto hole = solid;
    hole.mode = ShapeMode::Carve;
    hole.id = world.NewId();
    hole.floorCut = true;
    hole.primitives.front().size = glm::vec3(1);
    world.shapes.push_back(solid);
    world.shapes.push_back(hole);
    const size_t last = world.shapes.size()-1;
    for (auto background : {world.background, Background::Rock}) {
      world.background = background;
      CHECK(CaveSdf(world).Eval({0,.5f,0}) < 0);
      CHECK(CaveSdf(world).Eval({0,-.5f,0}) > 0);
      std::swap(world.shapes[last],world.shapes[last-1]);
      CHECK(CaveSdf(world).Eval({0,.5f,0}) > 0);
      std::swap(world.shapes[last],world.shapes[last-1]);
    }
  }
}

TEST_CASE("35J direct point moves and duplicates preserve path data and support cancellation")
{
  using namespace cave::carver;
  const ShapeFrame frame;
  for (auto preset : {ShapePreset::SurfacePath,ShapePreset::Landmass,ShapePreset::Path}) {
    auto l=NewWorld();
    auto s=MakeShapePreset(preset);
    s.id=l.NewId();
    s.pathPoints={{0,0,0},{2,0,0},{4,1,3}};
    l.shapes={s};
    auto prior=json(s);
    SurfacePathDrag gesture;
    REQUIRE(gesture.Begin(l,s,1,false));
    CHECK(gesture.Move(s,frame,{2,1,2})==1);
    CHECK(s.pathPoints[1]==glm::vec3(2,1,2));
    CHECK(s.pathPoints.size()==3);
    gesture.Restore(s);
    CHECK(json(s)==prior);
    REQUIRE(gesture.Begin(l,s,1));
    CHECK(gesture.Move(s,frame,{3,2,1})==2);
    CHECK(s.pathPoints.size()==4);
    gesture.Restore(s);
    CHECK(json(s)==prior);
    s.pathPoints.resize(TerrainField::maxPoints);
    CHECK(gesture.Begin(l,s,0,false));
    CHECK_FALSE(gesture.Begin(l,s,0,true));
  }
}

TEST_CASE("35K aligned solid tops stay planar, sides blend and ordered cuts still open")
{
  for (auto preset : {ShapePreset::Cylinder,ShapePreset::Box})
    for (float overlap : {0.f, .05f, .9f, 2.f}) {
      auto l=NewWorld();
      Shape a=MakeShapePreset(ShapePreset::Box), b=MakeShapePreset(preset);
      a.id=l.NewId(); b.id=l.NewId();
      a.mode=b.mode=ShapeMode::Fill;
      a.blend=b.blend=.6f;
      a.pos={-2,0,0};
      a.primitives[0].size={2,2,3};
      b.pos={1-overlap,1,0};
      b.primitives[0].pos={};
      b.primitives[0].size={1,1,1};
      b.rotationDeg.y=90;
      l.shapes={a,b};
      const CaveSdf sdf(l);
      for (float x=-3; x<1.95f-overlap; x+=.05f) {
        CHECK(std::abs(sdf.Eval({x,2,0})) < .0001f);
        CHECK(sdf.ExteriorAir({x,2.01f,0}));
        CHECK(sdf.Eval({x,1.99f,0})>0);
      }
      auto hole=MakeShapePreset(ShapePreset::Cylinder);
      hole.id=l.NewId();
      hole.primitives[0].size={.25f,4,0};
      hole.blend=0;
      l.shapes.push_back(hole);
      CHECK(CaveSdf(l).Eval({0,1.9f,0}) < 0);
    }
  FillFold fold;
  const TopPlane top{{0,1,0},2};
  fold.top=top;
  CHECK(fold.Add(0,0,.4f,top,{0,1,0})==doctest::Approx(.1f));
  CHECK(fold.Add(0,0,.4f,{{0,1,0},2.1f},{0,2,0}) > .09f);
}

TEST_CASE("35L raw and final planar surfaces retain locked seams through edits and undo")
{
  auto l=NewWorld();
  l.params.voxelSize=.25f;
  auto slab=MakeShapePreset(ShapePreset::Box);
  slab.mode=ShapeMode::Fill;
  slab.id=l.NewId();
  slab.primitives[0].size={20,2,20};
  slab.pos.y=.125f;
  l.shapes={slab};
  CaveMesher m;
  m.SetKeepDebug(true);
  m.Update(l);
  REQUIRE(m.Error().empty());
  const auto original=Snapshot(m.Chunks());
  const auto check=[&]() {
    auto& left=m.Chunks().at({-1,0,0});
    auto& right=m.Chunks().at({0,0,0});
    if (m.LastSdf()->Eval({0,2.13f,0})<0)
      MESSAGE("Flat chunk triangles, raw / render / collision = " << left.rawTriangles << " / "
              << left.mesh.indices.size()/3 << " / " << left.CollisionIndices().size()/3);
    for (auto chunk : {&left,&right}) {
      REQUIRE(chunk->rawTriangles>1000);
      CHECK(chunk->mesh.indices.size()<chunk->raw.indices.size()/3);
      for (auto mesh : {&chunk->raw,&chunk->mesh}) {
        for (auto& v:mesh->vertices) CHECK(std::abs(m.LastSdf()->Eval(v.position))<.0001f);
        for (size_t j=0;j<mesh->indices.size();j+=3) {
          auto point=[&](int k){return mesh->vertices[mesh->indices[j+k]].position;};
          REQUIRE(glm::cross(point(1)-point(0),point(2)-point(0)).y>0);
        }
      }
    }
    auto seam=[](const ChunkMesh& chunk) {
      std::vector<float> z;
      for (auto& v:chunk.mesh.vertices) if (v.position.x==-.125f) z.push_back(v.position.z);
      std::sort(z.begin(),z.end());
      return z;
    };
    REQUIRE(seam(left).size()==33);
    CHECK(seam(left)==seam(right));
  };
  check();
  l.shapes.front().pos.y+=.5f;
  m.Update(l); check();
  CaveMesher rebuilt;
  rebuilt.Update(l);
  CHECK(Snapshot(rebuilt.Chunks())==Snapshot(m.Chunks()));
  l.shapes.front()=slab;
  m.Update(l); check();
  CHECK(Snapshot(m.Chunks())==original);
}

TEST_CASE("35M unchanged static bodies survive a neighboring edit and stale bodies disappear")
{
  Physics physics;
  REQUIRE(physics.Init());
  StaticMesh a;
  a.key={StaticKey::Chunk,1,0,-1};
  a.positions={{0,0,0},{0,0,1},{1,0,0},{1,0,1}};
  a.indices={0,1,2,1,3,2};
  a.hash=888;
  auto b=a;
  b.key={StaticKey::Object,1};
  b.hash=0;
  for(auto& p:b.positions) p.x+=1;
  physics.SetStaticMeshes({a,b});
  CHECK(physics.StaticStats().created==2);
  REQUIRE(physics.MatchesStatic(a.key,a.hash,4,6));
  CHECK_FALSE(physics.MatchesStatic(a.key,a.hash,5,6));
  CHECK_FALSE(physics.MatchesStatic(a.key,0,4,6));
  StaticMesh retained;
  retained.key=a.key;
  retained.hash=a.hash;
  retained.retain=true;
  physics.SetStaticMeshes({b,retained});
  CHECK(physics.StaticStats().reused==2);
  CHECK(physics.StaticStats().created==0);
  CHECK(physics.StaticStats().removed==0);
  for(auto& p:b.positions) p.y+=.15f;
  physics.SetStaticMeshes({retained,b});
  CHECK(physics.StaticStats().reused==1);
  CHECK(physics.StaticStats().created==1);
  CHECK(physics.StaticStats().removed==1);
  RayHit hit;
  REQUIRE(physics.Raycast({1.4f,1,.3f},{0,-1,0},2,hit,true));
  CHECK(hit.position.y==doctest::Approx(.15f));
  physics.SetStaticMeshes({retained});
  CHECK(physics.StaticStats().removed==1);
  CHECK_FALSE(physics.Raycast({1.4f,1,.3f},{0,-1,0},2,hit,true));
  REQUIRE(physics.Raycast({.4f,1,.3f},{0,-1,0},2,hit,true));
  physics.SetStaticMeshes({});
  CHECK_FALSE(physics.Raycast({.4f,1,.3f},{0,-1,0},2,hit,true));
}

TEST_CASE("35M collision has an independent budget and preserves a through hole and ledge")
{
  auto l=NewWorld();
  l.params.simplify=false;
  auto floor=MakeShapePreset(ShapePreset::Box);
  floor.id=l.NewId();
  floor.primitives.front().size={20,1,12};
  floor.mode=ShapeMode::Fill;
  floor.pos.y=.125f;
  auto hole=MakeShapePreset(ShapePreset::Cylinder);
  hole.id=l.NewId();
  hole.primitives.front().size={.48f,4,0};
  hole.primitives.front().pos={};
  hole.blend=0;
  l.shapes={floor,hole};
  CaveMesher m;
  m.Update(l);
  REQUIRE(m.Error().empty());
  bool simplified=false, fallback=false;
  std::vector<StaticMesh> meshes;
  for (const auto& [key,chunk]:m.Chunks()) {
    if (chunk.mesh.indices.empty()) continue;
    REQUIRE(chunk.collisionHash!=0);
    auto& sm=meshes.emplace_back();
    sm.key={StaticKey::Chunk,key.x,key.y,key.z};
    sm.hash=chunk.collisionHash;
    for(auto& v:chunk.mesh.vertices) sm.positions.push_back(v.position);
    sm.indices=chunk.CollisionIndices();
    simplified |= sm.indices.size()<chunk.mesh.indices.size();
    fallback |= chunk.collisionIndices.empty();
    CHECK(sm.indices.size()<=chunk.mesh.indices.size());
  }
  CHECK(simplified);
  CHECK(fallback);
  Physics physics;
  REQUIRE(physics.Init());
  physics.SetStaticMeshes(meshes);
  REQUIRE(physics.StaticStats().rejected==0);
  RayHit hit;
  CHECK_FALSE(physics.Raycast({0,3,.05f},{0,-1,0},6,hit,true));
  for (float x:{-.8f,.8f,7.99f,8.01f,19.5f}) {
    REQUIRE(physics.Raycast({x,3,.1f},{0,-1,0},6,hit,true));
    CHECK(std::abs(hit.position.y-1.125f)<.02f);
  }
  CHECK_FALSE(physics.Raycast({20.2f,3,.1f},{0,-1,0},6,hit,true));
}

// Opt-in because the user's level is editable. Count the geometry the
// new bake snapshot sees, including the actual final CSG result.
TEST_CASE("35O Main chamber lighting check on isolated files")
{
  const auto* cm=std::getenv("CARVER_TILE_MAIN");
  if(!cm) return;
  Scene scene;
  Layout layout;
  REQUIRE(LoadScene("levels/main.scene.json",scene));
  REQUIRE(LoadLayout("levels/main.carver.json",layout));
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  WorldLighting world(scene,mesher.Chunks());
  const auto& r=scene.render;
  SurfelLighting env;
  env.sunDirection=SunDirection(r.sun);
  env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
  env.skyTop=r.sun.skyTop.rgb*r.ambient;
  env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
  env.ground=r.sun.ground.rgb*r.ambient;
  env.smoothing=r.pathBake.smoothing;
  env.lights=scene.lights;
  const auto* samples=std::getenv("CARVER_TILE_PATHS");
  env.pathSamples=samples?std::clamp(std::atoi(samples),1,256):64;
  auto request=std::make_shared<TileRequest>();
  const std::string prefix="build/Release/main";
  request->cache=prefix+".lighttiles";
  env.tiles=request;
  const auto step=.01f*std::clamp(std::atoi(cm),5,150);
  const auto result=world.SolveSurfels(step,env);
  REQUIRE(result);
  REQUIRE(result->tiles);
  const auto& v=*result->preview;
  REQUIRE(ValidSurfaceVolume(v));
  auto receivers=world.GenerateSurfels(.15f);
  unsigned hits=0,total=0;
  for(auto& batch:receivers->batches) if(batch->owner.source==SurfelSource::Carver)
    for(const auto& point:batch->samples) {
      SurfelLight light;
      ++total;
      if(ReadSurfacePage(v,point.position,point.normal,0,light)) ++hits;
    }
  MESSAGE("Main cm / samples / receivers / pages / conflicts / hit count / total / seconds = "
      <<100*step<<" / "<<env.pathSamples<<" / "<<result->tiles->values.size()<<" / "<<v.pageCount
      <<" / "<<result->tiles->conflicts<<" / "<<hits<<" / "<<total<<" / "<<result->tiles->seconds);
  CHECK(total>0);
  if(step<=.3f) CHECK(hits>total*.95);
  request->readOnly=request->matchSettings=true;
  auto warm=world.BakeTiles(step,env);
  REQUIRE(warm);
  REQUIRE(warm->tiles->restored);
  REQUIRE(warm->preview->texels==v.texels);
  SkyVisibilitySettings sky;
  sky.cell=.5f;
  sky.maxCells=500000;
  SkyVisibilityStats stats;
  SkyUpdate update;
  REQUIRE(world.Bake(env.sunDirection,sky,nullptr,stats,update,prefix+".lighting"));
  CHECK_FALSE(stats.writeFailed);
}

TEST_CASE("35L saved terrain range and placement audit")
{
  if (!std::getenv("CARVER_CHECK_TERRAIN_RANGES")) return;
  Scene scene;
  Layout layout;
  REQUIRE(LoadScene("levels/BobOmbBattlefield.scene.json",scene));
  REQUIRE(LoadLayout("levels/BobOmbBattlefield.carver.json",layout));
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  size_t raw=0, render=0, collision=0, verts=0, ranges=0, coarse=0, partial=0, small=0;
  size_t available=ClusterLod::indexBudget, scratch=8*1024*1024;
  PaintField paint;
  for (auto& stamp:scene.rockPaint) if (!paint.Add(stamp)) break;
  for (auto& [key,c]:mesher.Chunks()) {
    raw+=c.rawTriangles;
    render+=c.mesh.indices.size()/3;
    verts+=c.mesh.vertices.size();
    collision+=c.CollisionIndices().size()/3;
    if (c.mesh.indices.empty()) continue;
    size_t covered=0;
    for (auto& run:c.terrainSlots) {
      REQUIRE(run.first==covered);
      REQUIRE(run.count>0);
      REQUIRE(run.count%3==0);
      covered+=run.count;
    }
    if (!c.terrainSlots.empty()) REQUIRE(covered==c.mesh.indices.size());
    const auto bytes=c.mesh.vertices.size()*sizeof(Vertex)+c.mesh.indices.size()*4;
    ClusterLod lod;
    lod.BuildRuns(c.mesh,bytes<=scratch ? available : 0,c.terrainSlots);
    if (lod.ranges.empty()) { ++small; continue; }
    REQUIRE(lod.extra.size()*4<=available);
    available-=lod.extra.size()*4;
    if (!lod.extra.empty()) scratch-=bytes;
    auto runs=PaintRuns(c.mesh,paint,c.terrainSlots);
    if(runs.empty()) runs.push_back({0,uint32_t(c.mesh.indices.size()),{}});
    for(const auto& run:runs) {
      auto match=ClusterLod::Match(lod.ranges,run.first,run.count);
      if(match.empty()) ++partial;
      ranges+=match.size();
      for(const auto& r:match) if(r.depth) ++coarse;
    }
    for (auto& r:lod.ranges) {
      REQUIRE(r.first+r.count<=c.mesh.indices.size()+lod.extra.size());
    }
  }
  size_t standalone=0, others=0;
  for (const auto& o:scene.objects) {
    if (!o.Baked() || !o.castShadows || o.brushType!=BrushType::Standalone) continue;
    if (!o.model.empty()) { ++others; continue; }
    const auto& unit=UnitMesh(o.shape);
    standalone+=unit.indices.size()/3;
    verts+=unit.vertices.size();
  }
  MESSAGE("Terrain raw / render / collision = "<<raw<<" / "<<render<<" / "<<collision
          <<". Eligible ranges / parent regions = "<<ranges<<" / "<<coarse
          <<". Unmatched runs / outside cluster size = "<<partial<<" / "<<small);
  MESSAGE("Placement totals for terrain and fixed primitives = "<<render<<" + "<<standalone<<" = "
          <<render+standalone<<" triangles, "<<verts<<" vertices. Other models and actors not counted = "
          <<others+scene.actors.size());
  CHECK(collision<=render);
  CHECK(available<=ClusterLod::indexBudget);
  WorldLighting snapshot(scene,mesher.Chunks());
  const auto& b=snapshot.Counts();
  MESSAGE("Bake placed / unique / CSG = "<<b.placed<<" / "<<b.unique<<" / "<<b.csg
          <<". Resident / disk bytes = "<<b.resident<<" / "<<b.disk);
  CHECK(b.terrain==render);
  CHECK(b.placed==b.terrain+b.models+b.csg+b.actors);
  CHECK(b.resident<=BakeLimits{}.resident);
  CHECK(snapshot.Prepare());
  auto receivers=snapshot.GenerateSurfels(.5f);
  REQUIRE(receivers);
  const auto fit=MeasureBricks(*receivers,4);
  MESSAGE("50 cm target, receivers / density capped / continuous cell = "<<receivers->count<<" / "<<receivers->limited<<" / "<<fit.cell);
  REQUIRE(fit.cell>0);
  const auto* tileTest=std::getenv("CARVER_TILE_BATTLEFIELD");
  if(!tileTest && !std::getenv("CARVER_CHECK_BATTLEFIELD_PATHS")) return;
  receivers.reset();
  REQUIRE(scene.actors.empty());
  REQUIRE(scene.lights.empty());
  REQUIRE(scene.render.hybridLighting);
  REQUIRE(scene.render.surfaceLayout==int(SurfaceLayout::Continuous));
  SurfelLighting input;
  const auto& sun=scene.render.sun;
  input.sunDirection=SunDirection(sun);
  input.sunlight=sun.sunColor.rgb*sun.sunIntensity;
  input.skyTop=sun.skyTop.rgb*scene.render.ambient;
  input.skyHorizon=sun.skyHorizon.rgb*scene.render.ambient;
  input.ground=sun.ground.rgb*scene.render.ambient;
  input.pathSamples=64;
  input.smoothing=scene.render.bounceSmoothing;
  if(tileTest) {
    const float step=std::atoi(tileTest)*.01f;
    const char* rays=std::getenv("CARVER_TILE_PATHS");
    const int paths=rays?std::atoi(rays):0;
    auto settings=std::make_shared<TileRequest>();
    settings->cache="build/Release/BobOmbBattlefield.lighttiles";
    settings->planOnly=paths==0;
    input.tiles=settings;
    input.pathSamples=unsigned(std::max(1,paths));
    const auto baked=snapshot.SolveSurfels(step,input);
    REQUIRE(baked);
    REQUIRE(baked->tiles);
    REQUIRE(baked->preview);
    const auto& t=*baked->tiles;
    const auto& atlas=*baked->preview;
    MESSAGE("Fixed target / receivers / pages / conflicts / atlas bytes / seconds / restored / resumed = "
        <<step<<" / "<<t.values.size()<<" / "<<atlas.pageCount<<" / "<<t.conflicts<<" / "
        <<atlas.texels.size()<<" / "<<t.seconds<<" / "<<t.restored<<" / "<<t.resumed);
    CHECK(atlas.cell==step);
    CHECK(atlas.pageCount<=8640);
    CHECK(ValidSurfaceVolume(atlas));
    if(!paths) return;
    REQUIRE(atlas.occupiedCells>0);
    CHECK(atlas.texels.size()<=120*120*128*4);
    SkyVisibilitySettings sky;
    sky.cell=.5f;
    sky.maxCells=500000;
    SkyVisibilityStats stats;
    SkyUpdate update;
    const std::string skyPath="build/Release/BobOmbBattlefield.lighting";
    {
      const auto skyVolume=snapshot.Bake(input.sunDirection,sky,nullptr,stats,update,skyPath);
      REQUIRE(skyVolume);
      CHECK_FALSE(stats.writeFailed);
      MESSAGE("Sky cells / traced / saved = "<<stats.cells<<" / "<<stats.traced<<" / "<<stats.diskHit);
      update={};
      auto warmSky=snapshot.Bake(input.sunDirection,sky,nullptr,stats,update,skyPath,true);
      REQUIRE(warmSky);
      CHECK(stats.diskHit);
      CHECK(warmSky->texels==skyVolume->texels);
    }
    auto samples=snapshot.GenerateSurfels(.8f);
    size_t hits=0,positive=0,total=0;
    for(auto& batch:samples->batches) for(const auto& sample:batch->samples) {
      SurfelLight l;
      const auto owner=batch->owner.source==SurfelSource::Carver?0:batch->owner.id;
      ++total;
      if(!ReadSurfacePage(atlas,sample.position,sample.normal,owner,l)) continue;
      ++hits;
      positive+=glm::length(l.first+l.second)>0;
    }
    MESSAGE("Tile coverage / positive / independent surface samples = "<<hits<<" / "<<positive<<" / "<<total);
    CHECK(hits>total*.8);
    CHECK(positive>0);
    settings->readOnly=true;
    const auto warm=snapshot.BakeTiles(.1f,input);
    REQUIRE(warm);
    REQUIRE(warm->tiles->restored);
    CHECK(warm->preview->texels==atlas.texels);
    MESSAGE("Reload seconds (same geometry) = "<<warm->tiles->seconds);
    return;
  }
  auto baked=snapshot.SolveSurfels(3.20f,input,nullptr,nullptr,SurfaceLayout::Continuous);
  REQUIRE(baked);
  REQUIRE(baked->preview);
  REQUIRE(baked->preview->pageCount>0);
  REQUIRE(baked->preview->cell<=3.201f);
  size_t positive=0,packed=0;
  for(size_t b=0;b<baked->batches.size();++b) {
    auto& batch=*baked->batches[b];
    for(size_t i=0;i<batch.samples.size();++i) {
      const auto& sample=batch.samples[i];
      const auto& l=baked->lighting[b][i];
      REQUIRE(std::isfinite(glm::length(l.rawIndirect)));
      positive+=glm::length(l.rawIndirect)>0;
      SurfelLight stored;
      if(ReadSurfacePage(*baked->preview,sample.position,sample.normal,batch.owner.id,stored))
        packed+=glm::length(stored.first+stored.second)>0;
    }
  }
  MESSAGE("Battlefield CPU receivers / positive raw / positive packed / pages / cell = "
          <<baked->count<<" / "<<positive<<" / "<<packed<<" / "<<baked->preview->pageCount<<" / "<<baked->preview->cell);
  CHECK(positive>0);
  CHECK(packed>0);
}

namespace {
// Stratified barycentric samples, independent of the bake's face centres.
// Weight triangles by area so a tiny bevel cannot outvote a wall.
struct DisplayCoverage {
  double area=0, shown=0, primary=0, repaired=0, dark=0, recovered=0;
  unsigned invalid=0;
  unsigned state=17;
  float unit() {
    state=1664525u*state+1013904223u;
    return float(state>>8)*(1.f/16777216.f);
  }
  void Add(const SkyVolume& v,glm::vec3 a,glm::vec3 b,glm::vec3 c,glm::vec3 n,unsigned owner) {
    const double weight=glm::length(glm::cross(b-a,c-a))*.25;
    for(int i=0;i<4;++i) {
      const float u=std::sqrt((i+unit())*.25f);
      const auto p=glm::mix(a,glm::mix(b,c,unit()),u);
      auto normal=n;
      if(i&1) normal=glm::normalize(n+.002f*glm::vec3(1,-1,1));
      SurfelLight light;
      TileReconstruction r;
      const bool valid=ReadSurfacePage(v,p,normal,owner,light,true,&r);
      const float energy=glm::length(light.first+light.second)*r.coverage;
      invalid+=!std::isfinite(energy) || !(r.coverage>=0 && r.coverage<=1.00001f) ||
               valid!=(r.coverage>0);
      area+=weight;
      shown+=weight*r.coverage;
      primary+=weight*TilePrimaryWeight(r.support);
      recovered+=weight*(r.coverage-r.detail-TilePrimaryWeight(r.support));
      repaired+=weight*r.detail;
      if(valid && !energy) dark+=weight;
    }
  }
  void Report() const {
    REQUIRE(area>0);
    CHECK(invalid==0);
    MESSAGE("Area percent primary / detail / displayed / valid dark = "
      <<100*primary/area<<" / "<<100*repaired/area<<" / "<<100*shown/area<<" / "<<100*dark/area);
    MESSAGE("Area percent from weak primary recovery = "<<100*recovered/area);
    CHECK(shown>=primary);
    CHECK(std::abs(shown-primary-repaired-recovered)<.00001*area);
  }
};
}

TEST_CASE("Path lighting coverage on the imported atrium and small features")
{
  const auto* paths=std::getenv("CARVER_ATRIUM_PATHS");
  if(!paths) return;
  Scene scene;
  Layout layout;
  REQUIRE(LoadScene("levels/Sponza.scene.json",scene));
  REQUIRE(LoadLayout("levels/Sponza.carver.json",layout));
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  WorldLighting world(scene,mesher.Chunks());
  const auto& r=scene.render;
  SurfelLighting env;
  env.sunDirection=SunDirection(r.sun);
  env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
  env.skyTop=r.sun.skyTop.rgb*r.ambient;
  env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
  env.ground=r.sun.ground.rgb*r.ambient;
  env.smoothing=r.bounceSmoothing;
  env.lights=scene.lights;
  env.pathSamples=std::clamp(std::atoi(paths),1,64);
  const auto& obj=scene.objects.at(0);
  const auto* asset=FindModel(scene,obj.model);
  REQUIRE(asset);
  const auto* mesh=asset->Geometry();
  REQUIRE(mesh);
  const auto model=ToMatrix(obj.transform);
  const auto normalMatrix=glm::transpose(glm::inverse(glm::mat3(model)));
  auto coverage=[&](const SurfelSet& result) {
    DisplayCoverage display;
    size_t total=0,valid=0;
    double area=0,covered=0;
    SurfelLight out;
    for(size_t j=0;j<mesh->indices.size();j+=3) {
      auto v=[&](size_t i) {return mesh->vertices.at(mesh->indices.at(j+i));};
      auto p=[&](size_t i) {return glm::vec3(model*glm::vec4(v(i).position,1));};
      const auto a=p(0),b=p(1),c=p(2);
      auto n=glm::cross(b-a,c-a);
      const double w=glm::length(n);
      if(w<1e-9) continue;
      if(glm::dot(n,normalMatrix*(v(0).normal+v(1).normal+v(2).normal))<0) n=-n;
      ++total;area+=w;
      display.Add(*result.preview,a,b,c,glm::normalize(n),obj.id);
      if(ReadSurfacePage(*result.preview,(a+b+c)/3.f,glm::normalize(n),obj.id,out)) {
        ++valid;covered+=w;
      }
    }
    MESSAGE("Slots / valid triangle centers / total / area % / pages / unresolved / seconds = "
        <<asset->slots.size()<<" / "<<valid<<" / "<<total<<" / "<<100*covered/area<<" / "
        <<result.preview->pageCount<<" / "<<result.tiles->conflicts<<" / "<<result.tiles->seconds);
    CHECK(total>0);
    display.Report();
    return display.shown/area;
  };
  auto request=std::make_shared<TileRequest>();
  env.tiles=request;
  const auto step=85*.01f;
  if(std::getenv("CARVER_COMPARE_SAVED")) {
    request->cache="levels/Sponza.scene.json.lighttiles";
    request->readOnly=true;
    auto old=world.BakeTiles(step,env);
    REQUIRE(old);
    coverage(*old);
    if(std::getenv("CARVER_SAVED_ONLY")) return;
  }
  request->cache="build/Release/Sponza.lighttiles";
  request->readOnly=false;
  auto current=world.BakeTiles(step,env);
  REQUIRE(current);
  REQUIRE(current->tiles);
  CHECK(coverage(*current)>.90);
  CHECK(current->preview->texels.size()<=120*120*128*4);
  request->readOnly=request->matchSettings=true;
  auto loaded=world.BakeTiles(step,env);
  REQUIRE(loaded);
  CHECK(loaded->preview->texels==current->preview->texels);
  SkyVisibilitySettings sky;
  sky.cell=.5f;
  sky.maxCells=500000;
  SkyVisibilityStats stats;
  SkyUpdate update;
  REQUIRE(world.Bake(env.sunDirection,sky,nullptr,stats,update,"build/Release/Sponza.lighting"));
}

TEST_CASE("Path lighting check levels restore on disk without launching a solve")
{
  if(!std::getenv("CARVER_VALIDATE_LIGHTING_COPIES")) return;
  for(auto name:{"Sponza","main"}) {
    CAPTURE(name);
    const auto stem=std::string("build/Release/LightingChecks/")+name;
    const auto path=stem+".scene.json";
    Scene scene;
    Layout layout;
    REQUIRE(LoadScene(path,scene));
    REQUIRE(LoadLayout(stem+".carver.json",layout));
    const auto& r=scene.render;
    REQUIRE(r.PathTraced());
    CaveMesher mesher;
    mesher.Update(layout);
    REQUIRE(mesher.Error().empty());
    WorldLighting world(scene,mesher.Chunks());
    auto request=std::make_shared<TileRequest>();
    request->cache=path+".lighttiles";
    request->readOnly=request->matchSettings=true;
    SurfelLighting env;
    env.tiles=request;
    env.sunDirection=SunDirection(r.sun);
    env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
    env.skyTop=r.sun.skyTop.rgb*r.ambient;
    env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
    env.ground=r.sun.ground.rgb*r.ambient;
    env.lights=scene.lights;
    env.smoothing=r.pathBake.smoothing;
    env.pathSamples=r.pathBake.samples;
    env.pathDepth=r.pathBake.bounces;
    auto loaded=world.BakeTiles(r.pathBake.spacingCm*.01f,env);
    REQUIRE(loaded);
    CHECK(loaded->tiles->restored);
    SkyVisibilitySettings sky;
    sky.cell=.5f;
    sky.maxCells=500000;
    SkyVisibilityStats stats;
    SkyUpdate update;
    REQUIRE(world.Bake(env.sunDirection,sky,nullptr,stats,update,path+".lighting",true));
    CHECK(stats.diskHit);
  }
}

TEST_CASE("Terrain faces and seam representatives keep addresses above 65535") {
  ChunkMap chunks;
  for(int x=0;x<3;++x) {
    auto& m=chunks[{x,0,0}].mesh;
    const float u=x*2.f;
    // Keep the first face flat, so wrapping the last face to zero
    // cannot accidentally satisfy the curved receiver check.
    m.vertices.resize(x<2 ? 32768 : 3);
    for(auto& p:m.vertices) {p.position={u,0,0};p.normal={0,1,0};}
    m.vertices[1].position={u,0,1};
    m.vertices[2].position={u+1,0,0};
    if(x==2) m.vertices[2].normal=glm::normalize(glm::vec3(.1f,1,0));
    m.indices={0,1,2};
  }
  Scene scene;
  WorldLighting world(scene,chunks);
  world.CaptureTerrain(chunks);
  SurfelLighting env;
  env.pathSamples=1;
  env.pathDepth=1;
  env.tiles=std::make_shared<TileRequest>();
  const auto set=world.BakeTiles(.48f,env);
  REQUIRE(set);
  REQUIRE(set->preview);
  REQUIRE(set->tiles);
  const auto& v=*set->preview;
  CHECK(set->tiles->projectedChunks==0);
  REQUIRE(TerrainCount(v)==65539);
  REQUIRE(v.terrain.size()==3);
  CHECK(v.terrain.back().first==65536);
  for(unsigned i=65536;i<65539;++i) {
    const auto slot=TerrainStart(v)+i;
    CHECK(set->tiles->index[slot]>0);
    CHECK(v.texels[4*(8*14400+slot)+3]==253);
  }
}

TEST_CASE("35R curved chunks survive a full vertex budget regardless of insertion order") {
  auto sample=[](bool reverse) {
    ChunkMap chunks;
    for(unsigned k=0;k<3;++k) {
      const int x=reverse?2-int(k):int(k);
      auto& m=chunks[{x,0,0}].mesh;
      const float u=x*2.f;
      m.vertices.resize(x==0?terrainLimit-2:3);
      for(auto& v:m.vertices) {v.position={u,0,0};v.normal={0,1,0};}
      m.vertices[1].position={u,0,1};
      m.vertices[2].position={u+1,0,0};
      if(x==2) m.vertices[2].normal=glm::normalize(glm::vec3(.1f,1,0));
      m.indices={0,1,2};
    }
    Scene scene;
    WorldLighting world(scene,chunks);
    world.CaptureTerrain(chunks);
    SurfelLighting env;
    env.pathSamples=1;
    env.pathDepth=1;
    env.tiles=std::make_shared<TileRequest>();
    auto set=world.BakeTiles(.48f,env);
    REQUIRE(set);
    REQUIRE(set->preview);
    const auto& v=*set->preview;
    REQUIRE(TerrainCount(v)==6);
    REQUIRE(set->tiles);
    CHECK(set->tiles->projectedChunks==1);
    REQUIRE(v.terrain.size()==2);
    CHECK(v.terrain[0].x==1);
    CHECK(v.terrain[1].x==2);
    CHECK(v.terrain[1].first==3);
    for(unsigned i=3;i<6;++i) {
      // This gently curved face has a projection and a traced fallback.
      CHECK(v.texels[4*(8*14400+TerrainStart(v)+i)+3]==253);
      CHECK(set->tiles->index[TerrainStart(v)+i]>0);
    }
    return v.texels;
  };
  const auto forward=sample(false);
  CHECK(forward==sample(true));
}

TEST_CASE("35S adjoining chunks agree at the shared bend in both orders") {
  auto check=[](bool reverse) {
    Scene scene;
    ChunkMap chunks;
    for(int j=0;j<2;++j) {
      const int side=(j==int(reverse))?1:-1;
      auto& m=chunks[{side,0,0}].mesh;
      const glm::vec3 n(0,1,0),b=glm::normalize(glm::vec3(-.16f*side,1,0));
      m.vertices={{{0,0,0},n},{{0,0,.3f},n},{{.3f*side,.024f,0},b}};
      m.indices={0,side==1?1u:2u,side==1?2u:1u};
    }
    SurfelLighting env;
    env.pathSamples=8; env.pathDepth=1; env.smoothing=1;
    env.skyHorizon=env.skyTop=glm::vec3(.3f);
    env.tiles=std::make_shared<TileRequest>();
    WorldLighting world(scene,chunks);
    world.CaptureTerrain(chunks);
    const auto data=world.BakeTiles(.5f,env);
    REQUIRE(data);
    const auto& v=*data->preview;
    REQUIRE(TerrainCount(v)==6);
    auto base=4*(8*14400+TerrainStart(v));
    for(unsigned j=0;j<2;++j) {
      for(unsigned k=0;k<8;++k) CHECK(v.texels[base+k]==v.texels[base+k+12]);
      base+=4*14400*((v.pageCount+143)/144);
    }
    return v.texels;
  };
  const auto first=check(false);
  CHECK(first==check(true));
}

TEST_CASE("35W curved receiver denoising reduces short-path noise without creating energy") {
  // The sky reaches this gently curved floor indirectly via one wall.
  // Eight paths leave both bright hits and misses. The 12 cm bake spacing
  // is deliberately smaller than the 20 cm triangle edges.
  Scene scene;
  Object wall;
  wall.id=scene.NewId();
  wall.brushType=BrushType::Standalone;
  wall.transform.position={1.9f,1.2f,0};
  wall.transform.scale={.1f,2.4f,2.5f};
  scene.objects.push_back(wall);
  ChunkMap chunks;
  auto& mesh=chunks[{0,0,0}].mesh;
  constexpr unsigned side=11;
  for(unsigned z=0;z<side;++z) for(unsigned x=0;x<side;++x) {
    const float u=.2f*x-1.f;
    mesh.vertices.push_back({{u,.05f*u*u,.2f*z-1.f},glm::normalize(glm::vec3(-.1f*u,1,0))});
    if(x && z) {
      const auto i=z*side+x;
      mesh.indices.insert(mesh.indices.end(),{i-side-1,i-1,i,i-side-1,i,i-side});
    }
  }
  WorldLighting world(scene,chunks);
  world.CaptureTerrain(chunks);
  SurfelLighting env;
  env.pathSamples=8;
  env.pathDepth=1;
  env.skyTop=env.skyHorizon=glm::vec3(.4f);
  env.tiles=std::make_shared<TileRequest>();
  auto decode=[](uint16_t v) {return (std::exp2(TILE_LOG_STOPS*v/65535.)-1.)/TILE_LOG_SCALE;};
  for(float smoothing:{0.f,1.f}) {
    env.smoothing=smoothing;
    const auto result=world.BakeTiles(.12f,env);
    REQUIRE(result);
    const auto& field=*result->preview;
    const auto& views=*result->tiles;
    REQUIRE(TerrainCount(field)==side*side);
    double total=0,after=0,power=0,filteredPower=0;
    // Edge contrast catches angular noise even when the mean is unchanged.
    std::array<double,side*side> before{},smoothed{};
    double contrast=0,afterContrast=0;
    unsigned recovered=0;
    for(unsigned i=0;i<side*side;++i) {
      const auto id=views.index.at(TerrainStart(field)+i);
      REQUIRE(id>0);
      const auto& tap=views.values.at(id-1);
      const auto raw=decode(tap.raw[0]),filtered=decode(tap.filtered[0]);
      before[i]=raw;
      smoothed[i]=filtered;
      auto edge=[&](unsigned other) {
        const auto a=raw-before[other],b=filtered-smoothed[other];
        contrast+=a*a;
        afterContrast+=b*b;
      };
      if(i%side) edge(i-1);
      if(i>=side) edge(i-side);
      total+=raw; after+=filtered;
      power+=raw*raw; filteredPower+=filtered*filtered;
      recovered+=raw==0 && filtered>0;
    }
    REQUIRE(total>0);
    if(smoothing==0) {
      CHECK(recovered==0);
      CHECK(after==total);
      CHECK(filteredPower==power);
      CHECK(afterContrast==contrast);
    } else {
      // Pairwise flux preserves the sum up to the 16-bit diagnostic encoding.
      CHECK(std::abs(after-total)<.001*total);
      CHECK(recovered>0);
      CHECK(filteredPower<power);
      REQUIRE(contrast>0);
      CHECK(afterContrast<.5*contrast);
      CHECK(*std::max_element(smoothed.begin(),smoothed.end())<=
            *std::max_element(before.begin(),before.end()));
    }
  }
}

TEST_CASE("35W a divider blocks smoothing across edges of one continuous curved mesh") {
  Scene scene;
  auto box=[&](glm::vec3 p,glm::vec3 size) {
    Object object;
    object.id=scene.NewId();
    object.brushType=BrushType::Standalone;
    object.transform.position=p;
    object.transform.scale=size;
    scene.objects.push_back(object);
  };
  // Left room is sealed. The right has no roof and receives reflected sky.
  // The shared divider crosses every triangle, between the two endpoint
  // columns. Neither endpoint is buried or in contact with the divider.
  box({0,-.10f,0},{2.4f,.12f,2.4f});
  box({-.55f,1.5f,0},{1.11f,.1f,2.4f});
  box({0,.7f,0},{.02f,1.8f,2.4f});
  for(float s:{-1.f,1.f}) {
    box({1.05f*s,.7f,0},{.1f,1.8f,2.4f});
    box({0,.7f,1.05f*s},{2.4f,1.8f,.1f});
  }
  ChunkMap chunks;
  auto& m=chunks[{0,0,0}].mesh;
  for(unsigned j=0;j<=16;++j) {
    for(float s:{-1.f,1.f})
      m.vertices.push_back({{s*.15f,0,j*.1f-.8f},glm::normalize(glm::vec3(-s*.03f,1,0))});
    if(j) {
      const auto i=j*2;
      m.indices.insert(m.indices.end(),{i-2,i,i+1,i-2,i+1,i-1});
    }
  }
  WorldLighting world(scene,chunks);
  world.CaptureTerrain(chunks);
  SurfelLighting env;
  env.pathSamples=8;
  env.pathDepth=1;
  env.skyTop=env.skyHorizon=glm::vec3(.4f);
  env.tiles=std::make_shared<TileRequest>();
  env.smoothing=1;
  const auto result=world.BakeTiles(.4f,env);
  REQUIRE(result);
  const auto& v=*result->preview;
  REQUIRE(TerrainCount(v)==m.vertices.size());
  unsigned lit=0;
  for(unsigned i=0;i<m.vertices.size();++i) {
    const auto id=result->tiles->index.at(TerrainStart(v)+i);
    REQUIRE(id>0);
    const auto& tap=result->tiles->values.at(id-1);
    if(i%2) lit+=tap.raw[0]>0;
    else for(int c=0;c<3;++c) {
      CHECK(tap.raw[c]==0);
      CHECK(tap.filtered[c]==0);
    }
  }
  CHECK(lit>0);
}

TEST_CASE("35S staged bake and reload preserve the receiver mapping") {
  const auto* name=std::getenv("CARVER_CHECK_35S");
  if(!name) return;
  const std::string level(name);
  REQUIRE((level=="main" || level=="Test" || level=="BeaconCrag"));
  const auto stem=level+"35S";
  Scene scene;
  Layout layout;
  REQUIRE(LoadScene("build/Release/LightingChecks/"+stem+".scene.json",scene));
  REQUIRE(LoadLayout("build/Release/LightingChecks/"+stem+".carver.json",layout));
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  const auto& r=scene.render;
  const float spacing=.01f*r.pathBake.spacingCm;
  auto request=std::make_shared<TileRequest>();
  request->cache="build/Release/"+stem+".lighttiles";
  SurfelLighting env;
  env.tiles=request;
  env.sunDirection=SunDirection(r.sun);
  env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
  env.skyTop=r.sun.skyTop.rgb*r.ambient;
  env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
  env.ground=r.sun.ground.rgb*r.ambient;
  env.lights=scene.lights;
  env.smoothing=r.pathBake.smoothing;
  env.pathSamples=r.pathBake.samples;
  env.pathDepth=r.pathBake.bounces;
  env.automatic=true;
  env.captures=r.reflectionProbes;
  uint64_t checksum=0;
  for(bool restore:{false,true}) {
    WorldLighting world(scene,mesher.Chunks());
    world.CaptureTerrain(mesher.Chunks(),&scene,spacing,mesher.LastSdf().get());
    world.CapturePassages(mesher.LastSdf().get());
    request->readOnly=request->matchSettings=restore;
    auto result=world.SolveSurfels(spacing,env);
    REQUIRE(result);
    REQUIRE(result->tiles);
    REQUIRE(result->preview);
    const auto& v=*result->preview;
    const auto& stats=*result->tiles;
    REQUIRE(ValidSurfaceVolume(v));
    CHECK(TerrainCount(v)<=terrainLimit);
    if(restore) REQUIRE(stats.restored);
    uint64_t digest=1;
    for(auto b:v.texels) digest=(digest^b)*1099511628211ull;
    if(restore) CHECK(checksum==digest);
    checksum=digest;
    unsigned crowns=0;
    for(const auto& range:v.mappedImports) if(range.unit) {
      CHECK(range.first+range.count<=TerrainCount(v));
      for(const auto& o:scene.objects) if(o.id==range.owner && o.name=="Canopy") ++crowns;
    }
    if(level=="BeaconCrag") CHECK(crowns==12);
    if(!restore) {
      SkyVisibilitySettings sky;
      sky.cell=.5f;
      sky.maxCells=500000;
      SkyVisibilityStats skyStats;
      SkyUpdate update;
      REQUIRE(world.Bake(env.sunDirection,sky,nullptr,skyStats,update,"build/Release/"+stem+".lighting"));
      CHECK_FALSE(skyStats.writeFailed);
    }
    MESSAGE(level<<" vertices "<<TerrainCount(v)<<" crowns "<<crowns<<" weak "<<stats.weakFaces<<" / "<<stats.testedFaces<<" LOD "<<stats.lodChunks<<" / "<<v.terrain.size()<<" probe misses "<<result->probePageMisses<<" / "<<result->count);
    REQUIRE(result->reflections);
    const auto& field=*result->reflections;
    REQUIRE(field.Valid());
    if(level=="Test") {
      // This fixture crosses both the old hash quota and the 16-bit
      // address boundary. Check the entire map on bake and cold load.
      CHECK(stats.projectedChunks==0);
      unsigned expected=0;
      for(const auto& [key,chunk]:mesher.Chunks())
        if(!chunk.mesh.indices.empty()) expected+=unsigned(chunk.mesh.vertices.size());
      CHECK(stats.mappedVertices==expected);
      // Test the authored bend independently of how the solver samples it.
      const auto route=std::find_if(layout.passages.begin(),layout.passages.end(),
          [](const Passage& p){return p.from==9 && p.to==1;});
      REQUIRE(route!=layout.passages.end());
      REQUIRE_FALSE(route->points.empty());
      const auto eye=route->points.front().pos+glm::vec3(0,1.4f,0);
      bool covered=false;
      for(unsigned k=0;k<field.count;++k) {
        const auto* rows=field.data.data()+4*k;
        if(field.placement[k].type!=ReflectionField::Space::Passage || !field.carverHits[k]) continue;
        const glm::vec3 origin(rows[0]), center(rows[1].w,rows[2].w,rows[3].w);
        float edge=0;
        for(unsigned axis=1;axis<=3;++axis)
          edge=std::max(edge,std::abs(glm::dot(eye-center,glm::vec3(rows[axis]))));
        float reach=glm::distance(eye,origin);
        if(edge<.8f && (reach<.001f || !world.Occluded(origin,(eye-origin)/reach,reach))) {
          MESSAGE("9 to 1 passage capture "<<k<<" distance "<<reach<<" box edge "<<edge);
          covered=true;
        }
      }
      CHECK(covered);
    }
    if(!restore) for(unsigned k=0;k<field.count;++k) {
      const auto p=field.data[4*k];
      MESSAGE("Capture "<<k<<" at "<<p.x<<","<<p.y<<","<<p.z);
    }
  }
}

TEST_CASE("35R static sphere and curved tunnel retain their original vertices") {
  const auto* check=std::getenv("CARVER_WALL_CHECK");
  if(!check) return;
  const bool probes=std::string_view(check)=="probes";
  const bool budget=std::string_view(check)=="budget";
  const bool tunnel=std::string_view(check)=="tunnel";
  if(!probes && !budget && !tunnel && std::string_view(check)!="sphere") return;
  Scene scene;
  Layout layout;
  const std::string test=tunnel?"build/Release/LightingChecks/TestBore":"build/Release/LightingChecks/TestRStage";
  REQUIRE(LoadScene(test+".scene.json",scene));
  REQUIRE(LoadLayout(test+".carver.json",layout));
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  const auto& r=scene.render;
  if(budget) {
    using Coord=std::array<float,3>;
    std::map<std::pair<Coord,Coord>,unsigned> edges;
    std::map<int,std::array<unsigned,4>> bins;
    unsigned total=0,curved=0,sealed=0;
    for(const auto& [key,c]:mesher.Chunks()) {
      const auto& m=c.mesh;
      bool bent=false;
      unsigned inside=0;
      for(const auto& v:m.vertices) inside+=!mesher.LastSdf()->ExteriorAir(v.position+v.normal*.09f);
      for(size_t j=0;j<m.indices.size();++j) {
        auto a=m.indices[j],b=m.indices[j%3==2?j-2:j+1];
        const auto &v=m.vertices[a],&w=m.vertices[b];
        bent|=glm::dot(v.normal,w.normal)<.9999f;
        Coord p{v.position.x,v.position.y,v.position.z},q{w.position.x,w.position.y,w.position.z};
        if(p!=q) ++edges[std::minmax(p,q)];
      }
      const auto n=unsigned(m.vertices.size());
      auto& bin=bins[key.x];
      bin[0]+=n; bin[1]+=bent?n:0; bin[2]+=inside; ++bin[3];
      total+=n;curved+=bent?n:0;sealed+=inside;
    }
    unsigned open=0, local=0;
    for(const auto& [edge,n]:edges) if(n==1) {
      ++open;
      auto [x,y,z]=edge.first;
      if(x>12 && x<26 && z<-32 && z>-47) ++local;
    }
    for(const auto& [x,b]:bins) MESSAGE(x<<" "<<b[0]<<" curved "<<b[1]<<" interior "<<b[2]<<" in "<<b[3]);
    MESSAGE("Total "<<total<<" curved "<<curved<<" interior "<<sealed<<" open "<<open<<" tunnel open "<<local);
    CHECK(local==0);
    CHECK(total>legacyTerrainLimit);
    return;
  }
  const float spacing=(tunnel || probes)?.64f:r.pathBake.spacingCm*.01f;
  auto request=std::make_shared<TileRequest>();
  request->cache=probes?"build/Release/TestRNew.lighttiles":tunnel?"build/Release/TestBore.lighttiles":"build/Release/TestRCurved.lighttiles";
  SurfelLighting env;
  env.tiles=request;
  env.sunDirection=SunDirection(r.sun);
  env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
  env.skyTop=r.sun.skyTop.rgb*r.ambient;
  env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
  env.ground=r.sun.ground.rgb*r.ambient;
  env.lights=scene.lights;
  env.smoothing=r.pathBake.smoothing;
  env.pathSamples=r.pathBake.samples;
  env.pathDepth=r.pathBake.bounces;
  for(bool restore:{false,true}) {
    if(probes && !restore) continue;
    WorldLighting world(scene,mesher.Chunks());
    world.CaptureTerrain(mesher.Chunks(),&scene,spacing,mesher.LastSdf().get(),probes ? bakefile::curves:bakefile::current);
    request->readOnly=request->matchSettings=restore;
    env.automatic=true;
    if(!probes) env.captures=r.reflectionProbes;
    auto result=world.SolveSurfels(spacing,env);
    REQUIRE(result);
    REQUIRE(result->tiles);
    REQUIRE(result->reflections);
    const auto& field=*result->reflections;
    REQUIRE(field.Valid());
    MESSAGE("Donor misses "<<result->probePageMisses<<" / "<<result->count);
    CHECK(result->probePageMisses*100<result->count);
    bool coversRoom=false;
    for(unsigned k=0;k<field.count;++k) {
      const auto p=field.data[4*k];
      if(!p.w && glm::distance(glm::vec3(p),glm::vec3(-20,.44f,-15))<6.f) coversRoom=true;
      unsigned hits=0,black=0;
      for(unsigned face=0;face<6;++face) for(unsigned u=0;u<field.side*field.side;++u) {
        const auto c=field.data[field.header+field.stride*k+face*field.faceSize+u];
        if(c.w<60000) { ++hits; black+=c.x+c.y+c.z<1e-6f; }
      }
      MESSAGE("Probe "<<k<<" at "<<p.x<<","<<p.y<<","<<p.z<<" dark hits "<<black<<"/"<<hits);
    }
    CHECK(coversRoom);
    if(restore) REQUIRE(result->tiles->restored);
    const auto& v=*result->preview;
    REQUIRE(ValidSurfaceVolume(v));
    CHECK(TerrainCount(v)<=terrainLimit);
    MESSAGE("Mapped "<<v.mappedImports.size()<<" models and "<<v.terrain.size()<<" terrain chunks, "<<v.texels.size()<<" bytes");
    unsigned entrance=0,missing=0;
    for(const auto& [key,c]:mesher.Chunks()) {
      const bool mapped=std::any_of(v.terrain.begin(),v.terrain.end(),[&](const auto& a){
        return a.x==key.x && a.y==key.y && a.z==key.z;
      });
      for(const auto& vert:c.mesh.vertices) {
        const auto p=vert.position;
        if(p.x<12 || p.x>25 || p.z<-45 || p.z>-35 || p.y>5 ||
           mesher.LastSdf()->ExteriorAir(p+.08f*vert.normal)) continue;
        ++entrance;
        missing+=!mapped;
      }
    }
    MESSAGE("Entrance "<<entrance<<" vertices, "<<missing<<" unmapped");
    REQUIRE(entrance>100);
    CHECK(missing==0);
    bool brush=false,found=false,bore=false;
    for(const auto& range:v.mappedImports) {
      MESSAGE("Object "<<range.owner<<" with "<<range.count<<" samples");
      if(range.owner==33) found=true;
      if(range.owner==6 && range.brush && range.refined) {
        bore=true;
        const auto& mesh=*range.refined;
        const auto& table=*result->tiles;
        const auto base=TerrainStart(v)+range.first;
        unsigned pairs=0;
        double raw=0,filtered=0;
        for(size_t j=0;j<mesh.indices.size();++j) {
          auto i=mesh.indices[j],k=mesh.indices[j%3==2?j-2:j+1];
          if(glm::distance(mesh.vertices[i].position,mesh.vertices[k].position)>.02f) continue;
          const auto& a=table.values.at(table.index.at(base+i)-1);
          const auto& b=table.values.at(table.index.at(base+k)-1);
          for(int c=0;c<3;++c) {
            raw+=std::abs(int(a.raw[c])-int(b.raw[c]));
            filtered+=std::abs(int(a.filtered[c])-int(b.filtered[c]));
          }
          ++pairs;
        }
        REQUIRE(pairs>0);
        MESSAGE("Edges under 2 cm "<<pairs<<" mean encoded contrast raw "<<raw/(3*pairs)
                <<" filtered "<<filtered/(3*pairs));
      }
      if(range.brush && range.owner==16 && range.count==1284) brush=true;
      REQUIRE(range.first+range.count<=TerrainCount(v));
      for(unsigned i=0;i<range.count;++i) {
        const auto offset=TerrainStart(v)+range.first+i;
        REQUIRE(result->tiles->index[offset]>0);
        REQUIRE(v.texels[4*(8*14400+offset)+3]==255);
      }
    }
    REQUIRE(found);
    CHECK(brush==!probes);
    if(tunnel) CHECK(bore);
  }
}

TEST_CASE("Main Carver receiver coverage on curved walls") {
  const auto* check=std::getenv("CARVER_WALL_CHECK");
  if(!check) return;
  Scene scene;
  Layout layout;
  REQUIRE(LoadScene("levels/main.scene.json",scene));
  REQUIRE(LoadLayout("levels/main.carver.json",layout));
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  WorldLighting world(scene,mesher.Chunks());
  auto request=std::make_shared<TileRequest>();
  const bool saved=std::string_view(check)=="saved";
  const bool rawOnly=std::string_view(check)=="raw";
  const bool latest=std::string_view(check)=="latest";
  const bool chamber=latest || std::string_view(check)=="chamber23";
  const bool authored=chamber || std::string_view(check)=="authored";
  const bool full=authored || rawOnly || std::string_view(check)=="full";
  if(latest) request->cache="build/Release/MainRCurved.lighttiles";
  else if(chamber) request->cache="build/Release/MainRStage.lighttiles";
  else if(full) request->cache=authored?"build/Release/MainQAuthored.lighttiles":"build/Release/MainQ.lighttiles";
  if(saved) {
    request->cache="levels/main.scene.json.lighttiles";
    request->readOnly=true;
  }
  const auto& r=scene.render;
  SurfelLighting env;
  env.tiles=request;
  env.sunDirection=SunDirection(r.sun);
  env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
  env.skyTop=r.sun.skyTop.rgb*r.ambient;
  env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
  env.ground=r.sun.ground.rgb*r.ambient;
  env.lights=scene.lights;
  env.smoothing=rawOnly?0.f:r.pathBake.smoothing;
  env.pathSamples=authored?r.pathBake.samples:(full?128:4);
  env.pathDepth=authored?r.pathBake.bounces:4;
  const float spacing=authored?r.pathBake.spacingCm*.01f:.64f;
  bakefile::Header header{};
  const bool prior=saved && bakefile::ReadHeader(request->cache,header);
  world.CaptureTerrain(mesher.Chunks(),!prior || header.version>=bakefile::precise ? &scene:nullptr,
    prior?header.spacing:spacing,mesher.LastSdf().get(),prior ? header.version:bakefile::current);
  auto result=world.BakeTiles(spacing,env);
  REQUIRE(result);
  if(!full) REQUIRE(result->tiles->restored==saved);
  if(full) {
    request->readOnly=request->matchSettings=true;
    const auto warm=world.BakeTiles(spacing,env);
    REQUIRE(warm);
    REQUIRE(warm->tiles->restored);
    CHECK(warm->preview->texels==result->preview->texels);
    CHECK(warm->tiles->mappedVertices==result->tiles->mappedVertices);
    CHECK(warm->tiles->lodChunks==result->tiles->lodChunks);
    CHECK(warm->preview->terrain.size()==result->preview->terrain.size());
  }
  const auto& v=*result->preview;
  const auto& metrics=*result->tiles;
  MESSAGE("Terrain vertices mapped/traced/repaired "<<metrics.mappedVertices<<" / "<<metrics.tracedVertices<<" / "<<metrics.repairedVertices
     <<"  weak/tested "<<metrics.weakFaces<<" / "<<metrics.testedFaces<<" LOD chunks "<<metrics.lodChunks<<" / "<<v.terrain.size());
  if(!saved) {
    CHECK(metrics.mappedVertices>0);
    CHECK(metrics.lodChunks>0);
    CHECK(metrics.mappedVertices==TerrainCount(v));
    CHECK(TerrainCount(v)<=terrainLimit);
  }
  bakefile::Header original{};
  if(saved && bakefile::ReadHeader(request->cache,original) && original.digest==0x7053b9e0dc1fbf67ull) {
    // Regression coordinates in the signed grid of the archived 64 cm room.
    // Same tangent plane, 0.71 mm apart, straddling the old 1% cutoff.
    REQUIRE(original.version==bakefile::sheets);
    REQUIRE(TileDetailSlots(v)>0);
    const glm::vec3 n(-.78212833f,-.49534794f,-.37802869f);
    const glm::vec3 a(78.8531746f,24.6468254f,30.5119048f),b(78.8536579f,24.6468254f,30.5109048f);
    SurfelLight l,r;
    TileReconstruction left,right;
    REQUIRE(ReadSurfacePage(v,v.origin+a*v.cell,n,0,l,true,&left));
    REQUIRE(ReadSurfacePage(v,v.origin+b*v.cell,n,0,r,true,&right));
    MESSAGE("Saved boundary support / coverage "<<left.support<<" "<<right.support<<" / "<<left.coverage<<" "<<right.coverage);
    CHECK(left.coverage>.99f);
    CHECK(right.coverage>.99f);
    CHECK(glm::length((l.first+l.second)*left.coverage-(r.first+r.second)*right.coverage)<.02f);
  }
  if(authored) {
    REQUIRE(ValidSurfaceVolume(v));
    CHECK(result->targetSpacing==spacing);
    MESSAGE("Authored spacing "<<spacing<<" m, pages "<<v.pageCount<<" atlas bytes "<<v.texels.size());
    return;
  }
  auto diagnostic=v;
  auto* data=diagnostic.texels.data();
  auto& views=*result->tiles;
  size_t raw=0,lit=0;
  for(unsigned i=0;i<32768;++i) {
    unsigned tag,owner;
    std::memcpy(&tag,data+12*i+8,4);
    std::memcpy(&owner,data+12*i+4,4);
    if(owner || (tag>>19)!=1) continue;
    tag&=0x77fff;
    std::memcpy(data+12*i+8,&tag,4);
    const unsigned page=(tag&65535)-1;
    for(unsigned k=0;k<100;++k) {
      const auto pixel=page/144*14400+(page/12%12*10+k/10)*120+page%12*10+k%10;
      const auto id=views.index[pixel];
      if(!id) continue;
      const auto& rgb=views.values[id-1].raw;
      ++raw;
      if(rgb[0] || rgb[1] || rgb[2]) ++lit;
      data[4*(8*14400+pixel)+3]=255;
    }
  }
  struct Counts {size_t total=0,base=0,full=0,smooth=0,relaxed=0,recoveredLit=0;};
  Counts walls,floor;
  DisplayCoverage curved,flat;
  for(auto& [_,chunk]:mesher.Chunks()) {
    const auto& m=chunk.mesh;
    for(size_t i=0;i<m.indices.size();i+=3) {
      auto& a=m.vertices[m.indices[i]];
      auto& b=m.vertices[m.indices[i+1]];
      auto& c=m.vertices[m.indices[i+2]];
      auto n=glm::cross(b.position-a.position,c.position-a.position);
      if(glm::length(n)<1e-7f) continue;
      n=glm::normalize(n);
      const auto smooth=glm::normalize(a.normal+b.normal+c.normal);
      if(glm::dot(n,smooth)<0) n=-n;
      auto& count=n.y>.9999f?floor:walls;
      (n.y>.9999f?flat:curved).Add(v,a.position,b.position,c.position,n,0);
      for(auto p:{(a.position+b.position+c.position)/3.f,.49f*(a.position+b.position)+.02f*c.position}) {
        SurfelLight light;
        ++count.total;
        count.base+=ReadSurfacePage(v,p,n,0,light,false);
        const bool hit=ReadSurfacePage(v,p,n,0,light);
        count.full+=hit;
        count.smooth+=ReadSurfacePage(v,p,smooth,0,light);
        if(ReadSurfacePage(diagnostic,p,n,0,light)) {
          ++count.relaxed;
          if(!hit && glm::length(light.first+light.second)>0) ++count.recoveredLit;
        }
      }
    }
  }
  MESSAGE("Raw nonzero / packed terrain taps "<<lit<<" / "<<raw);
  for(auto& s:{walls,floor})
    MESSAGE("total / base / with detail / smooth / diagnostic / recovered lit "<<s.total<<" / "<<s.base<<" / "<<s.full<<" / "<<s.smooth<<" / "<<s.relaxed<<" / "<<s.recoveredLit);
  REQUIRE(walls.total>0);
  curved.Report();
  flat.Report();
  const auto detailSlots=TileDetailSlots(v);
  REQUIRE(detailSlots<=65536u);
  REQUIRE(views.index.size()>=3*detailSlots);
  unsigned chosen=0,smoothed=0;
  for(auto j=views.index.size()-3*detailSlots;j<views.index.size();j+=3) {
    const unsigned id=views.index[j+2];
    if(!id) continue;
    ++chosen;
    const auto& s=views.values.at(id-1);
    smoothed+=std::memcmp(s.raw,s.filtered,sizeof(s.raw))!=0;
  }
  MESSAGE("Detail samples / changed by filter / paths restored = "<<chosen<<" / "<<smoothed<<" / "<<views.resumed);
  CHECK(chosen<=detailSlots*4/5);
  if(!saved) {
    if(env.smoothing>0) CHECK(smoothed>0);
    else CHECK(smoothed==0);
    CHECK(curved.shown>.97*curved.area);
    CHECK(flat.shown>.99*flat.area);
  }
  if(!saved) {
    CHECK(walls.full>.95*walls.total);
    CHECK(floor.full>.99*floor.total);
  }
}

TEST_CASE("Imported static mesh clusters preserve slots and make complete camera cuts") {
  MeshData grid;
  for(unsigned y=0;y<=32;++y) for(unsigned x=0;x<=32;++x)
    grid.vertices.push_back({{float(x),float(y),0},{0,0,1}});
  for(unsigned y=0;y<32;++y) for(unsigned x=0;x<32;++x) {
    auto a=33*y+x;
    grid.indices.insert(grid.indices.end(),{a,a+1,a+33,a+1,a+34,a+33});
  }
  const auto original=grid.indices;
  std::array<ModelSlot,2> slots{};
  slots[0].count=slots[1].count=unsigned(original.size()/2);
  ClusterLod lod;
  lod.BuildImported(grid,slots);
  CHECK(grid.indices==original);
  const auto base=unsigned(original.size());
  auto border=[&](unsigned offset,unsigned count) {
    std::set<std::pair<unsigned,unsigned>> edges;
    for(unsigned i=0;i<count;i+=3) for(unsigned j=0;j<3;++j) {
      auto a=lod.extra.at(offset-base+i+j),b=lod.extra.at(offset-base+i+(j+1)%3);
      auto e=std::minmax(a,b);
      if(!edges.erase(e)) edges.insert(e);
    }
    return edges;
  };
  glm::mat4 model(1);
  model[0]={-3.f,1.f,.25f,0};
  model[1]={-.5f,2.f,0.f,0};
  model[2]={.2f,0.f,.4f,0};
  model[3]={23,-11,2,1};
  const float stretch=ClusterLod::ErrorScale(model);
  for(int j=0;j<32;++j) {
    auto v=glm::normalize(glm::vec3(std::cos(float(j)),std::sin(float(j)),.02f*j));
    CHECK(glm::length(glm::mat3(model)*v)<=stretch);
  }
  for(auto first:{0u,slots[0].count}) {
    auto group=ClusterLod::Match(lod.ranges,first,slots[0].count);
    REQUIRE(group.size()>8);
    for(auto& r:group) {
      if(r.depth) CHECK(border(r.first,r.count)==border(r.coarseFirst,r.coarseCount));
      if(r.parent) {
        REQUIRE(r.parent<=group.size());
        const auto& parent=group[r.parent-1];
        CHECK(parent.error>=r.error);
        CHECK(glm::all(glm::lessThanEqual(parent.lo,r.lo)));
        CHECK(glm::all(glm::greaterThanEqual(parent.hi,r.hi)));
      }
      glm::vec3 lo,hi;
      ClusterLod::WorldBounds(r,model,lo,hi);
      for(unsigned i=0;i<r.count;++i) {
        const auto p=glm::vec3(model*glm::vec4(grid.vertices[lod.extra.at(r.first-base+i)].position,1));
        REQUIRE(glm::all(glm::greaterThanEqual(p,lo)));
        REQUIRE(glm::all(glm::lessThanEqual(p,hi)));
      }
    }
  }
  lod.BuildImported(grid,slots,slots[0].count*4);
  CHECK(lod.extra.size()==slots[0].count);
  CHECK(ClusterLod::Match(lod.ranges,slots[0].count,slots[0].count).empty());
  lod.BuildImported(grid,slots,ClusterLod::importBudget,1);
  CHECK(lod.ranges.empty());
  lod.BuildImported(grid,slots,0);
  CHECK(lod.ranges.empty());
  grid.skin=std::make_shared<Skeleton>();
  lod.BuildImported(grid,slots);
  CHECK(lod.ranges.empty());
  grid.skin.reset();
  grid.indices.back()=UINT32_MAX;
  lod.BuildImported(grid,slots);
  CHECK(lod.ranges.empty());
  grid.indices=original;
  slots[1].count-=3;
  lod.BuildImported(grid,slots);
  CHECK(lod.ranges.empty());
}

TEST_CASE("Sponza imported GPU cluster inputs and 1080p camera cuts") {
  if(!std::getenv("CARVER_CHECK_SPONZA_CLUSTERS")) return;
  Scene s;
  REQUIRE(LoadScene("levels/Sponza.scene.json",s));
  const auto& o=s.objects.at(0);
  REQUIRE(o.mobility==Mobility::Static);
  const auto* asset=FindModel(s,o.model);
  REQUIRE(asset);
  const auto* mesh=asset->Geometry();
  REQUIRE(mesh);
  const auto model=ToMatrix(o.transform);
  const auto pages=s.materials.Pages();
  REQUIRE(pages);
  ClusterLod lod;
  lod.BuildImported(*mesh,asset->slots);
  REQUIRE(lod.ranges.size()<=ClusterLod::limit);
  REQUIRE(lod.extra.size()*4<=ClusterLod::importBudget);
  size_t charged=0;
  unsigned leaves=0,parents=0,groups=0,first=0,excluded=0,whole=0;
  glm::vec3 lo(1e30f),hi(-1e30f);
  for(const auto& v:mesh->vertices) {
    const auto p=glm::vec3(model*glm::vec4(v.position,1));
    lo=glm::min(lo,p); hi=glm::max(hi,p);
  }
  const auto center=(lo+hi)*.5f;
  const float radius=glm::length(hi-lo)*.5f;
  const auto prefix=unsigned(mesh->indices.size());
  using Tri=std::array<uint32_t,3>;
  std::vector<ClusterRange> ranges;
  for(const auto& slot:asset->slots) {
    auto group=ClusterLod::Match(lod.ranges,first,slot.count);
    auto material=s.materials.Resolve(o.SlotName(slot.key,slot.material),o.albedo.rgb,
      Projection::Authored,int(o.shape),model,*pages).params;
    const bool opaque=material.variation.w>=0 && material.variation.w<1 && material.tint.a>=1;
    if(!opaque) ++excluded;
    if(group.empty() || !opaque) whole+=slot.count/3;
    if(!group.empty()) {
      std::vector<Tri> src,sorted;
      for(unsigned i=first;i<first+slot.count;i+=3)
        src.push_back({mesh->indices[i],mesh->indices[i+1],mesh->indices[i+2]});
      const auto base=unsigned(ranges.size());
      for(auto r:group) {
        charged+=r.extraBytes;
        REQUIRE(r.first>=prefix);
        REQUIRE(r.first+r.count<=prefix+lod.extra.size());
        if(!r.depth) for(unsigned j=r.first-prefix;j<r.first-prefix+r.count;j+=3)
          sorted.push_back({lod.extra[j],lod.extra[j+1],lod.extra[j+2]});
        if(!opaque) continue;
        if(r.depth) ++parents; else ++leaves;
        if(r.parent) {
          REQUIRE(r.parent<=group.size());
          REQUIRE(group[r.parent-1].error>=r.error);
          r.parent+=base;
        }
        glm::vec3 a,b;
        ClusterLod::WorldBounds(r,model,a,b);
        r.lo=a; r.hi=b; r.error*=ClusterLod::ErrorScale(model);
        ranges.push_back(r);
      }
      std::sort(src.begin(),src.end());
      std::sort(sorted.begin(),sorted.end());
      REQUIRE(src==sorted);
      if(opaque) ++groups;
    }
    first+=slot.count;
  }
  CHECK(first==prefix);
  CHECK(charged==lod.extra.size()*4);
  REQUIRE(groups>1);
  REQUIRE(parents>0);
  MESSAGE("Sponza slots / clustered opaque / excluded / leaves / parents / extra bytes = "
    <<asset->slots.size()<<" / "<<groups<<" / "<<excluded<<" / "<<leaves<<" / "<<parents<<" / "<<charged);
  const float scale=ClusterLod::ErrorScale(model);
  CHECK(scale>0);
  for(int view=0;view<3;++view) {
    Camera camera;
    camera.position=view==0?glm::vec3(center.x+.25f*radius,lo.y+2.f,center.z):
      center+glm::vec3(view==1?2.f*radius:8.f*radius,0,0);
    camera.yawDeg=90;
    const auto proj=camera.Projection(1920.f/1080);
    const auto vp=proj*camera.View();
    // Match scene_cull.hlsl including conservative partial near crossings.
    auto visible=[&](const ClusterRange& r) {
      glm::vec2 depths(-1e30f),low(1e30f),high(-1e30f);
      bool crossing=false;
      for(int j=0;j<8;++j) {
        auto q=vp*glm::vec4((j&1)?r.hi.x:r.lo.x,(j&2)?r.hi.y:r.lo.y,(j&4)?r.hi.z:r.lo.z,1);
        depths=glm::max(depths,glm::vec2(q.z,q.w-q.z));
        crossing|=!(q.w>.0001f && q.z>0 && q.z<q.w);
        const auto p=glm::vec2(q)/std::max(q.w,.0001f);
        low=glm::min(low,p); high=glm::max(high,p);
      }
      if(depths.x<-.00001f || depths.y<-.00001f) return false;
      return crossing || (low.x<=1.0001f && low.y<=1.0001f && high.x>=-1.0001f && high.y>=-1.0001f);
    };
    const auto frustum=Frustum::FromViewProjection(vp);
    unsigned ordinary=0;
    for(bool tiled:{false,true}) {
      const auto flags=SceneTable::ClusterFlags(true,tiled);
      CHECK((flags&SceneTable::linked)==0);
      CHECK(SceneTable::ClusterFlags(false,tiled)==0);
      auto accepts=[&](const ClusterRange& r) {
        if(!r.depth || (flags&SceneTable::keepLeaves)) return false;
        float nearW=1e30f;
        for(int j=0;j<8;++j) {
          auto q=vp*glm::vec4((j&1)?r.hi.x:r.lo.x,(j&2)?r.hi.y:r.lo.y,(j&4)?r.hi.z:r.lo.z,1);
          if(!(q.w>.0001f && q.z>0 && q.z<q.w)) return false;
          nearW=std::min(nearW,q.w);
        }
        return SceneTable::Coarse(nearW,r.error,540*std::abs(proj[1][1]),1);
      };
      unsigned tris=whole,culled=0,coarse=0,full=whole;
      std::vector<unsigned char> cover(lod.extra.size()/3);
      for(auto& r:ranges) {
        if((r.depth && !accepts(r)) || (r.parent && accepts(ranges.at(r.parent-1)))) continue;
        full+=r.count/3;
        for(unsigned k=0;k<r.count;k+=3) ++cover.at((r.first-prefix+k)/3);
        if(!visible(r)) {
          ++culled;
          // Brute force against all source vertices of a rejected region.
          bool separated=false;
          for(const auto& plane:frustum.planes) {
            bool outside=true;
            for(unsigned k=0;k<r.count && outside;++k) {
              auto point=mesh->vertices[lod.extra.at(r.first-prefix+k)].position;
              outside=glm::dot(plane,model*glm::vec4(point,1))<0;
            }
            if(outside) {separated=true;break;}
          }
          REQUIRE(separated);
          continue;
        }
        if(r.depth) ++coarse;
        tris+=(r.depth?r.coarseCount:r.count)/3;
      }
      CHECK(full==prefix/3);
      bool exact=true;
      for(auto& r:ranges) if(!r.depth) for(unsigned i=0;i<r.count;i+=3)
        exact&=cover.at((r.first-prefix+i)/3)==1;
      CHECK(exact);
      MESSAGE("camera / source triangles / after frustum and LOD / rejected regions / proxies = "
        <<view<<" / "<<full<<" / "<<tris<<" / "<<culled<<" / "<<coarse);
      if(!view) CHECK(culled>0);
      if(tiled) {
        CHECK(coarse==0);
        CHECK(tris<=full);
        MESSAGE("Baked leaf triangle delta at 1080p = "<<int(tris)-int(ordinary));
      } else {
        ordinary=tris;
        if(view==2) {CHECK(coarse>0); CHECK(tris<full);}
      }
    }
  }
}

TEST_CASE("37D layer visibility is editorial and support dependencies are local")
{
  auto l=Ground();
  auto& path=Trail(l,1.f);
  path.terrain.relative=true;
  path.layer.support=l.shapes.front().id;
  const auto road=path.id;
  auto distant=l.shapes.front();
  distant.id=l.NewId();
  distant.pos={200,4,0};
  l.shapes.push_back(distant);
  const TerrainField initial(l);
  REQUIRE(initial.Find(road));
  REQUIRE(initial.Find(distant.id));
  const auto remoteKey=initial.Find(distant.id)->key;
  const auto originalKey=initial.Find(road)->key;
  auto& support=l.shapes.front();
  support.layer.visible=false;
  support.layer.locked=true;
  CHECK_FALSE(support.Editable());
  const TerrainField hidden(l);
  REQUIRE(hidden.Find(road));
  CHECK(hidden.Find(road)->key==originalKey);
  CHECK(hidden.Find(support.id)->key==initial.Find(support.id)->key);

  support.layer.strength=.5f;
  const TerrainField reduced(l);
  REQUIRE(reduced.Find(road));
  CHECK(reduced.Find(road)->key!=originalKey);
  CHECK(reduced.Find(road)->points.front().y==doctest::Approx(-4.f));
  CHECK(reduced.Find(distant.id)->key==remoteKey);
  support.layer.enabled=false;
  const TerrainField muted(l);
  CHECK_FALSE(muted.Find(support.id));
  CHECK_FALSE(muted.Find(road));
  CHECK(muted.Find(distant.id)->key==remoteKey);
  const auto restored=json(l).get<Layout>();
  REQUIRE(restored.FindShape(road));
  CHECK(restored.FindShape(road)->layer.support==support.id);
  CHECK_FALSE(restored.shapes.front().Active());
  auto legacy=json(support);
  legacy.erase("layer");
  CHECK(legacy.get<Shape>().Active());
  CHECK(legacy.get<Shape>().Editable());
}

TEST_CASE("37G terrain snow blends the same diffuse layers for bake hits and respects overrides")
{
  Scene scene;
  auto& rock=scene.materials.entries.emplace_back();
  rock.name="Slate";
  rock.baseColor.rgb={.2f,.1f,.1f};
  scene.materials.rock=rock.name;
  auto& snow=scene.materials.entries.emplace_back();
  snow.name="Snow";
  snow.baseColor.rgb={.8f,.8f,.8f};
  auto& config=scene.materials.snow;
  config.enabled=true;
  config.material=snow.name;
  config.elevation=0;
  config.transition=2;
  const auto layer=scene.materials.ResolveSnow(*scene.materials.Pages());
  REQUIRE(layer.Enabled());
  CHECK(layer.Weight(0,1)==doctest::Approx(.5f));
  CHECK(layer.Weight(5,0)==0);
  CHECK(layer.Weight(5,-1)==0);
  auto library=json(scene.materials).get<MaterialLibrary>();
  CHECK(library.snow.material=="Snow");
  CHECK(library.snow.enabled);
  ChunkMap chunks;
  auto& chunk=chunks[{0,0,0}];
  chunk.mesh.vertices={{{-1,0,-1},{0,1,0}},{{0,0,1},{0,1,0}},{{1,0,-1},{0,1,0}}};
  chunk.mesh.indices={0,1,2};
  auto sample=[&]() {
    WorldLighting world(scene,chunks);
    CHECK(world.Prepare());
    glm::vec3 normal{},color{};
    float distance=3.f;
    CHECK(world.ClosestSurface({0,1,0},{0,-1,0},distance,normal,color));
    return color.r;
  };
  CHECK(sample()==doctest::Approx(.5f));
  config.elevation=-2;
  CHECK(sample()==doctest::Approx(.8f));
  for (auto& v:chunk.mesh.vertices) v.normal=glm::normalize(glm::vec3(1,.1f,0));
  CHECK(sample()==doctest::Approx(.2f));
  for (auto& v:chunk.mesh.vertices) v.normal={0,1,0};
  chunk.terrainSlots.push_back({0,3,"Slate"});
  CHECK(sample()==doctest::Approx(.2f));
  config.enabled=false;
  chunk.terrainSlots.clear();
  CHECK(sample()==doctest::Approx(.2f));
}
