// Loose things in water: light ones float with the waves, heavy ones sink, boards hear about it.
#include <doctest/doctest.h>

#include <engine/physics/Physics.h>
#include <engine/scene/WaterField.h>
#include <game/ActorAsset.h>
#include <game/Gameplay.h>

#include <algorithm>
#include <cmath>

using namespace cave;

namespace {
struct Pond {
  Physics physics;
  ActorWorld world;
  LevelWater water;
  WaterField field;
  float time = 0;
  explicit Pond(float waves, std::vector<float> weights)
  {
    REQUIRE(physics.Init());
    WaterBody b;
    b.id = 1;
    b.waveHeight = waves;
    water.bodies = {b};
    std::vector<ActorAsset> assets;
    std::vector<ActorInstance> placed;
    for (size_t i = 0; i < weights.size(); ++i) {
      ActorAsset a;
      a.name = "Box " + std::to_string(i);
      a.kind = ActorKind::Object;
      MeshPart box;
      box.scale = {1, 1, 1};
      box.collisionBox = box.simulatePhysics = true;
      box.massKg = weights[i];
      a.components = {box};
      assets.push_back(a);
      placed.push_back({uint32_t(i + 1), a.name, a.name});
      placed.back().transform.position = {4.f * float(i), 1.5f, 0};
    }
    world.Begin(placed, assets);
  }
  void Run(float seconds, const std::function<void()>& each = {})
  {
    for (int i = 0; i < int(seconds * 60); ++i) {
      time += 1.f / 60;
      field.Set(water, time);
      physics.StepActors(world, 1.f / 60, &field);
      if (each) each();
    }
  }
  ActorState& Thing(int i) { return world.RuntimeTargets().at(size_t(i)); }
  ~Pond() { physics.ClearActors(); }
};
}

TEST_CASE("Floating: how deep a box lies says its weight, and what is heavier than water sinks")
{
  Pond pond(0, {200, 800, 1500});
  pond.Run(12);
  CHECK(pond.Thing(0).going.water == doctest::Approx(0.2f).epsilon(0.15));
  CHECK(pond.Thing(1).going.water == doctest::Approx(0.8f).epsilon(0.1));
  CHECK(pond.Thing(2).Pose().position.y < -4);
  const auto touches = pond.physics.TakeWaterTouches();
  CHECK(std::count_if(touches.begin(), touches.end(), [](auto& t) { return t.in && t.who == 1; }) >= 1);
  CHECK(touches[0].speed > 2);
  CHECK(pond.physics.TakeWaterTouches().empty());
}

TEST_CASE("Floating: a box goes up and down with the waves, leans and drifts along the wind")
{
  Pond pond(1, {300});
  pond.water.windDeg = 90;
  float most = 0, lean = 0;
  pond.Run(4);
  const float from = pond.Thing(0).Pose().position.x;
  pond.Run(25, [&] {
    const auto pose = pond.Thing(0).Pose();
    const auto here = pond.field.At({pose.position.x, pose.position.y - 3, pose.position.z});
    most = std::max(most, std::abs(pose.position.y - (here.surface + 0.2f)));
    lean = std::max(lean, std::acos(std::clamp(RotationMatrix(pose.rotationDeg)[1].y, -1.f, 1.f)));
  });
  CHECK(most < 0.4f);
  CHECK(lean > 0.03f);
  CHECK(pond.Thing(0).Pose().position.x > from);
}

TEST_CASE("Floating: what falls into water moves it, what lies still there does not")
{
  Pond pond(0, {300});
  float rises = 0, foam = 0;
  pond.Run(2, [&] {
    for (const auto& stir : pond.physics.TakeWaterStirs()) {
      rises += stir.now - stir.before;
      foam = std::max(foam, stir.foam);
    }
  });
  // All that the water notices of the box, no matter in how many steps it came.
  CHECK(rises == doctest::Approx(WaterTrail::felt).epsilon(0.02));
  CHECK(foam > 0.9f);
  pond.Run(20);
  pond.physics.TakeWaterStirs();
  size_t later = 0;
  pond.Run(1, [&] { later += pond.physics.TakeWaterStirs().size(); });
  CHECK(later <= 1);
}

TEST_CASE("Water on a board: enters and leaves once, for the player and the actor itself")
{
  ActorAsset a;
  a.name = "Gate";
  a.kind = ActorKind::Object;
  a.components = {MeshPart{}};
  auto& graph = a.logic.behaviors.emplace_back();
  for (const char* who : {"Player", ""}) for (auto op : {Operation::EnterWater, Operation::LeaveWater}) {
    auto& event = graph.nodes.emplace_back();
    event.op = op;
    event.binding = who;
    auto& print = graph.nodes.emplace_back();
    print.op = Operation::Print;
    print.target = std::string(*who ? "player " : "self ") + (op == Operation::EnterWater ? "in" : "out");
    const int at = int(graph.nodes.size());
    graph.wires.push_back({at - 2, at - 1, 2, 511, 0});
  }
  REQUIRE(CheckBehavior(graph, a).empty());
  // Saved and loaded it is the same board.
  a = json::parse(json(a).dump()).get<ActorAsset>();
  ActorWorld world;
  world.Begin({{1, "Gate", "Gate"}}, {a});
  LogicContext c;
  c.hasPlayer = true;
  c.playerPosition = {0, 5, 0};
  c.water = [](glm::vec3 at) { return std::max(-at.y - 1, 0.f); };
  const auto step = [&](float player, float gate) {
    c.playerPosition.y = player;
    world.RuntimeTargets()[0].base.position.y = gate;
    world.Step(1.f / 60, c);
  };
  step(5, 0);
  CHECK(world.Log().empty());
  step(-3, 0);
  step(-3, 0);
  step(-1.05f, 0);  // still in it
  step(0, -4);
  step(0, 0);
  const std::vector<std::string> said = {"Gate: player in", "Gate: self in", "Gate: player out", "Gate: self out"};
  auto log = world.Log();
  std::sort(log.begin(), log.end());
  auto wanted = said;
  std::sort(wanted.begin(), wanted.end());
  CHECK(log == wanted);
}
