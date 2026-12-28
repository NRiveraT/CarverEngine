// How a player moves: jumps, falls and slides by the settings of a person, the legs that walk sideways, the ready sets.
#include <doctest/doctest.h>

#include <engine/physics/Physics.h>
#include <engine/scene/MeshData.h>
#include <engine/scene/Scene.h>
#include <engine/scene/Skeleton.h>
#include <engine/scene/Content.h>
#include <game/MoveSettings.h>
#include <game/Person.h>

#include <algorithm>
#include <cmath>
#include <set>

using namespace cave;

namespace {
StaticMesh Slab(glm::vec3 center, glm::vec3 size, glm::vec3 turn = {})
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
// Highest point of one jump whose key is let go after `held` steps. `again`: a second jump at the top.
float Peak(Physics::CharacterAir air, int held, float share, bool again)
{
  Physics physics;
  physics.Init();
  physics.SetStaticMeshes({Slab({0, -0.5f, 0}, {40, 1, 40})});
  PlayerDims dims;
  physics.CreateCharacter(dims, {0, 0, 0});
  constexpr float dt = 1.0f / 60;
  for (int i = 0; i < 10; ++i) physics.UpdateCharacter(dt, {}, false, dims, 1, false, air);
  const float full = air.jumpHeight >= 0 ? air.jumpHeight : dims.jumpHeight;
  float peak = 0;
  bool second = false;
  for (int i = 0; i < 240; ++i) {
    air.cutRise = i > held ? std::sqrt(2 * air.gravity * full * share) : -1;
    const bool top = again && !second && i > 5 && physics.CharacterVelocity().y <= 0;
    second |= top;
    physics.UpdateCharacter(dt, {}, i == 0 || top, dims, 1, top, air);
    peak = std::max(peak, physics.CharacterFeet().y);
  }
  CHECK(physics.CharacterOnGround());
  physics.Shutdown();
  return peak;
}
}  // namespace

TEST_CASE("A jump gets as high as it says under any gravity, a tap gets its part and a jump in the air adds one")
{
  Physics::CharacterAir air;
  for (float gravity : {5.0f, 9.81f, 20.0f}) {
    air.gravity = gravity;
    air.jumpHeight = 1.2f;
    CHECK(Peak(air, 1000, 1, false) == doctest::Approx(1.2f).epsilon(.1));
    CHECK(Peak(air, 0, .4f, false) == doctest::Approx(.48f).epsilon(.15));
    CHECK(Peak(air, 1000, 1, true) == doctest::Approx(2.4f).epsilon(.1));
  }
}

TEST_CASE("On too steep ground she slides down or holds on, and never walks up")
{
  for (float slide : {0.0f, 1.0f}) {
    Physics physics;
    physics.Init();
    // Rises towards -Z with 55 degrees.
    physics.SetStaticMeshes({Slab({0, -0.5f, 0}, {40, 1, 40}), Slab({0, 2, -4}, {6, .4f, 10}, {55, 0, 0})});
    PlayerDims dims;
    dims.maxSlopeDeg = 40;
    Physics::CharacterAir air;
    air.slide = slide;
    physics.CreateCharacter(dims, {0, 3.2f, -4});
    float start = 0;
    for (int i = 0; i < 90; ++i) {
      physics.UpdateCharacter(1.0f / 60, {}, false, dims, 1, false, air);
      if (i == 30) start = physics.CharacterFeet().y;
    }
    const float rest = physics.CharacterFeet().y;
    if (slide > 0) CHECK(rest < start - .5f);
    else CHECK(rest == doctest::Approx(start).epsilon(.02));
    for (int i = 0; i < 60; ++i) physics.UpdateCharacter(1.0f / 60, {0, 0, -2}, false, dims, 1, false, air);
    CHECK(physics.CharacterFeet().y < rest + .1f);
    physics.Shutdown();
  }
}

TEST_CASE("Six ready ways to move have different names and safe values")
{
  std::set<std::string> names;
  int ready = 0;
  for (const auto& set : MoveSets()) {
    if (set.own) continue;
    ++ready;
    names.insert(set.name);
    CHECK_FALSE(set.about.empty());
    CHECK(set.movement.walk.speed > 0);
    CHECK(set.movement.crouch.height < 1.6f);
    CHECK(set.camera.armLength > 0);
    // Written and read again it is the same.
    CHECK(json(json(set.movement).get<CharacterMovement>()) == json(set.movement));
    CHECK(json(json(set.camera).get<PlayerCamera>()) == json(set.camera));
  }
  CHECK(ready == 6);
  CHECK(names.size() == 6);
  // Taking a set changes neither the keys nor the size of the body.
  CharacterMovement mine;
  mine.jump.action.name = "Hop";
  mine.capsule.height = 1.2f;
  const auto id = mine.componentId;
  TakeMovement(mine, MoveSets()[1].movement, false);
  CHECK(mine.jump.action.name == "Hop");
  CHECK(mine.capsule.height == 1.2f);
  CHECK(mine.componentId == id);
  CHECK(mine.jump.airJumps == 1);
}

TEST_CASE("Hips turned for a sideways walk leave the head looking ahead, crouching leaves the feet on the ground")
{
  std::string error;
  REQUIRE_MESSAGE(ImportPerson("builder", error), error);
  const auto asset = ReadContent(PersonId("builder"));
  const auto& rig = *asset.model.Geometry()->skin;
  Skeleton::Leg legs[2];
  REQUIRE(rig.Legs(legs));
  const int head = rig.HeadJoint();
  REQUIRE(head >= 0);
  const auto pose = [&](float warp, float sink) {
    JointPose p;
    p.clip = "idle";
    p.warp = warp;
    p.sink = sink;
    std::vector<glm::mat4> palette;
    REQUIRE(rig.Pose(p, palette, 0));
    return palette;
  };
  const auto at = [&](const std::vector<glm::mat4>& palette, int node) {
    for (size_t j = 0; j < rig.joints.size(); ++j)
      if (int(rig.joints[j].node) == node) return palette[j] * glm::inverse(rig.joints[j].inverseBind);
    REQUIRE(false);
    return glm::mat4(1);
  };
  const auto plain = pose(0, 0);
  const int headNode = int(rig.joints[size_t(head)].node), hips = rig.nodes[legs[0].thigh].parent;
  for (float warp : {-90.0f, 45.0f, 90.0f}) {
    const auto turned = pose(warp, 0);
    const auto a = glm::mat3(at(plain, headNode)), b = glm::mat3(at(turned, headNode));
    for (int k = 0; k < 3; ++k) CHECK(glm::distance(glm::normalize(a[k]), glm::normalize(b[k])) < .02f);
    const auto h0 = glm::normalize(glm::vec3(at(plain, legs[0].thigh)[3] - at(plain, legs[1].thigh)[3]));
    const auto h1 = glm::normalize(glm::vec3(at(turned, legs[0].thigh)[3] - at(turned, legs[1].thigh)[3]));
    CHECK(glm::degrees(std::acos(glm::clamp(glm::dot(h0, h1), -1.0f, 1.0f))) == doctest::Approx(std::abs(warp)).epsilon(.06));
  }
  const auto low = pose(0, .4f);
  for (const auto& leg : legs)
    CHECK(glm::distance(glm::vec3(at(plain, leg.foot)[3]), glm::vec3(at(low, leg.foot)[3])) < .02f);
  CHECK(at(plain, hips)[3].y - at(low, hips)[3].y == doctest::Approx(.4f).epsilon(.05));
}
