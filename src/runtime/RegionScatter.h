#pragma once
#include <carver/TerrainScatter.h>
#include <engine/TerrainScatterDraw.h>
#include <SDL3/SDL_log.h>
#include <array>
#include <utility>

namespace cave {
// Project once from the complete proxy. Streaming is free to retire the
// source chunks and change detail without moving stones under the camera.
class RegionScatter {
  struct Patch {
    ScatterRule rule;
    std::vector<carver::ScatterPlacement> placements;
  };
  std::array<Patch,ScatterData::maxRules> patches_;
  std::vector<DrawItem> scratch_;
public:
  void Prepare(App& app,const carver::ChunkMap& base,const carver::CaveSdf& field,float voxel) {
    patches_={};
    const auto& rules=app.scene.scatter.rules;
    if (rules.size()>patches_.size()) return;
    for (size_t i=0;i<rules.size();++i) {
      if (!rules[i].enabled || !ValidScatter(rules[i])) continue;
      auto& patch=patches_[i];
      patch.rule=rules[i];
      const auto issue=carver::dressing::ScatterCells(patch.rule,app.scene.playerStart,base,
                                                      voxel,field.Land(),patch.placements);
      if (!issue.empty()) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Terrain scatter %u: %s",
                                       unsigned(i+1),issue.c_str());
    }
  }

  void Draw(App& app,std::vector<DrawItem>& items) {
    TerrainScatterDraw pass(app,items,scratch_);
    for (const auto& p:patches_) pass.Add(p.rule,p.placements);
  }
};
} // namespace cave
