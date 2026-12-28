#pragma once
// The saved state sets (States.h) and how a mesh finds the one it plays. In files, assets/animboards/<id>.animboard, and in
// the code they keep the name Anim Board.
#include "Model.h"
#include "States.h"
#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <SDL3/SDL_log.h>
#include <fstream>
#include <map>

namespace cave {
using AnimBoard=StateSet;

// A set without a mesh fits every body.
inline bool Fits(const StateSet& set,const ModelAsset& asset) {
  return set.modelId.empty() ? set.modelName.empty() || asset.name==set.modelName : asset.assetId==set.modelId;
}

// Main thread only. Never read files in the per-draw lookup.
struct AnimLibrary {
  std::map<std::string,AnimBoard> entries;
  std::filesystem::path dir=ProjectRoot()/"assets"/"animboards";
  static bool Safe(const std::string& id) {
    return !id.empty() && id.size()<=64 &&
      id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos;
  }
  AnimLibrary() {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir,ec),end; !ec && it!=end;it.increment(ec)) {
      auto path=it->path();
      auto id=path.stem().string();
      if (path.extension()!=".animboard" || !Safe(id)) continue;
      try {
        std::ifstream in(path);
        auto board=LoadStates(json::parse(in));
        if (!board.name.empty()) entries.emplace(id,std::move(board));
      } catch (const std::exception& e) {SDL_Log("%s is not read: %s",path.string().c_str(),e.what());}
    }
    // The ready ones are always there. Saved once, the file counts.
    for (const auto& ready:ReadySets()) if (!entries.contains(ready.file)) entries.emplace(ready.file,MakeReady(ready.file));
  }
  bool Save(const std::string& id,const AnimBoard& board) {
    if (!Safe(id)) return false;
    std::error_code ec;
    std::filesystem::create_directories(dir,ec);
    if (ec || !WriteFileAtomic((dir/(id+".animboard")).string(),SaveStates(board).dump(1))) return false;
    entries[id]=board;
    return true;
  }
};
// Straight from the file, for work beside the main thread.
inline bool ReadStates(const std::string& id,StateSet& out) {
  if (!AnimLibrary::Safe(id)) return false;
  std::ifstream in(ProjectRoot()/"assets"/"animboards"/(id+".animboard"));
  if (in) out=LoadStates(json::parse(in));
  else if (IsReady(id)) out=MakeReady(id);
  else return false;
  return true;
}
inline AnimLibrary& Boards() { static AnimLibrary library;return library; }

// The set this mesh plays, or none: then its clip plays.
inline const AnimBoard* BoardFor(const ModelAsset& asset,const JointPose& pose) {
  if (pose.board.empty()) return nullptr;
  const auto& entries=Boards().entries;
  const auto it=entries.find(pose.board);
  if (it==entries.end() || it->second.layers.empty() || it->second.layers[0].states.empty()) return nullptr;
  return Fits(it->second,asset) && asset.Geometry() && asset.Geometry()->skin ? &it->second : nullptr;
}
// What a mesh shows. A running body has its mix already, everything else gets the first state of its set.
inline JointPose EvaluatePose(const ModelAsset& asset,const JointPose& input,float seconds=0) {
  if (!input.mix.empty()) return input;
  const auto* board=BoardFor(asset,input);
  return board ? StillPose(*asset.Geometry()->skin,*board,input,seconds) : input;
}
}
