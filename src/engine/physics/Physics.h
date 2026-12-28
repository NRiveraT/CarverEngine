#pragma once
// Jolt, used directly (setup follows Jolt's HelloWorld sample, the character
// follows its CharacterVirtual sample). Jolt headers stay in Physics.cpp.

#include <engine/PlayerDims.h>

#include <glm/glm.hpp>

#include <memory>
#include <compare>
#include <cstdint>
#include <vector>

namespace cave {

struct StaticKey {
  enum Kind { Anonymous, Object, Model, Chunk } kind=Anonymous;
  int64_t x=0;
  int y=0,z=0;
  auto operator<=>(const StaticKey&) const = default;
};

struct StaticBodyStats {
  size_t created=0, reused=0, removed=0, rejected=0;
};

struct StaticMesh {
  std::vector<glm::vec3> positions;  // world space
  std::vector<uint32_t> indices;
  StaticKey key;
  uint64_t hash=0;             // Precomputed by Carver, computed here for scene meshes.
  bool retain=false;           // Verified unchanged chunk, no array copies.

};

struct RayHit {
  glm::vec3 position{0.0f};
  glm::vec3 normal{0.0f, 1.0f, 0.0f};
  float distance = 0.0f;
};

struct MovingBox;
struct BodyHit;
class ActorWorld;
class WaterField;
struct WaterTouch;
struct WaterStir;
class Physics {
public:
  Physics();
  ~Physics();

  bool Init();
  void Shutdown();

  // Diff a complete snapshot. Unkeyed callers retain replace-all semantics.
  bool MatchesStatic(StaticKey key,uint64_t hash,size_t vertices,size_t indices) const;
  StaticBodyStats StaticStats() const;
  void SetStaticMeshes(const std::vector<StaticMesh>& meshes);

  // Boxes that move without forces, known by their names from one call to the next.
  void StepActors(ActorWorld& world,float dt,const WaterField* water=nullptr);
  void ClearActors();
  void SyncBoxes(const std::vector<MovingBox>& boxes,float dt=0,bool integrate=false,bool afterPhysics=false);

  // Who walks: a capsule whose position is the feet (its bottom). 0 is the player, the people of the level have the numbers
  // AddPerson gives. They stop at each other, and each goes through the collision box of its own actor.
  static constexpr int kPlayer = 0;
  void CreateCharacter(const PlayerDims& dims, const glm::vec3& feet);
  int AddPerson(const PlayerDims& dims, const glm::vec3& feet, uint32_t instance);
  void RemovePerson(int who);
  void TeleportCharacter(const glm::vec3& feet, int who = kPlayer);
  // A taller or shorter capsule (crouching); false, and unchanged, when the
  // new capsule doesn't fit where the character stands (no room to stand up).
  bool SetCharacterHeight(float height, int who = kPlayer);
  float CharacterHeight(int who = kPlayer) const;
  // wishVelocity is horizontal (m/s); jump is applied only when on ground.
  // airControl: how much of wishVelocity applies in the air (0..1; 1 = full).
  // lateJump: the caller lets a jump count although the ground is just gone.
  // `air` is for the way up and down: gravity, a jump in the air, sliding, pushing.
  struct CharacterAir {
    float gravity = 9.81f, fallFactor = 1.0f, maxFall = 0.0f;  // maxFall 0: no limit
    float jumpHeight = -1.0f;  // of this jump, below 0: the one of `dims`
    float cutRise = -1.0f;     // the jump key is up again: rises at most this fast. Below 0: as it is
    float slide = 1.0f;        // on ground that is too steep, 0 holds on, 1 slides
    float massKg = 70.0f, pushForce = 100.0f;
  };
  void UpdateCharacter(float dt, const glm::vec3& wishVelocity, bool jump, const PlayerDims& dims, float airControl, bool lateJump, const CharacterAir& air, int who = kPlayer);
  void UpdateCharacter(float dt, const glm::vec3& wishVelocity, bool jump, const PlayerDims& dims, float airControl = 1.0f, bool lateJump = false)
  {
    UpdateCharacter(dt, wishVelocity, jump, dims, airControl, lateJump, CharacterAir{});
  }
  // One step in water: goes with this velocity, without gravity and steps, along slopes of any angle.
  void SwimCharacter(float dt, const glm::vec3& velocity, const PlayerDims& dims, const CharacterAir& air, int who = kPlayer);
  // Throws the character. The speed is kept in the air, where the player steers but does not brake, and rubs off on the
  // ground. Motion across the launch goes on: a spring does not stop a run.
  void LaunchCharacter(const glm::vec3& velocity, int who = kPlayer);
  glm::vec3 CharacterFeet(int who = kPlayer) const;
  bool CharacterOnGround(int who = kPlayer) const;
  bool CharacterOnSteepGround(int who = kPlayer) const;  // slides, or would
  glm::vec3 CharacterVelocity(int who = kPlayer) const;
  // How the ground below moves: a lift, a platform. Zero in the air.
  glm::vec3 CharacterGroundVelocity(int who = kPlayer) const;

  // For ways over the ground (WalkGrid), blind for everybody who walks: what is below a place, and whether a person fits
  // there. What is lower than `climb` above the feet is no obstacle.
  bool WalkFloor(const glm::vec3& from, float down, float& height, glm::vec3& normal) const;
  bool WalkRoom(const glm::vec3& feet, float radius, float height, float climb) const;

  bool Raycast(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, RayHit& hit,bool terrainOnly=false) const;
  // Where a ball of this radius first touches the level.
  bool Sweep(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, float radius, RayHit& hit) const;
  // Under everything that stands still, or a huge number without any.
  float LowestPoint() const;
  // Touches that began since the last call, one per pair of bodies.
  std::vector<BodyHit> TakeHits();
  // What fell into water or left it since the last call.
  std::vector<WaterTouch> TakeWaterTouches();
  // How loose things moved the water since the last call.
  std::vector<WaterStir> TakeWaterStirs();
  // How far a ball gets from `origin` along `dir` before it touches something that is not simulated, at most `maxDistance`.
  float SphereWay(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, float radius) const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  void Float(const WaterField& water,float step);
};

}  // namespace cave
