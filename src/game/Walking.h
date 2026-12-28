#pragma once
// How a body with weight goes over the ground: speeds up, brakes, turns, glides up a stair. The player and the people who
// live in a level use the same functions with the same settings (CharacterMovement). One call each per fixed step.
#include <engine/physics/Physics.h>
#include <game/ActorAsset.h>

namespace cave {

struct WalkBody {
  glm::vec3 walk{0.0f};             // own velocity along the ground
  float yaw = 0.0f;                 // degrees
  float stair = 0.0f, stairV = 0.0f;  // height still to make up after a step, so body and camera glide

  // Turns to `want` degrees as fast as it may. Returns how far it was off.
  float TurnTo(float want, const WalkSection& s, bool ground, float dt);
  // How much of the speed is left while the body still turns into the way `dir` (length 1). She brakes, turns and goes
  // off again, she does not run backwards meanwhile.
  float Ahead(glm::vec3 dir) const;
  // What `wish` becomes with weight. `moving`: somebody wants to go.
  glm::vec3 Weigh(glm::vec3 wish, const WalkSection& s, bool ground, bool moving, float dt);
  // After the step: `delta` is the way really gone. A wall takes the speed away, a stair is made up softly.
  void Settle(glm::vec3 delta, bool ground, float stepHeight, float dt);
};

Physics::CharacterAir AirOf(const CharacterMovement& movement);

}  // namespace cave
