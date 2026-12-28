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
#include <peaks/Place.h>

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
  std::vector<RockCut> rockCuts;    // those that reach this island
  std::map<uint32_t, MeshData> meshes;
  std::vector<uint32_t> working;    // cuts that took something away
};

struct WorldGeometry {
  std::map<uint32_t, std::shared_ptr<const BrushIsland>> islands;
  size_t rebuilt = 0;
  std::vector<Object> inputs;
  std::vector<RockCut> rockCuts;
  std::map<uint32_t, std::shared_ptr<const MeshData>> surfaces;
  struct Shared {
    std::vector<std::shared_ptr<const BrushIsland>> from;
    std::shared_ptr<const MeshData> mesh;
  };
  std::map<uint32_t, Shared> shared;  // faces of rock cuts, by the islands they are in
  // Rock cuts that keep their own look inside a building. Nobody placed these objects: they only say how the faces in
  // `surfaces` look, under the id of the cut.
  std::vector<Object> linings;
  // The objects of a scene that can have a surface, and the linings.
  std::vector<const Object*> Solids(const std::vector<Object>& objects) const {
    std::vector<const Object*> all;
    all.reserve(objects.size() + linings.size());
    for (const auto& o : objects) all.push_back(&o);
    for (const auto& o : linings) all.push_back(&o);
    return all;
  }
  bool Cuts(uint32_t id) const {
    for (const auto& [key, island] : islands)
      for (const auto cut : island->working) if (cut == id) return true;
    return false;
  }
};

// What happens to a player who falls out of the level: back to the last checkpoint.
enum class FallLimit { Automatic, Height, Off };
BOOST_DESCRIBE_ENUM(FallLimit, Automatic, Height, Off)
struct PlayRules {
  static constexpr float kBelow = 20.0f;   // Automatic: this far under the lowest thing that stands still
  FallLimit fallLimit = FallLimit::Automatic;
  float fallHeight = -20.0f;               // Height: world Y
};
BOOST_DESCRIBE_STRUCT(PlayRules, (), (fallLimit, fallHeight))

struct Scene {
  mutable std::shared_ptr<const WorldGeometry> geometry;
  mutable std::string geometryError;
  std::shared_ptr<const WorldGeometry> Geometry() const;
  void MoveObject(uint32_t id, uint32_t target, bool after);
  std::vector<Light> lights;
  std::vector<Object> objects;
  std::vector<RockCut> rockCuts;  // the cuts of the layout that reach buildings, from carver::ShareCuts. Not saved
  // Placed actors (engine/scene/ActorInstance.h): runtime, not part of the static world.
  std::vector<ActorInstance> actors;
  RenderSettings render;
  MaterialLibrary materials;
  std::vector<carver::PaintStamp> rockPaint;
  std::vector<ModelAsset> models;
  glm::vec3 playerStart{0.0f, 0.1f, 4.0f};  // the player's feet; the player itself is assets/player.actor.json
  PlayRules play;
  std::string playerActor;  // or, for this level, assets/<playerActor>.actor.json
  uint32_t nextId = 1;
  ActorBindings playerBindings;
  // Parent IDs drive Play. Groups and folders are editor-only. Poses on disk stay in world space.
  std::vector<LevelLink> organization;
  ScatterData scatter;
  peaks::Place peaks;  // mountains of this level
  // Not saved: the "player" block of a level saved before the player became
  // an actor asset (null if none), for migrating it (game/ActorAsset.h).
  json legacyPlayer;

  uint32_t NewId() { return nextId++; }
};
BOOST_DESCRIBE_STRUCT(Scene, (), (lights, objects, actors, render, playerStart, playerActor, play, nextId, materials, models, rockPaint, playerBindings, organization, scatter, peaks))

// A small scene to start from when no file exists.
Scene MakeDefaultScene();

bool LoadScene(const std::string& path, Scene& out, std::string* error = nullptr);
// Every water of the level gets a number of its own, and what is put into the level next gets one no water has. A level
// read from its file has that. A level read from anything else may come from a program that knew water without numbers.
void SettleWater(Scene& scene);
bool SaveScene(const std::string& path, const Scene& scene, std::string* error = nullptr);

inline bool IsSkinned(const Scene& scene,const std::string& model)
{
  const auto* asset=FindModel(scene,model);
  return asset && asset->Geometry() && asset->Geometry()->skin;
}
}  // namespace cave
