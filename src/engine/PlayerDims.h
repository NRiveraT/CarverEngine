#pragma once
// The player's size and abilities as the engine and the tools see them: the
// physics capsule, the cave checks, passage routing. Made from the player
// actor's Character Movement component (game/ActorAsset.h: PlayerDimsOf).

#include <engine/reflect/Reflect.h>

namespace cave {

struct PlayerDims {
  float radius = 0.35f;
  float height = 1.8f;
  float crouchHeight = 1.1f;  // set to height when crouching is off
  float eyeHeight = 1.65f;
  float stepHeight = 0.4f;
  float maxSlopeDeg = 35.0f;
  float walkSpeed = 2.5f;
  float jumpHeight = 1.0f;  // 0: no jumping
};
BOOST_DESCRIBE_STRUCT(PlayerDims, (), (radius, height, crouchHeight, eyeHeight, stepHeight, maxSlopeDeg, walkSpeed, jumpHeight))

}  // namespace cave
