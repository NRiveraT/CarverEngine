// One order and one cut for rock and buildings.
#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/LevelFiles.h>
#include <carver/Sdf.h>
#include <carver/SharedCuts.h>
#include <carver/WorldLighting.h>
#include <engine/scene/Picking.h>
#include <engine/scene/Scene.h>
#include <live/LevelCommands.h>

#include <glm/gtx/intersect.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace cave;
using namespace cave::carver;

namespace {
uint64_t Fold(uint64_t h, const void* data, size_t n)
{
  const auto* b = static_cast<const unsigned char*>(data);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

std::vector<std::string> Levels()
{
  std::vector<std::string> out;
  for (const auto& f : std::filesystem::directory_iterator("levels")) {
    const auto name = f.path().filename().string();
    if (const auto at = name.find(".scene.json"); at != std::string::npos && at + 11 == name.size()) out.push_back("levels/" + name.substr(0, at));
  }
  std::sort(out.begin(), out.end());
  return out;
}

bool Load(const std::string& stem, Scene& scene, Layout& layout)
{
  std::string message;
  return LevelFiles{stem + ".scene.json", stem + ".carver.json"}.Load(scene, layout, message);
}
} // namespace

// CARVER_LEVEL_HASHES=<file> writes one line per level: every triangle of the rock and of the buildings. Run it with two
// versions of the engine and compare the files.
TEST_CASE("Hashes of all levels" * doctest::skip(!std::getenv("CARVER_LEVEL_HASHES")))
{
  std::ofstream out(std::getenv("CARVER_LEVEL_HASHES"));
  for (const auto& stem : Levels()) {
    Scene scene;
    Layout layout;
    if (!Load(stem, scene, layout)) { out << stem << " does not load\n"; continue; }
    CaveMesher mesher;
    mesher.Update(layout, scene.rockPaint);
    std::vector<ChunkKey> keys;
    for (const auto& [key, chunk] : mesher.Chunks()) keys.push_back(key);
    std::sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); });
    uint64_t rock = 1469598103934665603ull, built = rock;
    size_t triangles = 0, faces = 0;
    for (const auto& key : keys) {
      const auto& chunk = mesher.Chunks().at(key);
      for (const auto i : chunk.mesh.indices) {
        const auto& v = chunk.mesh.vertices[i];
        rock = Fold(rock, &v.position, sizeof(v.position));
        rock = Fold(rock, &v.normal, sizeof(v.normal));
      }
      for (const auto& run : chunk.terrainSlots) rock = Fold(rock, run.slot.data(), run.slot.size());
      triangles += chunk.mesh.indices.size() / 3;
    }
    const auto geometry = scene.Geometry();
    for (const auto& [id, mesh] : geometry->surfaces) {
      built = Fold(built, &id, sizeof(id));
      for (const auto i : mesh->indices) {
        built = Fold(built, &mesh->vertices[i].position, sizeof(glm::vec3));
        built = Fold(built, &mesh->vertices[i].normal, sizeof(glm::vec3));
      }
      faces += mesh->indices.size() / 3;
    }
    out << stem << " rock " << triangles << ' ' << std::hex << rock << std::dec << " built " << faces << ' ' << std::hex << built << std::dec
        << ' ' << mesher.Error() << std::endl;
  }
}

namespace {
// A hill with a hollow house on it, and a tunnel through both. The hill is 24 m wide, the tunnel runs along x at z = 0.
struct Place {
  Scene scene;
  Layout layout;
  Place()
  {
    layout = NewWorld();
    layout.params.noiseAmp = 0;
    auto hill = MakeShapePreset(ShapePreset::Box);
    hill.id = layout.NewId();
    hill.mode = ShapeMode::Fill;
    hill.pos = {-10, 0, 0};
    hill.primitives.front().size = {6, 6, 6};
    layout.shapes.push_back(hill);
    Object house;
    house.id = scene.NewId();
    house.name = "House";
    house.transform.position = {4, 0, 0};
    house.transform.scale = {6, 8, 8};
    scene.objects.push_back(house);
    Settle();
  }
  void Settle()
  {
    SettleOrder(scene, layout);
    ShareCuts(scene, layout);
  }
  Passage& Tunnel()
  {
    Passage p;
    p.id = layout.NewId();
    p.name = "Tunnel";
    p.points = {{{-20, -1, 0}, 2, 2.5f}, {{12, -1, 0}, 2, 2.5f}};
    layout.passages.push_back(p);
    return layout.passages.back();
  }
  bool Rock(glm::vec3 p) const { return CaveSdf(layout).Eval(p) > 0; }
  bool House(glm::vec3 p) const
  {
    // Odd number of walls on the way out.
    int hits = 0;
    for (const auto& [id, mesh] : scene.Geometry()->surfaces)
      for (size_t i = 0; i < mesh->indices.size(); i += 3) {
        const auto v = [&](size_t j) { return mesh->vertices[mesh->indices[i + j]].position; };
        glm::vec2 uv;
        float t = 0;
        if (glm::intersectRayTriangle(p, glm::normalize(glm::vec3(.0131f, 1, .0173f)), v(0), v(1), v(2), uv, t) && t > 0) ++hits;
      }
    return hits & 1;
  }
};

constexpr glm::vec3 inHill{-10, 0, 0}, inHouse{4, 0, 0};
}  // namespace

TEST_CASE("One cut: a tunnel opens rock and buildings that were there before it")
{
  Place w;
  CHECK(w.Rock(inHill));
  CHECK(w.House(inHouse));
  w.Tunnel();
  w.Settle();
  CHECK_FALSE(w.Rock(inHill));
  CHECK_FALSE(w.House(inHouse));
  CHECK(w.Rock(inHill + glm::vec3(0, 3, 0)));
  CHECK(w.House(inHouse + glm::vec3(0, 3, 0)));
  // Both holes have the same shape: walk around the section and compare.
  const CaveSdf sdf(w.layout);
  for (int i = 0; i < 24; ++i) {
    const float a = float(i) * .2618f;
    for (float r = .3f; r < 2; r += .1f) {
      const glm::vec3 off(0, .1f + r * std::sin(a), r * std::cos(a));
      const float d = sdf.Eval(inHill + off);
      if (std::abs(d) > .04f) CHECK_MESSAGE((d > 0) == w.House(inHouse + off), "angle " << a << " radius " << r << " field " << d);
    }
  }
}

TEST_CASE("One cut: a subtractive block opens rock and buildings")
{
  Place w;
  Object cut;
  cut.id = w.scene.NewId();
  cut.brushType = BrushType::Subtractive;
  cut.transform.position = {-2, 0, 0};
  cut.transform.scale = {40, 2, 2};
  w.scene.objects.push_back(cut);
  w.Settle();
  CHECK_FALSE(w.Rock(inHill));
  CHECK_FALSE(w.House(inHouse));
  // The edge is where the block says, not rounded or blended.
  CHECK_FALSE(w.Rock(inHill + glm::vec3(0, .99f, .99f)));
  CHECK(w.Rock(inHill + glm::vec3(0, 1.01f, 0)));
  CHECK(CaveSdf(w.layout).ElementAt(inHill) == (cut.id | kOtherSide));
}

TEST_CASE("One cut: what is placed later stays whole, and Apply last opens it")
{
  Place w;
  const auto tunnel = w.Tunnel().id;
  w.Settle();
  auto wall = w.scene.objects.front();
  wall.id = w.scene.NewId();
  wall.order = 0;
  wall.transform.position = {11, 0, 0};
  wall.transform.scale = {1, 4, 4};
  w.scene.objects.push_back(wall);
  auto rock = w.layout.shapes.front();
  rock.id = w.layout.NewId();
  rock.order = 0;
  rock.pos = {-18, 0, 0};
  rock.primitives.front().size = {1, 2, 2};
  w.layout.shapes.push_back(rock);
  w.Settle();
  CHECK(w.House({11, 0, 0}));
  CHECK(w.Rock({-18, 0, 0}));
  CHECK_FALSE(w.House(inHouse));
  CHECK_FALSE(w.Rock(inHill));
  LevelKey last;
  for (const auto& row : LevelItems{w.scene, w.layout}.Rows()) if (row.rank == 5) last = row.key;
  REQUIRE(LevelCommands{w.scene, w.layout}.Reorder({{LevelKind::Passage, tunnel}, last, true, {}}));
  w.Settle();
  CHECK_FALSE(w.House({11, 0, 0}));
  CHECK_FALSE(w.Rock({-18, 0, 0}));
  // Apply last once more changes nothing.
  CHECK_FALSE(LevelCommands{w.scene, w.layout}.Reorder({{LevelKind::Passage, tunnel}, last, true, {}}));
}

TEST_CASE("One cut: limits")
{
  Place w;
  auto& tunnel = w.Tunnel();
  tunnel.cut.scope = CutScope::Rock;
  w.Settle();
  CHECK_FALSE(w.Rock(inHill));
  CHECK(w.House(inHouse));
  w.layout.passages.front().cut.scope = CutScope::Buildings;
  w.Settle();
  CHECK(w.Rock(inHill));
  CHECK_FALSE(w.House(inHouse));
  auto second = w.scene.objects.front();
  second.id = w.scene.NewId();
  second.order = 0;
  second.transform.position.x = 7.5f;  // touches the first
  w.scene.objects.push_back(second);
  auto& cut = w.layout.passages.front().cut;
  cut.scope = CutScope::OneBuilding;
  cut.target = second.id;  // placed later: a named target is cut all the same
  w.Settle();
  CHECK(w.Rock(inHill));
  CHECK(w.House({2, 0, 0}));
  CHECK_FALSE(w.House({9, 0, 0}));
  cut.scope = CutScope::OneRock;
  cut.target = w.layout.shapes.front().id;
  w.Settle();
  CHECK_FALSE(w.Rock(inHill));
  CHECK(w.House(inHouse));
}

TEST_CASE("One cut: the inside belongs to what was cut, or to the cut")
{
  Place w;
  const auto house = w.scene.objects.front().id, tunnel = w.Tunnel().id;
  w.Settle();
  auto g = w.scene.Geometry();
  REQUIRE(g->surfaces.size() == 1);
  const auto& mesh = *g->surfaces.at(house);
  REQUIRE(mesh.cutBy.size() * 3 == mesh.indices.size());
  CHECK(std::find(mesh.cutBy.begin(), mesh.cutBy.end(), tunnel | kOtherSide) != mesh.cutBy.end());
  float t = 0;
  uint32_t id = 0, solid = 0;
  REQUIRE(RaycastObjects(w.scene, inHouse, {0, 1, 0}, t, id, nullptr, nullptr, &solid));
  CHECK(id == (tunnel | kOtherSide));
  CHECK(solid == house);
  w.layout.passages.front().cut.inherit = false;
  w.layout.passages.front().cut.material = "Brick";
  auto far = w.scene.objects.front();
  far.id = w.scene.NewId();
  far.order = 0;
  far.transform.position.x = 60;  // a second island, not reached
  w.scene.objects.push_back(far);
  w.Settle();
  g = w.scene.Geometry();
  REQUIRE(g->surfaces.contains(tunnel | kOtherSide));
  REQUIRE(g->linings.size() == 1);
  CHECK(g->linings.front().material == "Brick");
  CHECK(CaveSdf(w.layout).HasMaterials());
}

TEST_CASE("One cut: one tunnel through two separate buildings keeps the faces of both")
{
  Place w;
  auto second = w.scene.objects.front();
  second.id = w.scene.NewId();
  second.order = 0;
  second.transform.position = {10.5f, 0, 0};
  second.transform.scale = {2, 8, 8};
  w.scene.objects.push_back(second);
  w.Tunnel().cut.inherit = false;
  w.Settle();
  const auto g = w.scene.Geometry();
  CHECK(g->islands.size() == 2);
  CHECK_FALSE(w.House(inHouse));
  CHECK_FALSE(w.House({10.5f, 0, 0}));
  CHECK(w.House({10.5f, 3, 0}));
  CHECK(w.scene.Geometry() == g);
}

TEST_CASE("One cut: undo restores order and rules")
{
  Place w;
  const auto before = LevelSnapshot(w.scene, w.layout);
  auto& tunnel = w.Tunnel();
  tunnel.cut.scope = CutScope::Buildings;
  tunnel.cut.inherit = false;
  w.Settle();
  const auto after = LevelSnapshot(w.scene, w.layout);
  Place other;
  other.scene = before.at("scene").get<Scene>();
  other.layout = before.at("layout").get<Layout>();
  other.Settle();
  CHECK(LevelSnapshot(other.scene, other.layout) == before);
  CHECK(other.House(inHouse));
  other.scene = after.at("scene").get<Scene>();
  other.layout = after.at("layout").get<Layout>();
  other.Settle();
  CHECK(LevelSnapshot(other.scene, other.layout) == after);
  CHECK_FALSE(other.House(inHouse));
  CHECK(other.Rock(inHill));
}

TEST_CASE("One cut: the order runs through rock and buildings, and lists follow it")
{
  Place w;
  const auto tunnel = w.Tunnel().id;
  w.Settle();
  const LevelKey hill{LevelKind::Shape, w.layout.shapes.front().id}, house{LevelKind::Object, w.scene.objects.front().id}, cut{LevelKind::Passage, tunnel};
  const auto rank = [&](LevelKey key) {
    for (const auto& row : LevelItems{w.scene, w.layout}.Rows()) if (row.key == key) return row.rank;
    return 0;
  };
  CHECK(rank(cut) == 3);
  LevelCommands edit{w.scene, w.layout};
  REQUIRE(edit.Reorder({house, cut, true, {}}));
  CHECK(rank(cut) == 2);
  CHECK(rank(house) == 3);
  CHECK_FALSE(edit.Reorder({house, cut, true, {}}));
  w.Settle();
  CHECK(w.House(inHouse));
  CHECK_FALSE(w.Rock(inHill));
  REQUIRE(edit.Reorder({cut, hill, false, {}}));
  w.Settle();
  CHECK(w.House(inHouse));
  CHECK(w.Rock(inHill));
}

TEST_CASE("One cut: extruded cuts reach the rock through their mesh")
{
  Place w;
  Object cut;
  cut.id = w.scene.NewId();
  cut.brushType = BrushType::Subtractive;
  cut.transform.position = inHill;
  cut.transform.scale = {2, 2, 20};
  cut.profile = BrushProfile::Preset(ProfileKind::Extrude);
  w.scene.objects.push_back(cut);
  w.Settle();
  REQUIRE(w.layout.fromBuildings.size() == 1);
  CHECK(w.layout.fromBuildings.front().primitives.front().mesh != nullptr);
  CHECK_FALSE(w.Rock(inHill));
  CHECK(w.Rock(inHill + glm::vec3(2.5f, 0, 0)));
}

TEST_CASE("One cut: while a tunnel is dragged the buildings follow on a worker, and end where the drag ends")
{
  Place w;
  auto& tunnel = w.Tunnel();
  w.Settle();
  REQUIRE_FALSE(w.House(inHouse));
  const auto before = w.scene.Geometry();
  CutSharing sharing;
  for (auto& p : tunnel.points) p.pos.z = 3;
  sharing.Update(w.scene, w.layout, true);
  CHECK(sharing.Busy());
  CHECK(w.scene.Geometry() == before);
  for (int i = 0; i < 1000 && w.scene.Geometry() == before; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    sharing.Update(w.scene, w.layout, true);
  }
  CHECK(w.House(inHouse));
  for (auto& p : tunnel.points) p.pos.z = 0;
  sharing.Update(w.scene, w.layout, true);
  sharing.Update(w.scene, w.layout, false);
  CHECK_FALSE(sharing.Busy());
  CHECK_FALSE(w.House(inHouse));
}

TEST_CASE("One cut: baked light passes through the hole in the rock and in the building")
{
  Place w;
  const auto far = [&](float height) {
    CaveMesher mesher;
    mesher.Update(w.layout);
    WorldLighting world(w.scene, mesher.Chunks());
    REQUIRE(world.Prepare());
    float distance = 60;
    glm::vec3 normal, color;
    return world.ClosestSurface({-25, height, .13f}, {1, 0, 0}, distance, normal, color) ? distance : 60.f;
  };
  CHECK(far(0) < 12);
  w.Tunnel();
  w.Settle();
  CHECK(far(0) == 60);
  CHECK(far(3.5f) < 12);
  w.layout.passages.front().cut.scope = CutScope::Rock;
  w.Settle();
  const float house = far(0);
  CHECK(house > 20);
  CHECK(house < 30);
}
