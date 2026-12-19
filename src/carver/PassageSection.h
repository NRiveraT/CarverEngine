#pragma once
// Passage cross-sections with wall paths. The plain section is an ellipse
// (half-width a, height b) in the passage frame (x = side, y = up), cut at
// its floor later. Wall paths move it inward or outward locally. Where they
// act, the signed 2D distance to the modified section is precomputed every
// 0.5 m along the passage (as for chamber wall paths: a first-order estimate
// was measured to be unsafe for brick culling); elsewhere the analytic
// ellipse is used.

#include <carver/Layout.h>
#include <carver/Profile.h>

#include <glm/glm.hpp>

#include <vector>

namespace cave::carver {

// Angle around the section: 0 = right floor edge, pi/2 = top, pi = left floor
// edge (the lower half continues to 2*pi).
float SideTheta(PassageSide side, float across);
// The side and across (0..1) at an angle on the upper half; false on none.
bool ThetaSide(float theta, PassageSide& side, float& across);
glm::vec2 EllipsePoint(float a, float b, float theta);
glm::vec2 EllipseInwardNormal(float a, float b, float theta);

// The combined inward offset of a passage's wall paths at (distance, angle).
class PassageWallOffsets {
public:
  void Build(const Passage& p);
  bool Empty() const { return paths_.empty(); }
  float Offset(float dist, float theta) const;
  // Distance ranges where any wall path acts.
  std::vector<glm::vec2> Ranges() const;
  float MaxAbsOffset() const { return maxAbs_; }
  float MaxBulge() const { return maxBulge_; }

private:
  struct Path {
    float dist, falloff;
    PassageSide side;
    MonotoneCubic profile;
  };
  std::vector<Path> paths_;
  float maxAbs_ = 0.0f, maxBulge_ = 0.0f;
};

// The section outline at a distance: `steps` points around the ellipse, moved by the offsets.
std::vector<glm::vec2> SectionCurve(const PassageWallOffsets& offsets, float dist, float a, float b, int steps = 96);

// Precomputed signed distances to the modified section, every `spacing`
// metres where wall paths act.
class PassageSectionField {
public:
  // halfWidthAt / heightAt give the plain section's size along the passage.
  template <class SizeFn>
  void Build(const PassageWallOffsets& offsets, SizeFn sizeAt, float cell, float margin, float spacing = 0.5f);
  // False where no wall path acts (use the analytic ellipse).
  bool Sample(float dist, float x, float y, float& d) const;
  float Spread() const { return spread_; }  // how far the field may be off from a true distance: brick margin

private:
  struct Section {
    float dist;
    glm::vec2 origin;
    int nx, ny;
    std::vector<float> values;
  };
  void AddSection(const PassageWallOffsets& offsets, float dist, float a, float b, float cell, float margin);
  float SampleSection(const Section& s, float x, float y) const;
  std::vector<Section> sections_;  // ascending dist
  float spacing_ = 0.5f, cell_ = 0.25f, spread_ = 0.0f;
};

template <class SizeFn>
void PassageSectionField::Build(const PassageWallOffsets& offsets, SizeFn sizeAt, float cell, float margin, float spacing)
{
  sections_.clear();
  spacing_ = spacing;
  cell_ = cell;
  spread_ = offsets.MaxAbsOffset();
  for (const glm::vec2 range : offsets.Ranges()) {
    const float start = std::floor(range.x / spacing) * spacing;
    for (float d = start; d <= range.y + spacing; d += spacing) {
      if (!sections_.empty() && d <= sections_.back().dist + 1e-4f) continue;  // overlapping ranges
      const glm::vec2 ab = sizeAt(d);
      AddSection(offsets, d, ab.x, ab.y, cell, margin);
    }
  }
}

}  // namespace cave::carver
