#include "PassageSection.h"

#include <carver/Sdf.h>

#include <algorithm>
#include <cmath>

namespace cave::carver {
namespace {
constexpr float kPi = 3.14159265358979f;
constexpr float kArc = kPi / 3.0f;  // each side spans 60 degrees of the upper half
}  // namespace

float SideTheta(PassageSide side, float across)
{
  across = glm::clamp(across, 0.0f, 1.0f);
  switch (side) {
    case PassageSide::Right: return across * kArc;
    case PassageSide::Ceiling: return kArc + across * kArc;
    case PassageSide::Left: return kPi - across * kArc;
  }
  return 0.0f;
}

bool ThetaSide(float theta, PassageSide& side, float& across)
{
  if (theta < 0.0f || theta > kPi) return false;
  if (theta <= kArc) {
    side = PassageSide::Right;
    across = theta / kArc;
  } else if (theta <= 2.0f * kArc) {
    side = PassageSide::Ceiling;
    across = (theta - kArc) / kArc;
  } else {
    side = PassageSide::Left;
    across = (kPi - theta) / kArc;
  }
  return true;
}

glm::vec2 EllipsePoint(float a, float b, float theta) { return {a * std::cos(theta), b * std::sin(theta)}; }

glm::vec2 EllipseInwardNormal(float a, float b, float theta)
{
  return -glm::normalize(glm::vec2(std::cos(theta) / a, std::sin(theta) / b));
}

// ---------------------------------------------------------------------------
void PassageWallOffsets::Build(const Passage& p)
{
  paths_.clear();
  maxAbs_ = maxBulge_ = 0.0f;
  for (const PassageWallPath& wp : p.wallPaths) {
    if (wp.profile.empty()) continue;
    Path path;
    path.dist = wp.dist;
    path.falloff = std::max(wp.falloff, 0.05f);
    path.side = wp.side;
    path.profile.Build(wp.profile);
    paths_.push_back(std::move(path));
    for (const glm::vec2& q : wp.profile) {
      maxAbs_ = std::max(maxAbs_, std::abs(q.y));
      maxBulge_ = std::max(maxBulge_, -q.y);
    }
  }
}

float PassageWallOffsets::Offset(float dist, float theta) const
{
  if (paths_.empty()) return 0.0f;
  // Below the floor the walls continue straight down (the offset at their floor edge).
  theta = std::fmod(std::fmod(theta, 2.0f * kPi) + 2.0f * kPi, 2.0f * kPi);
  if (theta > kPi) theta = theta < 1.5f * kPi ? kPi : 0.0f;
  PassageSide side;
  float across;
  if (!ThetaSide(theta, side, across)) return 0.0f;

  float sum = 0.0f, weights = 0.0f;
  for (const Path& p : paths_) {
    if (p.side != side) continue;
    const float w = 1.0f - glm::smoothstep(0.0f, p.falloff, std::abs(dist - p.dist));
    if (w <= 0.0f) continue;
    // Fade out towards the shoulders so neighbouring sides join smoothly
    // (the walls keep their floor edge: the floor cut takes care of it).
    float taper = 1.0f - glm::smoothstep(0.8f, 1.0f, across);
    if (side == PassageSide::Ceiling) taper *= glm::smoothstep(0.0f, 0.2f, across);
    sum += w * p.profile.Eval(across) * taper;
    weights += w;
  }
  return weights > 1.0f ? sum / weights : sum;  // overlapping paths blend
}

std::vector<glm::vec2> PassageWallOffsets::Ranges() const
{
  std::vector<glm::vec2> r;
  for (const Path& p : paths_) r.push_back({p.dist - p.falloff, p.dist + p.falloff});
  std::sort(r.begin(), r.end(), [](const glm::vec2& a, const glm::vec2& b) { return a.x < b.x; });
  std::vector<glm::vec2> merged;
  for (const glm::vec2& x : r) {
    if (!merged.empty() && x.x <= merged.back().y) merged.back().y = std::max(merged.back().y, x.y);
    else merged.push_back(x);
  }
  return merged;
}

std::vector<glm::vec2> SectionCurve(const PassageWallOffsets& offsets, float dist, float a, float b, int steps)
{
  std::vector<glm::vec2> curve;
  curve.reserve(steps);
  const float maxInward = 0.8f * std::min(a, b);  // pushing further in would fold the outline
  for (int i = 0; i < steps; ++i) {
    const float theta = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(steps);
    const float o = std::min(offsets.Offset(dist, theta), maxInward);
    curve.push_back(EllipsePoint(a, b, theta) + EllipseInwardNormal(a, b, theta) * o);
  }
  return curve;
}

// ---------------------------------------------------------------------------
void PassageSectionField::AddSection(const PassageWallOffsets& offsets, float dist, float a, float b, float cell, float margin)
{
  const std::vector<glm::vec2> curve = SectionCurve(offsets, dist, a, b, 128);
  Section s;
  s.dist = dist;
  const float reach = offsets.MaxBulge() + margin;
  s.origin = glm::vec2(-(a + reach), -(b + reach));
  s.nx = static_cast<int>(std::ceil(2.0f * (a + reach) / cell)) + 2;
  s.ny = static_cast<int>(std::ceil(2.0f * (b + reach) / cell)) + 2;
  s.values.resize(static_cast<size_t>(s.nx) * s.ny);
  for (int j = 0; j < s.ny; ++j)
    for (int i = 0; i < s.nx; ++i) s.values[static_cast<size_t>(j) * s.nx + i] = SdPolygon(curve, s.origin + glm::vec2(i, j) * cell);
  sections_.push_back(std::move(s));
}

float PassageSectionField::SampleSection(const Section& s, float x, float y) const
{
  const float gx = glm::clamp((x - s.origin.x) / cell_, 0.0f, static_cast<float>(s.nx - 1) - 1e-3f);
  const float gy = glm::clamp((y - s.origin.y) / cell_, 0.0f, static_cast<float>(s.ny - 1) - 1e-3f);
  const int i = static_cast<int>(gx), j = static_cast<int>(gy);
  const float fx = gx - i, fy = gy - j;
  const float* r0 = &s.values[static_cast<size_t>(j) * s.nx + i];
  const float* r1 = r0 + s.nx;
  return glm::mix(glm::mix(r0[0], r0[1], fx), glm::mix(r1[0], r1[1], fx), fy);
}

bool PassageSectionField::Sample(float dist, float x, float y, float& d) const
{
  if (sections_.size() < 2) return false;
  const auto it = std::lower_bound(sections_.begin(), sections_.end(), dist, [](const Section& s, float v) { return s.dist < v; });
  if (it == sections_.end() || it == sections_.begin()) {
    if (it == sections_.begin() && std::abs(it->dist - dist) < 1e-4f) {
      d = SampleSection(*it, x, y);
      return true;
    }
    return false;
  }
  const Section& hi = *it;
  const Section& lo = *(it - 1);
  if (hi.dist - lo.dist > spacing_ * 1.01f) return false;  // a gap between two wall-path ranges
  const float t = (dist - lo.dist) / (hi.dist - lo.dist);
  d = glm::mix(SampleSection(lo, x, y), SampleSection(hi, x, y), t);
  return true;
}

}  // namespace cave::carver
