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

// Stairs of eleven steps that begin at z = -2. Returns the height reached after that many seconds of walking against them.
float ClimbStairs(const PlayerDims& ps, float speed, float rise, float going, float seconds = 8)
{
  Physics physics;
  physics.Init();
  std::vector<StaticMesh> level{Box({0, -0.5f, 0}, {40, 1, 40})};
  for (int i = 0; i < 11; ++i) level.push_back(Box({0, rise * float(i + 1) * .5f, -2 - going * (float(i) + .5f)}, {4, rise * float(i + 1), going}));
  level.push_back(Box({0, rise * 5.5f, -2 - going * 11 - 5}, {4, rise * 11, 10}));
  physics.SetStaticMeshes(level);
  physics.CreateCharacter(ps, {0, 0.05f, 0});
  for (int i = 0; i < int(seconds * 60); ++i) physics.UpdateCharacter(1.0f / 60.0f, {0, 0, -speed}, false, ps);
  const float y = physics.CharacterFeet().y;
  physics.Shutdown();
  return y;
}

// On a slope this steep, without a key. Returns how far down it went in two seconds.
float SlidesDown(float slope, float slide)
{
  Physics physics;
  physics.Init();
  Transform t;
  t.scale = {4, 1, 12};
  t.rotationDeg = {slope, 0, 0};
  const glm::mat4 m = ToMatrix(t);
  const MeshData data = MakePrimitive(PrimitiveShape::Box);
  StaticMesh s;
  for (const Vertex& v : data.vertices) s.positions.push_back(glm::vec3(m * glm::vec4(v.position, 1.0f)));
  s.indices = data.indices;
  physics.SetStaticMeshes({s});
  PlayerDims ps;
  ps.radius = .28f;
  ps.maxSlopeDeg = 35;
  physics.CreateCharacter(ps, {0, 1.6f, 0});
  Physics::CharacterAir air;
  air.slide = slide;
  float first = 0;
  for (int i = 0; i < 180; ++i) {
    physics.UpdateCharacter(1.0f / 60.0f, {0, 0, 0}, false, ps, 1, false, air);
    if (i == 60) first = physics.CharacterFeet().y;
  }
  const float y = first - physics.CharacterFeet().y;
  physics.Shutdown();
  return y;
}

}  // namespace

// A wall takes the speed of a person away, so she stands before the first step almost without any.
TEST_CASE("Stairs are walked up slowly and fast")
{
  for (const float rise : {.18f, .3f}) for (const float radius : {.28f, .35f, .45f}) for (const float speed : {.3f, 1.5f, 3.5f}) {
    PlayerDims ps;
    ps.radius = radius;
    ps.maxSlopeDeg = 35;
    INFO("rise " << rise << " radius " << radius << " speed " << speed);
    CHECK(ClimbStairs(ps, speed, rise, .3f, 6 / speed + 2) > rise * 10);
  }
}

TEST_CASE("Sliding is a setting: 0 holds on to steep ground")
{
  CHECK(SlidesDown(60, 0) < .001f);
  CHECK(SlidesDown(60, .5f) < SlidesDown(60, 1));
  CHECK(SlidesDown(60, 1) > 5);
}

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

// Whatever the round bottom does: stepHeight must be the height the character really climbs, for several capsule sizes.
TEST_CASE("stepHeight is the height actually climbed")
{
  struct Case {
    float radius, stepHeight;
  };
  for (const Case c : {Case{0.35f, 0.4f}, Case{0.25f, 0.4f}, Case{0.45f, 0.6f}, Case{0.35f, 0.7f}, Case{0.28f, 0.15f}, Case{0.28f, 0.4f}, Case{0.45f, 0.25f}}) {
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
