#pragma once
// Chamber wall profiles. A profile is an offset function P(h): how far the
// wall stands inward from the footprint outline at height h above the floor
// (negative = outward: bulge or overhang). Used by the SDF (the wall is the
// curve e = -P(h) in (outline distance, height) space) and by the editor to
// draw profiles.

#include <carver/Layout.h>

#include <glm/glm.hpp>

#include <vector>

namespace cave::carver {

// Monotone cubic Hermite interpolation (Fritsch & Carlson 1980): smooth, and
// never overshoots the control points. Constant beyond the ends.
class MonotoneCubic {
public:
  void Build(const std::vector<glm::vec2>& points);  // (x, y), any order
  float Eval(float x) const;
  bool Empty() const { return x_.empty(); }

private:
  std::vector<float> x_, y_, m_;
};

// One profile: the wall curve up to its last control point, then a quarter
// ellipse curving inward to the apex at (offset W, height H). W is the
// footprint's inradius, so the dome closes at the deepest point.
struct WallProfile {
  MonotoneCubic wall;
  float hEnd = 0.0f, oEnd = 0.0f;  // where the dome starts
  float W = 1.0f, H = 1.0f;

  static WallProfile Default(float domeStart, float W, float H);
  static WallProfile FromPath(const WallPath& path, float W, float chamberHeight);
  float Offset(float h) const;
};

// All profiles of one chamber and how they mix around the footprint:
//   no wall paths   the default profile (auto dome start)
//   one             its profile, all the way round
//   two or more     each owns the wall around it; neighbours blend smoothly
//                   halfway between them, over the average of their `blend`
//                   widths (at most the whole gap)
class ChamberProfiles {
public:
  // perimeter: length of the footprint outline in metres.
  void Build(const Chamber& c, float domeStart, float W, float perimeter);
  bool HasWallPaths() const { return !paths_.empty(); }
  float Offset(float s, float h) const;  // s = position along the outline, 0..1
  const WallProfile& Default() const { return default_; }
  const WallProfile& Path(size_t i) const { return paths_[order_[i]]; }

  // Largest outward bulge and highest local ceiling, for bounds.
  float MaxBulge() const { return maxBulge_; }
  float MaxHeight() const { return maxHeight_; }

private:
  WallProfile default_;
  std::vector<WallProfile> paths_;
  std::vector<size_t> order_;       // indices into paths_, sorted by s
  std::vector<float> s_, blend_;    // per path, in order_ order
  float perimeter_ = 1.0f;
  float maxBulge_ = 0.0f, maxHeight_ = 0.0f;
};

// Signed 2D distance to the blended wall profile, precomputed. For `bins`
// positions around the footprint, the profile curve e = -P(s, h) is sampled
// into a polyline in (e, h) space and its distance stored on a grid (negative
// inside the room). Sampling interpolates between neighbouring positions.
// A plain first-order estimate (e + P) / |grad| is not good enough here: it
// measures towards the wall at the same height, and in a flattened dome the
// nearest surface is the ceiling above (measured: it overestimated by 2.8 m).
class ProfileField {
public:
  // e covers [-W - margin, bulge + margin]; h covers [-margin, maxHeight + margin].
  void Build(const ChamberProfiles& profiles, float W, float bulge, float maxHeight, float margin, float cell, int bins);
  float Sample(float s, float e, float h) const;
  // Largest distance between two sections' curves: how much the field may
  // overestimate near the room's centre. Brick culling adds it to its margin.
  float Spread() const { return spread_; }

private:
  float SampleBin(int bin, float e, float h) const;
  int bins_ = 0, ne_ = 0, nh_ = 0;
  float e0_ = 0, h0_ = 0, cell_ = 1;
  float spread_ = 0.0f;
  std::vector<float> d_;
};

}  // namespace cave::carver
