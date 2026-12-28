#include <carver/RockSet.h>
#include <carver/Near.h>
#include <land/LandMath.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace cave::carver {
namespace {
// What makes a pattern.
struct Look {
  float bed;     // height of a block, in sizes
  float loose;   // how far its middle may lie from an even grid, 0 to 1
  float ledges;  // how much of its depth a whole bed shares
  float lean;    // the steepest slope of a face against the wall
  float round;   // the least radius of its edges, in sizes
  float filled;  // the radius that fills the corner between two blocks, against the radius of their edges
  float wave;    // the steepest slope of its beds, which swing up and down
};
Look LookOf(RockPattern pattern)
{
  switch (pattern) {
    case RockPattern::Blocks: return {.6f, .85f, .3f, .2f, 0, 1, .2f};
    case RockPattern::Ledges: return {.35f, .85f, .75f, .1f, 0, 1, .08f};
    case RockPattern::Columns: return {5, .5f, 0, .04f, 0, 1, 0};
    case RockPattern::Boulders: return {.75f, .9f, .1f, .25f, .2f, .25f, .5f};
    default: return {};
  }
}
constexpr float kTurn = 6.2831853f;
constexpr float kUneven = .5f;  // how far the border between two beds may move, in beds
constexpr float kSwing = 2.2f;  // the length of a wave of the beds, in sizes

// The reach of the search, all in sizes. Middles within kSeen are always among the cells looked at: those are 3 to each
// side, and a middle lies at most .45 off the middle of its cell. A block ends at the distance kHold from its middle, so
// one that is not seen could never have mattered: (kSeen - kHold - kRange) / 2 = kRange.
constexpr float kRange = .32f, kSeen = 3.05f, kHold = kSeen - 3 * kRange;
constexpr int kSide = 3, kCells = (2 * kSide + 1) * (2 * kSide + 1);

float Unit(uint32_t h) { return float(h >> 8) * 0x1p-24f; }

// Whether a block is there takes a look at the wall, so a thread remembers what it found.
struct Middle {
  uint32_t rock = 0;
  int x = 0, z = 0, bed = 0;
  float height = 0;
  bool there = false;
};
thread_local std::array<Middle, 2048> middles;
std::atomic<uint32_t> rocks{0};
}  // namespace

RockBlocks::RockBlocks(const RockSet& set, uint32_t seed, float most)
{
  if (set.pattern == RockPattern::None) return;
  const Look look = LookOf(set.pattern);
  seed_ = seed;
  id_ = ++rocks;
  size_ = std::max(set.size, .1f);
  bed_ = look.bed * size_;
  depth_ = std::max(std::min({set.depth, most, size_}), 0.f);
  loose_ = look.loose;
  ledges_ = look.ledges;
  lean_ = look.lean;
  round_ = look.round;
  filled_ = look.filled;
  wave_ = look.wave;
  const float tilt = glm::radians(set.tilt), turn = kTurn * Unit(land::Hash(3, 4, seed));
  const float a = std::cos(tilt), b = std::sin(tilt), c = std::cos(turn), s = std::sin(turn);
  // First the beds lean, then the cells are turned within their bed. Written by rows.
  const glm::vec3 along(a, b, 0), up(-b, a, 0), across(0, 0, 1);
  beds_ = glm::transpose(glm::mat3(c * along + s * across, up, c * across - s * along));
}

float RockBlocks::Broken(float wall, const glm::vec3& p, float edges, const void* rock, Ask wallAt) const
{
  // Blocks farther away than `range` do not count.
  const float range = kRange * size_;
  const float round = Rounding::Of(std::min(std::max(edges, round_ * size_), .4f * std::min(.5f * size_, (1 - kUneven) * bed_)));
  // Where no face can be nearer than this, only how far away the wall is at least.
  const float reach = range - round, core = wall - depth_;
  if (wall <= -reach) return wall;
  if (core >= reach) return core;

  // The beds swing. `flat` keeps what is measured across them a distance.
  const glm::vec3 q = beds_ * p;
  const float k = kTurn / (kSwing * size_), flat = 1 / std::sqrt(1 + wave_ * wave_);
  const auto swing = [&](const glm::vec2& at) {
    if (wave_ <= 0) return 0.f;
    const auto half = [&](float x, int n) { return std::sin(k * x + kTurn * Unit(land::Hash(n, 8, seed_))); };
    return wave_ / (1.4142136f * k) * (half(at.x, 1) + half(at.y, 2));
  };
  const float height = q.y + swing({q.x, q.z});
  const auto border = [&](int j) { return bed_ * (j + kUneven * (Unit(land::Hash(j, 5, seed_)) - .5f)); };
  int own = int(std::floor(height / bed_));
  if (height < border(own)) --own;
  else if (height >= border(own + 1)) ++own;

  std::array<float, 4> best{-1e9f, -1e9f, -1e9f, -1e9f};  // the largest first
  float behind = 1e9f;                                    // how deep the point lies behind the faces of all blocks around it
  const auto bed = [&](int j, float over) {               // `over`: how far inside the bed the point is, negative outside
    struct Site {
      glm::ivec2 cell;
      glm::vec2 to;  // from the point to the middle, in sizes
      uint32_t hash;
      float d2, height;
    };
    std::array<Site, kCells> sites;
    const uint32_t seed = land::Hash(j, 6, seed_);
    const float shared = Unit(land::Hash(j, 7, seed_)), middle = .5f * (border(j) + border(j + 1));
    const glm::vec2 at = glm::vec2(q.x, q.z) / size_;
    const glm::ivec2 cell(glm::floor(at));
    const auto place = [&](const glm::ivec2& c, uint32_t hash) {
      const glm::vec2 u(float(hash & 0xffffu) / 65536, float(hash >> 16) / 65536);
      return glm::vec2(c) + .5f + loose_ * (u - .5f);
    };
    int count = 0;
    for (int z = -kSide; z <= kSide; ++z)
      for (int x = -kSide; x <= kSide; ++x) {
        Site& site = sites[count];
        site.cell = cell + glm::ivec2(x, z);
        site.hash = land::Hash(site.cell.x, site.cell.y, seed);
        site.to = place(site.cell, site.hash) - at;
        site.d2 = glm::dot(site.to, site.to);
        if (site.d2 < kSeen * kSeen) ++count;
      }
    const auto there = [&](Site& site) {
      Middle& m = middles[(site.hash ^ (id_ * 0x9e3779b1u >> 7)) % middles.size()];
      if (m.rock != id_ || m.x != site.cell.x || m.z != site.cell.y || m.bed != j) {
        const glm::vec2 c = size_ * place(site.cell, site.hash);
        const float y = middle - swing(c);
        m = {id_, site.cell.x, site.cell.y, j, y, wallAt(rock, glm::vec3(c.x, y, c.y) * beds_) >= depth_};
      }
      site.height = m.height;
      return m.there;
    };
    // The nearest block that is there. What is left of `sites` are the others that may be.
    int nearest = -1;
    while (count > 0) {
      nearest = int(std::min_element(sites.begin(), sites.begin() + count, [](const Site& a, const Site& b) { return a.d2 < b.d2; }) - sites.begin());
      if (there(sites[nearest])) break;
      sites[nearest] = sites[--count];
      nearest = -1;
    }
    float held = -1e9f;  // how far the point is inside the circle where the nearest block ends
    if (nearest >= 0) {
      const auto block = [&](const Site& site, float inside) {
        const auto unit = [&](int n) { return Unit(land::Hash(int(site.hash), n, seed)); };
        const float stand = depth_ * glm::mix(unit(0), shared, ledges_);
        const glm::vec3 slope = lean_ * (2.f * glm::vec3(unit(1), unit(2), unit(3)) - 1.f);
        const glm::vec3 r(-size_ * site.to.x, q.y - site.height, -size_ * site.to.y);
        const float face = std::min(wall, (wall - stand - glm::dot(slope, r)) / (1 + glm::length(slope)));
        const float solid = Rounded(Rounded(inside, over, round), face, round);
        behind = std::min(behind, std::max(face, -std::min(inside, over)));
        for (float value = solid; auto& b : best) if (value > b) std::swap(value, b);
      };
      // How far the point is inside each near cell. Measured against all of them and not only against its own: the
      // distance would jump where the own cell changes. A cell with a border beyond `range` is never the closest one.
      const auto within = [&](const Site& a, const Site& b) { return size_ * (b.d2 - a.d2) / (2 * glm::distance(a.to, b.to)); };
      const auto hold = [&](const Site& a) { return size_ * (kHold - std::sqrt(a.d2)); };
      std::array<int, kCells> close;
      int found = 0;
      for (int i = 0; i < count; ++i)
        if (i == nearest || (within(sites[nearest], sites[i]) < range && there(sites[i]))) close[found++] = i;
      for (int i = 0; i < found; ++i) {
        const Site& site = sites[close[i]];
        float side = std::min(range, hold(site));
        for (int n = 0; n < found; ++n) if (n != i) side = std::min(side, within(site, sites[close[n]]));
        block(site, side);
      }
      held = hold(sites[nearest]);
    }
    behind = std::min(behind, std::max(held, -over));
  };
  bed(own, flat * std::min(height - border(own), border(own + 1) - height));
  for (int j = own - 1; flat * (height - border(j + 1)) < range; --j) bed(j, flat * (border(j + 1) - height));
  for (int j = own + 1; flat * (border(j) - height) < range; ++j) bed(j, flat * (height - border(j)));

  float solid = best[0];
  for (size_t i = 1; i < best.size(); ++i) solid = -Rounded(-solid, -best[i], filled_ * round);
  // Two rounded blocks that touch leave a gap along their common edge. Deep in the rock there is none.
  solid = std::min(std::max({solid, behind - round, core}), wall);
  return glm::clamp(solid, -reach, reach);
}

}  // namespace cave::carver
