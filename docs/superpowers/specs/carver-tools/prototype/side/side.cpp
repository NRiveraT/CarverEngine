// Throwaway test, not engine code. Can the steep sides of a landmass wear a layer of real rock pieces that follow
// the rock's own beds and joints, never float, stay put when the land changes, and need no hand-made meshes?
// side.exe drawn.carver.json base.carver.json landId preset outFolder [seed]
// "drawn" is the land as drawn, "base" the same land with its walls set back: that is what lies behind the pieces.
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <carver/Terrain.h>
#include <FastNoiseLite.h>
#include <engine/scene/MeshData.h>
#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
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
  const int threads = std::min(8, std::max(1, int(std::thread::hardware_concurrency()) / 2));
  std::vector<std::thread> pool; std::atomic<int> next{0};
  for (int t = 0; t < threads; ++t) pool.emplace_back([&] { for (int i; (i = next.fetch_add(16)) < n;) for (int k = i; k < std::min(n, i + 16); ++k) f(k); });
  for (auto& t : pool) t.join();
}
static uint32_t Mix(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
static uint32_t Key(uint32_t seed, int a, int b, int c) { return Mix(seed ^ Mix(uint32_t(a) * 73856093u ^ Mix(uint32_t(b) * 19349663u ^ Mix(uint32_t(c) * 83492791u + 17u)))); }
static float Unit(uint32_t key, int k) { return float(Mix(key ^ Mix(uint32_t(k) * 2654435761u + 5u)) >> 8) * (1.f / 16777216.f); }

struct Plane { vec3 n; float d; };                       // inside where dot(n, p) <= d
struct Face { std::vector<vec3> p; int plane; };
struct Piece { std::vector<Plane> planes; int mains = 0; std::vector<Face> faces; vec3 c{}, lo{}, hi{}; int pass = 0; uint32_t key = 0; bool held = false; };

// Cut a closed convex solid by one plane and close it again.
static bool Clip(std::vector<Face>& faces, const Plane& pl, int id) {
  const float eps = 1e-5f; bool touched = false; std::vector<vec3> cap; std::vector<Face> out; out.reserve(faces.size() + 1);
  for (const auto& f : faces) {
    Face g; g.plane = f.plane; const size_t n = f.p.size();
    for (size_t i = 0; i < n; ++i) {
      const vec3 a = f.p[i], b = f.p[(i + 1) % n]; const float da = glm::dot(pl.n, a) - pl.d, db = glm::dot(pl.n, b) - pl.d;
      if (da > eps) touched = true; else g.p.push_back(a);
      if ((da < -eps && db > eps) || (da > eps && db < -eps)) { const vec3 m = a + (b - a) * (da / (da - db)); g.p.push_back(m); cap.push_back(m); }
      else if (std::abs(da) <= eps) cap.push_back(a);
    }
    if (g.p.size() > 2) out.push_back(std::move(g));
  }
  if (!touched) return true;
  std::vector<vec3> ring; for (const auto& p : cap) { bool same = false; for (const auto& q : ring) same |= glm::distance(p, q) < 1e-4f; if (!same) ring.push_back(p); }
  if (ring.size() > 2) {
    vec3 mid(0); for (const auto& p : ring) mid += p; mid /= float(ring.size());
    const vec3 t = glm::normalize(glm::cross(std::abs(pl.n.y) > .9f ? vec3(1, 0, 0) : vec3(0, 1, 0), pl.n)), b = glm::cross(pl.n, t);
    std::sort(ring.begin(), ring.end(), [&](const vec3& p, const vec3& q) { return std::atan2(glm::dot(p - mid, b), glm::dot(p - mid, t)) < std::atan2(glm::dot(q - mid, b), glm::dot(q - mid, t)); });
    out.push_back({ring, id});
  }
  faces = std::move(out); return faces.size() > 3;
}
static std::vector<Face> Box(float h) {
  const vec3 v[8] = {{-h, -h, -h}, {h, -h, -h}, {h, h, -h}, {-h, h, -h}, {-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}};
  const int q[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {3, 7, 6, 2}, {0, 4, 7, 3}, {1, 2, 6, 5}};
  std::vector<Face> f; for (const auto& s : q) f.push_back({{v[s[0]], v[s[1]], v[s[2]], v[s[3]]}, -1}); return f;
}
static float Support(const std::vector<Face>& f, vec3 n) { float m = -1e9f; for (const auto& a : f) for (const auto& p : a.p) m = std::max(m, glm::dot(n, p)); return m; }
// Break the corners a little: one narrow face along every sharp edge.
static void Bevel(Piece& s, float width) {
  s.mains = int(s.planes.size()); std::vector<Plane> extra;
  for (size_t i = 0; i < s.faces.size(); ++i) for (size_t j = i + 1; j < s.faces.size(); ++j) {
    vec3 shared[2]; int n = 0;
    for (const auto& a : s.faces[i].p) for (const auto& b : s.faces[j].p) if (n < 2 && glm::distance(a, b) < 2e-4f && (!n || glm::distance(shared[0], a) > 2e-4f)) shared[n++] = a;
    if (n < 2 || s.faces[i].plane < 0 || s.faces[j].plane < 0) continue;
    const vec3 a = s.planes[s.faces[i].plane].n, b = s.planes[s.faces[j].plane].n; if (glm::dot(a, b) > .94f) continue;
    const vec3 m = glm::normalize(a + b); const float wear = .55f + 1.1f * Unit(s.key, 300 + int(i * 37 + j));
    extra.push_back({m, glm::dot(m, shared[0]) - width * wear * std::sqrt(std::max(0.f, .5f - .5f * glm::dot(a, b)))});
  }
  for (const auto& e : extra) { s.planes.push_back(e); if (!Clip(s.faces, e, int(s.planes.size()) - 1)) return; }
}

struct Pass {
  const char* name; float bed, bedVary; vec2 size; float jitter; bool through;   // layer thickness, piece size, joints that run through every layer
  float out, in, share, clump, clumpSize, layer;                                 // how far pieces stand out or step back, how many, in groups, by whole layers
  int cuts; float chisel; int facets; float bevel; float dip, dipDir, turn;      // broken corners, broken faces, edges, tilt of the layers, turn of the outer face
};
struct Rubble { float cell, reach, small, big, share; };
struct Crystals { float cell = 0, small = 0, big = 0, share = 0; };
struct Style { std::vector<Pass> passes; Rubble foot{0, 0, 0, 0, 0}, field{0, 0, 0, 0, 0}; Crystals crystals; };
static Style Get(const std::string& n) {
  Style s;
  //              layer      size         jitter  through  out   in   share clump size layer cuts chisel facets bevel dip dir turn
  if (n == "blocks") {
    s.passes = {{"giant", 4.6f, .9f, {6.2f, 5.2f}, .85f, false, 1.05f, .45f, .42f, .7f, 11, .25f, 6, .12f, 3, .09f, 11, 12, .30f},
                {"big", 2.2f, .95f, {3.0f, 2.8f}, .9f, false, .70f, .80f, .55f, .6f, 7, .45f, 5, .13f, 2, .07f, 11, 12, .36f},
                {"middle", 1.0f, .95f, {1.6f, 1.5f}, .9f, false, .35f, .80f, .78f, .5f, 4, .40f, 4, .15f, 1, .045f, 11, 12, .42f},
                {"small", .48f, .9f, {.80f, .80f}, .9f, false, .10f, .80f, .80f, .5f, 2.5f, .25f, 2, .16f, 1, 0, 11, 12, .45f}};
    s.foot = {.70f, 4.4f, .20f, 1.7f, .75f};
  } else if (n == "slabs") {
    s.passes = {{"big", .80f, .95f, {4.2f, 3.0f}, .85f, false, .95f, .75f, .72f, .5f, 8, .70f, 4, .07f, 1, .04f, 8, 20, .22f},
                {"middle", .30f, .9f, {1.9f, 1.4f}, .9f, false, .50f, .80f, .9f, .5f, 4, .7f, 3, .10f, 0, 0, 8, 20, .3f}};
    s.foot = {.65f, 3.6f, .16f, 1.0f, .7f};
  } else if (n == "columns") {
    s.passes = {{"columns", 4.8f, .9f, {.95f, .95f}, .45f, true, .95f, .75f, 1, .65f, 3.4f, 0, 1, .05f, 0, .05f, 4, 10, .06f}};
    s.foot = {.70f, 3.6f, .22f, .9f, .75f};
  } else if (n == "boulders") { s.field = {1.15f, 0, .35f, 2.6f, .62f}; }
  else if (n == "crystals") { s.crystals = {3.6f, 1.3f, 5.2f, .34f}; }
  return s;
}

int main(int argc, char** argv) {
  if (argc < 6) return 2;
  Layout drawn, base; std::string error;
  if (!LoadLayout(argv[1], drawn, &error) || !LoadLayout(argv[2], base, &error)) { std::printf("%s\n", error.c_str()); return 1; }
  const int land = std::atoi(argv[3]); const std::string preset = argv[4], folder = argv[5]; const uint32_t seed = argc > 6 ? uint32_t(std::atoi(argv[6])) : 7u;
  const Style style = Get(preset); if (style.passes.empty() && !style.field.cell && !style.crystals.cell) { std::printf("no such preset\n"); return 1; }
  const CaveSdf sdf(drawn), behind(base); const auto* form = sdf.Land()->Find(land); if (!form) { std::printf("no such land\n"); return 1; }
  FastNoiseLite noise; noise.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2); noise.SetFrequency(1); noise.SetSeed(int(seed));
  const auto wall = [&](vec3 p) { return sdf.Eval(p); };                                        // > 0 inside
  const auto lean = [&](vec3 p) { const float e = .2f; const vec3 g(wall(p + vec3(e, 0, 0)) - wall(p - vec3(e, 0, 0)), wall(p + vec3(0, e, 0)) - wall(p - vec3(0, e, 0)), wall(p + vec3(0, 0, e)) - wall(p - vec3(0, 0, e))); const float l = glm::length(g); return l > 1e-6f ? -g / l : vec3(0, 1, 0); };
  const vec3 lo = form->bounds.min - 2.f, hi = form->bounds.max + 2.f; const bool joint = std::getenv("ONE") != nullptr; const float highest = [&] { float m = -1e9f; for (float x = lo.x; x < hi.x; x += 1) for (float z = lo.z; z < hi.z; z += 1) m = std::max(m, form->Top({x, z})); return m; }();

  std::vector<Piece> pieces; const float cellSize = 1.5f; std::unordered_map<uint64_t, std::vector<int>> grid;
  const auto keyOf = [](glm::ivec3 c) { return (uint64_t(uint32_t(c.x + (1 << 20))) << 42) ^ (uint64_t(uint32_t(c.y + (1 << 20))) << 21) ^ uint32_t(c.z + (1 << 20)); };
  const auto within = [](const Piece& s, vec3 p) { float m = 1e9f; p -= s.c; for (const auto& f : s.planes) m = std::min(m, f.d - glm::dot(f.n, p)); return m; };
  const auto holder = [&](vec3 p, int self) { const auto it = grid.find(keyOf(glm::ivec3(glm::floor(p / cellSize)))); if (it == grid.end()) return -1; for (int i : it->second) if (i != self && within(pieces[i], p) > 0) return i; return -1; };
  const auto stands = [&](vec3 p) { float m = -1e9f; const auto it = grid.find(keyOf(glm::ivec3(glm::floor(p / cellSize)))); if (it != grid.end()) for (int i : it->second) m = std::max(m, within(pieces[i], p)); return m; };
  const auto insert = [&](std::vector<Piece>&& fresh) {
    for (auto& s : fresh) if (s.faces.size() > 3) {
      const int id = int(pieces.size()); pieces.push_back(std::move(s)); const auto& q = pieces.back(); const glm::ivec3 a(glm::floor(q.lo / cellSize)), b(glm::floor(q.hi / cellSize));
      for (int z = a.z; z <= b.z; ++z) for (int y = a.y; y <= b.y; ++y) for (int x = a.x; x <= b.x; ++x) grid[keyOf({x, y, z})].push_back(id);
    }
  };
  const auto box = [](Piece& s) { s.lo = vec3(1e9f); s.hi = vec3(-1e9f); for (const auto& f : s.faces) for (const auto& p : f.p) { s.lo = glm::min(s.lo, p + s.c); s.hi = glm::max(s.hi, p + s.c); } };

  const auto start = Clock::now(); std::vector<size_t> made; int number = 0; size_t asked = 0;
  for (const auto& pass : style.passes) {
    // The bedding frame: layers lie across "up", joints run along it.
    const float dip = glm::radians(pass.dip), dir = glm::radians(pass.dipDir);
    const vec3 up = glm::normalize(vec3(std::sin(dip) * std::cos(dir), std::cos(dip), std::sin(dip) * std::sin(dir))), e1 = glm::normalize(glm::cross(vec3(0, 0, 1), up)), e2 = glm::cross(up, e1);
    const uint32_t own = Mix(seed * 977u + uint32_t(number) * 31u); vec3 a(1e9f), b(-1e9f);
    for (int k = 0; k < 8; ++k) { const vec3 p(k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z), q(glm::dot(p, e1), glm::dot(p, e2), glm::dot(p, up)); a = glm::min(a, q); b = glm::max(b, q); }
    const glm::ivec3 from(int(std::floor(a.x / pass.size.x)) - 1, int(std::floor(a.y / pass.size.y)) - 1, int(std::floor(a.z / pass.bed)) - 1), to(int(b.x / pass.size.x) + 2, int(b.y / pass.size.y) + 2, int(b.z / pass.bed) + 2), dims = to - from;
    const auto level = [&](int k, int i, int j) { const uint32_t h = pass.through ? Key(own, i, j, 9001) : own; return pass.bed * (float(k) + (pass.through ? Unit(h, 1) : 0) + pass.bedVary * (Unit(Key(h, k, 77, 5), 2) - .5f)); };
    const auto site = [&](int i, int j, int k) { const uint32_t h = Key(own, i, j, pass.through ? 0 : k); const vec2 shift = pass.through ? vec2(0) : vec2(Unit(Key(own, k, 3, 3), 8), Unit(Key(own, k, 3, 3), 9)); return (vec2(i, j) + shift + .5f + pass.jitter * (vec2(Unit(h, 3), Unit(h, 4)) - .5f)) * pass.size; };
    const int count = dims.x * dims.y * dims.z; asked += size_t(count); std::vector<Piece> fresh(count);
    Parallel(count, [&](int n) {
      const int i = from.x + n % dims.x, j = from.y + (n / dims.x) % dims.y, k = from.z + n / (dims.x * dims.y);
      const float w0 = level(k, i, j), w1 = level(k + 1, i, j); if (w1 - w0 < pass.bed * .12f) return;
      const vec2 s = site(i, j, k); const vec3 c = e1 * s.x + e2 * s.y + up * (.5f * (w0 + w1));
      if (glm::any(glm::lessThan(c, lo - pass.size.x)) || glm::any(glm::greaterThan(c, hi + pass.size.x))) return;
      const uint32_t h = Key(own, i, j, k); const float half = .25f * (pass.size.x + pass.size.y);
      // Each piece ends at its own distance from the drawn wall: whole layers together, neighbours in groups, and each one a little by itself.
      const float inside = wall(c); if (inside > half * 1.7f + pass.in || inside < -half * 1.7f - pass.out) return;
      const float group = .5f + .5f * glm::clamp(1.6f * noise.GetNoise(c.x / pass.clumpSize, c.y / pass.clumpSize * (pass.through ? .15f : 1.f), c.z / pass.clumpSize + 40.f * number), -1.f, 1.f), bed = Unit(Key(own, k, 41, 2), 6), mine = Unit(h, 7);
      if (pass.share < 1 && glm::mix(Unit(h, 8), 1.f - group, pass.clump) > pass.share) return;                              // left open for the next size
      const float f = glm::mix(-pass.in, pass.out, glm::clamp(glm::mix(glm::mix(mine, group, .35f), bed, pass.layer), 0.f, 1.f));
      if (c.z < -13) return;                                                                                                // the test pictures show one side
      const vec3 out = lean(c); if (out.y > .80f || out.y < -.95f) return;                                                  // steep sides only
      if (number && stands(c + out * std::min(0.f, inside + f - .1f)) > .05f && stands(c) > .05f) return;                     // a larger piece is already there
      Piece q; q.c = c; q.key = h; q.pass = number; q.faces = Box(12.f);
      const auto cut = [&](vec3 nn, float d) { q.planes.push_back({nn, d}); return Clip(q.faces, q.planes.back(), int(q.planes.size()) - 1); };
      const auto tilt = [&](int kk) { return pass.through ? vec3(0) : (e1 * (Unit(Key(own, kk, i, j), 21) - .5f) + e2 * (Unit(Key(own, kk, i, j), 22) - .5f)) * .10f; };
      if (!cut(glm::normalize(up + tilt(k + 1)), .5f * (w1 - w0)) || !cut(-glm::normalize(up + tilt(k)), .5f * (w1 - w0))) { q.faces.clear(); return; }
      for (int dj = -2; dj <= 2; ++dj) for (int di = -2; di <= 2; ++di) if (di || dj) {
        const vec2 t = site(i + di, j + dj, k), d = t - s; const float l = glm::length(d); if (l < 1e-4f) continue;
        const bool first = di > 0 || (di == 0 && dj > 0); const uint32_t pair = first ? Key(own ^ 0x51u, i * 5 + di, j * 5 + dj, k) : Key(own ^ 0x51u, (i + di) * 5 - di, (j + dj) * 5 - dj, k);
        const float slope = pass.through ? 0 : (Unit(pair, 1) - .5f) * .22f * (first ? 1.f : -1.f); const vec3 nn = glm::normalize(e1 * d.x / l + e2 * d.y / l + up * slope);
        if (!cut(nn, glm::dot(nn, e1 * d.x * .5f + e2 * d.y * .5f))) { q.faces.clear(); return; }
      }
      const vec3 front = glm::normalize(out * vec3(1, .6f, 1) + (vec3(Unit(h, 13), Unit(h, 14), Unit(h, 15)) - .5f) * pass.turn);
      if (!cut(front, inside + f)) { q.faces.clear(); return; }
      const float rim = form->Top({c.x, c.z}) + (number > 0 && Unit(h, 11) < .22f ? .55f * Unit(h, 12) * std::min(1.f, half) : -.22f * Unit(h, 12) - .02f);    // never a wall above the plateau, only a few heads
      if (!joint && rim - c.y < half * 3 && !cut(vec3(0, 1, 0), rim - c.y)) { q.faces.clear(); return; }
      const float size = std::min(2 * half, w1 - w0) * .5f + half * .5f;
      for (int m = 0; m < pass.facets; ++m) {  // the outer face breaks into a few slightly turned ones
        const vec3 r = glm::normalize(out * vec3(1, .35f, 1) + (vec3(Unit(h, 30 + m * 3), Unit(h, 31 + m * 3), Unit(h, 32 + m * 3)) - .5f) * .75f);
        if (!cut(r, Support(q.faces, r) - size * (.05f + .13f * Unit(h, 60 + m)))) { q.faces.clear(); return; }
      }
      for (int m = 0; m < pass.cuts; ++m) {    // broken corners
        const vec3 r = glm::normalize(out * .9f + (vec3(Unit(h, 90 + m * 3), Unit(h, 91 + m * 3), Unit(h, 92 + m * 3)) - .5f) * 2.3f);
        if (!cut(r, Support(q.faces, r) - size * pass.chisel * 2.f * std::pow(Unit(h, 120 + m), 1.4f))) { q.faces.clear(); return; }
      }
      if (joint) {
        // Judged on the finished piece, not on the middle of its cell: a stone with its foot in the ground may stand clearly out, every other one ends below the lowest ground around it.
        box(q); const float size2 = std::min(q.hi.x - q.lo.x, q.hi.z - q.lo.z); float ground = 1e9f, foot = 0; int feet = 0;
        if (q.hi.y > highest - 2.5f) {
          for (const auto& face : q.faces) for (const auto& p : face.p) { ground = std::min(ground, form->Top({p.x + c.x, p.z + c.z})); if (q.planes[std::max(0, face.plane)].n.y < -.5f) { foot += p.y + c.y; ++feet; } }
          const bool head = number > 0 && size2 > .5f && feet && foot / feet < ground - .30f && Unit(h, 11) < .22f; const float end = ground + (head ? .42f + .30f * Unit(h, 12) : -.05f - .16f * Unit(h, 12));
          if (q.hi.y > end && !cut(vec3(0, 1, 0), end - c.y)) { q.faces.clear(); return; }
        }
      }
      if (pass.bevel > 0) Bevel(q, pass.bevel); else q.mains = int(q.planes.size()); if (q.faces.size() < 4) { q.faces.clear(); return; }
      box(q); fresh[n] = std::move(q);
    });
    const size_t before = pieces.size(); insert(std::move(fresh)); made.push_back(pieces.size() - before); ++number;
  }
  // Fallen pieces at the foot: big ones near the wall, small ones further out, lying on the ground.
  if (style.foot.cell > 0 || style.field.cell > 0) {
    const bool field = style.field.cell > 0; const auto& r = field ? style.field : style.foot; const glm::ivec2 from(glm::floor((vec2(lo.x, lo.z) - r.reach) / r.cell)), dims = glm::ivec2(glm::ceil((vec2(hi.x, hi.z) + r.reach) / r.cell)) - from; std::vector<Piece> fresh(size_t(dims.x) * dims.y); const uint32_t own = Mix(seed * 977u + 555u);
    Parallel(int(fresh.size()), [&](int n) {
      const int i = from.x + n % dims.x, j = from.y + n / dims.x; const uint32_t h = Key(own, i, j, 1); const vec2 q2 = (vec2(i, j) + vec2(Unit(h, 1), Unit(h, 2))) * r.cell;
      if (q2.y < -13 && !field) return; float ground = field ? hi.y : 1.2f; if (wall({q2.x, ground, q2.y}) > 0) return; while (ground > -3 && wall({q2.x, ground, q2.y}) < 0) ground -= .1f; if (ground < -2.9f) return;
      const vec3 g(q2.x, ground + .05f, q2.y); const float flat = lean(g + vec3(0, .02f, 0)).y; if (flat < (field ? .42f : .7f)) return;
      float away = 0; if (field) away = glm::clamp(.5f - .9f * noise.GetNoise(q2.x / 9, q2.y / 9) - (flat < .97f ? .22f : -.22f), 0.f, 1.f); else { const vec3 o = lean(g + vec3(0, 1.0f, 0)); (void)o; float best = r.reach; for (int s = 0; s < 16; ++s) { const float an = 6.2831853f * s / 16; for (float d = .2f; d < best; d += .2f) if (wall({q2.x + std::cos(an) * d, ground + .9f, q2.y + std::sin(an) * d}) > 0) { best = d; break; } } away = best / r.reach; }
      if (away >= 1 || Unit(h, 3) > r.share * std::pow(1 - away, 1.3f)) return;
      const float size = glm::mix(r.small, r.big, std::pow(Unit(h, 4), 3.0f)) * glm::mix(1.15f, .5f, away); Piece q; q.key = h; q.pass = number; q.faces = Box(size * 2);
      const float turn = 6.2831853f * Unit(h, 5); const vec3 ax(std::cos(turn), 0, std::sin(turn)), az(-ax.z, 0, ax.x), dims3 = vec3(1.f, .55f + .3f * Unit(h, 6), .6f + .35f * Unit(h, 7)) * size * .5f;
      const auto cut = [&](vec3 nn, float d) { q.planes.push_back({nn, d}); return Clip(q.faces, q.planes.back(), int(q.planes.size()) - 1); };
      const vec3 tip = glm::normalize(vec3(Unit(h, 8) - .5f, 2.2f, Unit(h, 9) - .5f)), bx = glm::normalize(ax - tip * glm::dot(ax, tip)), bz = glm::normalize(az - tip * glm::dot(az, tip) - bx * glm::dot(az, bx));
      for (int m = 0; m < 6; ++m) { const vec3 nn = glm::normalize((m < 2 ? bx : m < 4 ? tip : bz) * (m & 1 ? -1.f : 1.f) + (vec3(Unit(h, 200 + m), Unit(h, 210 + m), Unit(h, 220 + m)) - .5f) * .35f); if (!cut(nn, m < 2 ? dims3.x : m < 4 ? dims3.y : dims3.z)) { q.faces.clear(); return; } }
      for (int m = 0; m < 13; ++m) { const vec3 nn = glm::normalize(vec3(Unit(h, 230 + m), Unit(h, 250 + m) + .15f, Unit(h, 270 + m)) - .5f); if (!cut(nn, Support(q.faces, nn) - size * (.04f + .15f * Unit(h, 290 + m)))) { q.faces.clear(); return; } }
      q.c = g + vec3(0, dims3.y * (field ? .22f : .42f), 0); if (size > .5f) Bevel(q, size * .05f); else q.mains = int(q.planes.size()); if (q.faces.size() < 4) { q.faces.clear(); return; } box(q); fresh[n] = std::move(q);
    });
    const size_t before = pieces.size(); insert(std::move(fresh)); made.push_back(pieces.size() - before);
  }
  if (style.crystals.cell > 0) {  // six-sided, pointed, several from one root, growing out of whatever surface is there
    const auto& r = style.crystals; const int most = 12; const glm::ivec3 from(glm::floor(lo / r.cell)), dims = glm::ivec3(glm::ceil(hi / r.cell)) - from; std::vector<Piece> fresh(size_t(dims.x) * dims.y * dims.z * most); const uint32_t own = Mix(seed * 977u + 771u);
    Parallel(dims.x * dims.y * dims.z, [&](int n) {
      const glm::ivec3 at = from + glm::ivec3(n % dims.x, (n / dims.x) % dims.y, n / (dims.x * dims.y)); const uint32_t h = Key(own, at.x, at.y, at.z); vec3 p = (vec3(at) + .2f + .6f * vec3(Unit(h, 1), Unit(h, 2), Unit(h, 3))) * r.cell; if (p.z < -13) return;
      const float d = wall(p); if (std::abs(d) > r.cell) return; const vec3 out = lean(p); p += out * d; if (glm::any(glm::greaterThan(glm::abs(p - (vec3(at) + .5f) * r.cell), vec3(r.cell * .5f)))) return;
      if (out.y > .85f || out.y < -.95f || p.y < .4f || Unit(h, 4) > r.share) return;
      const vec3 u = glm::normalize(glm::cross(out, std::abs(out.y) > .9f ? vec3(1, 0, 0) : vec3(0, 1, 0))), v = glm::cross(out, u); const int count = 7 + int(Unit(h, 5) * (most - 7)); const float tall = glm::mix(r.small, r.big, std::pow(Unit(h, 6), 1.5f));
      for (int m = 0; m < count; ++m) {
        const uint32_t hh = Mix(h + 101u * uint32_t(m)); const float t = float(m) / count, an = 2.399963f * m + 6.28f * Unit(h, 7), fan = .06f + .62f * t * (.6f + .8f * Unit(hh, 1)); const vec3 ray = u * std::cos(an) + v * std::sin(an), axis = glm::normalize(out + ray * fan + vec3(0, .25f, 0));
        const float length = tall * (1 - .62f * t) * glm::mix(.55f, 1.f, Unit(hh, 2)), wide = length * glm::mix(.055f, .095f, Unit(hh, 3)) + .05f, turn = 6.28f * Unit(hh, 4); const vec3 x = glm::normalize(glm::cross(axis, std::abs(axis.y) > .9f ? vec3(1, 0, 0) : vec3(0, 1, 0))), y = glm::cross(axis, x);
        Piece q; q.key = hh; q.pass = number; q.c = p + ray * (tall * .16f * std::sqrt(t)); q.faces = Box(length * 1.5f); const auto cut = [&](vec3 nn, float dd) { q.planes.push_back({nn, dd}); return Clip(q.faces, q.planes.back(), int(q.planes.size()) - 1); };
        bool ok = cut(-axis, .35f); for (int k = 0; ok && k < 6; ++k) { const float a6 = turn + 1.0471976f * k; const vec3 side = x * std::cos(a6) + y * std::sin(a6), tip = glm::normalize(side + axis * .62f); ok = cut(side, wide * glm::mix(.8f, 1.15f, Unit(hh, 20 + k))) && cut(tip, glm::dot(tip, axis * length * glm::mix(.86f, 1.f, Unit(hh, 30 + k)))); }
        if (!ok) continue; Bevel(q, wide * .10f); if (q.faces.size() < 4) continue; box(q); fresh[size_t(n) * most + m] = std::move(q);
      }
    });
    const size_t before = pieces.size(); insert(std::move(fresh)); made.push_back(pieces.size() - before);
  }
  const double pieceMs = Ms(start);

  // What touches the wall holds, what touches a held piece holds. The rest would float and goes.
  auto t0 = Clock::now(); std::vector<std::vector<int>> touch(pieces.size()); std::vector<int> queue; std::vector<uint8_t> anchored(pieces.size());
  Parallel(int(pieces.size()), [&](int i) { const auto& s = pieces[i]; for (const auto& f : s.faces) { vec3 m(0); for (const auto& p : f.p) m += p; m = m / float(f.p.size()) + s.c + s.planes[std::max(0, f.plane)].n * .02f; if (behind.Eval(m) > 0) { anchored[i] = 1; } if (const int o = holder(m, i); o >= 0) touch[i].push_back(o); } if (behind.Eval(s.c) > 0) anchored[i] = 1; });
  std::vector<std::vector<int>> back(pieces.size()); for (size_t i = 0; i < pieces.size(); ++i) for (int o : touch[i]) back[o].push_back(int(i));
  for (size_t i = 0; i < pieces.size(); ++i) if (anchored[i]) { pieces[i].held = true; queue.push_back(int(i)); }
  while (!queue.empty()) { const int i = queue.back(); queue.pop_back(); for (const auto* list : {&touch[i], &back[i]}) for (int o : *list) if (!pieces[o].held) { pieces[o].held = true; queue.push_back(o); } }
  size_t loose = 0; for (const auto& s : pieces) loose += !s.held;

  // Only the sides that can be seen become triangles.
  std::vector<std::vector<Vertex>> parts(pieces.size());
  Parallel(int(pieces.size()), [&](int i) {
    const auto& s = pieces[i]; if (!s.held) return;
    for (const auto& f : s.faces) {
      if (f.plane < 0) continue; const vec3 n = s.planes[f.plane].n; vec3 mid(0); for (const auto& p : f.p) mid += p; mid /= float(f.p.size());
      const auto covered = [&](vec3 p) { const vec3 w = p + s.c + n * .012f; if (behind.Eval(w) > .01f) return true; return holder(w, i) >= 0; };
      bool hidden = covered(mid); for (size_t k = 0; hidden && k < f.p.size(); ++k) hidden = covered(glm::mix(f.p[k], mid, .06f)) && covered(glm::mix(.5f * (f.p[k] + f.p[(k + 1) % f.p.size()]), mid, .06f));
      if (hidden) continue;
      std::vector<Vertex> ring; for (const auto& p : f.p) {
        vec3 nn = n; if (f.plane >= s.mains) { vec3 sum(0); for (int m = 0; m < s.mains; ++m) if (std::abs(glm::dot(s.planes[m].n, p) - s.planes[m].d) < 6e-4f) sum += s.planes[m].n; if (glm::length(sum) > .1f) nn = glm::normalize(sum); }
        ring.push_back({p + s.c, nn, glm::packHalf2x16(vec2(0))});
      }
      for (size_t k = 2; k < ring.size(); ++k) if (glm::length(glm::cross(ring[k - 1].position - ring[0].position, ring[k].position - ring[0].position)) > 1e-7f) { parts[i].push_back(ring[0]); parts[i].push_back(ring[k - 1]); parts[i].push_back(ring[k]); }
    }
  });
  { std::ofstream f(folder + "/solids_" + preset + ".bin", std::ios::binary); for (const auto& p : pieces) if (p.held) { const uint32_t n = uint32_t(p.planes.size()), kind = p.pass < int(style.passes.size()) ? 0u : 1u; f.write(reinterpret_cast<const char*>(&n), 4); f.write(reinterpret_cast<const char*>(&kind), 4); f.write(reinterpret_cast<const char*>(&p.c), 12); f.write(reinterpret_cast<const char*>(&p.lo), 12); f.write(reinterpret_cast<const char*>(&p.hi), 12); f.write(reinterpret_cast<const char*>(p.planes.data()), n * sizeof(Plane)); } }
  { std::ofstream f(folder + "/pieces_" + preset + ".bin", std::ios::binary); std::ofstream t(folder + "/pieces_" + preset + ".txt");
    for (size_t i = 0; i < pieces.size(); ++i) if (const auto& p = pieces[i]; p.held) { const uint32_t n = uint32_t(p.planes.size()); f.write(reinterpret_cast<const char*>(&n), 4); f.write(reinterpret_cast<const char*>(&p.c), 12); f.write(reinterpret_cast<const char*>(&p.lo), 12); f.write(reinterpret_cast<const char*>(&p.hi), 12); f.write(reinterpret_cast<const char*>(p.planes.data()), n * sizeof(Plane));
      uint64_t g = 1469598103934665603ull; for (const auto& v : parts[i]) for (float x : {v.position.x, v.position.y, v.position.z}) g = (g ^ uint64_t(int64_t(std::lround(x * 512)))) * 1099511628211ull; if (!parts[i].empty()) t << p.pass << ' ' << p.key << ' ' << p.c.x << ' ' << p.c.y << ' ' << p.c.z << ' ' << g << '\n'; } }
  // One mesh per 16 m of the world, like the rock itself.
  struct Part { std::vector<Vertex> verts; std::vector<uint32_t> index; }; std::map<std::array<int, 3>, Part> tiles; size_t seen = 0, triangles = 0, vertices = 0, passTris[8] = {}; std::map<std::array<int, 6>, uint32_t> same;
  for (size_t i = 0; i < parts.size(); ++i) { const auto& p = parts[i]; if (p.empty()) continue; ++seen; passTris[pieces[i].pass] += p.size() / 3; const glm::ivec3 t(glm::floor(pieces[i].c / 16.f)); auto& tile = tiles[{t.x, t.y, t.z}]; same.clear();
    for (const auto& v : p) { const std::array<int, 6> k{int(std::lround(v.position.x * 4096)), int(std::lround(v.position.y * 4096)), int(std::lround(v.position.z * 4096)), int(std::lround(v.normal.x * 100)), int(std::lround(v.normal.y * 100)), int(std::lround(v.normal.z * 100))}; const auto [it, fresh] = same.try_emplace(k, uint32_t(tile.verts.size())); if (fresh) tile.verts.push_back(v); tile.index.push_back(it->second); } }
  const double meshMs = Ms(t0); std::ofstream list(folder + "/side_" + preset + ".json"); list << "["; bool first = true;
  for (const auto& [t, tile] : tiles) {
    const auto& verts = tile.verts; const auto& index = tile.index; triangles += index.size() / 3; vertices += verts.size();
    std::vector<uint8_t> bytes(12 + verts.size() * sizeof(Vertex) + index.size() * 4); const uint32_t head[3] = {0x314d5643, uint32_t(verts.size()), uint32_t(index.size())};
    std::memcpy(bytes.data(), head, 12); std::memcpy(bytes.data() + 12, verts.data(), verts.size() * sizeof(Vertex)); std::memcpy(bytes.data() + 12 + verts.size() * sizeof(Vertex), index.data(), index.size() * 4);
    uint64_t h = 1469598103934665603ull; for (auto x : bytes) h = (h ^ x) * 1099511628211ull;
    std::ofstream(folder + "/" + std::to_string(h) + ".cmesh", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    vec3 a(1e9f), b(-1e9f); for (const auto& v : verts) { a = glm::min(a, v.position); b = glm::max(b, v.position); }
    list << (first ? "" : ",") << "{\"revision\":\"" << h << "\",\"count\":" << index.size() << ",\"lo\":[" << a.x << "," << a.y << "," << a.z << "],\"hi\":[" << b.x << "," << b.y << "," << b.z << "]}"; first = false;
  }
  list << "]";
  std::printf("%s: places asked %zu, pieces", preset.c_str(), asked); for (size_t m : made) std::printf(" %zu", m);
  std::printf(" = %zu, seen %zu, loose removed %zu\n  triangles %zu, vertices %zu\n  pieces %.0f ms, mesh %.0f ms\n", pieces.size(), seen, loose, triangles, vertices, pieceMs, meshMs); std::printf("  parts %zu, triangles per pass", tiles.size()); for (int p = 0; p < number + 1; ++p) std::printf(" %zu", passTris[p]); std::printf("\n");
}
