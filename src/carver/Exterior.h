#pragma once
// The exterior: a terrain height field that hugs the cave (see Exterior in
// Layout.h). Built from the layout alone (no SDF evaluation), on a 1 m grid:
//   1. the cave's top per column: chambers stamp their footprint (plus any
//      wall-path bulge) at their highest point; passages stamp a disc of
//      their half-width at each centre-line sample, at floor + height;
//   2. ground = top + rockThickness where stamped, falling away at slopeDeg
//      elsewhere: max over columns of (top + T - distance * tan(slope)), done
//      as two chamfer passes (8 neighbours, weights 1 and sqrt 2);
//   3. max with the base height (when used), plus noise >= 0.
// Outside the grid the edge values continue (clamped lookup).

#include <carver/Layout.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace cave::carver {

class TerrainGrid {
public:
  void Build(const Layout& layout);
  bool Empty() const { return h_.empty(); }

  float Height(float x, float z) const;        // bilinear
  glm::vec2 Slope(float x, float z) const;     // d(height)/d(x, z)
  // Signed distance bound to the ground, negative above it (in the air):
  // (height - y) / sqrt(1 + L^2), L = a Lipschitz bound of the height field
  // from the parameters alone (slope and noise; see Build), so the value at a
  // point depends only on the ground there and an edit elsewhere leaves it
  // alone. Never more than the true distance, so brick culling needs no extra
  // margin; the zero set is exact.
  float Air(const glm::vec3& p) const;
  float Lipschitz() const { return lipschitz_; }
  float AirScale() const { return airScale_; }
  // The largest gradient of the bilinear patches actually built (<= Lipschitz()).
  float MeasuredLipschitz() const;

  // Where the ground differs from `old` (compared at the 1 m grid nodes of
  // both, beyond either grid's edge by its clamped continuation): the
  // changed tiles of `tile` metres, with the lowest and highest ground in
  // each, before or after.
  struct Change {
    glm::vec2 lo, hi;  // world xz
    float hMin, hMax;
  };
  std::vector<Change> Diff(const TerrainGrid& old, float tile) const;
  // Lowest and highest ground within r of c (for bounds).
  glm::vec2 HeightRange(glm::vec2 c, float r) const;
  uint64_t Hash() const { return hash_; }

private:
  float At(int i, int j) const;
  glm::ivec2 Corner() const { return glm::ivec2(origin_ / cell_); }
  glm::vec2 origin_{0.0f};  // a whole number of cells
  float cell_ = 1.0f;
  int nx_ = 0, nz_ = 0;
  std::vector<float> h_;
  uint64_t hash_ = 0;
  float lipschitz_ = 0.0f, airScale_ = 1.0f;
};

}  // namespace cave::carver
