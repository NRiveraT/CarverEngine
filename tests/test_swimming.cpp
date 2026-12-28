// Water for the game: the waves on the processor are those of the picture, who swims and who wades, the way out.
#include <doctest/doctest.h>

#include <engine/physics/Physics.h>
#include <engine/scene/MeshData.h>
#include <engine/scene/Skeleton.h>
#include <engine/scene/States.h>
#include <engine/scene/WaterField.h>
#include <game/MoveSettings.h>
#include <game/Swimming.h>

#include <algorithm>
#include <cmath>

using namespace cave;

namespace {
LevelWater Sea(float height, glm::vec2 size = {})
{
  WaterBody b;
  b.id = 7;
  b.waveHeight = height;
  b.size = size;
  return {30, {b}};
}
WaterHere Still(float depth)
{
  WaterHere w;
  w.body = 0;
  w.surface = depth;
  w.depth = depth;
  return w;
}
StaticMesh Box(glm::vec3 center, glm::vec3 size, glm::vec3 turn = {})
{
  Transform t;
  t.position = center;
  t.scale = size;
  t.rotationDeg = turn;
  const glm::mat4 m = ToMatrix(t);
  const MeshData data = MakePrimitive(PrimitiveShape::Box);
  StaticMesh s;
  for (const Vertex& v : data.vertices) s.positions.push_back(glm::vec3(m * glm::vec4(v.position, 1.0f)));
  s.indices = data.indices;
  return s;
}
}

TEST_CASE("Swimming: waves on the processor are those of the shader")
{
  const auto water = Sea(1.0f);
  const float time = 12.4f;
  WaterField field;
  field.Set(water, time);
  const auto spectrum = SpectrumOf(SharedWaves(water));
  constexpr int side = WaterSpectrum::side;
  float most[2]{};
  for (int band = 0; band < 2; ++band) for (const glm::vec2 at : {glm::vec2(3.1f, -8.7f), glm::vec2(-61.3f, 17.2f), glm::vec2(140, 99)}) {
    const float patch = WaterSpectrum::patch[size_t(band)];
    glm::vec3 sum(0);
    for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
      const glm::vec4 a = spectrum->start[size_t((band * side + y) * side + x)];
      const glm::vec2 k = WaterSpectrum::tau / patch * glm::vec2(x - side / 2, y - side / 2);
      const float length = glm::length(k);
      if (length < 1e-6f) continue;
      const float turn = std::sqrt(WaterSpectrum::gravity * length) * time, c = std::cos(turn), s = std::sin(turn);
      const glm::vec2 h(a.x * c + a.y * s + a.z * c - a.w * s, a.y * c - a.x * s + a.w * c + a.z * s);
      const float phase = glm::dot(k, at - 0.5f * patch / side);
      sum.y += h.x * std::cos(phase) - h.y * std::sin(phase);
      const float side_ = -h.y * std::cos(phase) - h.x * std::sin(phase);
      sum.x += k.x / length * side_;
      sum.z += k.y / length * side_;
    }
    // The curves through 64 points a side are not exact for the shortest waves of a band: 2 cm on waves of a metre.
    CHECK(glm::distance(field.Shift(band, at), sum) < 0.02f);
    most[band] = std::max(most[band], glm::length(sum));
  }
  // The comparison says nothing about water that lies still.
  CHECK(most[0] > 0.1f);
  CHECK(most[1] > 0.04f);
}

TEST_CASE("Swimming: what the water notices of a body")
{
  WaterTrail trail;
  const auto go = [&](float x, float deep, float foam) { return trail.Follow({x, 0}, 0.3f, deep, 1.8f, foam); };
  CHECK(!go(0, 0, 1));
  const auto in = go(2, 1, 1);
  REQUIRE(in);
  CHECK(in->before == 0);
  CHECK(in->now == doctest::Approx(WaterTrail::felt));
  CHECK(in->from.x == 2);
  CHECK(!go(2, 1, 0));
  // A slow way is not lost, it adds up.
  CHECK(!go(2.0006f, 1, 0));
  const auto on = go(2.0012f, 1, 0);
  REQUIRE(on);
  CHECK(on->from.x == 2);
  // Far below the surface nobody makes waves or foam.
  const auto down = go(3, 4, 1);
  REQUIRE(down);
  CHECK(down->now == 0);
  CHECK(down->foam == 0);
  CHECK(!go(4, 4, 1));
}

TEST_CASE("Swimming: which water a place has")
{
  LevelWater water = Sea(0, {10, 4});
  water.bodies[0].position = {5, 2, 0};
  water.bodies[0].turnDeg = 90;
  WaterField field;
  field.Set(water, 1);
  CHECK(field.At({5, 1, 4}).depth == doctest::Approx(1).epsilon(0.02));  // the long side lies along z now
  CHECK_FALSE(field.At({9, 1, 0}));
  CHECK_FALSE(field.At({5, 2.5f, 0}));
  CHECK(field.At({5, 2.5f, 0}, {}, 1).depth == doctest::Approx(-0.5f).epsilon(0.05));
  const auto here = field.At({5, 1.9f, 0}, [](glm::vec3, float) { return std::optional<float>(1.5f); });
  CHECK(here.id == 7);
  CHECK(here.bed == doctest::Approx(0.5f).epsilon(0.05));
  // A lake over a sea: below the ground of the lake it is the sea that counts.
  WaterBody sea;
  sea.position.y = -5;
  sea.waveHeight = 0;
  water.bodies.push_back(sea);
  field.Set(water, 1);
  CHECK(field.At({5, 1, 0}).body == 0);
  CHECK(field.At({50, -6, 0}).body == 1);
}

TEST_CASE("Swimming: a fall into deep water is braked, then the body comes up and floats")
{
  const WaterSection s;
  SwimBody body;
  float feet = 6, speed = 0, lowest = 0;
  int changes = 0;
  for (int i = 0; i < 60 * 15; ++i) {
    const bool was = body.swims;
    if (body.Look(s, feet < 4 ? Still(4 - feet) : WaterHere{}, 1.8f, 1.65f, {0, speed, 0}, false, 1.f / 60)) {
      speed = body.Stroke(s, Still(4 - feet), 1.65f, {}, 0, 1.f / 60).y;
    } else speed -= 9.81f / 60;
    changes += was != body.swims;
    feet += speed / 60;
    lowest = std::min(lowest, feet);
  }
  CHECK(changes == 1);
  CHECK(4 - feet == doctest::Approx(SwimBody::Line(s, 1.65f)).epsilon(0.03));
  CHECK(lowest > -1);
  // Down with the key, and up again.
  for (int i = 0; i < 60; ++i) {
    body.Look(s, Still(4 - feet), 1.8f, 1.65f, {}, false, 1.f / 60);
    feet += body.Stroke(s, Still(4 - feet), 1.65f, {}, -1, 1.f / 60).y / 60;
  }
  CHECK(body.under);
  CHECK(feet < 1.9f);
}

TEST_CASE("Swimming: rides the waves, and only who wants to dive stays under")
{
  const WaterSection s;
  const auto water = Sea(1.5f);
  WaterField field;
  const float height = 1.8f, eyes = 1.62f;
  // Three swimmers with W held: one at the surface, one who fell in, one who dived with the key for down.
  for (const int who : {0, 1, 2}) {
    glm::vec3 feet(5, -SwimBody::Line(s, eyes) - (who ? 2.0f : 0.0f), 0);
    SwimBody body;
    int under = 0, later = 0;
    for (int i = 0; i < 60 * 30; ++i) {
      const float time = float(i) / 60;
      field.Set(water, time);
      const auto here = field.At(feet);
      body.Look(s, here, height, eyes, {}, false, 1.0f / 60);
      feet += body.Stroke(s, here, eyes, {0, 0, -s.speed}, who == 2 && time < 1 ? -1.0f : 0.0f, 1.0f / 60) / 60.0f;
      if (time > 6) { ++later; under += body.under; }
    }
    CHECK(body.swims);
    if (who < 2) CHECK(under == 0);
    else CHECK(under == later);
  }
}

TEST_CASE("Swimming: wades slower the deeper it is, and does not flicker at the edge")
{
  const WaterSection s;
  SwimBody body;
  float before = 2;
  for (float deep = 0; deep < 1.2f; deep += 0.1f) {
    CHECK_FALSE(body.Look(s, Still(deep), 1.8f, 1.65f, {}, true, 1.f / 60));
    const float left = body.Wading(s, 1.8f, 1.65f);
    CHECK(left <= before);
    before = left;
  }
  CHECK(before < 0.6f);
  int changes = 0;
  for (int i = 0; i < 600; ++i) {
    const bool was = body.swims;
    changes += was != body.Look(s, Still(1.3f + 0.03f * std::sin(i * 0.2f)), 1.8f, 1.65f, {}, true, 1.f / 60);
  }
  CHECK(changes <= 1);
  WaterSection stays = s;
  stays.swims = false;
  SwimBody walker;
  for (int i = 0; i < 60; ++i) CHECK_FALSE(walker.Look(stays, Still(5), 1.8f, 1.65f, {}, true, 1.f / 60));
}

TEST_CASE("Swimming: gets out over a beach by itself")
{
  Physics physics;
  physics.Init();
  // Rises 0.4 m per metre along x, the water ends at x = 5.
  physics.SetStaticMeshes({Box({5, -0.5f, 0}, {40, 1, 20}, {0, 0, glm::degrees(std::atan(0.4f))})});
  const PlayerDims dims;
  const WaterSection s;
  physics.CreateCharacter(dims, {-3, -1.5f, 0});
  SwimBody body;
  bool swam = false;
  for (int i = 0; i < 60 * 12; ++i) {
    const auto feet = physics.CharacterFeet();
    const auto water = feet.y < 0 ? Still(-feet.y) : WaterHere{};
    if (body.Look(s, water, dims.height, dims.eyeHeight, physics.CharacterVelocity(), physics.CharacterOnGround(), 1.f / 60)) {
      swam = true;
      physics.SwimCharacter(1.f / 60, body.Stroke(s, water, dims.eyeHeight, {1.2f, 0, 0}, 0, 1.f / 60), dims, {});
      body.Settle((physics.CharacterFeet() - feet) * 60.f);
    } else physics.UpdateCharacter(1.f / 60, {1.4f, 0, 0}, false, dims);
  }
  CHECK(swam);
  CHECK_FALSE(body.swims);
  CHECK(physics.CharacterFeet().y > 0.1f);
  CHECK(physics.CharacterOnGround());
}

TEST_CASE("Swimming: every ready set of states has water, and old settings get the usual values")
{
  for (const auto& r : ReadySets()) {
    const auto set = MakeReady(r.file);
    CHECK(Asks(set, "swim"));
    CHECK(StateAt(set.layers[0], "swim") > 0);
  }
  CharacterMovement m;
  m.water.speed = 3;
  m.water.swims = false;
  json j = m;
  CHECK(j.get<CharacterMovement>().water.speed == 3);
  CHECK_FALSE(j.get<CharacterMovement>().water.swims);
  j.erase("water");
  CHECK(j.get<CharacterMovement>().water.swims);
  CHECK(j.get<CharacterMovement>().water.speed == WaterSection{}.speed);
}
