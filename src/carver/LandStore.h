#pragma once
// Finds the solved land for a mountain. The layout holds the plan (the text), the solved heights live here and in <level>.land.
// Going back with Undo finds the heights of the earlier plan again.
#include "LandMap.h"
#include <memory>
#include <string>

namespace cave::carver {

struct Layout;
struct MountainRelief;

namespace LandStore {

// What the rock is made from now: the land of this very plan, else the last one shown for it, else the file, else level ground.
// Throws std::invalid_argument when a mountain without a plan has no file.
std::shared_ptr<const LandMap> For(const MountainRelief&);
// The finished land of this plan, or nothing. Reads the file when it holds this plan.
std::shared_ptr<const LandMap> Finished(const MountainRelief&);
// The solved land of a mountain and nothing that stands in for it: the finished land of its plan, or without a plan its
// file as it lies there now. Nothing when the land of the plan is not made yet. What is cooked is made from this one.
// Throws std::invalid_argument with a plain sentence when the plan has a mistake or such a file cannot be read.
std::shared_ptr<const LandMap> Solved(const MountainRelief&);
// Keep a land. A preview only stands in until the finished one arrives.
void Finish(const MountainRelief&, std::shared_ptr<const LandMap>);
void Preview(const MountainRelief&, std::shared_ptr<const LandMap>);
void EndPreview(const MountainRelief&);

// The key of a plan's text. Throws std::invalid_argument with the line and what is wrong.
uint64_t PlanKey(const std::string& plan);

// Every mountain with a plan gets files of its own beside its level: <level>.land and <level>.land.txt, the second one <level>.2.land.
// True when a name changed.
bool Name(Layout&, const std::string& scenePath);
// True when `land` is such a name for this level. Files with another name belong to another level.
bool Beside(const std::string& scenePath, const std::string& land);
std::string TextFile(const MountainRelief&);  // full path of <level>.land.txt
// Writes the plan to the text file, unless the file holds it already. Saving a level does this for its mountains (LevelFiles::Save).
bool SaveText(const MountainRelief&, std::string& error);
// Writes the finished land, unless there is none or the file holds it already.
bool SaveLand(const MountainRelief&, std::string& error);
// Takes over what somebody changed in the text file of this mountain since the level was saved. Returns what is wrong with
// the file, or an empty text. LevelFiles decides which text is such a change, see there.
std::string ReadText(MountainRelief&);

} // namespace LandStore
} // namespace cave::carver
