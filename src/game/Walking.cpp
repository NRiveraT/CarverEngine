#include "Walking.h"

#include <algorithm>
#include <cmath>

namespace cave {

float WalkBody::TurnTo(float want, const WalkSection& s, bool ground, float dt)
{
  const float fastest = (s.turnSpeedDeg > 0 ? s.turnSpeedDeg : 1e5f) * dt * (ground ? 1.0f : .4f);
  const float diff = std::remainder(want - yaw, 360.0f);
  yaw += std::clamp(diff * (1 - std::exp(-dt / .07f)), -fastest, fastest);
  return std::abs(diff);
}

float WalkBody::Ahead(glm::vec3 dir) const
{
  const float a = glm::radians(yaw);
  return glm::smoothstep(-.3f, .75f, glm::dot(dir, glm::vec3(-std::sin(a), 0, -std::cos(a))));
}

glm::vec3 WalkBody::Weigh(glm::vec3 wish, const WalkSection& s, bool ground, bool moving, float dt)
{
  // In the air without a key the way goes on.
  if (!ground && !moving) wish = walk;
  const auto change = wish - walk;
  const float length = glm::length(change);
  const float rate = glm::dot(change, walk) < 0 ? s.braking : s.acceleration;
  const float most = (rate > 0 ? rate : 1e6f) * dt * (ground ? 1.0f : std::clamp(s.airControl, 0.0f, 1.0f));
  walk += length > most ? change * (most / length) : change;
  return walk;
}

void WalkBody::Settle(glm::vec3 delta, bool ground, float stepHeight, float dt)
{
  const glm::vec3 real = glm::vec3(delta.x, 0, delta.z) / dt;
  if (glm::length(real) < glm::length(walk) * .98f) walk = glm::mix(walk, real, .25f);
  const float along = glm::length(glm::vec2(delta.x, delta.z));
  if (ground && std::abs(delta.y) > .8f * along + .015f) stair -= delta.y;
  const float y = 2 * .6931f / .05f, j = stairV + stair * y, e = std::exp(-y * dt);
  stair = e * (stair + j * dt);
  stairV = e * (stairV - j * y * dt);
  stair = std::clamp(stair, -stepHeight, stepHeight);
}

Physics::CharacterAir AirOf(const CharacterMovement& m)
{
  Physics::CharacterAir air;
  air.gravity = std::max(m.fall.gravity, .1f);
  air.fallFactor = m.fall.fallFactor;
  air.maxFall = m.fall.maxSpeed;
  air.slide = m.capsule.slide;
  air.massKg = m.capsule.massKg;
  air.pushForce = m.capsule.pushForce;
  return air;
}

}  // namespace cave
