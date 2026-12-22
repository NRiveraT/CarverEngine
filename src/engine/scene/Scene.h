#pragma once
#include <carver/PaintField.h>
// A level's scene: plain data, vectors of structs, no ECS. Every struct is
// described for reflection, so it saves, loads, undoes and shows in the
// inspector without extra code. Each kind of element has its own header;
// this one only gathers them. New kinds of placeable things should become
// actor assets with components (src/game/), not new structs here.

#include <engine/scene/ActorInstance.h>
#include <engine/scene/LevelKey.h>
#include <engine/scene/Light.h>
#include <engine/scene/MeshData.h>
#include <engine/scene/Material.h>
#include <engine/scene/Scatter.h>
#include <engine/scene/Model.h>
#include <memory>
#include <map>
#include <engine/scene/RenderSettings.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace cave {

// Generated world-space faces, keyed by the brush that supplied each face.
struct CutEdge {
  uint32_t owner, other;
  glm::vec3 a, b; // world endpoints before seam bevels
  glm::vec3 sideA, sideB; // unit directions into each adjacent face
  bool concave;
  float limit;
};
struct BrushIsland {
  std::vector<CutEdge> cuts;
  bool cutsLimited = false;
  std::vector<Object> inputs;
  std::map<uint32_t, MeshData> meshes;
};

struct WorldGeometry {
  std::map<uint32_t, std::shared_ptr<const BrushIsland>> islands;
  size_t rebuilt = 0;
  std::vector<Object> inputs;
  std::map<uint32_t, std::shared_ptr<const MeshData>> surfaces;
};

struct Scene {
  mutable std::shared_ptr<const WorldGeometry> geometry;
  mutable std::string geometryError;
  std::shared_ptr<const WorldGeometry> Geometry() const;
  void MoveObject(uint32_t id, uint32_t target, bool after);
  std::vector<Light> lights;
  std::vector<Object> objects;
  // Placed actors (engine/scene/ActorInstance.h): runtime, not part of the static world.
  std::vector<ActorInstance> actors;
  RenderSettings render;
  MaterialLibrary materials;
  std::vector<carver::PaintStamp> rockPaint;
  std::vector<ModelAsset> models;
  glm::vec3 playerStart{0.0f, 0.1f, 4.0f};  // the player's feet; the player itself is assets/player.actor.json
  uint32_t nextId = 1;
  ActorBindings playerBindings;
  // Parent IDs drive Play. Groups and folders are editor-only. Poses on disk stay in world space.
  std::vector<LevelLink> organization;
  ScatterData scatter;
  // Not saved: the "player" block of a level saved before the player became
  // an actor asset (null if none), for migrating it (game/ActorAsset.h).
  json legacyPlayer;

  uint32_t NewId() { return nextId++; }
};
BOOST_DESCRIBE_STRUCT(Scene, (), (lights, objects, actors, render, playerStart, nextId, materials, models, rockPaint, playerBindings, organization, scatter))

// A small scene to start from when no file exists.
Scene MakeDefaultScene();

bool LoadScene(const std::string& path, Scene& out, std::string* error = nullptr);
bool SaveScene(const std::string& path, const Scene& scene, std::string* error = nullptr);

inline bool IsSkinned(const Scene& scene,const std::string& model)
{
  const auto* asset=FindModel(scene,model);
  return asset && asset->Geometry() && asset->Geometry()->skin;
}
}  // namespace cave
