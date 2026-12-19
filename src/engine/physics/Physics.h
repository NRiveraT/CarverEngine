#pragma once
// Jolt, used directly (setup follows Jolt's HelloWorld sample, the character
// follows its CharacterVirtual sample). Jolt headers stay in Physics.cpp.

#include <engine/PlayerDims.h>

#include <glm/glm.hpp>

#include <memory>
#include <vector>

namespace cave {

struct StaticMesh {
  std::vector<glm::vec3> positions;  // world space
  std::vector<uint32_t> indices;
};

struct RayHit {
  glm::vec3 position{0.0f};
  glm::vec3 normal{0.0f, 1.0f, 0.0f};
  float distance = 0.0f;
};

class Physics {
public:
  Physics();
  ~Physics();

  bool Init();
  void Shutdown();

  // Replaces every static body with these meshes.
  void SetStaticMeshes(const std::vector<StaticMesh>& meshes);

  // Fixed pool of kinematic boxes, reused across Play frames.
  void SyncBoxes(const std::vector<glm::mat4>& boxes);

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

  bool Raycast(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, RayHit& hit) const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace cave
