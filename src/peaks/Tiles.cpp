#include "Tiles.h"

#include <algorithm>
#include <cmath>

namespace cave::peaks {
namespace {
using float2 = glm::vec2;
using float3 = glm::vec3;
using int2 = glm::ivec2;
using glm::clamp;
using glm::distance;
using glm::exp2;
[[maybe_unused]] float PeaksGround(float2) { return 0; }
#include "../../shaders/peaks_lod.hlsli"
}  // namespace

Bounds::Bounds(const Field& field, int cells)
    : cells_(cells), points_(field.points), lowest_(field.lowest), scale_((field.highest - field.lowest) / 65535.f)
{
  Level first;
  first.side = (points_ + cells - 1) / cells;
  first.squares.resize(size_t(first.side) * first.side);
  for (int r = 0; r < first.side; ++r)
    for (int c = 0; c < first.side; ++c) {
      uint16_t lo = 65535, hi = 0;
      // The points on the far edges belong to the next square too: the ground between them is part of both.
      const int right = std::min((c + 1) * cells, points_ - 1), bottom = std::min((r + 1) * cells, points_ - 1);
      for (int y = r * cells; y <= bottom; ++y) {
        const uint16_t* row = field.height.data() + size_t(y) * points_;
        for (int x = c * cells; x <= right; ++x) lo = std::min(lo, row[x]), hi = std::max(hi, row[x]);
      }
      first.squares[size_t(r) * first.side + c] = {lo, hi};
    }
  levels_.push_back(std::move(first));
  while (levels_.back().side > 1) {
    const Level& fine = levels_.back();
    Level next;
    next.side = (fine.side + 1) / 2;
    next.squares.resize(size_t(next.side) * next.side);
    for (int r = 0; r < next.side; ++r)
      for (int c = 0; c < next.side; ++c) {
        std::array<uint16_t, 2> box{65535, 0};
        for (int y = 2 * r; y < std::min(2 * r + 2, fine.side); ++y)
          for (int x = 2 * c; x < std::min(2 * c + 2, fine.side); ++x) {
            const auto& f = fine.squares[size_t(y) * fine.side + x];
            box = {std::min(box[0], f[0]), std::max(box[1], f[1])};
          }
        next.squares[size_t(r) * next.side + c] = box;
      }
    levels_.push_back(std::move(next));
  }
}

glm::vec2 Bounds::Between(glm::ivec2 lo, glm::ivec2 hi) const
{
  lo = glm::clamp(lo, glm::ivec2(0), glm::ivec2(points_ - 1));
  hi = glm::clamp(hi, lo, glm::ivec2(points_ - 1));
  size_t k = 0;
  int size = cells_;
  for (const int span = std::max(hi.x - lo.x, hi.y - lo.y); 2 * size < span && k + 1 < levels_.size(); ++k) size *= 2;
  const Level& level = levels_[k];
  // A range that ends on the edge of a square does not reach into the next one.
  const glm::ivec2 first = lo / size, last = glm::max(first, (hi - 1) / size);
  uint16_t low = 65535, high = 0;
  for (int r = first.y; r <= std::min(last.y, level.side - 1); ++r)
    for (int c = first.x; c <= std::min(last.x, level.side - 1); ++c) {
      const auto& box = level.squares[size_t(r) * level.side + c];
      low = std::min(low, box[0]);
      high = std::max(high, box[1]);
    }
  return {lowest_ + scale_ * float(low), lowest_ + scale_ * float(high)};
}

Outline::Outline(const Peaks& peaks)
{
  const Field& f = peaks.main;
  main = Bounds(f, 8);
  step = f.step;
  width = f.Width();
  points = f.points;
  if (!peaks.wide.Empty()) {
    wide = Bounds(peaks.wide, 4);
    wideStep = peaks.wide.step;
    wideWidth = peaks.wide.Width();
    widePoints = peaks.wide.points;
  }
}

glm::vec2 Outline::Between(glm::vec2 lo, glm::vec2 hi) const
{
  // In metres from the middle. Values stand in the middle of their cells.
  const glm::vec2 a = (lo + .5f) * step, b = (hi + .5f) * step;
  const float half = .5f * width, furthest = std::max({-a.x, -a.y, b.x, b.y}),
              nearest = std::max({a.x, -b.x, a.y, -b.y, 0.f});
  glm::vec2 out(1e30f, -1e30f);
  const auto include = [&](const Bounds& bounds, float spacing, int count) {
    const float middle = .5f * float(count) - .5f;
    const auto box = bounds.Between(glm::ivec2(glm::floor(a / spacing + middle)), glm::ivec2(glm::ceil(b / spacing + middle)));
    out = {std::min(out.x, box.x), std::max(out.y, box.y)};
  };
  if (wideStep <= 0 || nearest < half) include(main, step, points);
  if (wideStep > 0 && furthest > half * (1 - 1 / 8.f)) include(wide, wideStep, widePoints);  // MainShare below 1
  return out;
}

namespace {

struct Lister {
  const Outline& land;
  const TileView& view;
  TileLists& lists;
  float half;  // metres from the middle to the edge of all land

  struct Box {
    glm::vec3 lo, hi;
  };
  Box BoxOf(int x, int z, int level) const
  {
    const float size = float(PeaksQuads) * std::exp2(float(level));
    const glm::vec2 lo = glm::vec2(x, z) / float(PeaksUnits), hi = lo + size;
    auto height = land.Between(lo, hi);
    if (level < 0) {
      // Between the points the ground follows a curve through them, which may pass above and below them a little.
      const float bend = .13f * (height.y - height.x);
      height += glm::vec2(-bend, bend);
    }
    if (level <= view.finestReach) height += glm::vec2(-view.above, view.above);
    const float out = level <= view.finestReach ? view.above : 0.f;
    return {{(lo.x + .5f) * land.step - out, height.x, (lo.y + .5f) * land.step - out},
            {(hi.x + .5f) * land.step + out, height.y, (hi.y + .5f) * land.step + out}};
  }
  float Away(const Box& b) const { return glm::distance(view.eye, glm::clamp(view.eye, b.lo, b.hi)); }
  bool Needed(const Box& b) const
  {
    if (b.lo.x >= half || b.lo.z >= half || b.hi.x <= -half || b.hi.z <= -half) return false;
    for (const auto& p : view.planes) {
      const glm::vec3 far{p.x > 0 ? b.hi.x : b.lo.x, p.y > 0 ? b.hi.y : b.lo.y, p.z > 0 ? b.hi.z : b.lo.z};
      if (glm::dot(glm::vec3(p), far) + p.w < 0) return false;
    }
    return true;
  }
  void Visit(int x, int z, int level)
  {
    const Box box = BoxOf(x, z, level);
    if (!Needed(box)) return;
    const float below = PeaksReach(view.reach, level - 1);
    if (level <= view.finest || Away(box) >= below) {
      lists[4].push_back({x, z, level, 4});
      return;
    }
    const int size = (PeaksQuads * PeaksUnits / 2) << std::max(level, 0) >> std::max(-level, 0);
    const glm::vec2 middle = (glm::vec2(x + size, z + size) / float(PeaksUnits) + .5f) * land.step;
    const int nearest = (view.eye.x > middle.x ? 1 : 0) | (view.eye.z > middle.y ? 2 : 0);
    for (const int turn : {0, 1, 2, 3}) {
      const int part = nearest ^ turn, cx = x + (part & 1 ? size : 0), cz = z + (part & 2 ? size : 0);
      const Box child = BoxOf(cx, cz, level - 1);
      if (Away(child) < below) Visit(cx, cz, level - 1);
      else if (Needed(child)) lists[size_t(part)].push_back({x, z, level, part});
    }
  }
};

}  // namespace

void ListTiles(const Outline& land, const TileView& view, TileLists& lists)
{
  for (auto& list : lists) list.clear();
  if (land.points <= 0) return;
  Lister lister{land, view, lists, .5f * (land.wideStep > 0 ? land.wideWidth : land.width)};
  // Four tiles that meet in the middle and hold everything.
  int level = 0;
  while (float(PeaksQuads) * std::exp2(float(level)) * land.step < lister.half) ++level;
  const int size = (PeaksQuads * PeaksUnits) << level;
  const int nearest = (view.eye.x > 0 ? 1 : 0) | (view.eye.z > 0 ? 2 : 0);
  for (const int turn : {0, 1, 2, 3}) {
    const int part = nearest ^ turn;
    lister.Visit(part & 1 ? 0 : -size, part & 2 ? 0 : -size, level);
  }
}

}  // namespace cave::peaks
