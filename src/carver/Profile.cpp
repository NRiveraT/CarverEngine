#include "Profile.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace cave::carver {

// ---------------------------------------------------------------------------
void MonotoneCubic::Build(const std::vector<glm::vec2>& pointsIn)
{
  std::vector<glm::vec2> pts = pointsIn;
  std::sort(pts.begin(), pts.end(), [](const glm::vec2& a, const glm::vec2& b) { return a.x < b.x; });
  x_.clear();
  y_.clear();
  for (const glm::vec2& p : pts) {
    if (!x_.empty() && p.x - x_.back() < 1e-4f) continue;  // need strictly increasing x
    x_.push_back(p.x);
    y_.push_back(p.y);
  }
  const size_t n = x_.size();
  m_.assign(n, 0.0f);
  if (n < 2) return;
  std::vector<float> delta(n - 1);
  for (size_t k = 0; k + 1 < n; ++k) delta[k] = (y_[k + 1] - y_[k]) / (x_[k + 1] - x_[k]);
  m_[0] = delta[0];
  m_[n - 1] = delta[n - 2];
  for (size_t k = 1; k + 1 < n; ++k) m_[k] = delta[k - 1] * delta[k] > 0.0f ? 0.5f * (delta[k - 1] + delta[k]) : 0.0f;
  for (size_t k = 0; k + 1 < n; ++k) {
    if (delta[k] == 0.0f) {
      m_[k] = m_[k + 1] = 0.0f;
      continue;
    }
    const float a = m_[k] / delta[k], b = m_[k + 1] / delta[k];
    const float r = a * a + b * b;
    if (r > 9.0f) {
      const float tau = 3.0f / std::sqrt(r);
      m_[k] = tau * a * delta[k];
      m_[k + 1] = tau * b * delta[k];
    }
  }
}

float MonotoneCubic::Eval(float x) const
{
  const size_t n = x_.size();
  if (n == 0) return 0.0f;
  if (n == 1 || x <= x_[0]) return y_[0];
  if (x >= x_[n - 1]) return y_[n - 1];
  size_t k = 0;
  while (k + 2 < n && x > x_[k + 1]) ++k;
  const float h = x_[k + 1] - x_[k], t = (x - x_[k]) / h;
  const float t2 = t * t, t3 = t2 * t;
  return (2 * t3 - 3 * t2 + 1) * y_[k] + (t3 - 2 * t2 + t) * h * m_[k] + (-2 * t3 + 3 * t2) * y_[k + 1] + (t3 - t2) * h * m_[k + 1];
}

// ---------------------------------------------------------------------------
WallProfile WallProfile::Default(float domeStart, float W, float H)
{
  WallProfile p;
  p.hEnd = std::max(domeStart, 0.01f);
  p.oEnd = 0.0f;
  p.wall.Build({{0.0f, 0.0f}, {p.hEnd, 0.0f}});
  p.W = W;
  p.H = std::max(H, p.hEnd + 0.1f);
  return p;
}

WallProfile WallProfile::FromPath(const WallPath& path, float W, float chamberHeight)
{
  if (path.profile.empty()) return Default(0.0f, W, path.height > 0.0f ? path.height : chamberHeight);
  WallProfile p;
  p.wall.Build(path.profile);
  glm::vec2 last = path.profile[0];
  for (const glm::vec2& q : path.profile)
    if (q.x > last.x) last = q;
  p.hEnd = std::max(last.x, 0.01f);
  p.oEnd = last.y;
  p.W = W;
  p.H = std::max(path.height > 0.0f ? path.height : chamberHeight, p.hEnd + 0.1f);
  return p;
}

float WallProfile::Offset(float h) const
{
  if (h <= hEnd) return wall.Eval(std::max(h, 0.0f));
  // Dome: quarter ellipse from (oEnd, hEnd) to the apex (W, H).
  const float o = std::min(oEnd, 0.95f * W);
  const float t = (h - hEnd) / (H - hEnd);
  if (t >= 1.0f) return W + (h - H) * 50.0f;  // above the apex: closed
  return W - (W - o) * std::sqrt(1.0f - t * t);
}

// ---------------------------------------------------------------------------
void ChamberProfiles::Build(const Chamber& c, float domeStart, float W, float perimeter)
{
  default_ = WallProfile::Default(domeStart, W, c.height);
  perimeter_ = std::max(perimeter, 1e-3f);
  paths_.clear();
  order_.clear();
  s_.clear();
  blend_.clear();
  maxBulge_ = 0.0f;
  maxHeight_ = c.height;
  for (const WallPath& wp : c.wallPaths) {
    paths_.push_back(WallProfile::FromPath(wp, W, c.height));
    for (const glm::vec2& q : wp.profile) maxBulge_ = std::max(maxBulge_, -q.y);
    maxHeight_ = std::max(maxHeight_, paths_.back().H);
  }
  order_.resize(paths_.size());
  std::iota(order_.begin(), order_.end(), size_t(0));
  std::sort(order_.begin(), order_.end(), [&](size_t a, size_t b) { return c.wallPaths[a].s < c.wallPaths[b].s; });
  for (size_t i : order_) {
    const WallPath& wp = c.wallPaths[i];
    s_.push_back(wp.s - std::floor(wp.s));
    blend_.push_back(std::max(wp.blend, 0.01f));
  }
}

float ChamberProfiles::Offset(float s, float h) const
{
  const size_t n = order_.size();
  if (n == 0) return default_.Offset(h);
  s -= std::floor(s);
  const float L = perimeter_;

  if (n == 1) return paths_[order_[0]].Offset(h);  // the whole chamber

  // The pair of paths around s (cyclic) and how far along between them. Each
  // owns its half of the gap; they blend in a band centred where they meet.
  size_t i = n - 1;
  for (size_t k = 0; k < n; ++k)
    if (s_[k] <= s) i = k;
  const size_t j = (i + 1) % n;
  auto forward = [](float from, float to) { return to >= from ? to - from : to + 1.0f - from; };
  const float gap = forward(s_[i], s_[j]) * L;
  const float d = forward(s_[i], s) * L;
  const float a = paths_[order_[i]].Offset(h), b = paths_[order_[j]].Offset(h);
  const float width = std::min(0.5f * (blend_[i] + blend_[j]), gap);
  if (width < 1e-4f) return d < 0.5f * gap ? a : b;
  const float t = (d - 0.5f * (gap - width)) / width;
  return glm::mix(a, b, glm::smoothstep(0.0f, 1.0f, t));
}

// ---------------------------------------------------------------------------
void ProfileField::Build(const ChamberProfiles& profiles, float W, float bulge, float maxHeight, float margin, float cell, int bins)
{
  bins_ = bins;
  cell_ = cell;
  e0_ = -W - margin;
  h0_ = -margin;
  ne_ = static_cast<int>(std::ceil((W + bulge + 2 * margin) / cell)) + 2;
  nh_ = static_cast<int>(std::ceil((maxHeight + 2 * margin) / cell)) + 2;
  d_.assign(static_cast<size_t>(bins_) * ne_ * nh_, 0.0f);

  const float hTop = maxHeight + margin;
  std::vector<std::vector<glm::vec2>> curves(bins_);
  for (int b = 0; b < bins_; ++b) {
    const float s = static_cast<float>(b) / bins_;
    // The wall curve from below the floor up past the apex, as (e, h).
    std::vector<glm::vec2>& curve = curves[b];
    for (float h = h0_; h <= hTop; h += 0.5f * cell) {
      const float P = profiles.Offset(s, h);
      curve.push_back({-std::min(P, W + margin), h});
      if (P > W + margin) break;  // closed above the apex
    }
    float* out = &d_[static_cast<size_t>(b) * ne_ * nh_];
    for (int j = 0; j < nh_; ++j)
      for (int i = 0; i < ne_; ++i) {
        const glm::vec2 q(e0_ + i * cell, h0_ + j * cell);
        float best = 1e30f;
        for (size_t k = 0; k + 1 < curve.size(); ++k) {
          const glm::vec2 a = curve[k], e = curve[k + 1] - a;
          const float t = glm::clamp(glm::dot(q - a, e) / std::max(glm::dot(e, e), 1e-12f), 0.0f, 1.0f);
          best = std::min(best, glm::distance(q, a + e * t));
        }
        const bool inside = q.x < -profiles.Offset(s, q.y);
        out[static_cast<size_t>(j) * ne_ + i] = inside ? -best : best;
      }
  }

  // How far apart the sections' curves are (largest Hausdorff distance between
  // any two). Each section only knows its own curve, so near the room's centre,
  // where they all meet, the nearest surface may belong to another section and
  // the field can overestimate by up to about this much.
  spread_ = 0.0f;
  for (int a = 0; a < bins_; ++a)
    for (int b = a + 1; b < bins_; ++b)
      for (int dir = 0; dir < 2; ++dir) {
        const auto& from = dir ? curves[b] : curves[a];
        const auto& to = dir ? curves[a] : curves[b];
        for (const glm::vec2& p : from) {
          float best = 1e30f;
          for (const glm::vec2& q : to) best = std::min(best, glm::distance(p, q));
          spread_ = std::max(spread_, best);
        }
      }
}

float ProfileField::SampleBin(int bin, float e, float h) const
{
  const float* g = &d_[static_cast<size_t>(bin) * ne_ * nh_];
  const float x = glm::clamp((e - e0_) / cell_, 0.0f, static_cast<float>(ne_ - 1) - 1e-3f);
  const float y = glm::clamp((h - h0_) / cell_, 0.0f, static_cast<float>(nh_ - 1) - 1e-3f);
  const int i = static_cast<int>(x), j = static_cast<int>(y);
  const float fx = x - i, fy = y - j;
  const float* r0 = g + static_cast<size_t>(j) * ne_ + i;
  const float* r1 = r0 + ne_;
  return glm::mix(glm::mix(r0[0], r0[1], fx), glm::mix(r1[0], r1[1], fx), fy);
}

float ProfileField::Sample(float s, float e, float h) const
{
  s -= std::floor(s);
  const float f = s * bins_;
  const int b0 = static_cast<int>(f) % bins_, b1 = (b0 + 1) % bins_;
  return glm::mix(SampleBin(b0, e, h), SampleBin(b1, e, h), f - std::floor(f));
}

}  // namespace cave::carver
