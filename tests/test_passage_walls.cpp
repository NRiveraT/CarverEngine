#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/PassageGeometry.h>
#include <carver/PassageSection.h>
#include <carver/Sdf.h>

#include <meshoptimizer.h>

#include <cmath>
#include <cstdio>
#include <random>
#include <unordered_map>

using namespace cave;
using namespace cave::carver;

namespace {

// The spike with a niche in the left wall, a bulge in the right wall and a
// low ceiling, close enough to overlap.
Layout WithPassageWalls()
{
  Layout l = MakeSpikeLayout();
  Passage& p = l.passages[0];
  PassageWallPath niche;
  niche.id = l.NewId();
  niche.dist = 10.0f;
  niche.side = PassageSide::Left;
  niche.profile = {{0.0f, 0.0f}, {0.4f, -1.2f}, {0.9f, 0.0f}};  // carved 1.2 m into the left wall
  PassageWallPath bulge = niche;
  bulge.id = l.NewId();
  bulge.side = PassageSide::Right;
  bulge.profile = {{0.0f, 0.3f}, {0.5f, 0.6f}, {1.0f, 0.0f}};  // rock pushing in from the right
  PassageWallPath low = niche;
  low.id = l.NewId();
  low.dist = 11.0f;
  low.side = PassageSide::Ceiling;
  low.profile = {{0.0f, 0.0f}, {0.5f, 0.8f}, {1.0f, 0.0f}};  // the ceiling drops 0.8 m
  p.wallPaths = {niche, bulge, low};
  return l;
}

MeshData MergeAll(const ChunkMap& chunks, bool raw)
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

size_t OpenEdges(const MeshData& m)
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
  size_t open = 0;
  for (const auto& [k, n] : edges)
    if (!edges.count((k << 32) | (k >> 32))) ++open;
  return open;
}

}  // namespace

TEST_CASE("Passage wall path offsets fade back beyond the falloff and stay on their side")
{
  Passage p;
  PassageWallPath wp;
  wp.dist = 10.0f;
  wp.side = PassageSide::Left;
  wp.profile = {{0.0f, -1.0f}, {1.0f, -1.0f}};
  wp.falloff = 2.0f;
  p.wallPaths = {wp};
  PassageWallOffsets o;
  o.Build(p);
  const float leftWall = SideTheta(PassageSide::Left, 0.5f);
  CHECK(o.Offset(10.0f, leftWall) == doctest::Approx(-1.0f));          // full effect at its distance
  CHECK(o.Offset(11.0f, leftWall) == doctest::Approx(-0.5f));          // halfway out
  CHECK(o.Offset(12.5f, leftWall) == doctest::Approx(0.0f));           // faded back
  CHECK(o.Offset(10.0f, SideTheta(PassageSide::Right, 0.5f)) == 0.0f);  // other side untouched
  CHECK(o.Offset(10.0f, 4.0f) == doctest::Approx(-1.0f));              // below the floor: the wall continues down
}

TEST_CASE("Passage with niche, bulge and low ceiling meshes without holes")
{
  Layout l = WithPassageWalls();
  CaveMesher m;
  m.SetKeepDebug(true);
  m.Update(l);
  CHECK(OpenEdges(MergeAll(m.Chunks(), true)) == 0);
  CHECK(OpenEdges(MergeAll(m.Chunks(), false)) == 0);
}

TEST_CASE("Passage wall paths change the passage where they are, not elsewhere")
{
  Layout plain = MakeSpikeLayout(), walled = WithPassageWalls();
  const CaveSdf a(plain), b(walled);
  const std::vector<CenterlineSample> line = SampleCenterline(PassagePath(plain, plain.passages[0]), 0.25f);
  const CenterlineSample at = CenterlineAt(line, 10.0f), far = CenterlineAt(line, 3.0f);
  // In the niche: open space 0.6 m beyond the plain left wall at 1 m height.
  const glm::vec3 inNiche = at.p - at.b * (at.halfWidth + 0.6f) + at.n * 1.0f;
  CHECK(a.Eval(inNiche) > 0.0f);  // rock in the plain passage
  CHECK(b.Eval(inNiche) < 0.0f);  // open with the niche
  // Far from the wall paths the field is unchanged.
  const glm::vec3 farPoint = far.p - far.b * (far.halfWidth + 0.3f) + far.n * 1.0f;
  CHECK(b.Eval(farPoint) == doctest::Approx(a.Eval(farPoint)).epsilon(1e-4));
}

// As for chamber wall paths: brick culling is safe only if the field never
// overestimates the distance by more than the margin it uses there.
TEST_CASE("Passage wall path field does not overestimate beyond the brick margin")
{
  Layout l = WithPassageWalls();
  CaveMesher m;
  m.SetKeepDebug(true);
  m.Update(l);
  const MeshData surface = MergeAll(m.Chunks(), true);
  const CaveSdf sdf(l);
  const float v = l.params.voxelSize;
  const std::vector<CenterlineSample> line = SampleCenterline(PassagePath(l, l.passages[0]), 0.25f);
  std::mt19937 rng(11);
  std::uniform_real_distribution<float> u(-1.0f, 1.0f);
  float worst = 0.0f;
  for (int i = 0; i < 2000; ++i) {
    const CenterlineSample c = CenterlineAt(line, 8.0f + 5.0f * (u(rng) + 1.0f) * 0.5f);  // around the wall paths
    const glm::vec3 p = c.p + glm::vec3(u(rng), u(rng) * 0.5f + 0.5f, u(rng)) * 3.5f;
    float best = 1e30f;
    for (const Vertex& vert : surface.vertices) best = std::min(best, glm::distance(vert.position, p));
    worst = std::max(worst, std::abs(sdf.Eval(p)) - (best + 0.5f * v));
  }
  const float margin = 2.0f * v + sdf.ExtraCullMargin(sdf.Bounds());
  std::printf("passage wall field: worst overestimate %.3f m (brick margin %.2f m)\n", worst, margin);
  CHECK(worst < margin);
}
