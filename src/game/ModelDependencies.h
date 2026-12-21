#pragma once
#include <game/ActorAsset.h>
#include <engine/scene/Content.h>

namespace cave {
// The catalog is authoritative for identity. The level owns the selected
// revisions, material overrides and memory admission. Never load all actors.
struct ModelDependencies {
  static size_t Key(const Scene&,const ActorAsset&,const std::vector<ActorAsset>&,const std::string&);
  static std::string Resolve(Scene&,ActorAsset&,std::vector<ActorAsset>&,
                             const std::string& preview={},bool retry=false);
};
}
