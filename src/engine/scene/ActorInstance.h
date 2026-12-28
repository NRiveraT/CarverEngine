#pragma once
// Placed actors default to movable for compatibility with existing gameplay.

#include <engine/reflect/Reflect.h>
#include <engine/scene/Object.h>
#include <engine/scene/Material.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cave {

// Scene-owned assignments. IDs only have meaning inside the scene that
// contains this record. No actor definition owns a placed object's ID.
struct ActorBinding {
  uint64_t slot=0;
  uint32_t instance=0;
  std::string asset;
  uint64_t component=0;
};
BOOST_DESCRIBE_STRUCT(ActorBinding, (), (slot,instance,asset,component))
using ActorBindings=std::vector<ActorBinding>;

// One primitive to draw this frame.
struct ActorDraw {
  uint32_t instance = 0;  // ActorInstance::id
  PrimitiveShape shape = PrimitiveShape::Box;
  glm::mat4 model{1.0f};
  glm::vec3 albedo{0.6f};
  std::string material, modelAsset;
  Mobility mobility = Mobility::Movable;
  bool castShadows = true;
  JointPose pose;
  bool affectsGI=true, visibleInReflectionProbes=true;
  SurfaceLook look;
  bool onBody=false;  // a part of the player's body, not something that goes with his view
  bool operator==(const ActorDraw&) const = default;
};

struct ActorInstance {
  uint32_t id = 0;
  std::string name = "Actor";
  std::string asset;  // ActorAsset::name
  Transform transform;
  bool enabled = true;  // off: not spawned in Play, not drawn
  ActorBindings bindings;
  Mobility mobility = Mobility::Movable;
  bool castShadows = true;
  bool affectsGI=true, visibleInReflectionProbes=true;
  std::vector<std::string> tags;  // in addition to those of its asset
};
BOOST_DESCRIBE_STRUCT(ActorInstance, (), (id, name, asset, transform, enabled, bindings, mobility, castShadows, affectsGI, visibleInReflectionProbes, tags))

}  // namespace cave
