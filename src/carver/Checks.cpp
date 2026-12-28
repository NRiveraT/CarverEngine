#include <carver/Checks.h>

#include <carver/Exterior.h>
#include <carver/PassageGeometry.h>
#include <carver/Shapes.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace cave::carver {

const char* IssueKindName(IssueKind k)
{
  switch (k) {
  case IssueKind::NoStart: return "no start";
  case IssueKind::Isolated: return "cut off";
  case IssueKind::Split: return "blocked";
  case IssueKind::Sealed: return "sealed";
  case IssueKind::NoSpace: return "no space";
  case IssueKind::Touches: return "touches";
  case IssueKind::UnplannedOpening: return "opening";
  case IssueKind::ThinRock: return "thin rock";
  case IssueKind::TooNarrow: return "narrow";
  case IssueKind::TooLow: return "low";
  case IssueKind::Steep: return "steep";
  case IssueKind::World: return "world";
  case IssueKind::Pocket: return "pocket";
  }
  return "?";
}

namespace {

using Clock = std::chrono::steady_clock;
double Ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

constexpr int kRock = -1;
constexpr int kOutside = -2;  // open, above the exterior ground
constexpr int kUnvisited = -3;
constexpr int kBrickCells = 8;
constexpr int kMinPieceCells = 8;  // smaller pieces of an element in another component are ignored (1 m^3 at 0.5 m)

// Runs f(0..n-1) on a few threads (the mesher's workers are idle while checks run).
template <class F>
void ParallelFor(int n, const F& f)
{
  const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 1, 1, 8);
  std::atomic<int> next{0};
  auto work = [&]() {
    for (int i; (i = next++) < n;) f(i);
  };
  std::vector<std::thread> pool;
  for (int t = 1; t < std::min(threads, n); ++t) pool.emplace_back(work);
  work();
  for (std::thread& t : pool) t.join();
}

struct Grid {
  glm::vec3 origin{0.0f};
  float cell = 0.5f;
  glm::ivec3 n{0};
  std::vector<float> d;         // field at cell centres (a lower bound of it in culled bricks)
  std::vector<int> label;       // component, kRock or kOutside
  std::vector<uint32_t> owner;  // carving element of open cave cells (0: none)

  size_t Index(int i, int j, int k) const { return (static_cast<size_t>(k) * n.y + j) * n.x + i; }
  size_t Index(const glm::ivec3& c) const { return Index(c.x, c.y, c.z); }
  bool In(const glm::ivec3& c) const { return glm::all(glm::greaterThanEqual(c, glm::ivec3(0))) && glm::all(glm::lessThan(c, n)); }
  glm::vec3 Center(const glm::ivec3& c) const { return origin + (glm::vec3(c) + 0.5f) * cell; }
  glm::ivec3 CellOf(const glm::vec3& p) const { return glm::ivec3(glm::floor((p - origin) / cell)); }
  glm::ivec3 Coords(size_t idx) const
  {
    const int i = static_cast<int>(idx % n.x), j = static_cast<int>((idx / n.x) % n.y), k = static_cast<int>(idx / (static_cast<size_t>(n.x) * n.y));
    return {i, j, k};
  }
};

const glm::ivec3 kDirs6[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

// True if the segment a-b is open all along (da, db: the field at the ends).
// The open balls around the ends cover part of it; the rest is sphere traced.
bool SegmentOpen(const CaveSdf& sdf, const glm::vec3& a, const glm::vec3& b, float da, float db, std::atomic<uint64_t>& evals)
{
  if (da >= 0.0f || db >= 0.0f) return false;
  const float len = glm::distance(a, b);
  if (-da - db >= len) return true;
  const glm::vec3 dir = (b - a) / len;
  const float end = len + db;
  for (float t = -da; t < end;) {
    const float d = sdf.Eval(a + dir * t);
    ++evals;
    if (d >= 0.0f) return false;
    t += std::max(-d, 0.01f);
  }
  return true;
}

// Distance from a (open) along dir to the first rock, up to maxT.
float OpenRun(const CaveSdf& sdf, const glm::vec3& a, const glm::vec3& dir, float maxT, std::atomic<uint64_t>& evals)
{
  float t = 0.0f;
  while (t < maxT) {
    const float d = sdf.Eval(a + dir * t);
    ++evals;
    if (d >= 0.0f) return t;
    t += std::max(-d, 0.01f);
  }
  return maxT;
}

float PolygonArea(const std::vector<glm::vec2>& poly)
{
  double a = 0.0;
  for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) a += double(poly[j].x) * poly[i].y - double(poly[i].x) * poly[j].y;
  return static_cast<float>(std::abs(a) * 0.5);
}

struct Pending {
  const std::atomic<bool>* cancel;
  bool Cancelled() const { return cancel && cancel->load(std::memory_order_relaxed); }
};

}  // namespace

CheckReport RunChecks(const CheckInput& in, const std::atomic<bool>* cancel)
{
  CheckReport r;
  const auto tStart = Clock::now();
  const Pending job{cancel};
  if (!in.sdf) return r;
  const CaveSdf& sdf = *in.sdf;
  const Layout& L = in.layout;
  const PlayerDims& pl = in.player;
  const CheckSettings& cs = in.settings;
  std::atomic<uint64_t> evals{0};

  auto cancelled = [&]() {
    if (!job.Cancelled()) return false;
    r.cancelled = true;
    return true;
  };

  // Names and places of elements, for messages and "go to".
  auto nameOf = [&](uint32_t id) -> std::string {
    if (id == 0) return "open space";
    if (id & kExteriorIdBit) return "the outside";
    if (const Chamber* c = L.FindChamber(id)) return "Chamber \"" + c->name + "\"";
    if (const Passage* p = L.FindPassage(id)) return "Passage \"" + p->name + "\"";
    if (const Shape* s = L.FindShape(id)) return "Shape \"" + s->name + "\"";
    return "element " + std::to_string(id);
  };
  auto placeOf = [&](uint32_t id) -> glm::vec3 {
    if (const Chamber* c = L.FindChamber(id)) return c->pos + c->up * 1.5f;
    if (const Passage* p = L.FindPassage(id)) {
      const std::vector<CenterlineSample> S = SampleCenterline(PassagePath(L, *p), 0.5f);
      if (!S.empty()) {
        const CenterlineSample m = CenterlineAt(S, S.back().dist * 0.5f);
        return m.p + m.n * 1.0f;
      }
    }
    CaveSdf::ShapeInfo info;
    if (sdf.FindShape(id, info)) return info.frame.origin;
    return glm::vec3(0.0f);
  };
  auto issue = [&](IssueKind kind, Severity sev, std::string text, std::vector<uint32_t> ids, const glm::vec3& pos) {
    r.issues.push_back({kind, sev, std::move(text), std::move(ids), pos});
  };
  char buf[256];

  // The elements that make open space: chambers, passages, carve shapes.
  std::vector<uint32_t> carvers;
  for (const Chamber& c : L.chambers) carvers.push_back(c.id);
  for (const Passage& p : L.passages) carvers.push_back(p.id);
  for (const Shape& s : L.shapes)
    if (!s.IsTerrain() && s.mode == ShapeMode::Carve) carvers.push_back(s.id);

  // ---------------------------------------------------------------------
  // 1. The grid: the field at cell centres over the carving elements.
  // ---------------------------------------------------------------------
  const auto t0 = Clock::now();
  const auto startCenter = in.playerStart + glm::vec3(0, pl.height * .5f, 0);
  const bool startsOutside = (sdf.StandaloneSolids() || sdf.EmptyWorld()) && sdf.ExteriorAir(startCenter);
  Aabb box;
  for (const SdfElement& e : sdf.Elements()) {
    if (e.id & kExteriorIdBit) continue;
    const Shape* s = L.FindShape(e.id);
    // Rock that is added makes no space: a land is walked on, not in. What is cut into it has a box of its own.
    if (s && (s->mode == ShapeMode::Fill || s->terrain.kind == TerrainKind::Landmass || (s->terrain.kind == TerrainKind::SurfacePath && s->terrain.solidPath))) continue;
    box.Expand(e.inflated);
  }
  if (!box.Valid()) {
    if (!(sdf.StandaloneSolids() || sdf.EmptyWorld()))
      issue(IssueKind::NoStart, Severity::Error, "The cave is empty.", {}, in.playerStart);
    else if (!startsOutside)
      issue(IssueKind::NoStart, Severity::Error, "The player start is inside solid rock.", {}, in.playerStart);
    r.totalMs = Ms(tStart, Clock::now());
    return r;
  }
  Grid g;
  g.cell = std::max(cs.cell, 0.1f);
  box = box.Inflated(g.cell);
  // Keep the grid within reason on huge layouts: coarser cells.
  for (;;) {
    g.n = glm::max(glm::ivec3(glm::ceil((box.max - box.min) / g.cell)), glm::ivec3(1));
    if (static_cast<double>(g.n.x) * g.n.y * g.n.z <= 24e6) break;
    g.cell *= 1.25f;
  }
  g.origin = box.min;
  const size_t total = static_cast<size_t>(g.n.x) * g.n.y * g.n.z;
  g.d.assign(total, 0.0f);
  g.label.assign(total, kRock);
  g.owner.assign(total, 0);

  const glm::ivec3 nb = (g.n + kBrickCells - 1) / kBrickCells;
  const int bricks = nb.x * nb.y * nb.z;
  const float noise = L.params.noiseAmp;
  ParallelFor(bricks, [&](int b) {
    if (job.Cancelled()) return;
    const glm::ivec3 bc(b % nb.x, (b / nb.x) % nb.y, b / (nb.x * nb.y));
    const glm::ivec3 lo = bc * kBrickCells, hi = glm::min(lo + kBrickCells, g.n) - 1;
    const glm::vec3 clo = g.Center(lo), chi = g.Center(hi), centre = (clo + chi) * 0.5f;
    const float dc = sdf.Eval(centre);
    uint64_t local = 1;
    const float margin = g.cell + noise + sdf.ExtraCullMargin({clo, chi});
    const bool far = std::abs(dc) > 0.5f * glm::length(chi - clo) + margin;
    for (int k = lo.z; k <= hi.z; ++k)
      for (int j = lo.y; j <= hi.y; ++j)
        for (int i = lo.x; i <= hi.x; ++i) {
          const glm::ivec3 c(i, j, k);
          const glm::vec3 p = g.Center(c);
          float d;
          if (far) {
            // A lower bound of |field| that keeps the sign: the field is 1-Lipschitz.
            const float m = std::max(std::abs(dc) - glm::distance(p, centre) - margin, 0.01f);
            d = dc < 0.0f ? -m : m;
          } else {
            d = sdf.Eval(p);
            ++local;
          }
          const size_t idx = g.Index(c);
          g.d[idx] = d;
          if (d >= 0.0f) continue;
          if (sdf.ExteriorAir(p)) {
            g.label[idx] = kOutside;
          } else {
            g.label[idx] = kUnvisited;
            g.owner[idx] = sdf.ElementAt(p, false);
            ++local;
          }
        }
    evals += local;
  });
  if (cancelled()) return r;
  r.gridMs = Ms(t0, Clock::now());

  // ---------------------------------------------------------------------
  // 2. Components (6-neighbours joined through open segments), which
  //    elements share space, and where the cave meets the outside.
  // ---------------------------------------------------------------------
  const auto t1 = Clock::now();
  struct Piece {
    int cells = 0;
    glm::vec3 at{0.0f};  // a cell of it
  };
  std::map<uint32_t, std::map<int, Piece>> pieces;  // element -> component -> its cells there
  std::map<std::pair<uint32_t, uint32_t>, glm::vec3> touching;
  std::map<uint32_t, glm::vec3> openingsBy;  // owner of a cave cell next to the outside
  std::set<int> openToExterior;
  std::vector<int> componentCells;
  std::vector<glm::vec3> componentAt;  // a cell of each
  size_t caveCells = 0;
  std::vector<size_t> queue;
  for (size_t seed = 0; seed < total; ++seed) {
    if (g.label[seed] != kUnvisited) continue;
    if ((componentCells.size() & 63) == 0 && cancelled()) return r;
    const int comp = static_cast<int>(componentCells.size());
    componentCells.push_back(0);
    componentAt.push_back(g.Center(g.Coords(seed)));
    queue.assign(1, seed);
    g.label[seed] = comp;
    for (size_t qi = 0; qi < queue.size(); ++qi) {
      const size_t a = queue[qi];
      const glm::ivec3 ca = g.Coords(a);
      const glm::vec3 pa = g.Center(ca);
      ++componentCells[comp];
      Piece& piece = pieces[g.owner[a]][comp];
      if (piece.cells++ == 0) piece.at = pa;
      for (const glm::ivec3& dir : kDirs6) {
        const glm::ivec3 cb = ca + dir;
        if (!g.In(cb)) continue;
        const size_t b = g.Index(cb);
        const int lb = g.label[b];
        if (lb == kRock) continue;
        const bool known = lb >= 0 || lb == kOutside;  // visited (or outside): only touches and openings are left to see
        const uint32_t oa = g.owner[a], ob = g.owner[b];
        const bool interesting = lb == kUnvisited || lb == kOutside || (oa != ob && oa && ob);
        if (!interesting) continue;
        if (known && lb == comp && touching.count({std::min(oa, ob), std::max(oa, ob)})) continue;
        const glm::vec3 pb = g.Center(cb);
        if (!SegmentOpen(sdf, pa, pb, g.d[a], g.d[b], evals)) continue;
        if (lb == kOutside) {
          openToExterior.insert(comp);
          openingsBy.emplace(oa, (pa + pb) * 0.5f);
          continue;
        }
        if (oa != ob && oa && ob) touching.emplace(std::make_pair(std::min(oa, ob), std::max(oa, ob)), (pa + pb) * 0.5f);
        if (lb == kUnvisited) {
          g.label[b] = comp;
          queue.push_back(b);
        }
      }
    }
    caveCells += queue.size();
  }
  r.components = static_cast<int>(componentCells.size());
  r.volume = static_cast<float>(caveCells) * g.cell * g.cell * g.cell;

  // The player start's component: the nearest open cave cell to the capsule's middle.
  auto componentNear = [&](const glm::vec3& p, int radiusCells) -> int {
    const glm::ivec3 c0 = g.CellOf(p);
    int best = -1;
    float bestD = 1e30f;
    for (int dz = -radiusCells; dz <= radiusCells; ++dz)
      for (int dy = -radiusCells; dy <= radiusCells; ++dy)
        for (int dx = -radiusCells; dx <= radiusCells; ++dx) {
          const glm::ivec3 c = c0 + glm::ivec3(dx, dy, dz);
          if (!g.In(c)) continue;
          const int l = g.label[g.Index(c)];
          if (l < 0) continue;
          const float d = glm::distance(g.Center(c), p);
          if (d < bestD) bestD = d, best = l;
        }
    return best;
  };
  r.startComponent = componentNear(in.playerStart + glm::vec3(0.0f, pl.height * 0.5f, 0.0f), 3);
  int main = r.startComponent;
  // Keep outside cells out of cave volume and thin-wall statistics, but
  // allow a route between two mouths through the same exterior air.
  std::set<int> reachable;
  if (main >= 0) reachable.insert(main);
  if (sdf.HasShells()) {
    const auto start = g.CellOf(in.playerStart + glm::vec3(0, pl.height * .5f, 0));
    queue.clear();
    if (main >= 0) queue.push_back(g.Index(g.CellOf(componentAt[main])));
    else if (g.In(start) && g.label[g.Index(start)] == kOutside) queue.push_back(g.Index(start));
    std::vector<uint8_t> seen(total);
    for (size_t i = 0; i < queue.size(); ++i) {
      if ((i & 4095) == 0 && cancelled()) return r;
      const auto a = queue[i];
      const auto cell = g.Coords(a);
      if (g.label[a] >= 0) reachable.insert(g.label[a]);
      for (const auto& step : kDirs6) {
        const auto next = cell + step;
        if (!g.In(next)) continue;
        const auto b = g.Index(next);
        if (seen[b] || g.label[b] == kRock) continue;
        if (!SegmentOpen(sdf, g.Center(cell), g.Center(next), g.d[a], g.d[b], evals)) continue;
        seen[b] = 1;
        queue.push_back(b);
      }
    }
    if (main < 0 && !reachable.empty()) main = r.startComponent = *reachable.begin();
  }
  // Outside starts can be beyond the grid, which only covers the cuts.
  if (startsOutside) {
    reachable.insert(openToExterior.begin(), openToExterior.end());
    if (main < 0 && !reachable.empty()) main = *reachable.begin();
  }
  if (main < 0 && !startsOutside) {
    issue(IssueKind::NoStart, Severity::Error, "The player start is not inside the cave.", {}, in.playerStart);
    // Judge the rest against the largest space instead.
    if (!componentCells.empty()) main = static_cast<int>(std::max_element(componentCells.begin(), componentCells.end()) - componentCells.begin());
  }
  r.componentsMs = Ms(t1, Clock::now());

  // ---------------------------------------------------------------------
  // 3. Issues from the components.
  // ---------------------------------------------------------------------
  const auto t2 = Clock::now();
  // Links the layout asks for: attaches. Free carve shapes may cut anything.
  std::map<uint32_t, std::set<uint32_t>> links;
  std::set<uint32_t> freeShapes;
  auto link = [&](uint32_t a, uint32_t b) {
    if (!a || !b) return;
    links[a].insert(b);
    links[b].insert(a);
  };
  for (const Passage& p : L.passages) {
    if (p.fromAttach.kind != AttachKind::None) link(p.id, p.fromAttach.id);
    if (p.toAttach.kind != AttachKind::None) link(p.id, p.toAttach.id);
  }
  for (const Shape& s : L.shapes) {
    if (s.IsTerrain()) continue;
    if (s.attach.kind != AttachKind::None) link(s.id, s.attach.id);
    else freeShapes.insert(s.id);
  }
  auto wanted = [&](uint32_t a, uint32_t b) {
    if (freeShapes.count(a) || freeShapes.count(b)) return true;
    const std::set<uint32_t>& la = links[a];
    if (la.count(b)) return true;
    // Two things joined to the same chamber or passage may meet at it (side by side mouths).
    const std::set<uint32_t>& lb = links[b];
    for (uint32_t x : la)
      if (lb.count(x)) return true;
    return false;
  };

  for (uint32_t id : carvers) {
    auto it = pieces.find(id);
    bool inMain = false;
    std::vector<std::pair<int, const Piece*>> big;
    if (it != pieces.end())
      for (const auto& [comp, piece] : it->second) {
        if (comp == main || reachable.contains(comp)) inMain = true;
        if (piece.cells >= kMinPieceCells || comp == main) big.push_back({comp, &piece});
      }
    r.reachable.push_back({id, inMain && main >= 0});
    if (it == pieces.end()) {
      issue(IssueKind::NoSpace, Severity::Warning, nameOf(id) + " has no open space (filled in, or smaller than the check grid).", {id},
            placeOf(id));
      continue;
    }
    if (!inMain && main >= 0) {
      issue(IssueKind::Isolated, Severity::Error, nameOf(id) + " can't be reached from the player start (not connected).", {id},
            placeOf(id));
    } else if (big.size() > 1) {
      const Piece* other = nullptr;
      for (const auto& [comp, piece] : big)
        if (comp != main) other = piece;
      if (other) issue(IssueKind::Split, Severity::Error, nameOf(id) + " is blocked: part of it is cut off from the rest.", {id}, other->at);
    }
  }

  // Enclosed pockets no element accounts for (noise, or rock left between
  // fills and walls): hidden triangles in the rock.
  {
    std::set<int> explained{main};
    for (const auto& [id, comps] : pieces)
      for (const auto& [comp, piece] : comps)
        if (id && piece.cells >= kMinPieceCells) explained.insert(comp);
    int pockets = 0;
    float pocketVolume = 0.0f;
    glm::vec3 at{0.0f};
    for (int c = 0; c < r.components; ++c) {
      if (explained.count(c) || openToExterior.contains(c)) continue;
      if (pockets++ == 0) at = componentAt[c];
      pocketVolume += componentCells[c] * g.cell * g.cell * g.cell;
    }
    if (pockets) {
      std::snprintf(buf, sizeof(buf), "%d small enclosed pocket%s of open space in the rock (%.1f m3): hidden triangles.", pockets,
                    pockets == 1 ? "" : "s", pocketVolume);
      issue(IssueKind::Pocket, Severity::Info, buf, {}, at);
    }
  }

  // Attached passage ends: the passage and what it is attached to share space at the mouth.
  for (const Passage& p : L.passages) {
    const std::vector<PassagePoint> path = PassagePath(L, p);
    if (path.size() < 2) continue;
    const std::vector<CenterlineSample> S = SampleCenterline(path, 0.5f);
    if (S.empty()) continue;
    for (int end = 0; end < 2; ++end) {
      const Attach& a = end == 0 ? p.fromAttach : p.toAttach;
      if (a.kind == AttachKind::None) continue;
      const float len = S.back().dist;
      const CenterlineSample tip = CenterlineAt(S, end == 0 ? 0.0f : len);                       // inside the target
      const int cTarget = componentNear(tip.p + tip.n * std::min(1.0f, 0.4f * tip.height), 2);
      if (cTarget < 0) continue;  // can't tell
      // The first open space walking into the passage from 1 m past the
      // mouth (up to its middle): it should be the target's.
      int cPassage = -1;
      glm::vec3 at{0.0f};
      for (float t = kInside + 1.0f; t < 0.5f * len && cPassage < 0; t += 0.5f) {
        const CenterlineSample s = CenterlineAt(S, end == 0 ? t : len - t);
        at = s.p + s.n * std::min(1.0f, 0.4f * s.height);
        cPassage = componentNear(at, 1);
      }
      if (cPassage >= 0 && cPassage != cTarget)
        issue(IssueKind::Sealed, Severity::Error,
              nameOf(p.id) + " is sealed from " + nameOf(a.id) + " at its " + (end == 0 ? "start" : "end") + ".", {p.id, a.id}, at);
    }
  }
  // Attached carve shapes: open into what they are attached to.
  for (const Shape& s : L.shapes) {
    if (s.IsTerrain() || s.mode != ShapeMode::Carve || s.attach.kind == AttachKind::None) continue;
    auto ps = pieces.find(s.id), ph = pieces.find(s.attach.id);
    if (ps == pieces.end() || ph == pieces.end()) continue;
    bool shared = false;
    for (const auto& [comp, piece] : ps->second) shared |= ph->second.count(comp) > 0;
    if (!shared)
      issue(IssueKind::Sealed, Severity::Warning, nameOf(s.id) + " doesn't open into " + nameOf(s.attach.id) + " (rock between them).",
            {s.id, s.attach.id}, placeOf(s.id));
  }
  // Space shared without a link.
  for (const auto& [pair, at] : touching) {
    if (wanted(pair.first, pair.second)) continue;
    issue(IssueKind::Touches, Severity::Warning,
          nameOf(pair.first) + " runs into " + nameOf(pair.second) + ", which it isn't attached to.", {pair.first, pair.second}, at);
  }
  // Openings to the outside: only through what is made for it. That is a shape that opens, a tunnel with a free end and
  // a cut of the buildings.
  std::set<uint32_t> planned;
  for (const Shape& s : L.shapes) {
    CaveSdf::ShapeInfo info;
    if (sdf.FindShape(s.id, info) && info.opens) planned.insert(s.id);
  }
  r.openings = int(planned.size());
  for (const Passage& p : L.passages)
    if (openingsBy.contains(p.id) && (p.fromAttach.kind == AttachKind::None || p.toAttach.kind == AttachKind::None)) planned.insert(p.id);
  for (const Shape& s : L.fromBuildings) planned.insert(s.id);
  for (const auto& [owner, at] : openingsBy) {
    if ((sdf.StandaloneSolids() || sdf.EmptyWorld())) continue;  // intentional through-cuts need no exterior patch
    if (planned.contains(owner)) continue;
    issue(IssueKind::UnplannedOpening, Severity::Warning, nameOf(owner) + " opens to the outside.", {owner}, at);
  }
  if (cancelled()) return r;

  // Thin rock between separate spaces (or a space and the outside): from
  // open cells by the rock, to open cells of another label within reach,
  // the rock along the segment between them.
  {
    // The nearest open cell centres may each be up to a cell from their wall.
    const float maxLen = cs.thinRock + 2.0f * g.cell;
    const int reach = static_cast<int>(std::ceil(maxLen / g.cell));
    std::vector<glm::ivec3> offsets;
    for (int z = -reach; z <= reach; ++z)
      for (int y = -reach; y <= reach; ++y)
        for (int x = -reach; x <= reach; ++x) {
          const glm::ivec3 o(x, y, z);
          if (o == glm::ivec3(0) || glm::length(glm::vec3(o)) * g.cell > maxLen) continue;
          offsets.push_back(o);
        }
    struct Thin {
      float t = 1e30f;
      glm::vec3 at{0.0f};
      uint32_t a = 0, b = 0;
    };
    std::map<std::pair<int, int>, Thin> thin;
    int significant = 0;
    for (int c : componentCells) significant += c >= kMinPieceCells;
    bool anyOutside = false;
    for (int l : g.label) anyOutside |= l == kOutside;
    std::mutex merge;
    if (significant > 1 || anyOutside) {
      ParallelFor(g.n.z, [&](int k) {
        if (job.Cancelled()) return;
        std::map<std::pair<int, int>, Thin> local;
        for (int j = 0; j < g.n.y; ++j)
          for (int i = 0; i < g.n.x; ++i) {
            const glm::ivec3 ca(i, j, k);
            const size_t a = g.Index(ca);
            const int la = g.label[a];
            if (la == kRock || (la >= 0 && componentCells[la] < kMinPieceCells)) continue;
            bool byRock = false;
            for (const glm::ivec3& dir : kDirs6) {
              const glm::ivec3 c = ca + dir;
              byRock |= g.In(c) && g.label[g.Index(c)] == kRock;
            }
            if (!byRock) continue;
            for (const glm::ivec3& o : offsets) {
              const glm::ivec3 cb = ca + o;
              if (!g.In(cb)) continue;
              const size_t b = g.Index(cb);
              const int lb = g.label[b];
              if (lb == kRock || lb == la || (lb >= 0 && componentCells[lb] < kMinPieceCells)) continue;  // pockets
              // The rim of a planned opening is thin by nature.
              if (la == kOutside || lb == kOutside) {
                if (la == kOutside) continue;  // each cave-outside pair once, from the cave side
                if (planned.contains(g.owner[a])) continue;
              }
              const glm::vec3 pa = g.Center(ca), pb = g.Center(cb);
              const float len = glm::distance(pa, pb);
              const glm::vec3 dir = (pb - pa) / len;
              const float ta = OpenRun(sdf, pa, dir, len, evals);
              const float tb = OpenRun(sdf, pb, -dir, len, evals);
              const float t = std::max(len - ta - tb, 0.0f);
              if (t >= cs.thinRock) continue;
              Thin& th = local[{std::min(la, lb), std::max(la, lb)}];
              if (t < th.t) th = {t, pa + dir * (ta + 0.5f * t), g.owner[a], g.owner[b]};
            }
          }
        std::lock_guard<std::mutex> lock(merge);
        for (const auto& [key, th] : local) {
          Thin& best = thin[key];
          if (th.t < best.t) best = th;
        }
      });
    }
    if (cancelled()) return r;
    for (const auto& [labels, th] : thin) {
      const uint32_t inside = th.a;  // cave-outside pairs are measured from the cave side
      std::snprintf(buf, sizeof(buf), "%.2f m", th.t);
      if (labels.first == kOutside || labels.second == kOutside)
        issue(IssueKind::ThinRock, Severity::Warning, std::string("Only ") + buf + " of rock between " + nameOf(inside) + " and the outside.",
              {inside}, th.at);
      else
        issue(IssueKind::ThinRock, Severity::Warning,
              std::string("Only ") + buf + " of rock between " + nameOf(th.a) + " and " + nameOf(th.b) + " (separate spaces).", {th.a, th.b},
              th.at);
    }
  }
  r.issuesMs = Ms(t2, Clock::now());
  if (cancelled()) return r;

  // ---------------------------------------------------------------------
  // 4. Readouts: passages (clearance for the capsule, slope, sightlines), chambers.
  // ---------------------------------------------------------------------
  const auto t3 = Clock::now();
  const float needWidth = 2.0f * pl.radius + cs.clearance, needHeight = pl.height + cs.clearance;
  const float needCrouch = std::min(pl.crouchHeight, pl.height) + cs.clearance;
  auto ray = [&](const glm::vec3& o, const glm::vec3& dir, float maxT) {
    float t = maxT;
    return sdf.Raycast(o, dir, maxT, t) ? t : maxT;
  };
  for (const Passage& p : L.passages) {
    if (cancelled()) return r;
    PassageReadout pr;
    pr.id = p.id;
    const std::vector<PassagePoint> path = PassagePath(L, p);
    if (path.size() < 2) continue;
    const std::vector<CenterlineSample> S = SampleCenterline(path, 0.5f);
    if (S.size() < 2) continue;
    const float len = S.back().dist;
    float d0 = p.fromAttach.kind != AttachKind::None ? kInside : 0.0f;
    float d1 = p.toAttach.kind != AttachKind::None ? len - kInside : len;
    if (d1 <= d0) d0 = 0.0f, d1 = len;
    // A free end is a flat cap at its last point: measure from half a metre in.
    const float c0 = p.fromAttach.kind != AttachKind::None ? d0 : d0 + 0.5f;
    const float c1 = p.toAttach.kind != AttachKind::None ? d1 : d1 - 0.5f;
    pr.length = d1 - d0;
    pr.walkSeconds = pr.length / std::max(pl.walkSpeed, 0.1f);
    pr.minWidth = pr.minHeight = 1e30f;
    pr.minSight = -1.0f;
    for (size_t i = 0; i < S.size(); ++i) {
      const CenterlineSample& s = S[i];
      if (s.dist < c0 || s.dist > c1) continue;
      // Floor to ceiling through the middle of the capsule.
      const glm::vec3 mid = s.p + s.n * std::clamp(pl.height * 0.5f, 0.2f, 0.5f * s.height);
      ++evals;
      if (sdf.Eval(mid) >= 0.0f) {  // rock on the centre line: blocked here
        if (pr.minWidth > 0.0f) pr.minWidthAt = mid;
        if (pr.minHeight > 0.0f) pr.minHeightAt = mid;
        pr.minWidth = pr.minHeight = 0.0f;
        continue;
      }
      const float down = ray(mid, -s.n, 2.0f * s.height + 5.0f), up = ray(mid, s.n, 2.0f * s.height + 5.0f);
      const glm::vec3 floor = mid - s.n * down;
      const float height = down + up;
      if (height < pr.minHeight) pr.minHeight = height, pr.minHeightAt = mid;
      // Width at the capsule's knee and head (an arched passage narrows upwards).
      for (float h : {pl.radius, pl.height - pl.radius}) {
        if (h > height - 0.05f) continue;
        const glm::vec3 o = floor + s.n * h;
        ++evals;
        if (sdf.Eval(o) >= 0.0f) continue;
        const float w = ray(o, s.b, 20.0f) + ray(o, -s.b, 20.0f);
        if (w < pr.minWidth) pr.minWidth = w, pr.minWidthAt = o;
      }
      // Slope over the next metre.
      if (i + 2 < S.size() && S[i + 2].dist <= d1) {
        const glm::vec3 dv = S[i + 2].p - s.p;
        const float deg = glm::degrees(std::atan2(std::abs(dv.y), glm::length(glm::vec2(dv.x, dv.z))));
        if (deg > pr.maxSlopeDeg) pr.maxSlopeDeg = deg, pr.steepAt = s.p + dv * 0.5f;
      }
      // Sightlines every metre, both ways along the passage.
      if (i % 2 == 0) {
        const glm::vec3 eye = floor + s.n * std::min(pl.eyeHeight, 0.6f * height);
        for (int sgn : {1, -1}) {
          const float remaining = sgn > 0 ? d1 - s.dist : s.dist - d0;
          if (remaining < 2.0f) continue;
          const glm::vec3 dir = s.t * static_cast<float>(sgn);
          const float t = ray(eye, dir, 80.0f);
          if (t < remaining - 1.0f && (pr.minSight < 0.0f || t < pr.minSight)) pr.minSight = t, pr.sightFrom = eye, pr.sightTo = eye + dir * t;
        }
      }
    }
    if (pr.minWidth > 1e29f) pr.minWidth = 0.0f;
    if (pr.minHeight > 1e29f) pr.minHeight = 0.0f;
    r.totalLength += pr.length;
    r.totalWalkSeconds += pr.walkSeconds;
    if (pr.minHeight <= 0.0f) {
      issue(IssueKind::TooNarrow, Severity::Error, nameOf(p.id) + " has rock across its centre line (the way through is blocked or squeezed round it).", {p.id}, pr.minHeightAt);
    } else {
      if (pr.minWidth < needWidth) {
        std::snprintf(buf, sizeof(buf), " is too narrow for the player: %.2f m, needs %.2f m.", pr.minWidth, needWidth);
        issue(IssueKind::TooNarrow, Severity::Error, nameOf(p.id) + buf, {p.id}, pr.minWidthAt);
      }
      if (pr.minHeight < needCrouch) {
        std::snprintf(buf, sizeof(buf), " is too low for the player%s: %.2f m, needs %.2f m.",
                      needCrouch < needHeight ? " even crouching" : "", pr.minHeight, needCrouch);
        issue(IssueKind::TooLow, Severity::Error, nameOf(p.id) + buf, {p.id}, pr.minHeightAt);
      } else if (pr.minHeight < needHeight) {
        std::snprintf(buf, sizeof(buf), " can only be passed crouching: %.2f m (standing needs %.2f m).", pr.minHeight, needHeight);
        issue(IssueKind::TooLow, Severity::Warning, nameOf(p.id) + buf, {p.id}, pr.minHeightAt);
      }
    }
    if (pr.maxSlopeDeg > pl.maxSlopeDeg) {
      std::snprintf(buf, sizeof(buf), " is too steep to walk: %.0f deg (the player climbs %.0f).", pr.maxSlopeDeg, pl.maxSlopeDeg);
      issue(IssueKind::Steep, Severity::Warning, nameOf(p.id) + buf, {p.id}, pr.steepAt);
    }
    r.passages.push_back(pr);
  }
  for (const Chamber& c : L.chambers) {
    ChamberReadout cr;
    cr.id = c.id;
    cr.floorArea = PolygonArea(ChamberOutline(c));
    cr.height = c.height;
    r.chambers.push_back(cr);
  }
  r.readoutsMs = Ms(t3, Clock::now());

  std::stable_sort(r.issues.begin(), r.issues.end(), [](const CheckIssue& a, const CheckIssue& b) { return a.severity > b.severity; });
  r.evaluations = evals.load();
  r.totalMs = Ms(tStart, Clock::now());
  return r;
}

}  // namespace cave::carver
