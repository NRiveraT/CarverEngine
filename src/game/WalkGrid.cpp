#include "WalkGrid.h"

#include <algorithm>
#include <cmath>

namespace cave {
namespace {
// Two millions of cells to each side, heights in steps of 20 cm.
uint64_t Key(int x, int z, float y) { return (uint64_t(uint32_t(x) & 0x3fffff) << 42) | (uint64_t(uint32_t(z) & 0x3fffff) << 20) | (uint32_t(int(std::floor(y / .2f))) & 0xfffff); }
constexpr float kKeep = 3;          // seconds until a place is looked at again: boxes and doors move
constexpr size_t kMost = 400000;    // cells, then it starts anew
constexpr size_t kSearch = 60000;   // places of one way
}  // namespace

void WalkGrid::Clear() { cells_.clear(); }

const WalkGrid::Cell* WalkGrid::Floor(int x, int z, float from, const Body& b)
{
  if (cells_.size() > kMost) cells_.clear();
  auto& cell = cells_[Key(x, z, from)];
  if (cell.until > now_) return cell.ok ? &cell : nullptr;
  cell = {};
  cell.until = now_ + kKeep;
  const glm::vec3 at(Middle(x), from, Middle(z));
  glm::vec3 normal;
  float y = 0;
  if (!physics_.WalkFloor(at + glm::vec3(0, b.climb + .05f, 0), 2 * b.climb + .15f, y, normal)) return nullptr;
  if (normal.y < .75f || !physics_.WalkRoom({at.x, y, at.z}, b.radius, b.height, b.climb)) return nullptr;
  cell.ok = true;
  cell.y = y;
  return &cell;
}

bool WalkGrid::Edge(int x, int z, float y, const Body& b)
{
  for (const auto& [dx, dz] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) if (!Floor(x + dx, z + dz, y, b)) return true;
  return false;
}

bool WalkGrid::Nearest(glm::vec3 at, const Body& b, float far, glm::vec3& out)
{
  const int cx = Index(at.x), cz = Index(at.z), rings = int(far / kCell);
  for (int r = 0; r <= rings; ++r) {
    float least = 1e30f;
    for (int dx = -r; dx <= r; ++dx) for (int dz = -r; dz <= r; ++dz) {
      if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
      const auto* f = Floor(cx + dx, cz + dz, at.y, b);
      if (!f) continue;
      const glm::vec3 p(Middle(cx + dx), f->y, Middle(cz + dz));
      if (const float d = glm::distance(p, at); d < least) { least = d; out = p; }
    }
    if (least < 1e29f) {
      if (!r) { out.x = at.x; out.z = at.z; }
      return true;
    }
  }
  return false;
}

bool WalkGrid::Line(glm::vec3 from, glm::vec3 to, const Body& b)
{
  const glm::vec2 way(to.x - from.x, to.z - from.z);
  const float length = glm::length(way);
  const int steps = std::max(1, int(std::ceil(length / (kCell * .5f))));
  float y = from.y;
  int lastX = Index(from.x), lastZ = Index(from.z);
  for (int i = 1; i <= steps; ++i) {
    const auto p = glm::vec2(from.x, from.z) + way * (float(i) / float(steps));
    const int x = Index(p.x), z = Index(p.y);
    if (x == lastX && z == lastZ) continue;
    const auto* f = Floor(x, z, y, b);
    if (!f) return false;
    // Not along a drop or a wall when there is a way with more room.
    const float next = f->y;
    if (i < steps && Edge(x, z, next, b)) return false;
    y = next;
    lastX = x;
    lastZ = z;
  }
  return std::abs(y - to.y) < b.climb + .3f;
}

void WalkGrid::Begin(Search& s, glm::vec3 from, glm::vec3 to, const Body& b)
{
  s = {};
  s.body = b;
  s.to = to;
  if (!Nearest(from, b, 1.5f, s.from)) { s.state = Search::Nothing; return; }
  // A goal inside a table or a wall: as near as one can stand.
  glm::vec3 stand;
  if (Nearest(to, b, 2.0f, stand)) s.to = stand;
  s.nodes.push_back({Index(s.from.x), Index(s.from.z), s.from.y, 0, -1, false});
  s.known[Key(s.nodes[0].x, s.nodes[0].z, s.from.y)] = 0;
  s.bestLeft = glm::distance(s.from, s.to);
  s.open.push({s.bestLeft, 0});
  s.state = Search::Busy;
}

int WalkGrid::Go(Search& s, int budget)
{
  int looked = 0;
  if (s.state != Search::Busy) return 0;
  const int gx = Index(s.to.x), gz = Index(s.to.z);
  const auto left = [&](int x, int z, float y) {
    const float dx = float(std::abs(x - gx)), dz = float(std::abs(z - gz));
    return kCell * (std::max(dx, dz) + .4142f * std::min(dx, dz)) + .5f * std::abs(y - s.to.y);
  };
  while (looked < budget) {
    if (s.open.empty() || s.nodes.size() > kSearch) {
      s.whole = false;
      Finish(s, s.best);
      return looked;
    }
    const int at = s.open.top().node;
    s.open.pop();
    if (s.nodes[at].done) continue;
    s.nodes[at].done = true;
    ++looked;
    const auto here = s.nodes[at];
    if (here.x == gx && here.z == gz && std::abs(here.y - s.to.y) < s.body.climb + .3f) { Finish(s, at); return looked; }
    bool free[4]{};
    static constexpr int kSides[8][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    const bool edge = Edge(here.x, here.z, here.y, s.body);
    for (int k = 0; k < 8; ++k) {
      // Slantwise only where both sides are free: nobody cuts a corner.
      if (k >= 4 && !(free[k - 4] && free[(k - 3) % 4])) continue;
      const int x = here.x + kSides[k][0], z = here.z + kSides[k][1];
      const auto* f = Floor(x, z, here.y, s.body);
      if (!f) continue;
      if (k < 4) free[k] = true;
      const float y = f->y;
      const float cost = here.cost + kCell * (k < 4 ? 1.f : 1.4142f) * (edge ? 2.5f : 1.f) + .5f * std::abs(y - here.y);
      const auto [it, fresh] = s.known.try_emplace(Key(x, z, y), int(s.nodes.size()));
      if (fresh) s.nodes.push_back({x, z, y, cost, at, false});
      else if (auto& old = s.nodes[it->second]; old.done || old.cost <= cost) continue;
      else { old.cost = cost; old.before = at; old.y = y; }
      const float rest = left(x, z, y);
      if (rest < s.bestLeft) { s.bestLeft = rest; s.best = it->second; }
      s.open.push({cost + rest, it->second});
    }
  }
  return looked;
}

void WalkGrid::Finish(Search& s, int node)
{
  std::vector<glm::vec3> all;
  for (int n = node; n >= 0; n = s.nodes[n].before) all.push_back({Middle(s.nodes[n].x), s.nodes[n].y, Middle(s.nodes[n].z)});
  std::reverse(all.begin(), all.end());
  all[0] = s.from;
  if (s.whole) {
    if (all.size() > 1) all.back() = s.to;
    else all.push_back(s.to);
  }
  // Pull it straight: from each corner to the furthest one in sight.
  s.way.clear();
  size_t at = 0;
  while (at + 1 < all.size()) {
    size_t next = at + 1;
    for (size_t step = 32; step >= 1; step /= 2)
      while (next + step < all.size() && Line(all[at], all[next + step], s.body)) next += step;
    s.way.push_back(all[next]);
    at = next;
  }
  s.nodes.clear();
  s.known.clear();
  s.open = {};
  s.state = s.way.empty() && !s.whole ? Search::Nothing : Search::Found;
}

}  // namespace cave
