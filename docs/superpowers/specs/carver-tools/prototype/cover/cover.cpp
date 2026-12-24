// Throwaway test, not engine code. Can a landmass wear a separate top cover whose edge follows a drawn
// profile, stays smooth where the voxel rock is jagged, and stops cleanly at walls, holes and roads?
// cover.exe level.carver.json shapeId style outFolder
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <carver/Terrain.h>
#include <FastNoiseLite.h>
#include <engine/scene/MeshData.h>
#include <glm/gtc/packing.hpp>
#include <meshoptimizer.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
using namespace cave;
using namespace cave::carver;
using glm::vec2;
using glm::vec3;
using Clock = std::chrono::steady_clock;
static double Ms(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

// Cross-section: x grows outward from the rock's edge, y is height above the rock's top. The part with x < 0 is
// the thickness toward the middle, the rest is swept along the edge. Below the top it leans on the real wall.
struct Style {
  std::vector<vec2> inner, lip;
  float smooth = 6;                                    // rounds of corner softening
  float vary = 0, period = 1, tuft = 0;                // edge length noise, its size, and rounded tufts
  float bank = 0, bankWidth = .5f;                     // rise against walls
  float swell = 0, swellSize = 4;                      // gentle bumps over the middle
  float wander = 0, wanderSize = 2;                    // the border line itself
  float crease = 50;                                   // degrees
  float holes = 0;                                     // moss: bare patches
};
static Style Get(const std::string& n) {
  Style s;
  if (n == "grass") {
    s.inner = {{-.9f, .14f}, {-.35f, .165f}, {-.10f, .18f}, {0, .172f}};
    s.lip = {{.07f, .150f}, {.13f, .095f}, {.165f, .02f}, {.18f, -.08f}, {.175f, -.18f}, {.15f, -.28f}, {.105f, -.36f}};
    s.vary = .22f; s.period = .55f; s.tuft = .62f; s.bank = .42f; s.bankWidth = .8f; s.swell = .035f; s.swellSize = 3.5f; s.crease = 75;
  } else if (n == "snow") {
    s.inner = {{-1.7f, .36f}, {-.8f, .37f}, {-.35f, .345f}, {-.12f, .30f}, {0, .26f}};
    s.lip = {{.09f, .205f}, {.155f, .13f}, {.185f, .045f}, {.17f, -.04f}, {.115f, -.10f}};
    s.vary = .30f; s.period = 2.2f; s.bank = .55f; s.bankWidth = 1.1f; s.swell = .10f; s.swellSize = 5; s.smooth = 16; s.crease = 89;
  } else if (n == "paving") {
    s.inner = {{-.3f, .16f}, {0, .16f}};
    s.lip = {{.085f, .16f}, {.115f, .13f}, {.115f, -.035f}, {.085f, -.065f}};
    s.smooth = 0; s.crease = 25;
  } else if (n == "slime") {
    s.inner = {{-1.f, .10f}, {-.3f, .13f}, {-.08f, .15f}, {0, .15f}};
    s.lip = {{.07f, .135f}, {.12f, .08f}, {.135f, 0}, {.125f, -.12f}, {.115f, -.30f}, {.115f, -.50f}, {.10f, -.64f}, {.06f, -.72f}};
    s.vary = .5f; s.period = .75f; s.tuft = .85f; s.swell = .02f; s.crease = 89; s.smooth = 10;
  } else if (n == "sand") {
    s.inner = {{-1.8f, .12f}, {-.9f, .10f}, {-.45f, .035f}, {0, -.05f}};   // sinks into the rock before the edge: no lip
    s.wander = .45f; s.wanderSize = 3; s.bank = .30f; s.bankWidth = 1.4f; s.swell = .03f; s.swellSize = 2.5f; s.crease = 89; s.smooth = 14;
  }
  return s;
}
static float Along(const std::vector<vec2>& c, float x) {
  if (x <= c.front().x) return c.front().y;
  for (size_t i = 1; i < c.size(); ++i)
    if (x <= c[i].x) { const float t = (x - c[i - 1].x) / (c[i].x - c[i - 1].x), s = t * t * (3 - 2 * t); return glm::mix(c[i - 1].y, c[i].y, s); }
  return c.back().y;
}
enum Kind : uint8_t { Free, Wall, Road, Joined };

template <class F> static void Parallel(int n, F f) {
  const int threads = std::min(8, std::max(1, int(std::thread::hardware_concurrency()) / 2));
  std::vector<std::thread> pool;
  for (int t = 0; t < threads; ++t) pool.emplace_back([=] { for (int i = t; i < n; i += threads) f(i); });
  for (auto& t : pool) t.join();
}

int main(int argc, char** argv) {
  if (argc < 5) return 2;
  Layout layout; std::string error;
  if (!LoadLayout(argv[1], layout, &error)) { std::printf("%s\n", error.c_str()); return 1; }
  const std::string which = argv[2], styleName = argv[3], folder = argv[4];
  const float fine = argc > 5 ? float(std::atof(argv[5])) : .09f, reduce = argc > 6 ? float(std::atof(argv[6])) : .004f;
  const Style style = Get(styleName);
  const CaveSdf sdf(layout);
  // "18" is one landmass, "=a,b" is every landmass with one of these materials.
  std::vector<const TerrainField::Form*> covered; std::set<std::string> materials;
  if (which[0] == '=') { std::string word; for (char c : which.substr(1) + ",") if (c == ',') { materials.insert("asset://" + word); word.clear(); } else word += c; }
  for (const auto& s : layout.shapes) if (const auto* f = sdf.Land()->Find(s.id); f && s.terrain.kind == TerrainKind::Landmass)
    if (which[0] == '=' ? materials.count(f->settings.material) > 0 : std::to_string(s.id) == which) { covered.push_back(f); materials.insert(f->settings.material); }
  std::set<std::string> roads; for (const auto& s : layout.shapes) if (s.terrain.kind == TerrainKind::SurfacePath) roads.insert(s.terrain.material);
  if (covered.empty()) { std::printf("nothing to cover\n"); return 1; }
  FastNoiseLite noise; noise.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2); noise.SetFrequency(1);
  const auto rock = [&](vec3 p) { return sdf.Eval(p); };                              // > 0 inside rock

  double sampleMs = 0, shapeMs = 0, heightMs = 0, lipMs = 0, finishMs = 0; size_t lipPoints = 0, borders = 0, rawTris = 0; float length = 0, worst = 0;
  std::vector<Vertex> allVerts; std::vector<uint32_t> allIds;
  for (const auto* form : covered) {
  auto t0 = Clock::now();
  const float g = .25f;
  const vec2 lo = glm::floor(vec2(form->bounds.min.x, form->bounds.min.z) / g) * g - g, hi = vec2(form->bounds.max.x, form->bounds.max.z) + 2 * g;
  const int nx = int((hi.x - lo.x) / g) + 1, nz = int((hi.y - lo.y) / g) + 1;
  std::vector<float> field(size_t(nx) * nz); std::vector<uint8_t> why(field.size());
  const auto at = [&](int i, int j) { return size_t(j) * nx + i; };
  const auto measure = [&](vec2 q, uint8_t& kind) {
    const float inside = -SdPolygon(form->outline, form->Domain(q));
    kind = Free;
    if (inside < -1) return inside;
    const float top = form->Top(q);
    float s = inside;
    if (style.wander > 0) s += style.wander * (noise.GetNoise(q.x / style.wanderSize, q.y / style.wanderSize) - 1);
    const float clear = -rock({q.x, top + .45f, q.y}) + .35f, solid = rock({q.x, top - .30f, q.y}) ;
    if (clear < s) { s = clear; kind = Wall; }
    if (solid + .30f < s && solid < .05f) { s = solid; kind = Free; }
    if (s > 0 && roads.count(sdf.TerrainMaterial({q.x, top + .02f, q.y})) > 0) { s = -g * .5f; kind = Road; }
    return s;
  };
  Parallel(nz, [&](int j) { for (int i = 0; i < nx; ++i) field[at(i, j)] = measure(lo + g * vec2(i, j), why[at(i, j)]); });
  sampleMs += Ms(t0);

  // Marching squares. Grid corners inside, one point per crossed edge, border segments kept in order.
  t0 = Clock::now();
  std::vector<vec2> pos; std::vector<uint8_t> kind; std::vector<uint32_t> tri; std::vector<int> next;
  std::vector<int> node(field.size(), -1); std::unordered_map<uint64_t, int> cross;
  std::vector<uint8_t> border;
  const auto add = [&](vec2 p, uint8_t k, bool b) { pos.push_back(p); kind.push_back(k); border.push_back(b); next.push_back(-1); return int(pos.size()) - 1; };
  const auto corner = [&](int i, int j) { int& n = node[at(i, j)]; if (n < 0) n = add(lo + g * vec2(i, j), Free, false); return n; };
  const auto edge = [&](int i, int j, int a, int b) {  // corner numbers 0..3 counter-clockwise from (i,j)
    static const glm::ivec2 c[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    size_t u = at(i + c[a].x, j + c[a].y), v = at(i + c[b].x, j + c[b].y);
    if (u > v) std::swap(u, v);
    const auto [it, fresh] = cross.try_emplace(uint64_t(u) << 32 | v, 0);
    if (fresh) {
      const vec2 p = lo + g * vec2(u % nx, u / nx), q = lo + g * vec2(v % nx, v / nx);
      const float a0 = field[u], b0 = field[v];
      it->second = add(glm::mix(p, q, glm::clamp(a0 / (a0 - b0), .02f, .98f)), a0 <= 0 ? why[u] : why[v], true);
    }
    return it->second;
  };
  for (int j = 0; j + 1 < nz; ++j) for (int i = 0; i + 1 < nx; ++i) {
    const bool in[4] = {field[at(i, j)] > 0, field[at(i + 1, j)] > 0, field[at(i + 1, j + 1)] > 0, field[at(i, j + 1)] > 0};
    const int count = in[0] + in[1] + in[2] + in[3];
    if (!count) continue;
    const int cx[4] = {i, i + 1, i + 1, i}, cz[4] = {j, j, j + 1, j + 1};
    if (count == 2 && in[0] == in[2]) {  // two separate corners
      for (int c = 0; c < 4; ++c) if (in[c]) {
        const int a = edge(i, j, (c + 3) % 4, c), b = corner(cx[c], cz[c]), d = edge(i, j, c, (c + 1) % 4);
        tri.insert(tri.end(), {uint32_t(a), uint32_t(b), uint32_t(d)}); next[d] = a;
      }
      continue;
    }
    std::vector<int> poly; int leave = -1, enter = -1;
    for (int c = 0; c < 4; ++c) {
      if (in[c]) poly.push_back(corner(cx[c], cz[c]));
      if (in[c] != in[(c + 1) % 4]) { const int e = edge(i, j, c, (c + 1) % 4); poly.push_back(e); (in[c] ? leave : enter) = e; }
    }
    if (leave >= 0) next[leave] = enter;
    for (size_t k = 2; k < poly.size(); ++k) tri.insert(tri.end(), {uint32_t(poly[0]), uint32_t(poly[k - 1]), uint32_t(poly[k])});
  }
  std::vector<std::vector<int>> loops; std::vector<uint8_t> seen(pos.size());
  for (size_t v = 0; v < pos.size(); ++v) if (border[v] && !seen[v] && next[v] >= 0) {
    std::vector<int> loop; for (int k = int(v); k >= 0 && !seen[k]; k = next[k]) { seen[k] = 1; loop.push_back(k); }
    if (loop.size() > 7) loops.push_back(std::move(loop));
  }
  // Soften corners along the border, then let the few rows of points beside it settle.
  for (int pass = 0; pass < int(style.smooth); ++pass) for (auto& loop : loops) {
    const size_t n = loop.size(); std::vector<vec2> q(n);
    for (size_t k = 0; k < n; ++k) q[k] = .5f * pos[loop[k]] + .25f * (pos[loop[(k + 1) % n]] + pos[loop[(k + n - 1) % n]]);
    for (size_t k = 0; k < n; ++k) pos[loop[k]] = q[k];
  }
  {
    std::vector<uint8_t> nearBorder(pos.size()); for (size_t v = 0; v < pos.size(); ++v) nearBorder[v] = border[v];
    for (int ring = 0; ring < 3; ++ring) { auto old = nearBorder; for (size_t t = 0; t < tri.size(); t += 3) if (old[tri[t]] | old[tri[t + 1]] | old[tri[t + 2]]) for (int k = 0; k < 3; ++k) nearBorder[tri[t + k]] = 1; }
    for (int pass = 0; pass < 12; ++pass) {
      std::vector<vec2> sum(pos.size(), vec2(0)); std::vector<int> num(pos.size());
      for (size_t t = 0; t < tri.size(); t += 3) for (int k = 0; k < 3; ++k) { const uint32_t a = tri[t + k], b = tri[t + (k + 1) % 3]; sum[a] += pos[b]; sum[b] += pos[a]; ++num[a]; ++num[b]; }
      for (size_t v = 0; v < pos.size(); ++v) if (nearBorder[v] && !border[v] && num[v]) pos[v] = glm::mix(pos[v], sum[v] / float(num[v]), .6f);
    }
  }
  // Split the border finer than the grid, then round it again.
  {
    std::unordered_map<uint64_t, uint32_t> owner; const auto k2 = [](uint32_t a, uint32_t b) { return a < b ? uint64_t(a) << 32 | b : uint64_t(b) << 32 | a; };
    for (size_t t = 0; t < tri.size(); t += 3) for (int k = 0; k < 3; ++k) if (border[tri[t + k]] && border[tri[t + (k + 1) % 3]]) owner[k2(tri[t + k], tri[t + (k + 1) % 3])] = uint32_t(t);
    for (auto& loop : loops) {
      std::vector<int> finer;
      for (size_t k = 0; k < loop.size(); ++k) {
        const uint32_t a = loop[k]; uint32_t b = loop[(k + 1) % loop.size()]; finer.push_back(int(a));
        const int parts = std::min(8, int(std::ceil(glm::distance(pos[a], pos[b]) / fine))); uint32_t from = a;
        const vec2 pa = pos[a], pb = pos[b]; const uint8_t kk = std::max(kind[a], kind[b]);
        for (int s = 1; s < parts; ++s) {
          const auto it = owner.find(k2(from, b)); if (it == owner.end()) break;
          const uint32_t t = it->second, m = uint32_t(pos.size()); pos.push_back(glm::mix(pa, pb, float(s) / parts)); kind.push_back(kk); border.push_back(1); next.push_back(-1);
          int c = 0; while (tri[t + c] == from || tri[t + c] == b) ++c;                      // the corner opposite the border
          const uint32_t top = tri[t + c], n1 = tri[t + (c + 1) % 3], n2 = tri[t + (c + 2) % 3]; const uint32_t fresh = uint32_t(tri.size());
          const uint32_t keep = from, move = b;                                                // the part next to `b` stays splittable
          if (n1 == keep) { tri[t] = top; tri[t + 1] = keep; tri[t + 2] = m; tri.insert(tri.end(), {top, m, move}); }
          else { tri[t] = top; tri[t + 1] = m; tri[t + 2] = keep; tri.insert(tri.end(), {top, move, m}); }
          (void)n2; owner.erase(it); owner[k2(m, b)] = fresh; if (const auto side = owner.find(k2(top, b)); side != owner.end()) side->second = fresh; if (const auto side = owner.find(k2(top, keep)); side != owner.end()) side->second = t;
          finer.push_back(int(m)); from = m;
        }
      }
      loop = std::move(finer);
      for (int pass = 0; pass < (style.smooth > 0 ? 10 : 0); ++pass) { const size_t n = loop.size(); std::vector<vec2> q(n); for (size_t k = 0; k < n; ++k) q[k] = .5f * pos[loop[k]] + .25f * (pos[loop[(k + 1) % n]] + pos[loop[(k + n - 1) % n]]); for (size_t k = 0; k < n; ++k) pos[loop[k]] = q[k]; }
      for (int v : loop) if (kind[v] == Free) for (const auto* other : covered) if (other != form && -SdPolygon(other->outline, other->Domain(pos[v])) > -.2f && std::abs(other->Top(pos[v]) - form->Top(pos[v])) < .45f) { kind[v] = Joined; break; }
    }
  }
  shapeMs += Ms(t0); borders += loops.size();

  // Distance to each kind of border, by a small grid of segments.
  t0 = Clock::now();
  const float reach = std::max(1.9f, std::max(-style.inner.front().x, style.bankWidth));
  struct Seg { vec2 a, b; uint8_t kind; };
  std::vector<Seg> segs; std::unordered_map<int64_t, std::vector<int>> cells;
  const auto cell = [&](vec2 p) { return glm::ivec2(glm::floor(p / reach)); };
  const auto keyOf = [](glm::ivec2 c) { return int64_t(c.x) << 32 ^ uint32_t(c.y); };
  for (auto& loop : loops) for (size_t k = 0; k < loop.size(); ++k) {
    const int a = loop[k], b = loop[(k + 1) % loop.size()];
    segs.push_back({pos[a], pos[b], std::max(kind[a], kind[b])});
    cells[keyOf(cell((pos[a] + pos[b]) * .5f))].push_back(int(segs.size()) - 1);
  }
  const auto distances = [&](vec2 p) {
    glm::vec4 d(1e9f); const auto c = cell(p);
    for (int z = -1; z <= 1; ++z) for (int x = -1; x <= 1; ++x) if (const auto it = cells.find(keyOf(c + glm::ivec2(x, z))); it != cells.end())
      for (int s : it->second) { const auto& e = segs[s]; const vec2 u = e.b - e.a, v = p - e.a; d[e.kind] = std::min(d[e.kind], glm::length(v - u * glm::clamp(glm::dot(v, u) / std::max(glm::dot(u, u), 1e-9f), 0.f, 1.f))); }
    return d;
  };
  const auto ground = [&](vec2 q) {  // real surface near this landmass's own top
    const float top = form->Top(q); float a = top + .29f, b = top - .29f;
    if (rock({q.x, a, q.y}) > 0 || rock({q.x, b, q.y}) < 0) return top;
    for (int k = 0; k < 12; ++k) { const float m = .5f * (a + b); (rock({q.x, m, q.y}) > 0 ? b : a) = m; }
    return std::abs(a - top) < .12f ? top : a;
  };
  std::vector<vec3> out(pos.size()); std::vector<float> baseY(pos.size());
  Parallel(int(pos.size()), [&](int v) {
    const vec2 q = pos[v]; const glm::vec4 d = distances(q);
    float y = Along(style.inner, -d[Free]);
    if (style.swell > 0) y += style.swell * noise.GetNoise(q.x / style.swellSize, q.y / style.swellSize) * glm::smoothstep(0.f, 1.2f, d[Free]);
    if (style.bank > 0 && d[Wall] < style.bankWidth) { const float t = 1 - d[Wall] / style.bankWidth; y += style.bank * t * t; }
    if (d[Road] < .5f) y = glm::mix(-.05f, y, glm::smoothstep(0.f, .5f, d[Road]));
    baseY[v] = ground(q);
    out[v] = {q.x, baseY[v] + y, q.y};
  });
  heightMs += Ms(t0);

  // Sweep the lip along every free border.
  t0 = Clock::now();
  std::vector<uint32_t> index = tri;
  for (auto& loop : loops) {
    const int n = int(loop.size()); std::vector<float> along(n), fade(n, 1.f); float total = 0;
    for (int k = 0; k < n; ++k) { along[k] = total; total += glm::distance(pos[loop[k]], pos[loop[(k + 1) % n]]); }
    bool any = false; for (int k = 0; k < n; ++k) any |= kind[loop[k]] == Free;
    if (!any || style.lip.empty()) continue;
    for (int k = 0; k < n; ++k) if (kind[loop[k]] != Free)
      for (int s = -24; s <= 24; ++s) { const int m = ((k + s) % n + n) % n; float d = std::abs(along[m] - along[k]); d = std::min(d, total - d); fade[m] = std::min(fade[m], glm::smoothstep(0.f, 1.3f, d)); }
    const int m = int(style.lip.size()), first = int(out.size()); lipPoints += size_t(n) * (m + 1); length += total;
    out.resize(out.size() + size_t(n) * (m + 1));
    const float repeats = std::max(1.f, std::round(total / style.period));
    Parallel(n, [&](int k) {
      const vec2 q = pos[loop[k]], a = pos[loop[(k + n - 3) % n]], b = pos[loop[(k + 3) % n]];
      const vec2 along2 = glm::normalize(b - a + vec2(1e-9f)); const vec2 o(along2.y, -along2.x);  // away from the cover: borders run counter-clockwise
      const float u = along[k] / total * repeats; const float w = u - std::floor(u);
      const float wave = noise.GetNoise(q.x / style.period * 1.3f, q.y / style.period * 1.3f);
      const float each = .5f + .5f * noise.GetNoise(std::floor(u) * 7.13f, 3.7f);                    // every tuft its own length
      const float bump = std::pow(std::max(0.f, std::sin(3.14159265f * w)), .7f);
      const float hang = (1 + style.vary * wave) * (1 - style.tuft + style.tuft * bump * (.65f + .7f * each)) * fade[k];
      const float fat = (1 - .45f * style.tuft + .45f * style.tuft * bump) * fade[k];
      const float y0 = baseY[loop[k]], ring = out[loop[k]].y - y0;
      const auto wall = [&](float y) {  // how far the real wall stands out at this depth
        if (y >= 0) return 0.f;
        float outside = 1.2f, inside = -1.5f;
        if (rock({q.x + o.x * outside, y0 + y, q.y + o.y * outside}) > 0) return outside;
        for (float x = outside; x > inside; x -= .1f) if (rock({q.x + o.x * x, y0 + y, q.y + o.y * x}) > 0) { inside = x; break; } else outside = x;
        for (int s = 0; s < 8; ++s) { const float mid = .5f * (inside + outside); (rock({q.x + o.x * mid, y0 + y, q.y + o.y * mid}) > 0 ? inside : outside) = mid; }
        return inside;
      };
      float x = 0, y = 0;
      for (int j = 0; j < m; ++j) {
        const vec2 c = style.lip[j]; y = c.y > 0 ? c.y * ring / std::max(style.inner.back().y, .01f) : c.y * hang; x = c.x * fat;
        const float lean = std::max(0.f, wall(y));
        out[size_t(first) + size_t(k) * (m + 1) + j] = {q.x + o.x * (x + lean), y0 + y, q.y + o.y * (x + lean)};
      }
      const float lift = y + .05f * fade[k], tuck = wall(std::min(lift, -.02f)) - .12f;                                // closes the underside against the rock
      out[size_t(first) + size_t(k) * (m + 1) + m] = {q.x + o.x * tuck, y0 + std::min(lift, -.02f), q.y + o.y * tuck};
    });
    for (int k = 0; k < n; ++k) {
      const int k1 = (k + 1) % n; if (fade[k] <= 0 && fade[k1] <= 0) continue;
      const auto P = [&](int kk, int j) { return uint32_t(j < 0 ? loop[kk] : first + kk * (m + 1) + j); };
      for (int j = -1; j < m; ++j) { const uint32_t a = P(k, j), b = P(k1, j), c = P(k1, j + 1), d = P(k, j + 1); index.insert(index.end(), {a, c, b, a, d, c}); }
    }
  }
  lipMs += Ms(t0);

  // Smooth normals with creases, front faces outward.
  t0 = Clock::now(); if (index.empty()) continue;
  if (glm::cross(out[index[1]] - out[index[0]], out[index[2]] - out[index[0]]).y < 0) for (size_t t = 0; t < index.size(); t += 3) std::swap(index[t + 1], index[t + 2]);
  std::vector<vec3> faceN(index.size() / 3); std::vector<std::vector<std::pair<uint32_t, float>>> around(out.size());
  for (size_t f = 0; f < faceN.size(); ++f) {
    const vec3 p[3] = {out[index[3 * f]], out[index[3 * f + 1]], out[index[3 * f + 2]]}; vec3 c = glm::cross(p[1] - p[0], p[2] - p[0]); const float l = glm::length(c);
    faceN[f] = l > 1e-10f ? c / l : vec3(0);
    if (l > 1e-10f) for (int k = 0; k < 3; ++k) { const vec3 a = glm::normalize(p[(k + 1) % 3] - p[k]), b = glm::normalize(p[(k + 2) % 3] - p[k]); around[index[3 * f + k]].push_back({uint32_t(f), std::acos(glm::clamp(glm::dot(a, b), -1.f, 1.f))}); }
  }
  const float limit = std::cos(glm::radians(style.crease));
  std::vector<Vertex> verts; std::vector<uint32_t> ids; std::map<std::array<int, 4>, uint32_t> dedupe;
  for (size_t f = 0; f < faceN.size(); ++f) {
    if (faceN[f] == vec3(0)) continue;
    for (int k = 0; k < 3; ++k) {
      const uint32_t v = index[3 * f + k]; vec3 sum(0); for (auto [o, w] : around[v]) if (glm::dot(faceN[o], faceN[f]) > limit) sum += faceN[o] * w;
      const vec3 nn = glm::length(sum) > 1e-4f ? glm::normalize(sum) : faceN[f]; const std::array<int, 4> key{int(v), int(std::lround(nn.x * 200)), int(std::lround(nn.y * 200)), int(std::lround(nn.z * 200))};
      const auto [it, fresh] = dedupe.try_emplace(key, uint32_t(verts.size())); if (fresh) verts.push_back({out[v], nn, glm::packHalf2x16(vec2(0))}); ids.push_back(it->second);
    }
  }
  rawTris += ids.size() / 3;
  const float weights[3] = {.15f, .15f, .15f}; std::vector<uint32_t> small(ids.size()); float err = 0;
  const size_t want = meshopt_simplifyWithAttributes(small.data(), ids.data(), ids.size(), &verts[0].position.x, verts.size(), sizeof(Vertex), &verts[0].normal.x, sizeof(Vertex), weights, 3, nullptr, 0, reduce, meshopt_SimplifyErrorAbsolute, &err);
  small.resize(want);
  std::vector<uint32_t> remap(verts.size()); const size_t used = meshopt_optimizeVertexFetchRemap(remap.data(), small.data(), small.size(), verts.size());
  std::vector<Vertex> packed(used); meshopt_remapVertexBuffer(packed.data(), verts.data(), verts.size(), sizeof(Vertex), remap.data()); meshopt_remapIndexBuffer(small.data(), small.data(), small.size(), remap.data());
  meshopt_optimizeVertexCache(small.data(), small.data(), small.size(), packed.size());
  finishMs += Ms(t0); worst = std::max(worst, err);
  const uint32_t offset = uint32_t(allVerts.size()); allVerts.insert(allVerts.end(), packed.begin(), packed.end()); for (auto i : small) allIds.push_back(i + offset);
  }
  auto& packed = allVerts; auto& small = allIds;

  // The engine's own cached mesh format.
  std::vector<uint8_t> bytes(12 + packed.size() * sizeof(Vertex) + small.size() * 4); const uint32_t head[3] = {0x314d5643, uint32_t(packed.size()), uint32_t(small.size())};
  std::memcpy(bytes.data(), head, 12); std::memcpy(bytes.data() + 12, packed.data(), packed.size() * sizeof(Vertex)); std::memcpy(bytes.data() + 12 + packed.size() * sizeof(Vertex), small.data(), small.size() * 4);
  uint64_t h = 1469598103934665603ull; for (auto b : bytes) h = (h ^ b) * 1099511628211ull;
  std::ofstream(folder + "/assets/imported/" + std::to_string(h) + ".cmesh", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  vec3 a(1e9f), b(-1e9f); for (auto& v : packed) { a = glm::min(a, v.position); b = glm::max(b, v.position); }
  std::ofstream(folder + "/cover_" + (which[0] == '=' ? std::string("all") : which) + "_" + styleName + ".json") << "{\"revision\":\"" << h << "\",\"count\":" << small.size() << ",\"lo\":[" << a.x << "," << a.y << "," << a.z << "],\"hi\":[" << b.x << "," << b.y << "," << b.z << "]}";
  std::printf("%s %s: landmasses %zu, borders %zu, edge %.0f m, lip points %zu\n  look %.1f ms  outline %.1f ms  heights %.1f ms  lip %.1f ms  normals+reduce %.1f ms\n  triangles %zu -> %zu (error %.4f m), vertices %zu\n",
              which.c_str(), styleName.c_str(), covered.size(), borders, length, lipPoints, sampleMs, shapeMs, heightMs, lipMs, finishMs, rawTris, small.size() / 3, worst, packed.size());
}
