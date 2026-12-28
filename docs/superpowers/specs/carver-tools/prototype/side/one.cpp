// Throwaway test, not engine code. One generation for everything that lies on a land: the broken rock is finished first,
// soil then reads that finished solid everywhere (plateau, ledges, foot), and plants grow only where soil ended up.
// one.exe base.carver.json solids.bin outFolder name
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <carver/Terrain.h>
#include <FastNoiseLite.h>
#include <engine/scene/MeshData.h>
#include <glm/gtc/packing.hpp>
#include <meshoptimizer.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <numeric>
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
template <class F> static void Parallel(int n, F f) {
  const int threads = std::min(8, std::max(1, int(std::thread::hardware_concurrency()) / 2)); std::vector<std::thread> pool; std::atomic<int> next{0};
  for (int t = 0; t < threads; ++t) pool.emplace_back([&] { for (int i; (i = next.fetch_add(64)) < n;) for (int k = i; k < std::min(n, i + 64); ++k) f(k); });
  for (auto& t : pool) t.join();
}
static uint32_t Mix(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
static uint32_t Key(int a, int b, int c) { return Mix(77u ^ Mix(uint32_t(a) * 73856093u ^ Mix(uint32_t(b) * 19349663u ^ Mix(uint32_t(c) * 83492791u + 17u)))); }
static float Unit(uint32_t key, int k) { return float(Mix(key ^ Mix(uint32_t(k) * 2654435761u + 5u)) >> 8) * (1.f / 16777216.f); }
struct Plane { vec3 n; float d; };
struct Bit { uint32_t loose; vec3 c, lo, hi; std::vector<Plane> planes; };
struct Span { float a, b; };
struct Spot { int i, j; float y; float free = 1e9f, wall = 1e9f, soil = 0; int link[4] = {-1, -1, -1, -1}; uint8_t edge = 0; int patch = -1; };   // the top of something solid with room above it
struct Mesh { std::vector<Vertex> v; std::vector<uint32_t> i; };

int main(int argc, char** argv) {
  if (argc < 5) return 2;
  Layout layout; std::string error; if (!LoadLayout(argv[1], layout, &error)) { std::printf("%s\n", error.c_str()); return 1; }
  const CaveSdf sdf(layout); std::vector<Bit> bits; { std::ifstream f(argv[2], std::ios::binary); uint32_t n; while (f.read(reinterpret_cast<char*>(&n), 4)) { Bit b; f.read(reinterpret_cast<char*>(&b.loose), 4); f.read(reinterpret_cast<char*>(&b.c), 36); b.planes.resize(n); f.read(reinterpret_cast<char*>(b.planes.data()), n * sizeof(Plane)); bits.push_back(std::move(b)); } }
  const std::string folder = argv[3], name = argv[4]; FastNoiseLite noise; noise.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2); noise.SetFrequency(1);
  const float step = .35f;                                                     // lower steps are ground and get covered, higher ones are walls: what a player can walk over
  const float g = .125f; const vec2 lo(-41, -14), hi(41, 17); const int nx = int((hi.x - lo.x) / g), nz = int((hi.y - lo.y) / g);
  std::vector<std::vector<int>> cells(size_t(83) * 32); for (int k = 0; k < int(bits.size()); ++k) for (int z = std::max(0, int(bits[k].lo.z - lo.y)); z <= std::min(31, int(bits[k].hi.z - lo.y)); ++z) for (int x = std::max(0, int(bits[k].lo.x - lo.x)); x <= std::min(82, int(bits[k].hi.x - lo.x)); ++x) cells[size_t(z) * 83 + x].push_back(k);
  const auto around = [&](vec2 p) -> const std::vector<int>& { static const std::vector<int> none; const int x = int(p.x - lo.x), z = int(p.y - lo.y); return p.x < lo.x || p.y < lo.y || x > 82 || z > 31 ? none : cells[size_t(z) * 83 + x]; };
  const auto solid = [&](vec3 p, bool loose) { if (sdf.Eval(p) > 0) return true; for (int k : around({p.x, p.z})) { const auto& b = bits[k]; if (b.loose && !loose) continue; bool in = true; for (const auto& q : b.planes) if (glm::dot(q.n, p - b.c) > q.d) { in = false; break; } if (in) return true; } return false; };

  // Every upright line through the land: which stretches are solid? Exact for the pieces, by search for the rock behind them.
  auto t0 = Clock::now(); std::vector<std::vector<Span>> spans(size_t(nx) * nz); std::vector<std::vector<Spot>> tops(spans.size());
  Parallel(nx * nz, [&](int n) {
    const int i = n % nx, j = n / nx; const vec2 p = lo + g * (vec2(i, j) + .5f); auto& s = spans[n]; std::vector<Span> all; float y = -.7f, before = sdf.Eval({p.x, y, p.y}), from = y;
    for (float up = y + .22f; up < 14.8f; up += .22f) { const float v = sdf.Eval({p.x, up, p.y}); if ((v > 0) != (before > 0)) { float a = up - .22f, b = up; for (int k = 0; k < 9; ++k) { const float m = .5f * (a + b); ((sdf.Eval({p.x, m, p.y}) > 0) == (before > 0) ? a : b) = m; } if (before > 0) all.push_back({from, a}); else from = b; } before = v; }
    for (int k : around(p)) { const auto& b = bits[k]; if (b.loose) continue; float a = -1e9f, c = 1e9f; for (const auto& q : b.planes) { const float d = q.d - q.n.x * (p.x - b.c.x) - q.n.z * (p.y - b.c.z); if (std::abs(q.n.y) < 1e-6f) { if (d < 0) c = -1e9f; } else if (q.n.y > 0) c = std::min(c, d / q.n.y); else a = std::max(a, d / q.n.y); } if (c > a) all.push_back({a + b.c.y, c + b.c.y}); }
    std::sort(all.begin(), all.end(), [](const Span& a, const Span& b) { return a.a < b.a; }); for (const auto& x : all) if (!s.empty() && x.a <= s.back().b + .05f) s.back().b = std::max(s.back().b, x.b); else s.push_back(x);
    for (size_t k = 0; k < s.size(); ++k) if (k + 1 == s.size() || s[k + 1].a - s[k].b > .45f) { Spot q; q.i = i; q.j = j; q.y = s[k].b; tops[n].push_back(q); }
  });
  std::vector<Spot> spot; std::vector<int> first(spans.size() + 1); for (size_t n = 0; n < tops.size(); ++n) { first[n] = int(spot.size()); spot.insert(spot.end(), tops[n].begin(), tops[n].end()); } first[tops.size()] = int(spot.size()); tops.clear(); const int count = int(spot.size());
  const double lineMs = Ms(t0); t0 = Clock::now();
  const int dx[4] = {1, 0, -1, 0}, dz[4] = {0, 1, 0, -1};
  const auto best = [&](const Spot& s, int k) { const int i = s.i + dx[k], j = s.j + dz[k]; if (i < 0 || j < 0 || i >= nx || j >= nz) return -1; int found = -1; float d = step; for (int q = first[size_t(j) * nx + i]; q < first[size_t(j) * nx + i + 1]; ++q) if (std::abs(spot[q].y - s.y) <= d) { d = std::abs(spot[q].y - s.y); found = q; } return found; };
  const auto connect = [&](const std::vector<uint8_t>& dead) { Parallel(count, [&](int n) { for (int k = 0; k < 4; ++k) { int o = dead[n] ? -1 : best(spot[n], k); if (o >= 0 && (dead[o] || best(spot[o], (k + 2) % 4) != n)) o = -1; spot[n].link[k] = o; } }); };
  std::vector<uint8_t> dead(count); connect(dead);
  // Too steep over half a metre: no soil stays there.
  { std::vector<uint8_t> steep(count); Parallel(count, [&](int n) { vec2 rise(0); for (int k = 0; k < 2; ++k) { int a = n, b = n; int la = 0, lb = 0; for (int s = 0; s < 3; ++s) { if (spot[a].link[k] >= 0) { a = spot[a].link[k]; ++la; } if (spot[b].link[k + 2] >= 0) { b = spot[b].link[k + 2]; ++lb; } } if (la + lb) rise[k] = (spot[a].y - spot[b].y) / (g * (la + lb)); } steep[n] = glm::length(rise) > .95f; }); dead = steep; connect(dead); }
  // A stone that rises less than one step above the ground around it is ground too. Higher ones stay rock and the soil ends at their foot.
  // Per place: walking only uphill from here, how far above the ground does one get? That separates a low stone from the foot of a high one.
  int lowStones = 0, highStones = 0;
  { const auto near8 = [&](int n, auto f) { const auto& s = spot[n]; for (int z = -1; z <= 1; ++z) for (int x = -1; x <= 1; ++x) { const int i = s.i + x, j = s.j + z; if ((x || z) && i >= 0 && j >= 0 && i < nx && j < nz) for (int q = first[size_t(j) * nx + i]; q < first[size_t(j) * nx + i + 1]; ++q) if (std::abs(spot[q].y - s.y) < 1.f) f(q); } };
    std::vector<float> level(count, 1e9f), peak(count); std::vector<int> wave, order; for (int n = 0; n < count; ++n) if (dead[n]) { order.push_back(n); near8(n, [&](int q) { if (!dead[q] && spot[n].y > spot[q].y - .03f) level[n] = std::min(level[n], spot[q].y); }); if (level[n] < 1e8f) wave.push_back(n); }
    for (int pass = 0; pass < 10 && !wave.empty(); ++pass) { std::vector<int> more; for (int n : wave) near8(n, [&](int q) { if (dead[q] && level[q] > 1e8f && spot[q].y > level[n] - .03f) { level[q] = level[n]; more.push_back(q); } }); wave.swap(more); }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return spot[a].y > spot[b].y; }); for (int n : order) { peak[n] = spot[n].y; near8(n, [&](int q) { if (spot[q].y >= spot[n].y) peak[n] = std::max(peak[n], dead[q] ? peak[q] : spot[q].y); }); }
    for (int n : order) if (level[n] < 1e8f) { if (peak[n] - level[n] < step) { dead[n] = 0; ++lowStones; } else ++highStones; }
    connect(dead); }
  // Where a patch ends it either drops away or meets a wall.
  Parallel(count, [&](int n) { auto& s = spot[n]; if (dead[n]) return; for (int k = 0; k < 4; ++k) if (s.link[k] < 0) { const int i = s.i + dx[k], j = s.j + dz[k]; if (i < 0 || j < 0 || i >= nx || j >= nz) continue; bool wall = false; for (const auto& x : spans[size_t(j) * nx + i]) wall |= x.a <= s.y + .22f && x.b >= s.y + .22f; s.edge |= wall ? 2 : 1; (wall ? s.wall : s.free) = 0; } });
  std::vector<float> f2(count), w2(count);
  for (int pass = 0; pass < 36; ++pass) { Parallel(count, [&](int n) { const auto& s = spot[n]; float f = s.free, w = s.wall; for (int k = 0; k < 4; ++k) if (const int o = s.link[k]; o >= 0) { f = std::min(f, spot[o].free + g); w = std::min(w, spot[o].wall + g); if (const int d = spot[o].link[(k + 1) % 4]; d >= 0) { f = std::min(f, spot[d].free + 1.4142f * g); w = std::min(w, spot[d].wall + 1.4142f * g); } } f2[n] = f; w2[n] = w; }); for (int n = 0; n < count; ++n) { spot[n].free = f2[n]; spot[n].wall = w2[n]; } }
  std::vector<int> root(count); std::iota(root.begin(), root.end(), 0); const auto find = [&](int a) { while (root[a] != a) a = root[a] = root[root[a]]; return a; };
  for (int n = 0; n < count; ++n) for (int k = 0; k < 2; ++k) if (spot[n].link[k] >= 0) root[find(n)] = find(spot[n].link[k]);
  struct Patch { int count = 0; float wide = 0, high = -1e9f; }; std::unordered_map<int, Patch> patch; for (int n = 0; n < count; ++n) if (!dead[n]) { auto& p = patch[find(n)]; ++p.count; p.wide = std::max(p.wide, std::min(9.f, spot[n].free)); p.high = std::max(p.high, spot[n].y); }
  int kept = 0; for (const auto& [id, p] : patch) kept += p.wide >= .24f && p.count * g * g >= .25f;
  for (int n = 0; n < count; ++n) if (!dead[n]) { const int id = find(n); const auto& p = patch[id]; if (p.wide >= .24f && p.count * g * g >= .25f) spot[n].patch = id; }

  // Soil is a depth: nothing at an open edge, full further in, a little more against a wall. It then settles into the smoothest
  // surface that still covers what lies under it, so steps and cracks between the pieces disappear below.
  std::vector<float> least(count), most(count), next(count);
  Parallel(count, [&](int n) { auto& s = spot[n]; if (s.patch < 0) return; const auto& p = patch[s.patch]; const float wide = std::min(p.wide, 1.2f), deep = s.y < .3f ? 0.f : std::min(.24f, .32f * wide), t = glm::smoothstep(0.f, std::max(.2f, .75f * wide), s.free), bank = .13f * std::exp(-s.wall / .22f) * glm::smoothstep(.25f, 1.1f, p.wide); s.soil = s.y - .015f + deep * t + bank * t; least[n] = s.y - .015f + .30f * deep * t; most[n] = s.y + deep + bank + .30f; });
  for (int pass = 0; pass < 70; ++pass) { Parallel(count, [&](int n) { const auto& s = spot[n]; next[n] = s.soil; if (s.patch < 0 || (s.edge & 1)) return; float sum = 0; int m = 0; for (int k = 0; k < 4; ++k) if (s.link[k] >= 0) { sum += spot[s.link[k]].soil; ++m; } if (m) next[n] = glm::clamp(.35f * s.soil + .65f * sum / m, least[n], most[n]); }); for (int n = 0; n < count; ++n) spot[n].soil = next[n]; }
  const double soilMs = Ms(t0); t0 = Clock::now();
  // The plateau's ground as a map: how far inside its border, how high, and whether something solid stands beyond. A drawn edge is swept along this border.
  { const int all = nx * nz; std::vector<int> owner(all, -1); for (int n = 0; n < count; ++n) if (const auto& s = spot[n]; s.patch >= 0 && patch[s.patch].high > 11.5f && patch[s.patch].wide > 1.f) { int& o = owner[size_t(s.j) * nx + s.i]; if (o < 0 || spot[o].y < s.y) o = n; }
    std::vector<float> dist(all), high(all); std::vector<uint8_t> wall(all);
    Parallel(all, [&](int n) { const int i = n % nx, j = n / nx; const bool in = owner[n] >= 0; float best = 1.5f; int at = -1; for (int z = -12; z <= 12; ++z) for (int x = -12; x <= 12; ++x) { const int a = i + x, b = j + z; if (a < 0 || b < 0 || a >= nx || b >= nz || (owner[size_t(b) * nx + a] >= 0) == in) continue; const float d = g * std::sqrt(float(x * x + z * z)); if (d < best) { best = d; at = b * nx + a; } }
      dist[n] = in ? best - .5f * g : .5f * g - best; const int m = in ? n : at; if (m < 0) return; high[n] = spot[owner[m]].soil; if (!in) for (const auto& x : spans[n]) wall[n] |= x.a <= high[n] + .22f && x.b >= high[n] + .22f; });
    std::ofstream f(folder + "/map_" + name + ".bin", std::ios::binary); const int head[2] = {nx, nz}; const float more[3] = {g, lo.x, lo.y}; f.write(reinterpret_cast<const char*>(head), 8); f.write(reinterpret_cast<const char*>(more), 12); f.write(reinterpret_cast<const char*>(dist.data()), all * 4); f.write(reinterpret_cast<const char*>(high.data()), all * 4); f.write(reinterpret_cast<const char*>(wall.data()), all); }

  // Soil as triangles. Against a wall it reaches one step into it, along open edges the outline is evened out.
  std::vector<vec3> pos; std::vector<uint32_t> tri; std::vector<int> vert(count, -1); std::map<std::array<int, 3>, int> extra; std::vector<std::vector<std::pair<int, int>>> col(size_t(nx) * nz);
  for (int n = 0; n < count; ++n) if (spot[n].patch >= 0) { const auto& s = spot[n]; vert[n] = int(pos.size()); const vec2 p = lo + g * (vec2(s.i, s.j) + .5f); pos.push_back({p.x, s.soil, p.y}); col[size_t(s.j) * nx + s.i].push_back({s.patch, vert[n]}); }
  for (int n = 0; n < count; ++n) if (spot[n].patch >= 0 && (spot[n].edge & 2)) { const auto& s = spot[n]; for (int k = 0; k < 4; ++k) if (s.link[k] < 0) { const int i = s.i + dx[k], j = s.j + dz[k]; if (i < 0 || j < 0 || i >= nx || j >= nz) continue; bool wall = false; for (const auto& x : spans[size_t(j) * nx + i]) wall |= x.a <= s.y - .05f && x.b >= s.soil + .06f; if (!wall || extra.count({s.patch, i, j})) continue; bool taken = false; for (auto [q, v] : col[size_t(j) * nx + i]) taken |= q == s.patch; if (taken) continue; const vec2 p = lo + g * (vec2(i, j) + .5f); extra[{s.patch, i, j}] = 1; col[size_t(j) * nx + i].push_back({s.patch, int(pos.size())}); pos.push_back({p.x, s.soil, p.y}); } }
  for (int j = 0; j + 1 < nz; ++j) for (int i = 0; i + 1 < nx; ++i) for (auto [q, a] : col[size_t(j) * nx + i]) {
    const auto at = [&](int x, int z) { for (auto [r, v] : col[size_t(z) * nx + x]) if (r == q && std::abs(pos[v].y - pos[a].y) < .6f) return v; return -1; }; const int b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
    const auto add = [&](int x, int y, int z) { tri.insert(tri.end(), {uint32_t(x), uint32_t(y), uint32_t(z)}); }; if (b >= 0 && c >= 0 && d >= 0) { add(a, c, b); add(a, d, c); } else if (b >= 0 && d >= 0) add(a, d, b); else if (b >= 0 && c >= 0) add(a, c, b); else if (c >= 0 && d >= 0) add(a, d, c);
  }
  { std::map<std::pair<uint32_t, uint32_t>, int> used; for (size_t t = 0; t < tri.size(); t += 3) for (int k = 0; k < 3; ++k) { auto a = tri[t + k], b = tri[t + (k + 1) % 3]; ++used[{std::min(a, b), std::max(a, b)}]; } std::vector<float> floor0(pos.size()); for (size_t v = 0; v < pos.size(); ++v) floor0[v] = pos[v].y; std::vector<std::vector<uint32_t>> rim(pos.size()); for (auto& [e, n] : used) if (n == 1) { rim[e.first].push_back(e.second); rim[e.second].push_back(e.first); }
    for (int pass = 0; pass < 5; ++pass) { auto old = pos; for (size_t v = 0; v < pos.size(); ++v) if (rim[v].size() == 2) { const vec3 m = .5f * (old[rim[v][0]] + old[rim[v][1]]); pos[v] = glm::mix(old[v], m, .5f); pos[v].y = std::max(pos[v].y, floor0[v]); } } }
  std::vector<vec3> nrm(pos.size(), vec3(0)); for (size_t t = 0; t < tri.size(); t += 3) { const vec3 c = glm::cross(pos[tri[t + 1]] - pos[tri[t]], pos[tri[t + 2]] - pos[tri[t]]); for (int k = 0; k < 3; ++k) nrm[tri[t + k]] += c; }
  Mesh ground; for (size_t v = 0; v < pos.size(); ++v) ground.v.push_back({pos[v], glm::length(nrm[v]) > 1e-9f ? glm::normalize(nrm[v]) : vec3(0, 1, 0), glm::packHalf2x16(vec2(0))}); size_t rawSoil = tri.size() / 3;
  { std::vector<uint32_t> small(tri.size()); const float weights[3] = {.12f, .12f, .12f}; small.resize(meshopt_simplifyWithAttributes(small.data(), tri.data(), tri.size(), &ground.v[0].position.x, ground.v.size(), sizeof(Vertex), &ground.v[0].normal.x, sizeof(Vertex), weights, 3, nullptr, 0, .012f, meshopt_SimplifyErrorAbsolute, nullptr)); ground.i = small; }

  // What a plant may know about its place. Everything that grows reads this list and nothing else.
  { std::ofstream f(folder + "/surface_" + name + ".bin", std::ios::binary); for (int n = 0; n < count; ++n) if (const auto& s = spot[n]; s.patch >= 0) { const auto& p = patch[s.patch]; const vec2 at = lo + g * (vec2(s.i, s.j) + .5f); vec2 rise(0), out(0);
      for (int k = 0; k < 4; ++k) { const int o = s.link[k]; const vec2 d(dx[k], dz[k]); if (o >= 0) rise += d * (spot[o].soil - s.soil) / g * (s.link[(k + 2) % 4] >= 0 ? .5f : 1.f); out -= d * (o >= 0 ? spot[o].free : (s.edge & 1) ? -g : s.free); } const float l = glm::length(out); out = l > 1e-4f ? out / l : vec2(0, 1);
      const vec3 nn = glm::normalize(vec3(-rise.x, 1, -rise.y)); const float row[14] = {at.x, s.soil, at.y, nn.x, nn.y, nn.z, s.soil - s.y, std::min(s.free, 99.f), std::min(s.wall, 99.f), p.wide, p.high, out.x, out.y, float((s.edge & 1) != 0)}; f.write(reinterpret_cast<const char*>(row), sizeof row); } }
  const double plantMs = Ms(t0);

  // Same check for any cover mesh: on how much of the covered ground does rock stick out of it by 2 to 35 cm?
  const auto pokes = [&](const std::vector<vec3>& v, const std::vector<uint32_t>& ix, const char* what) { std::vector<float> over(count, -1e9f); for (size_t t = 0; t + 2 < ix.size(); t += 3) { const vec3 a = v[ix[t]], b = v[ix[t + 1]], c = v[ix[t + 2]]; const float area = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z); if (area > -1e-9f) continue; const vec3 l = glm::min(a, glm::min(b, c)), h = glm::max(a, glm::max(b, c));
        for (int j = std::max(0, int((l.z - lo.y) / g - .5f)); j <= std::min(nz - 1, int((h.z - lo.y) / g)); ++j) for (int i = std::max(0, int((l.x - lo.x) / g - .5f)); i <= std::min(nx - 1, int((h.x - lo.x) / g)); ++i) { const vec2 p = lo + g * (vec2(i, j) + .5f); const float u = ((b.x - p.x) * (c.z - p.y) - (c.x - p.x) * (b.z - p.y)) / area, w = ((c.x - p.x) * (a.z - p.y) - (a.x - p.x) * (c.z - p.y)) / area; if (u < -1e-4f || w < -1e-4f || u + w > 1.0001f) continue; const float y = u * a.y + w * b.y + (1 - u - w) * c.y; for (int q = first[size_t(j) * nx + i]; q < first[size_t(j) * nx + i + 1]; ++q) if (std::abs(spot[q].y - y) < .6f) over[q] = std::max(over[q], y); } }
      // Level of the cover carried a few steps into the stones that stand in it, then one entry per stone: how far does its highest point rise above that level?
      int on = 0; for (int n = 0; n < count; ++n) on += over[n] > -1e8f && spot[n].y > 11.5f; std::vector<float> level = over; for (int pass = 0; pass < 6; ++pass) { std::vector<float> was = level; for (int n = 0; n < count; ++n) if (was[n] < -1e8f && spot[n].y > 11.5f) { float m = -1e9f; for (int k = 0; k < 4; ++k) { const int i = spot[n].i + dx[k], j = spot[n].j + dz[k]; if (i < 0 || j < 0 || i >= nx || j >= nz) continue; for (int q = first[size_t(j) * nx + i]; q < first[size_t(j) * nx + i + 1]; ++q) if (was[q] > -1e8f && spot[n].y > was[q] - .05f && spot[n].y - was[q] < 3) m = std::max(m, was[q]); } level[n] = m; } }
      std::vector<uint8_t> bad(count); for (int n = 0; n < count; ++n) bad[n] = level[n] > -1e8f && spot[n].y > 11.5f && spot[n].y - level[n] > .03f; std::vector<int> r2(count); std::iota(r2.begin(), r2.end(), 0); const auto root2 = [&](int a) { while (r2[a] != a) a = r2[a] = r2[r2[a]]; return a; };
      for (int n = 0; n < count; ++n) if (bad[n]) for (int k = 0; k < 2; ++k) { const int i = spot[n].i + dx[k], j = spot[n].j + dz[k]; if (i < nx && j < nz) for (int q = first[size_t(j) * nx + i]; q < first[size_t(j) * nx + i + 1]; ++q) if (bad[q] && std::abs(spot[q].y - spot[n].y) < 1) r2[root2(n)] = root2(q); }
      struct Stone { int cells = 0; float peak = 0; int at = 0; }; std::map<int, Stone> stones; for (int n = 0; n < count; ++n) if (bad[n]) { auto& x = stones[root2(n)]; ++x.cells; if (spot[n].y - level[n] > x.peak) x.peak = spot[n].y - level[n], x.at = n; } int half = 0, high = 0; float area = 0; for (auto& [k, x] : stones) if (x.cells >= 4) { if (x.peak < step) { ++half; area += x.cells * g * g; if (std::getenv("WHY")) std::printf("    half way: %d cells, %.2f m, at x %.1f z %.1f y %.2f, free %.2f dead %d patch %d\n", x.cells, x.peak, lo.x + g * (spot[x.at].i + .5f), lo.y + g * (spot[x.at].j + .5f), spot[x.at].y, spot[x.at].free, int(dead[x.at]), spot[x.at].patch); } else ++high; }
      std::printf("  %s: covers %.0f m2 of the top, stones that stand out clearly %d, stones that end half way %d (%.1f m2)\n", what, on * g * g, high, half, area); };
  { std::vector<vec3> v; for (const auto& x : ground.v) v.push_back(x.position); pokes(v, ground.i, "soil of this test"); }
  for (int k = 5; k < argc; ++k) { std::ifstream f(argv[k], std::ios::binary); uint32_t head[3]; f.read(reinterpret_cast<char*>(head), 12); std::vector<Vertex> vx(head[1]); std::vector<uint32_t> ix(head[2]); f.read(reinterpret_cast<char*>(vx.data()), vx.size() * sizeof(Vertex)); f.read(reinterpret_cast<char*>(ix.data()), ix.size() * 4); std::vector<vec3> v; for (const auto& x : vx) v.push_back(x.position); pokes(v, ix, "grass of the old test"); }
  std::ofstream list(folder + "/one_" + name + ".json"); list << "["; bool comma = false; const char* mats[1] = {"soil"}; size_t total = 0;
  const auto save = [&](const Mesh& whole, const char* mat) { const size_t limit = 20000 * 3; for (size_t at = 0; at < whole.i.size(); at += limit) { Mesh m; std::unordered_map<uint32_t, uint32_t> map; for (size_t k = at; k < std::min(whole.i.size(), at + limit); ++k) { const auto [it, fresh] = map.try_emplace(whole.i[k], uint32_t(m.v.size())); if (fresh) m.v.push_back(whole.v[whole.i[k]]); m.i.push_back(it->second); } total += m.i.size() / 3;
      std::vector<uint8_t> bytes(12 + m.v.size() * sizeof(Vertex) + m.i.size() * 4); const uint32_t head[3] = {0x314d5643, uint32_t(m.v.size()), uint32_t(m.i.size())}; std::memcpy(bytes.data(), head, 12); std::memcpy(bytes.data() + 12, m.v.data(), m.v.size() * sizeof(Vertex)); std::memcpy(bytes.data() + 12 + m.v.size() * sizeof(Vertex), m.i.data(), m.i.size() * 4);
      uint64_t h = 1469598103934665603ull; for (auto x : bytes) h = (h ^ x) * 1099511628211ull; std::ofstream(folder + "/" + std::to_string(h) + ".cmesh", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), bytes.size()); vec3 a(1e9f), b(-1e9f); for (const auto& v : m.v) { a = glm::min(a, v.position); b = glm::max(b, v.position); }
      list << (comma ? "," : "") << "{\"mat\":\"test-" << mat << "\",\"revision\":\"" << h << "\",\"count\":" << m.i.size() << ",\"lo\":[" << a.x << "," << a.y << "," << a.z << "],\"hi\":[" << b.x << "," << b.y << "," << b.z << "]}"; comma = true; } };
  save(ground, mats[0]); list << "]";
  std::printf("  places on low stones that became ground %d, on high ones left as rock %d\n", lowStones, highStones);
  std::printf("%s: upright lines %d, solid tops %d, patches kept %d of %zu, soil triangles %zu -> %zu\n  lines %.0f ms, soil %.0f ms, mesh %.0f ms\n", name.c_str(), nx * nz, count, kept, patch.size(), rawSoil, ground.i.size() / 3, lineMs, soilMs, plantMs);
}
