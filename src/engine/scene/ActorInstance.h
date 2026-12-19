#pragma once
// An actor placed in a level: which actor asset (game/ActorAsset.h, by name)
// and where. Kept apart from Scene::objects on purpose: objects are static
// world geometry (collision, CSG, baked lighting); actor instances are runtime
// things that may move in Play, so they are never baked and never collide.

#include <engine/reflect/Reflect.h>
#include <engine/scene/Types.h>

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

struct ActorInstance {
  uint32_t id = 0;
  std::string name = "Actor";
  std::string asset;  // ActorAsset::name
  Transform transform;
  bool enabled = true;  // off: not spawned in Play, not drawn
  ActorBindings bindings;
};
BOOST_DESCRIBE_STRUCT(ActorInstance, (), (id, name, asset, transform, enabled, bindings))

}  // namespace cave
