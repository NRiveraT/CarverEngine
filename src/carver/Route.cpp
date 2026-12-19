#include "Route.h"

#include <carver/PassageGeometry.h>
#include <carver/Sdf.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <queue>

namespace cave::carver {
namespace {

constexpr int kDx[8] = {1, 1, 0, -1, -1, -1, 0, 1};
constexpr int kDz[8] = {0, 1, 1, 1, 0, -1, -1, -1};

void Rdp(const std::vector<glm::vec2>& line, size_t a, size_t b, float tol, std::vector<bool>& keep)
{
  if (b <= a + 1) return;
  const glm::vec2 p = line[a], q = line[b], d = q - p;
  const float len = glm::length(d);
  float worst = -1.0f;
  size_t at = a;
  for (size_t i = a + 1; i < b; ++i) {
    const glm::vec2 v = line[i] - p;
    const float dist = len > 1e-6f ? std::abs(d.x * v.y - d.y * v.x) / len : glm::length(v);
    if (dist > worst) {
      worst = dist;
      at = i;
    }
  }
  if (worst > tol) {
    keep[at] = true;
    Rdp(line, a, at, tol, keep);
    Rdp(line, at, b, tol, keep);
  }
}

}  // namespace

std::vector<size_t> SimplifyRdp(const std::vector<glm::vec2>& line, float tolerance)
{
  if (line.size() <= 2) {
    std::vector<size_t> all(line.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = i;
    return all;
  }
  std::vector<bool> keep(line.size(), false);
  keep.front() = keep.back() = true;
  Rdp(line, 0, line.size() - 1, tolerance, keep);
  std::vector<size_t> out;
  for (size_t i = 0; i < keep.size(); ++i)
    if (keep[i]) out.push_back(i);
  return out;
}

RouteResult RoutePassage(const Layout& layout, const Passage& passage, const RouteOptions& opt)
{
  const auto t0 = std::chrono::steady_clock::now();
  RouteResult r;
  auto finish = [&](RouteResult& res) -> RouteResult& {
    res.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
  };

  // The two lead-ins, from the attaches alone.
  Passage ends = passage;
  ends.points.clear();
  const std::vector<PassagePoint> full = PassagePath(layout, ends);
  if (passage.fromAttach.kind == AttachKind::None || passage.toAttach.kind == AttachKind::None || full.size() < 4) {
    r.message = "Both ends must be attached to route.";
    return finish(r);
  }
  const glm::vec3 start = full[1].pos, goal = full[full.size() - 2].pos;
  const float halfW = 0.5f * passage.width;
  const float inflate = halfW + opt.clearance;
  const float yLo = std::min(start.y, goal.y) - 0.5f, yHi = std::max(start.y, goal.y) + passage.height + 0.5f;
  auto overlaps = [&](float lo, float hi) { return lo <= yHi && hi >= yLo; };

  // Grid around both ends.
  const float margin = 40.0f, cell = opt.cell;
  const glm::vec2 lo = glm::min(glm::vec2(start.x, start.z), glm::vec2(goal.x, goal.z)) - margin;
  const glm::vec2 hi = glm::max(glm::vec2(start.x, start.z), glm::vec2(goal.x, goal.z)) + margin;
  const int nx = std::min(static_cast<int>(std::ceil((hi.x - lo.x) / cell)) + 1, 600);
  const int nz = std::min(static_cast<int>(std::ceil((hi.y - lo.y) / cell)) + 1, 600);
  auto centre = [&](int i, int k) { return lo + glm::vec2(i, k) * cell; };
  auto index = [&](int i, int k) { return static_cast<size_t>(k) * nx + i; };

  // Obstacles: chambers and other passages in the same height band, inflated.
  std::vector<uint8_t> blocked(static_cast<size_t>(nx) * nz, 0);
  for (const Chamber& c : layout.chambers) {
    if (!overlaps(c.pos.y, c.pos.y + c.height)) continue;
    const std::vector<glm::vec2> outline = ChamberOutline(c);
    float bulge = 0.0f;
    for (const WallPath& wp : c.wallPaths)
      for (const glm::vec2& q : wp.profile) bulge = std::max(bulge, -q.y);
    for (int k = 0; k < nz; ++k)
      for (int i = 0; i < nx; ++i) {
        const glm::vec2 q = centre(i, k);
        const glm::vec2 local = WorldToFootprint(c, glm::vec3(q.x, c.pos.y, q.y));
        const float e = c.footprint.size() >= 3 ? SdPolygon(outline, local) : glm::length(local) - c.radius;
        if (e < inflate + bulge) blocked[index(i, k)] = 1;
      }
  }
  for (const Passage& other : layout.passages) {
    if (other.id == passage.id) continue;
    for (const CenterlineSample& smp : SampleCenterline(PassagePath(layout, other), cell)) {
      if (!overlaps(smp.p.y, smp.p.y + smp.height)) continue;
      const float reach = smp.halfWidth + inflate;
      const int i0 = std::max(0, static_cast<int>((smp.p.x - reach - lo.x) / cell)), i1 = std::min(nx - 1, static_cast<int>((smp.p.x + reach - lo.x) / cell) + 1);
      const int k0 = std::max(0, static_cast<int>((smp.p.z - reach - lo.y) / cell)), k1 = std::min(nz - 1, static_cast<int>((smp.p.z + reach - lo.y) / cell) + 1);
      for (int k = k0; k <= k1; ++k)
        for (int i = i0; i <= i1; ++i)
          if (glm::distance(centre(i, k), glm::vec2(smp.p.x, smp.p.z)) < reach) blocked[index(i, k)] = 1;
    }
  }
  // The lead-ins sit just outside their walls, inside the inflation: clear around them.
  auto cellOf = [&](const glm::vec3& p) {
    return glm::ivec2(glm::clamp(static_cast<int>(std::round((p.x - lo.x) / cell)), 0, nx - 1),
                      glm::clamp(static_cast<int>(std::round((p.z - lo.y) / cell)), 0, nz - 1));
  };
  const glm::ivec2 s0 = cellOf(start), g0 = cellOf(goal);
  for (const glm::ivec2 c : {s0, g0}) {
    const int rad = static_cast<int>(std::ceil(inflate / cell));
    for (int k = c.y - rad; k <= c.y + rad; ++k)
      for (int i = c.x - rad; i <= c.x + rad; ++i)
        if (i >= 0 && k >= 0 && i < nx && k < nz && glm::length(glm::vec2(i - c.x, k - c.y)) * cell <= inflate) blocked[index(i, k)] = 0;
  }

  // A* over (cell, heading) so turns can cost extra.
  const size_t states = static_cast<size_t>(nx) * nz * 8;
  std::vector<float> g(states, 1e30f);
  std::vector<int64_t> parent(states, -1);
  struct Node {
    float f;
    int64_t state;
    bool operator<(const Node& o) const { return f > o.f; }
  };
  std::priority_queue<Node> open;
  auto heuristic = [&](int i, int k) {
    const float dx = std::abs(i - g0.x), dz = std::abs(k - g0.y);
    return (std::max(dx, dz) + (1.41421356f - 1.0f) * std::min(dx, dz)) * cell;
  };
  for (int dir = 0; dir < 8; ++dir) {
    const int64_t st = static_cast<int64_t>(index(s0.x, s0.y)) * 8 + dir;
    g[st] = 0.0f;
    open.push({heuristic(s0.x, s0.y), st});
  }
  int64_t found = -1;
  while (!open.empty()) {
    const Node node = open.top();
    open.pop();
    const int64_t st = node.state;
    const int dir = static_cast<int>(st % 8);
    const size_t ci = static_cast<size_t>(st / 8);
    const int i = static_cast<int>(ci % nx), k = static_cast<int>(ci / nx);
    if (node.f > g[st] + heuristic(i, k) + 1e-3f) continue;  // stale
    if (i == g0.x && k == g0.y) {
      found = st;
      break;
    }
    for (int nd = 0; nd < 8; ++nd) {
      const int ni = i + kDx[nd], nk = k + kDz[nd];
      if (ni < 0 || nk < 0 || ni >= nx || nk >= nz || blocked[index(ni, nk)]) continue;
      const int turn = std::min(std::abs(nd - dir), 8 - std::abs(nd - dir));
      const float step = (nd % 2 ? 1.41421356f : 1.0f) * cell + opt.turnPenalty * cell * static_cast<float>(turn);
      const int64_t ns = static_cast<int64_t>(index(ni, nk)) * 8 + nd;
      if (g[st] + step < g[ns]) {
        g[ns] = g[st] + step;
        parent[ns] = st;
        open.push({g[ns] + heuristic(ni, nk), ns});
      }
    }
  }
  if (found < 0) {
    r.message = "No route found around the chambers and passages in the way; kept straight.";
    return finish(r);
  }

  // Cells -> polyline -> RDP -> control points with interpolated heights.
  std::vector<glm::vec2> line;
  for (int64_t st = found; st >= 0; st = parent[st]) {
    const size_t ci = static_cast<size_t>(st / 8);
    line.push_back(centre(static_cast<int>(ci % nx), static_cast<int>(ci / nx)));
  }
  std::reverse(line.begin(), line.end());
  line.front() = glm::vec2(start.x, start.z);
  line.back() = glm::vec2(goal.x, goal.z);
  const std::vector<size_t> kept = SimplifyRdp(line, opt.simplify);
  float total = 0.0f;
  std::vector<float> along(kept.size(), 0.0f);
  for (size_t j = 1; j < kept.size(); ++j) {
    total += glm::distance(line[kept[j - 1]], line[kept[j]]);
    along[j] = total;
  }
  for (size_t j = 1; j + 1 < kept.size(); ++j) {  // the ends are the lead-ins themselves
    const glm::vec2 q = line[kept[j]];
    const float y = glm::mix(start.y, goal.y, total > 0.0f ? along[j] / total : 0.0f);
    r.points.push_back({glm::vec3(q.x, y, q.y), passage.width, passage.height});
  }
  r.ok = true;
  r.lengthM = total;
  r.maxSlopeDeg = total > 0.0f ? glm::degrees(std::atan(std::abs(goal.y - start.y) / total)) : 0.0f;
  r.message = "Routed: " + std::to_string(static_cast<int>(std::round(total))) + " m, " + std::to_string(r.points.size()) + " control points";
  return finish(r);
}

}  // namespace cave::carver
