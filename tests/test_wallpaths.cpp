#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/Profile.h>
#include <carver/Sdf.h>
#include <engine/gpu/Frustum.h>

#include <meshoptimizer.h>

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdio>
#include <random>
#include <unordered_map>

using namespace cave;
using namespace cave::carver;

namespace {

// One circle chamber (r = 8, height 8) with three very different walls:
// an overhang, a wall leaning in, and a bulge.
Layout WallPathLayout()
{
  Layout l;
  Chamber c;
  c.id = l.NewId();
  WallPath overhang;
  overhang.id = l.NewId();
  overhang.s = 0.0f;
  overhang.profile = {{0.0f, 0.0f}, {1.5f, -1.5f}, {3.0f, -0.5f}, {4.0f, 0.0f}};
  WallPath lean;
  lean.id = l.NewId();
  lean.s = 0.33f;
  lean.profile = {{0.0f, 0.0f}, {3.0f, 1.5f}};
  WallPath bulge;
  bulge.id = l.NewId();
  bulge.s = 0.66f;
  bulge.profile = {{0.0f, 0.0f}, {2.0f, -1.0f}, {4.0f, 0.0f}};
  bulge.height = 9.5f;  // local ceiling
  c.wallPaths = {overhang, lean, bulge};
  l.chambers.push_back(c);
  return l;
}

MeshData Merge(const ChunkMap& chunks, bool raw)
{
  MeshData all;
  for (const auto& [key, chunk] : chunks) {
    const MeshData& m = raw && !chunk.raw.indices.empty() ? chunk.raw : chunk.mesh;
    const uint32_t base = static_cast<uint32_t>(all.vertices.size());
    all.vertices.insert(all.vertices.end(), m.vertices.begin(), m.vertices.end());
    for (uint32_t i : m.indices) all.indices.push_back(base + i);
  }
  return all;
}

// Edges used more often in one direction than in the other. "strict": also those that more than two triangles share.
size_t OpenEdges(const MeshData& m, bool strict)
{
  std::vector<glm::vec3> pos;
  for (const Vertex& v : m.vertices) pos.push_back(v.position);
  std::vector<unsigned int> remap(pos.size());
  meshopt_generateVertexRemap(remap.data(), m.indices.data(), m.indices.size(), pos.data(), pos.size(), sizeof(glm::vec3));
  std::unordered_map<uint64_t, int> edges;
  for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    for (int e = 0; e < 3; ++e) {
      const uint64_t a = remap[m.indices[t + e]], b = remap[m.indices[t + (e + 1) % 3]];
      if (a != b) ++edges[(a << 32) | b];
    }
  size_t bad = 0;
  for (const auto& [k, n] : edges) {
    auto it = edges.find((k << 32) | (k >> 32));
    if (it == edges.end() || it->second != n || (strict && n != 1)) ++bad;
  }
  return bad;
}

}  // namespace

TEST_CASE("Monotone cubic never overshoots its points")
{
  MonotoneCubic c;
  c.Build({{0, 0}, {1, 0}, {2, 3}, {3, 3}, {4, 0}});
  for (float x = 0; x <= 4.0f; x += 0.01f) {
    const float y = c.Eval(x);
    CHECK(y >= -1e-4f);
    CHECK(y <= 3.0f + 1e-4f);
  }
  CHECK(c.Eval(2.0f) == doctest::Approx(3.0f));
  CHECK(c.Eval(-5.0f) == doctest::Approx(0.0f));  // constant beyond the ends
}

TEST_CASE("Wall profile continues into the dome and closes at the apex")
{
  WallPath wp;
  wp.profile = {{0, 0}, {3, 1}};
  const WallProfile p = WallProfile::FromPath(wp, 8.0f, 8.0f);
  CHECK(p.Offset(0.0f) == doctest::Approx(0.0f));
  CHECK(p.Offset(3.0f) == doctest::Approx(1.0f));
  CHECK(p.Offset(3.001f) == doctest::Approx(1.0f).epsilon(0.01));  // continuous into the dome
  CHECK(p.Offset(8.0f) == doctest::Approx(8.0f).epsilon(0.01));    // apex at the inradius
  CHECK(p.Offset(9.0f) > 8.0f);                                    // closed above
}

TEST_CASE("Wall path blending: one shapes the whole chamber, several blend where they meet, s wraps")
{
  Chamber c;  // circle, r = 8: perimeter ~50 m
  WallPath a;
  a.s = 0.0f;
  a.profile = {{0, 2}, {3, 2}};  // 2 m inward
  a.blend = 4.0f;
  c.wallPaths = {a};
  ChamberProfiles one;
  const float L = 6.28318530718f * 8.0f;
  one.Build(c, 0.0f, 8.0f, L);
  for (float s : {0.0f, 0.25f, 0.5f, 0.9f}) CHECK(one.Offset(s, 1.0f) == doctest::Approx(2.0f));  // everywhere

  WallPath b = a;
  b.s = 0.5f;
  b.profile = {{0, -2}, {3, -2}};  // 2 m outward
  c.wallPaths = {a, b};
  ChamberProfiles two;
  two.Build(c, 0.0f, 8.0f, L);
  // Each owns its half: exact until the 4 m band centred where they meet (s = 0.25, 0.75).
  const float halfBand = 2.0f / L;
  CHECK(two.Offset(0.25f - halfBand - 0.01f, 1.0f) == doctest::Approx(2.0f));
  CHECK(two.Offset(0.25f + halfBand + 0.01f, 1.0f) == doctest::Approx(-2.0f));
  CHECK(two.Offset(0.25f, 1.0f) == doctest::Approx(0.0f).epsilon(0.01));  // middle of the band: the average
  CHECK(two.Offset(0.75f, 1.0f) == doctest::Approx(0.0f).epsilon(0.01));  // the other meeting point
  // Wraparound: just before s = 1 we are in a's half.
  CHECK(two.Offset(0.99f, 1.0f) == doctest::Approx(2.0f));
  // A blend wider than the gap covers the whole gap (smooth all the way).
  c.wallPaths[0].blend = c.wallPaths[1].blend = 1000.0f;
  ChamberProfiles wide;
  wide.Build(c, 0.0f, 8.0f, L);
  CHECK(wide.Offset(0.1f, 1.0f) < 2.0f);
  CHECK(wide.Offset(0.1f, 1.0f) > 0.0f);
}

TEST_CASE("Auto dome start follows the highest passage opening")
{
  Layout l = MakeSpikeLayout();  // attached on the floor; the end takes its height from the control point (2.8 m)
  const float c = l.params.domeClearance;
  const float h = l.passages[0].points.front().height;
  CHECK(EffectiveDomeStart(l, l.chambers[0]) == doctest::Approx(h + c));
  l.passages[0].fromAttach.height = 1.0f;  // raise the opening by 1 m: a ledge
  CHECK(EffectiveDomeStart(l, l.chambers[0]) == doctest::Approx(1.0f + h + c));
  l.passages[0].points.front().height = 2.0f;
  CHECK(EffectiveDomeStart(l, l.chambers[0]) == doctest::Approx(1.0f + 2.0f + c));
  l.chambers[0].autoDomeStart = false;
  l.chambers[0].domeStart = 1.25f;
  CHECK(EffectiveDomeStart(l, l.chambers[0]) == doctest::Approx(1.25f));
  l.chambers[0].height = 3.0f;  // never above the chamber's height (minus 0.5 m)
  l.chambers[0].domeStart = 9.0f;
  CHECK(EffectiveDomeStart(l, l.chambers[0]) == doctest::Approx(2.5f));
}

TEST_CASE("Raising a passage rebuilds the chamber whose dome depends on it")
{
  Layout l = MakeSpikeLayout();
  CaveMesher m;
  m.Update(l);
  l.passages[0].fromAttach.height += 1.0f;
  m.Update(l);
  CaveMesher fresh;
  fresh.Update(l);
  REQUIRE(fresh.Chunks().size() == m.Chunks().size());
  for (const auto& [k, c] : fresh.Chunks()) {
    auto it = m.Chunks().find(k);
    REQUIRE(it != m.Chunks().end());
    CHECK(it->second.mesh.indices == c.mesh.indices);
  }
}

TEST_CASE("Wall path chamber meshes closed, raw and simplified")
{
  Layout l = WallPathLayout();
  CaveMesher m;
  m.SetKeepDebug(true);
  m.Update(l);
  const MeshData raw = Merge(m.Chunks(), true), fin = Merge(m.Chunks(), false);
  CHECK(raw.indices.size() > 3000);
  CHECK(OpenEdges(raw, true) == 0);
  CHECK(OpenEdges(fin, false) == 0);  // simplifying may lay two sides of a thin piece on each other
}

// Brick culling skips a brick when |field at its centre| > half-diagonal +
// margin (2 voxels). That is only safe if the field never overestimates the
// distance to the surface by more than the margin. Measure it.
TEST_CASE("Wall path field does not overestimate the distance beyond the brick margin")
{
  Layout l = WallPathLayout();
  CaveMesher m;
  m.SetKeepDebug(true);
  m.Update(l);
  const MeshData surface = Merge(m.Chunks(), true);
  const CaveSdf sdf(l);
  const float v = l.params.voxelSize;

  std::mt19937 rng(7);
  std::uniform_real_distribution<float> u(-1.0f, 1.0f);
  float worstOver = 0.0f;
  int tested = 0;
  for (int i = 0; i < 3000; ++i) {
    // Random points around the surface, up to 3 m away from it.
    const glm::vec3 base = surface.vertices[rng() % surface.vertices.size()].position;
    const glm::vec3 p = base + glm::vec3(u(rng), u(rng), u(rng)) * 3.0f;
    float best = 1e30f;
    for (const Vertex& vert : surface.vertices) best = std::min(best, glm::distance(vert.position, p));
    const float field = std::abs(sdf.Eval(p));
    const float over = field - (best + 0.5f * v);  // surface samples are within half a voxel of the surface
    if (over > worstOver) {
      worstOver = over;
      const float r = glm::length(glm::vec2(p.x, p.z));
      float s = std::atan2(p.z, p.x) / 6.28318530718f;
      s -= std::floor(s);
      std::printf("  worse: p (%.2f %.2f %.2f) r %.2f e %.2f h %.2f s %.3f field %.3f true %.3f\n", p.x, p.y, p.z, r, r - 8.0f, p.y, s,
                  sdf.Eval(p), best);
    }
    ++tested;
  }
  const float margin = 2.0f * v + sdf.ExtraCullMargin(sdf.Bounds());  // as BuildChunk uses it here
  std::printf("wall path field: worst overestimate %.3f m over %d points (brick margin %.2f m)\n", worstOver, tested, margin);
  CHECK(worstOver < margin);
}

TEST_CASE("Frustum culls boxes outside the view")
{
  const glm::mat4 proj = glm::perspectiveRH_ZO(glm::radians(75.0f), 16.0f / 9.0f, 3000.0f, 0.05f);  // reverse-Z, as the renderer
  const glm::mat4 view = glm::lookAtRH(glm::vec3(0), glm::vec3(0, 0, -1), glm::vec3(0, 1, 0));
  const Frustum f = Frustum::FromViewProjection(proj * view);
  CHECK(f.Intersects({-1, -1, -11}, {1, 1, -9}));       // in front
  CHECK_FALSE(f.Intersects({-1, -1, 9}, {1, 1, 11}));   // behind
  CHECK_FALSE(f.Intersects({50, -1, -11}, {52, 1, -9}));  // far to the right
  CHECK(f.Intersects({-1, -1, -1}, {1, 1, 1}));          // around the camera
}
