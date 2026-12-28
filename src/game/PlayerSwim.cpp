// The player in water: keys, walls and edges around the rules of Swimming.h.
#include "Player.h"

#include <engine/App.h>
#include <engine/scene/Scene.h>

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace cave {

// One step of Update. False: walks, and the step still has to be made.
bool Player::Swim(App& app, const CharacterMovement& mv, const PlayerDims& dims, const Keys& keys)
{
  const glm::vec3 feet = app.physics.CharacterFeet();
  const float yaw = body_.yaw;
  const WaterHere here = app.WaterAt(feet);
  const bool was = water_.swims, wet = water_.deep > 0.0f;
  const glm::vec3 speed = app.physics.CharacterVelocity();
  water_.Look(mv.water, here, dims.height, dims.eyeHeight, speed, app.physics.CharacterOnGround(), kStep);
  if (here) rest_ = here.rest;
  // Every 0.7 m a stroke or a step, to the left and to the right by turns. Who stays on the spot moves the arms, too.
  stroke_ = std::fmod(stroke_ + kStep * std::max(actualSpeed_ / 0.7f, water_.swims ? 0.6f : 0.0f), 2.0f);
  if (wet != (water_.deep > 0.0f)) {
    app.waterTouches.push_back({-1, !wet, std::abs(speed.y), {feet.x, here ? here.surface : feet.y, feet.z}});
    if (!wet) splash_ = std::abs(speed.y);
  }
  if (!water_.swims && climb_.left <= 0.0f) {
    // Out of the water it goes on walking as fast as it swam.
    if (was) body_.walk = {velocity_.x, 0.0f, velocity_.z};
    return false;
  }
  // A crouched body stretches out as soon as there is room.
  app.physics.SetCharacterHeight(dims.height);
  crouched_ = app.physics.CharacterHeight() < dims.height - 1e-3f;
  prevFeet_ = feet;
  prevYaw_ = yaw;
  // Water ends a fall and a jump.
  sinceGround_ = 0.0f;
  sinceJump_ += kStep;
  top_ = feet.y;
  drop_ = stunned_ = 0.0f;
  airJumps_ = 0;
  jumped_ = crouchToggled_ = turning_ = false;
  jumpEarly_ = -1.0f;

  const bool moves = glm::length(keys.dir) > 1e-4f;
  sprinting_ = keys.fast && moves && CanSprint(mv.stamina, stamina_);
  StepStamina(mv.stamina, stamina_, sprinting_, kStep);
  const auto air = AirOf(mv);
  if (climb_.left <= 0.0f && moves && !water_.under) StartClimb(app, mv, dims, here, keys.dir);
  if (climb_.left > 0.0f) {
    // First up along the wall, then onto the edge.
    climb_.left -= kStep;
    const bool up = feet.y < climb_.top + 0.03f;
    if (!up && !climb_.over) {
      climb_.over = true;
      climb_.left = std::min(climb_.left, 0.45f);
    }
    water_.velocity = climb_.over ? climb_.way * 1.7f : climb_.way * 0.4f + glm::vec3(0.0f, 2.3f, 0.0f);
    app.physics.SwimCharacter(kStep, water_.velocity, dims, air);
    if (climb_.left <= 0.0f || !moves) climb_ = {};
  } else {
    // Under water it goes where the view goes, at the surface along it.
    glm::vec3 wish = keys.dir;
    if (moves && water_.under) wish = app.camera.Forward() * glm::dot(keys.dir, keys.forward) + app.camera.Right() * glm::dot(keys.dir, keys.right);
    wish *= sprinting_ ? mv.water.fast : mv.water.speed * std::min(keys.push, 1.0f);
    app.physics.SwimCharacter(kStep, water_.Stroke(mv.water, here, dims.eyeHeight, wish, keys.rise, kStep), dims, air);
  }
  const glm::vec3 real = (app.physics.CharacterFeet() - feet) / kStep;
  if (climb_.left <= 0.0f) water_.Settle(real);
  velocity_ = real;
  // Bobbing up and down on the waves is no swimming.
  actualSpeed_ = moves || keys.rise != 0.0f ? glm::length(real) : glm::length(glm::vec2(real.x, real.z));
  body_.walk = {real.x, 0.0f, real.z};
  body_.stair = body_.stairV = 0.0f;
  if (!keys.outside) body_.yaw = app.camera.yawDeg;
  else if (moves) body_.TurnTo(keys.strafes ? app.camera.yawDeg : glm::degrees(std::atan2(-keys.dir.x, -keys.dir.z)), mv.walk, true, kStep);
  return true;
}

std::optional<WaterStir> Player::StirWater(const PlayerDims& dims)
{
  // A calm stroke makes rings, a fast one and running through shallow water make foam, too.
  const float kicks = water_.swims ? (actualSpeed_ - 0.6f) / 1.6f : (actualSpeed_ - 1.0f) / 3.0f;
  const float splash = std::min(std::exchange(splash_, 0.0f), 12.0f);
  const float foam = std::clamp(std::max(kicks, splash / 3.0f), 0.0f, 1.0f);
  // Each stroke and step makes a ring of its own. Without them a body would only draw two straight lines.
  const float most = (water_.swims ? 0.35f : 0.0f) + 0.45f * std::min(actualSpeed_, 1.0f);
  const float push = 1.0f - most * (0.5f + 0.5f * std::cos(glm::two_pi<float>() * stroke_));
  const float turn = glm::radians(body_.yaw), aside = 0.2f * most * std::sin(glm::pi<float>() * stroke_);
  return trail_.Follow(rest_ + aside * glm::vec2(std::cos(turn), -std::sin(turn)), 0.8f * dims.radius + 0.05f * splash, water_.deep, dims.height, foam, push);
}

// The drawn body. Who swims lies stretched out: raised, or the head would sink to where the chest was, and under water it
// points to where it goes.
void Player::LieInWater(const PlayerDims& dims, float dt)
{
  const auto ease = [dt](float& value, float to, float seconds) { value = glm::mix(to, value, std::exp(-dt / seconds)); };
  const bool swims = water_.swims && climb_.left <= 0.0f;
  const float flat = glm::length(glm::vec2(velocity_.x, velocity_.z));
  ease(prone_, swims ? std::clamp(actualSpeed_ / 0.9f, 0.0f, 1.0f) : 0.0f, 0.14f);
  ease(lean_, swims && water_.under ? prone_ * std::clamp(glm::degrees(std::atan2(velocity_.y, flat)), -75.0f, 75.0f) : 0.0f, 0.18f);
  bodyRoot_.rotationDeg.x = 0.0f;
  if (prone_ < 1e-3f && std::abs(lean_) < 0.05f) return;
  bodyRoot_.position.y += 0.22f * dims.height * prone_;
  // It turns about the hips.
  const glm::vec3 hips(0.0f, 0.55f * dims.height, 0.0f);
  bodyRoot_.rotationDeg.x = lean_;
  bodyRoot_.position += hips - RotationMatrix(bodyRoot_.rotationDeg) * hips;
}

// The wall of a pool, a dock, a boat: who swims against an edge that is low enough gets out onto it.
void Player::StartClimb(App& app, const CharacterMovement& mv, const PlayerDims& dims, const WaterHere& here, glm::vec3 way)
{
  const glm::vec3 feet = app.physics.CharacterFeet();
  const float most = here.surface + mv.water.climb;
  const glm::vec3 beyond = feet + way * (dims.radius + 0.25f);
  float top = 0.0f;
  glm::vec3 normal(0.0f);
  if (!app.physics.WalkFloor({beyond.x, most, beyond.z}, most - feet.y, top, normal) || normal.y < 0.7f) return;
  // Up there it has to stand, not swim. What is lower than this it swims over.
  if (top < feet.y + 0.1f || here.surface - top > SwimBody::From(mv.water, dims.height, dims.eyeHeight) - 0.1f) return;
  RayHit wall;
  if (!app.physics.Raycast({feet.x, top - 0.06f, feet.z}, way, dims.radius + 0.25f, wall) || std::abs(wall.normal.y) > 0.5f) return;
  if (!app.physics.WalkRoom({beyond.x, top + 0.03f, beyond.z}, dims.radius, dims.height, 0.05f)) return;
  climb_ = {(top - feet.y) / 2.3f + 0.7f, top, way, false};
}

}  // namespace cave
