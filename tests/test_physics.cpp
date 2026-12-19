#include <doctest/doctest.h>

#include <engine/physics/Physics.h>
#include <engine/scene/MeshData.h>

#include <algorithm>
#include <cmath>

using namespace cave;

namespace {

StaticMesh Box(glm::vec3 center, glm::vec3 size)
{
  Transform t;
  t.position = center;
  t.scale = size;
  const glm::mat4 m = ToMatrix(t);
  const MeshData data = MakePrimitive(PrimitiveShape::Box);
  StaticMesh s;
  for (const Vertex& v : data.vertices) s.positions.push_back(glm::vec3(m * glm::vec4(v.position, 1.0f)));
  s.indices = data.indices;
  return s;
}

// Walks along -Z for 3 s at the game's fixed 60 Hz step toward a 10 m deep
// step of the given height starting at z = -2. Returns the final feet position.
glm::vec3 WalkIntoStep(const PlayerDims& ps, float stepHeight)
{
  Physics physics;
  physics.Init();
  physics.SetStaticMeshes({Box({0, -0.5f, 0}, {40, 1, 40}), Box({0, stepHeight * 0.5f, -7}, {4, stepHeight, 10})});
  physics.CreateCharacter(ps, {0, 0.05f, 0});
  for (int i = 0; i < 180; ++i) physics.UpdateCharacter(1.0f / 60.0f, {0, 0, -ps.walkSpeed}, false, ps);
  const glm::vec3 feet = physics.CharacterFeet();
  physics.Shutdown();
  return feet;
}

bool Climbs(const PlayerDims& ps, float height) { return WalkIntoStep(ps, height).y > height * 0.5f; }

// Highest step the character gets onto, to ~1 cm.
float MaxClimb(const PlayerDims& ps)
{
  float lo = 0.0f, hi = 1.5f;
  for (int i = 0; i < 8; ++i) {
    const float mid = 0.5f * (lo + hi);
    (Climbs(ps, mid) ? lo : hi) = mid;
  }
  return lo;
}

}  // namespace

TEST_CASE("Player climbs a step lower than stepHeight")
{
  PlayerDims ps;  // step 0.4
  const glm::vec3 feet = WalkIntoStep(ps, 0.3f);
  CHECK(feet.y == doctest::Approx(0.3f).epsilon(0.05));
  CHECK(feet.z < -2.5f);
}

TEST_CASE("Player is blocked by a step higher than stepHeight")
{
  PlayerDims ps;  // step 0.4
  const glm::vec3 feet = WalkIntoStep(ps, 0.5f);
  CHECK(feet.y < 0.1f);
  CHECK(feet.z > -2.0f);
}

// Guards the calibration in Physics.cpp (StairStepUp): stepHeight must be the
// height the character really climbs, for several capsule sizes.
TEST_CASE("stepHeight is the height actually climbed")
{
  struct Case {
    float radius, stepHeight;
  };
  for (const Case c : {Case{0.35f, 0.4f}, Case{0.25f, 0.4f}, Case{0.45f, 0.6f}, Case{0.35f, 0.7f}}) {
    PlayerDims ps;
    ps.radius = c.radius;
    ps.stepHeight = c.stepHeight;
    const float climbed = MaxClimb(ps);
    INFO("radius " << c.radius << " stepHeight " << c.stepHeight << " climbed " << climbed);
    CHECK(std::abs(climbed - c.stepHeight) < 0.03f);
  }
}

TEST_CASE("Jump reaches jumpHeight")
{
  Physics physics;
  physics.Init();
  physics.SetStaticMeshes({Box({0, -0.5f, 0}, {40, 1, 40})});
  PlayerDims ps;  // jump 1.0 m
  physics.CreateCharacter(ps, {0, 0.0f, 0});
  for (int i = 0; i < 10; ++i) physics.UpdateCharacter(1.0f / 60.0f, {}, false, ps);  // settle
  REQUIRE(physics.CharacterOnGround());
  float peak = 0;
  physics.UpdateCharacter(1.0f / 60.0f, {}, true, ps);
  for (int i = 0; i < 120; ++i) {
    physics.UpdateCharacter(1.0f / 60.0f, {}, false, ps);
    peak = std::max(peak, physics.CharacterFeet().y);
  }
  CHECK(peak == doctest::Approx(ps.jumpHeight).epsilon(0.1));
  CHECK(physics.CharacterOnGround());
  physics.Shutdown();
}

TEST_CASE("Crouching: can't stand up under a low ceiling, can in the open")
{
  Physics physics;
  physics.Init();
  // Floor, and a 1.3 m high slab over x in [-1, 1]; the open floor is at x = 5.
  physics.SetStaticMeshes({Box({0, -0.5f, 0}, {40, 1, 40}), Box({0, 1.3f + 0.25f, 0}, {2, 0.5f, 2})});
  PlayerDims ps;
  physics.CreateCharacter(ps, {5, 0.05f, 0});
  for (int i = 0; i < 30; ++i) physics.UpdateCharacter(1.0f / 60.0f, {0, 0, 0}, false, ps);

  CHECK(physics.SetCharacterHeight(ps.crouchHeight));
  CHECK(physics.CharacterHeight() == doctest::Approx(ps.crouchHeight));
  physics.TeleportCharacter({0, 0.05f, 0});
  for (int i = 0; i < 30; ++i) physics.UpdateCharacter(1.0f / 60.0f, {0, 0, 0}, false, ps);

  CHECK_FALSE(physics.SetCharacterHeight(ps.height));  // rock overhead
  CHECK(physics.CharacterHeight() == doctest::Approx(ps.crouchHeight));

  physics.TeleportCharacter({5, 0.05f, 0});
  for (int i = 0; i < 30; ++i) physics.UpdateCharacter(1.0f / 60.0f, {0, 0, 0}, false, ps);
  CHECK(physics.SetCharacterHeight(ps.height));
  CHECK(physics.CharacterHeight() == doctest::Approx(ps.height));
  physics.Shutdown();
}
