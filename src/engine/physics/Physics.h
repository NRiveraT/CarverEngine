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

class ActorWorld;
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

  // Fixed pool of kinematic boxes, reused across Play frames.
  void StepActors(ActorWorld& world,float dt);
  void ClearActors();
  void SyncBoxes(const std::vector<glm::mat4>& boxes,float dt=0,bool integrate=false,bool afterPhysics=false);

  // The player capsule. Its position is the feet (bottom of the capsule).
  void CreateCharacter(const PlayerDims& dims, const glm::vec3& feet);
  void TeleportCharacter(const glm::vec3& feet);
  // A taller or shorter capsule (crouching); false, and unchanged, when the
  // new capsule doesn't fit where the character stands (no room to stand up).
  bool SetCharacterHeight(float height);
  float CharacterHeight() const;
  // wishVelocity is horizontal (m/s); jump is applied only when on ground.
  // airControl: how much of wishVelocity applies in the air (0..1; 1 = full).
  void UpdateCharacter(float dt, const glm::vec3& wishVelocity, bool jump, const PlayerDims& dims, float airControl = 1.0f);
  glm::vec3 CharacterFeet() const;
  bool CharacterOnGround() const;

  bool Raycast(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, RayHit& hit,bool terrainOnly=false) const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace cave
