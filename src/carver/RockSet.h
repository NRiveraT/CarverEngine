#pragma once
// A rock set breaks the walls of a rock into blocks, ledges, columns or boulders, as part of the solid.
//
// Beds of uneven thickness lie on each other. Each is broken into the cells of S. Worley, "A Cellular Texture Basis
// Function", 1996, with the true distance to the border of a cell (https://iquilezles.org/articles/voronoilines/). Every
// block is a solid of its own: what lies inside its cell and behind its face. The wall is the union of all blocks, joined
// with the smooth minimum the rock uses everywhere. So a step between two blocks is a real edge that the mesh follows, and
// the field stays a distance: it never grows by more than a metre per metre.
//
// A set only takes rock away, and never more than its depth. Nothing reaches farther out than the drawn wall. Only a block
// whose middle lies in the rock that always stays is there at all. Its place goes to its neighbours otherwise, so no block
// ever floats in the air.

#include <carver/Layout.h>

#include <glm/glm.hpp>

namespace cave::carver {

class RockBlocks {
public:
  RockBlocks() = default;
  // `most`: how deep the blocks may go at most, so that thin rock keeps its core.
  RockBlocks(const RockSet& set, uint32_t seed, float most = 1e9f);
  float Depth() const { return depth_; }

  // `wall` says how deep p lies behind the drawn wall, negative in front of it, and wallAt(q) the same for any other place.
  // Returns how deep p lies behind the broken wall. wallAt must always give the same answer for the same place.
  template <class WallAt>
  float Break(float wall, const glm::vec3& p, float edges, const WallAt& wallAt) const
  {
    if (depth_ <= 0) return wall;
    return Broken(wall, p, edges, &wallAt, [](const void* rock, const glm::vec3& q) -> float { return (*static_cast<const WallAt*>(rock))(q); });
  }

private:
  using Ask = float (*)(const void* rock, const glm::vec3& q);
  float Broken(float wall, const glm::vec3& p, float edges, const void* rock, Ask wallAt) const;

  glm::mat3 beds_{1.0f};  // from a place in the rock to its place in the beds, y across them
  uint32_t seed_ = 0, id_ = 0;
  float size_ = 1, bed_ = 1, depth_ = 0;  // metres across a block, its height, how deep it may stand back
  float loose_ = 0, ledges_ = 0, lean_ = 0, round_ = 0, filled_ = 0, wave_ = 0;  // see Look
};

}  // namespace cave::carver
