#pragma once
// Simpler copies of a body for the distance, and where a posed body reaches. Made once for every model with bones.
#include "Skeleton.h"
#include <span>
#include <vector>

namespace cave {
struct SkinLevel {
  // Empty in the first level: that is the body itself.
  std::vector<Vertex> points;
  std::vector<Skeleton::Influence> influences;
  std::vector<uint32_t> indices;
  std::vector<uint32_t> counts; // indices of every material slot
  float error=0;                // metres this copy may lie off the body
};
// Every copy keeps points of the body, with their bones and weights. It never moves or invents one.
std::vector<SkinLevel> MakeSkinLevels(const Skeleton& rig,std::span<const uint32_t> indices,std::span<const uint32_t> counts);

// The coarsest level whose error stays below a pixel. `scale` is how many pixels a metre covers where the body stands.
// `now` is the level that is drawn, -1 for none: it is kept until the change is clear.
int PickLevel(std::span<const SkinLevel> levels,float scale,int now=-1);

// For every joint the box of the points it moves, as they were bound. The last box holds what no joint moves.
struct JointBox {
  glm::vec3 lo{1e30f},hi{-1e30f};
  bool Empty() const {return lo.x>hi.x;}
};
std::vector<JointBox> JointBoxes(const Skeleton& rig);
// A skinned point is a weighted mean of what its joints make of it, so it lies in the box around all of theirs.
bool PosedBounds(const Skeleton& rig,std::span<const JointBox> boxes,std::span<const glm::mat4> palette,glm::vec3& lo,glm::vec3& hi);
} // namespace cave
