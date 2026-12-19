#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>

#include <meshoptimizer.h>

#include <cmath>
#include <cstdio>
#include <unordered_map>

using namespace cave;
using namespace cave::carver;

namespace {

Layout Hemisphere(MesherKind mesher, bool simplify, float voxel = 0.25f)
{
  Layout l;
  Chamber c;
  c.id = l.NewId();
  l.chambers.push_back(c);  // r = 8, height = 8, dome from the floor: a hemisphere
  l.params.floorFillet = 0.0f;  // exact (sharp) floor/wall crease for this test
  l.params.mesher = mesher;
  l.params.simplify = simplify;
  l.params.voxelSize = voxel;
  return l;
}

MeshData Merge(const ChunkMap& chunks)
{
  MeshData all;
  for (const auto& [key, chunk] : chunks) {
    const uint32_t base = static_cast<uint32_t>(all.vertices.size());
    all.vertices.insert(all.vertices.end(), chunk.mesh.vertices.begin(), chunk.mesh.vertices.end());
    for (uint32_t i : chunk.mesh.indices) all.indices.push_back(base + i);
  }
  return all;
}

// Welds by position, then checks every directed edge appears once and its
// reverse once: closed, manifold and consistently wound.
struct Topology {
  size_t triangles = 0, badEdges = 0;
  size_t openEdges = 0;         // holes
  size_t nonManifoldEdges = 0;  // edges shared by more than two triangles (sub-voxel folds)
};
Topology CheckClosed(const MeshData& m)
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
  Topology r;
  r.triangles = m.indices.size() / 3;
  for (const auto& [k, n] : edges) {
    const uint64_t rev = (k << 32) | (k >> 32);
    auto it = edges.find(rev);
    if (n != 1 || it == edges.end() || it->second != 1) {
      ++r.badEdges;
      (it == edges.end() ? r.openEdges : r.nonManifoldEdges)++;
      const glm::vec3 a = pos[std::find(remap.begin(), remap.end(), static_cast<unsigned>(k >> 32)) - remap.begin()];
      const glm::vec3 b = pos[std::find(remap.begin(), remap.end(), static_cast<unsigned>(k & 0xffffffffu)) - remap.begin()];
      std::printf("  bad edge (%.3f %.3f %.3f)-(%.3f %.3f %.3f) count %d reverse %d\n", a.x, a.y, a.z, b.x, b.y, b.z, n,
                  it == edges.end() ? 0 : it->second);
    }
  }
  return r;
}

}  // namespace

TEST_CASE("Circle chamber meshes to the exact hemisphere")
{
  for (MesherKind mk : {MesherKind::SurfaceNets, MesherKind::DualContouring}) {
    const float v = 0.25f;
    CaveMesher mesher;
    mesher.Update(Hemisphere(mk, false, v));
    float dome = 0, floor = 0, all = 0;
    for (const auto& [key, chunk] : mesher.Chunks())
      for (const Vertex& vert : chunk.mesh.vertices) {
        const glm::vec3 p = vert.position;
        const float dev = std::abs(std::max(glm::length(p) - 8.0f, -p.y));  // exact SDF of the solid hemisphere
        all = std::max(all, dev);
        if (p.y > 2 * v) dome = std::max(dome, dev);
        if (glm::length(glm::vec2(p.x, p.z)) < 8.0f - 2 * v && p.y < v) floor = std::max(floor, dev);
      }
    INFO(boost::describe::enum_to_string(mk, "?"));
    std::printf("hemisphere %s: max deviation dome %.4f floor %.4f overall %.4f (voxels)\n",
                boost::describe::enum_to_string(mk, "?"), dome / v, floor / v, all / v);
    CHECK(dome < 0.1f * v);
    CHECK(floor < 0.05f * v);
    // The floor/wall crease is a sharp edge: Surface Nets rounds it (up to half
    // a voxel), Dual Contouring keeps it.
    CHECK(all <= (mk == MesherKind::SurfaceNets ? 0.51f : 0.1f) * v);
  }
}

// No holes, ever. The simplified mesh (what the game uses) is fully
// manifold. The raw mesh may have a few millimetre folds where a feature is
// thinner than a voxel (measured: 4 edges on the passage roof where the level
// lead-in turns up); simplification removes them.
TEST_CASE("Spike layout is closed and consistently wound, raw and simplified, both meshers")
{
  for (MesherKind mk : {MesherKind::SurfaceNets, MesherKind::DualContouring})
    for (bool simplify : {false, true}) {
      Layout l = MakeSpikeLayout();
      l.params.mesher = mk;
      l.params.simplify = simplify;
      CaveMesher mesher;
      mesher.Update(l);
      const Topology t = CheckClosed(Merge(mesher.Chunks()));
      INFO(boost::describe::enum_to_string(mk, "?") << " simplify " << simplify << " triangles " << t.triangles);
      CHECK(t.triangles > 1000);
      CHECK(t.openEdges == 0);
      if (simplify) CHECK(t.nonManifoldEdges == 0);
      else CHECK(t.nonManifoldEdges <= 8);
    }
}

TEST_CASE("Triangles face the open side")
{
  Layout l = MakeSpikeLayout();
  l.params.simplify = false;
  CaveMesher mesher;
  mesher.Update(l);
  const MeshData m = Merge(mesher.Chunks());
  size_t agree = 0, total = 0;
  for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
    const Vertex& a = m.vertices[m.indices[t]];
    const Vertex& b = m.vertices[m.indices[t + 1]];
    const Vertex& c = m.vertices[m.indices[t + 2]];
    const glm::vec3 face = glm::cross(b.position - a.position, c.position - a.position);
    if (glm::length(face) < 1e-8f) continue;
    ++total;
    if (glm::dot(face, a.normal + b.normal + c.normal) > 0.0f) ++agree;
  }
  CHECK(total > 0);
  CHECK(static_cast<double>(agree) / total > 0.995);
}

TEST_CASE("Cached footprint distance matches the exact distance near the outline")
{
  Layout l = MakeSpikeLayout();
  Chamber& a = l.chambers[0];
  FootprintToPoints(a, 12);
  a.footprint[0] += glm::vec2(2.0f, 1.0f);  // not a circle any more
  a.footprint[5] *= 0.7f;
  const std::vector<glm::vec2> outline = SampleClosedCurve(a.footprint, 8);

  SdfCache cache;
  const CaveSdf cached(l, &cache);
  REQUIRE(cache.grids.size() == 1);
  const DistanceGrid2D& grid = *cache.grids.begin()->second;
  const float v = l.params.voxelSize;
  float worstNear = 0.0f;
  for (int i = 0; i < 4000; ++i) {
    const float u = static_cast<float>(i) / 4000.0f;
    // Points within 1 m of the outline, where the surface is.
    const glm::vec2 on = outline[static_cast<size_t>(u * outline.size()) % outline.size()];
    const glm::vec2 p = on + glm::vec2(std::cos(u * 977.0f), std::sin(u * 977.0f)) * (std::fmod(u * 131.0f, 1.0f));
    if (!grid.Contains(p)) continue;
    worstNear = std::max(worstNear, std::abs(grid.Sample(p) - SdPolygon(outline, p)));
  }
  std::printf("cached footprint distance: max error near the outline %.4f m (%.2f%% of a voxel)\n", worstNear, 100.0f * worstNear / v);
  // Measured: ~3% of a voxel (8 mm at 0.25 m) where the edited outline bends
  // sharply. Bilinear error shrinks with the square of the cell size; half a
  // voxel keeps grid rebuilds cheap while dragging.
  CHECK(worstNear < 0.05f * v);

  // The cache is reused while the footprint is unchanged, rebuilt when it changes.
  const auto first = cache.grids.begin()->second;
  const CaveSdf again(l, &cache);
  CHECK(cache.grids.begin()->second == first);
  l.chambers[0].footprint[2].x += 0.5f;
  const CaveSdf changed(l, &cache);
  CHECK(cache.grids.size() == 1);
  CHECK(cache.grids.begin()->second != first);
}

TEST_CASE("Asynchronous build gives the same chunks as a synchronous one")
{
  Layout l = MakeSpikeLayout();
  CaveMesher sync;
  sync.Update(l);
  CaveMesher async;
  REQUIRE(async.Begin(l));
  CHECK_FALSE(async.Begin(l));  // one build at a time
  while (!async.Poll()) {
  }
  REQUIRE(async.Chunks().size() == sync.Chunks().size());
  for (const auto& [key, chunk] : sync.Chunks()) {
    auto it = async.Chunks().find(key);
    REQUIRE(it != async.Chunks().end());
    CHECK(it->second.mesh.indices == chunk.mesh.indices);
  }
}

TEST_CASE("Chamber yaw rotates the footprint about up")
{
  Chamber c;
  c.pos = {10, 2, 0};
  c.yawDeg = 90.0f;
  const glm::vec3 w = FootprintToWorld(c, {1, 0});  // local +x turns to +z at 90 degrees
  CHECK(w.x == doctest::Approx(10.0f).epsilon(1e-4));
  CHECK(w.z == doctest::Approx(1.0f).epsilon(1e-4));
  const glm::vec2 back = WorldToFootprint(c, w);
  CHECK(back.x == doctest::Approx(1.0f).epsilon(1e-4));
  CHECK(back.y == doctest::Approx(0.0f).epsilon(1e-4));
}

TEST_CASE("Layout files from before version 1 still load")
{
  // A milestone 1 file: no version, no yawDeg, no floorFillet.
  const json old = json::parse(R"({ "chambers": [ { "id": 1, "name": "A", "pos": [0,0,0], "radius": 6 } ], "nextId": 2 })");
  Layout l;
  old.get_to(l);
  CHECK(l.version == 2);  // missing fields keep their defaults (LoadLayout reads the file's own version for migration)
  CHECK(l.chambers[0].radius == doctest::Approx(6.0f));
  CHECK(l.chambers[0].yawDeg == doctest::Approx(0.0f));
  CHECK(l.params.floorFillet == doctest::Approx(0.4f));
}

TEST_CASE("An incremental edit gives the same chunks as a full rebuild")
{
  Layout l = MakeSpikeLayout();
  FootprintToPoints(l.chambers[0], 12);
  CaveMesher incremental;
  incremental.Update(l);

  l.chambers[0].footprint[0] += glm::vec2(1.5f, 0.0f);  // push one wall point out
  const RegenStats s = incremental.Update(l);
  CHECK(s.chunksRebuilt > 0);
  // (The passage is rebuilt too: its mouth is placed by distance along A's
  // outline, which the edit changes.)
  std::printf("incremental edit: %d chunks rebuilt\n", s.chunksRebuilt);

  CaveMesher fresh;
  fresh.Update(l);
  REQUIRE(fresh.Chunks().size() == incremental.Chunks().size());
  for (const auto& [key, chunk] : fresh.Chunks()) {
    auto it = incremental.Chunks().find(key);
    REQUIRE(it != incremental.Chunks().end());
    CHECK(it->second.mesh.indices == chunk.mesh.indices);
    CHECK(it->second.mesh.vertices.size() == chunk.mesh.vertices.size());
  }
}
