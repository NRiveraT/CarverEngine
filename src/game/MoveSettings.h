#pragma once
// How a person moves and how the camera follows: the blocks `movement` and `camera` of a person file. They are the same
// structs the player runs on (ActorAsset.h), so nothing is written down twice. A height of 0 means: measured from the body.
#include <game/ActorAsset.h>

#include <string>
#include <vector>

namespace cave {

// What a new person starts with.
CharacterMovement PersonMovement();
PlayerCamera PersonCamera();

// A ready way to move: both blocks under one name. Six are built in, own ones are in assets/people/sets.
struct MoveSet {
  std::string name, about;
  CharacterMovement movement;
  PlayerCamera camera;
  bool own = false;  // made by the user
};
std::vector<MoveSet> MoveSets();
bool SaveMoveSet(const std::string& name, const CharacterMovement& movement, const PlayerCamera& camera, std::string& error);

// `from` into `to`, without the keys and names `to` has. Heights of the body stay when `body` is false.
void TakeMovement(CharacterMovement& to, const CharacterMovement& from, bool body);
void TakeCamera(PlayerCamera& to, const PlayerCamera& from, bool body);

}  // namespace cave
