#include "Exterior.h"

#include <carver/PassageGeometry.h>
#include <carver/PassageSection.h>
#include <carver/Sdf.h>

#include <FastNoiseLite.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace cave::carver {
namespace {
constexpr float kNone = -1e9f;

uint64_t Fnv(const void* data, size_t n, uint64_t h = 1469598103934665603ull)
{
  const auto* b = static_cast<const unsigned char*>(data);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}
}  // namespace

void TerrainGrid::Build(const Layout& layout)
{
  h_.clear();
  hash_ = 0;
  const Exterior& ex = layout.exterior;

  // What to stamp: per chamber its outline in its floor plane, bulge and top;
  // per passage its centre line.
  struct ChamberStamp {
    const Chamber* c;
    std::vector<glm::vec2> outline;
    float bulge, top;
    glm::vec2 lo, hi;  // world xz bounds
  };
  std::vector<ChamberStamp> chambers;
  glm::vec2 lo(1e30f), hi(-1e30f);
  for (const Chamber& c : layout.chambers) {
    if (c.shell.Exposed()) continue;
    ChamberStamp s{&c, ChamberOutline(c), 0.0f, -1e30f, glm::vec2(1e30f), glm::vec2(-1e30f)};
    float hMax = c.height;
    for (const WallPath& wp : c.wallPaths) {
      hMax = std::max(hMax, wp.height);
      for (const glm::vec2& q : wp.profile) s.bulge = std::max(s.bulge, -q.y);
    }
    const glm::vec3 up = glm::normalize(c.up);
    for (const glm::vec2& q : s.outline) {
      const glm::vec3 w = FootprintToWorld(c, q);
      s.top = std::max(s.top, (w + up * hMax).y);
      s.lo = glm::min(s.lo, glm::vec2(w.x, w.z) - glm::vec2(s.bulge));
      s.hi = glm::max(s.hi, glm::vec2(w.x, w.z) + glm::vec2(s.bulge));
    }
    lo = glm::min(lo, s.lo);
    hi = glm::max(hi, s.hi);
    chambers.push_back(std::move(s));
  }
  struct PassageStamp {
    std::vector<CenterlineSample> line;
    float bulge;
  };
  std::vector<PassageStamp> passages;
  for (const Passage& p : layout.passages) {
    if (p.shell.Exposed()) continue;
    PassageStamp s{SampleCenterline(PassagePath(layout, p), 0.5f), 0.0f};
    for (const PassageWallPath& wp : p.wallPaths)
      for (const glm::vec2& q : wp.profile) s.bulge = std::max(s.bulge, -q.y);
    for (const CenterlineSample& l : s.line) {
      lo = glm::min(lo, glm::vec2(l.p.x, l.p.z) - glm::vec2(l.halfWidth + s.bulge));
      hi = glm::max(hi, glm::vec2(l.p.x, l.p.z) + glm::vec2(l.halfWidth + s.bulge));
    }
    passages.push_back(std::move(s));
  }
  if (lo.x > hi.x) return;  // nothing to cover

  // Grid: the cave plus room for the ground around the hole exits.
  const float margin = ex.meshRadius + ex.rockThickness + 8.0f;
  cell_ = 1.0f;
  origin_ = glm::floor(lo - glm::vec2(margin));
  nx_ = static_cast<int>(std::ceil((hi.x - lo.x + 2.0f * margin) / cell_)) + 2;
  nz_ = static_cast<int>(std::ceil((hi.y - lo.y + 2.0f * margin) / cell_)) + 2;
  std::vector<float> top(static_cast<size_t>(nx_) * nz_, kNone);
  auto cellOf = [&](float x, float z) { return glm::ivec2(glm::floor((glm::vec2(x, z) - origin_) / cell_ + 0.5f)); };
  auto stamp = [&](int i, int j, float t) {
    if (i < 0 || j < 0 || i >= nx_ || j >= nz_) return;
    float& v = top[static_cast<size_t>(j) * nx_ + i];
    v = std::max(v, t);
  };

  for (const ChamberStamp& s : chambers) {
    const glm::ivec2 a = cellOf(s.lo.x, s.lo.y) - 1, b = cellOf(s.hi.x, s.hi.y) + 1;
    for (int j = a.y; j <= b.y; ++j)
      for (int i = a.x; i <= b.x; ++i) {
        const glm::vec2 w = origin_ + glm::vec2(i, j) * cell_;
        const glm::vec2 local = WorldToFootprint(*s.c, glm::vec3(w.x, s.c->pos.y, w.y));
        if (SdPolygon(s.outline, local) < s.bulge + 0.5f * cell_) stamp(i, j, s.top);
      }
  }
  for (const PassageStamp& s : passages)
    for (const CenterlineSample& l : s.line) {
      const float r = l.halfWidth + s.bulge + 0.5f * cell_;
      const float t = l.p.y + l.height + s.bulge;
      const glm::ivec2 a = cellOf(l.p.x - r, l.p.z - r), b = cellOf(l.p.x + r, l.p.z + r);
      for (int j = a.y; j <= b.y; ++j)
        for (int i = a.x; i <= b.x; ++i) {
          const glm::vec2 w = origin_ + glm::vec2(i, j) * cell_;
          if (glm::distance(w, glm::vec2(l.p.x, l.p.z)) <= r) stamp(i, j, t);
        }
    }

  // Cover, then the slope away from it: two chamfer passes of
  // g = max(g, neighbour - distance * tan(slope)).
  const float drop = std::tan(glm::radians(glm::clamp(ex.slopeDeg, 5.0f, 85.0f))) * cell_;
  const float dropDiag = drop * 1.41421356f;
  h_.assign(top.size(), kNone);
  for (size_t k = 0; k < top.size(); ++k)
    if (top[k] > kNone) h_[k] = top[k] + ex.rockThickness;
  auto relax = [&](int i, int j, int di, int dj, float w) {
    const int ii = i + di, jj = j + dj;
    if (ii < 0 || jj < 0 || ii >= nx_ || jj >= nz_) return;
    float& v = h_[static_cast<size_t>(j) * nx_ + i];
    v = std::max(v, h_[static_cast<size_t>(jj) * nx_ + ii] - w);
  };
  for (int j = 0; j < nz_; ++j)
    for (int i = 0; i < nx_; ++i) {
      relax(i, j, -1, 0, drop);
      relax(i, j, 0, -1, drop);
      relax(i, j, -1, -1, dropDiag);
      relax(i, j, 1, -1, dropDiag);
    }
  for (int j = nz_ - 1; j >= 0; --j)
    for (int i = nx_ - 1; i >= 0; --i) {
      relax(i, j, 1, 0, drop);
      relax(i, j, 0, 1, drop);
      relax(i, j, 1, 1, dropDiag);
      relax(i, j, -1, 1, dropDiag);
    }

  FastNoiseLite noise(layout.params.seed + 7919);
  noise.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
  noise.SetFractalType(FastNoiseLite::FractalType_FBm);
  noise.SetFractalOctaves(3);
  noise.SetFrequency(ex.noiseFreq);
  for (int j = 0; j < nz_; ++j)
    for (int i = 0; i < nx_; ++i) {
      float& v = h_[static_cast<size_t>(j) * nx_ + i];
      if (ex.useBaseHeight) v = std::max(v, ex.baseHeight);
      const glm::vec2 w = origin_ + glm::vec2(i, j) * cell_;
      if (ex.noiseAmp > 0.0f) v += ex.noiseAmp * (0.5f + 0.5f * noise.GetNoise(w.x, w.y));
    }
  // Lipschitz bound: neighbouring nodes of the chamfered mound differ by at
  // most `drop` per cell along each axis (both passes relax both ways), the
  // flat base keeps that, and the noise adds at most its own gradient,
  // 0.5 * amp * freq * G (G: largest gradient of FastNoiseLite's 3-octave
  // OpenSimplex2 fBm at frequency 1, measured 10.7; 14 for margin). A
  // bilinear patch with per-axis slopes <= a has a gradient <= sqrt(2) a.
  constexpr float kNoiseGradient = 14.0f;
  lipschitz_ = 1.41421356f * (drop / cell_ + 0.5f * ex.noiseAmp * ex.noiseFreq * kNoiseGradient);
  airScale_ = 1.0f / std::sqrt(1.0f + lipschitz_ * lipschitz_);
  hash_ = Fnv(h_.data(), h_.size() * sizeof(float), Fnv(&origin_, sizeof(origin_)));
}

float TerrainGrid::MeasuredLipschitz() const
{
  float l = 0.0f;
  for (int j = 0; j + 1 < nz_; ++j)
    for (int i = 0; i + 1 < nx_; ++i) {
      const float h00 = At(i, j), h10 = At(i + 1, j), h01 = At(i, j + 1), h11 = At(i + 1, j + 1);
      const float gx = std::max(std::abs(h10 - h00), std::abs(h11 - h01)) / cell_;
      const float gz = std::max(std::abs(h01 - h00), std::abs(h11 - h10)) / cell_;
      l = std::max(l, std::sqrt(gx * gx + gz * gz));
    }
  return l;
}

std::vector<TerrainGrid::Change> TerrainGrid::Diff(const TerrainGrid& old, float tile) const
{
  std::vector<Change> out;
  if (h_.empty() || old.h_.empty()) return out;
  struct Range {
    float hMin = 1e30f, hMax = -1e30f;
  };
  std::unordered_map<uint64_t, Range> tiles;
  auto visit = [&](const glm::vec2& w) {
    const float a = Height(w.x, w.y), b = old.Height(w.x, w.y);
    if (a == b) return;
    // A node's change reaches one cell around it (bilinear support).
    for (int dz = -1; dz <= 1; ++dz)
      for (int dx = -1; dx <= 1; ++dx) {
        const glm::ivec2 t(glm::floor((w + glm::vec2(dx, dz) * cell_) / tile));
        Range& r = tiles[(uint64_t(uint32_t(t.x)) << 32) | uint32_t(t.y)];
        r.hMin = std::min({r.hMin, a, b});
        r.hMax = std::max({r.hMax, a, b});
      }
  };
  for (const TerrainGrid* g : {this, &old})
    for (int j = 0; j < g->nz_; ++j)
      for (int i = 0; i < g->nx_; ++i) visit(g->origin_ + glm::vec2(i, j) * g->cell_);
  for (const auto& [key, r] : tiles) {
    const glm::vec2 t(static_cast<float>(static_cast<int32_t>(key >> 32)), static_cast<float>(static_cast<int32_t>(key & 0xffffffffu)));
    out.push_back({t * tile, (t + 1.0f) * tile, r.hMin, r.hMax});
  }
  return out;
}

float TerrainGrid::At(int i, int j) const
{
  i = std::clamp(i, 0, nx_ - 1);
  j = std::clamp(j, 0, nz_ - 1);
  return h_[static_cast<size_t>(j) * nx_ + i];
}

float TerrainGrid::Height(float x, float z) const
{
  if (h_.empty()) return kNone;
  // The place inside a cell comes from the world position itself. Measured from the corner of the grid it would be rounded
  // another way whenever a far room moves that corner, and ground that nobody touched would shift by a hair.
  const glm::vec2 g = glm::vec2(x, z) / cell_, f = glm::floor(g), t = g - f;
  const glm::ivec2 n = glm::ivec2(f) - Corner();
  const int i = n.x, j = n.y;
  return glm::mix(glm::mix(At(i, j), At(i + 1, j), t.x), glm::mix(At(i, j + 1), At(i + 1, j + 1), t.x), t.y);
}

glm::vec2 TerrainGrid::Slope(float x, float z) const
{
  const float e = 0.5f * cell_;
  return glm::vec2(Height(x + e, z) - Height(x - e, z), Height(x, z + e) - Height(x, z - e)) / (2.0f * e);
}

float TerrainGrid::Air(const glm::vec3& p) const
{
  if (h_.empty()) return 1e9f;
  return (Height(p.x, p.z) - p.y) * airScale_;
}

glm::vec2 TerrainGrid::HeightRange(glm::vec2 c, float r) const
{
  glm::vec2 range(1e30f, -1e30f);
  if (h_.empty()) return glm::vec2(0.0f);
  const glm::ivec2 a = glm::ivec2(glm::floor((c - glm::vec2(r)) / cell_)) - Corner(), b = glm::ivec2(glm::ceil((c + glm::vec2(r)) / cell_)) - Corner();
  for (int j = a.y; j <= b.y; ++j)
    for (int i = a.x; i <= b.x; ++i) {
      const float v = At(i, j);
      range = glm::vec2(std::min(range.x, v), std::max(range.y, v));
    }
  return range;
}

}  // namespace cave::carver
