// The spike benchmark: Surface Nets vs Dual Contouring on the same SDF.
// Skipped by default; run in Release:
//   build\Release\bin\CaveTests.exe -tc="bench*" --no-skip
#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/Exterior.h>
#include <carver/Sdf.h>
#include <carver/Shapes.h>
#include <carver/Layout.h>
#include <carver/PassageGeometry.h>

#include <meshoptimizer.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unordered_map>

using namespace cave;
using namespace cave::carver;

namespace {

MeshData MergeAll(const ChunkMap& chunks)
{
  MeshData all;
  for (const auto& [key, chunk] : chunks) {
    const uint32_t base = static_cast<uint32_t>(all.vertices.size());
    all.vertices.insert(all.vertices.end(), chunk.mesh.vertices.begin(), chunk.mesh.vertices.end());
    for (uint32_t i : chunk.mesh.indices) all.indices.push_back(base + i);
  }
  return all;
}

struct Quality {
  size_t triangles = 0;
  double sliverPct = 0;     // min angle < 10 degrees
  double meanMinAngle = 0;  // degrees
  size_t openEdges = 0;         // holes: an edge with no partner
  size_t nonManifoldEdges = 0;  // an edge shared by more than two triangles (sub-voxel features)
};

Quality Measure(const MeshData& m)
{
  Quality q;
  q.triangles = m.indices.size() / 3;
  size_t slivers = 0;
  double sum = 0;
  for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
    const glm::vec3 p[3] = {m.vertices[m.indices[t]].position, m.vertices[m.indices[t + 1]].position,
                            m.vertices[m.indices[t + 2]].position};
    float minAngle = 180.0f;
    for (int i = 0; i < 3; ++i) {
      const glm::vec3 a = p[(i + 1) % 3] - p[i], b = p[(i + 2) % 3] - p[i];
      const float la = glm::length(a), lb = glm::length(b);
      if (la < 1e-9f || lb < 1e-9f) {
        minAngle = 0;
        continue;
      }
      minAngle = std::min(minAngle, glm::degrees(std::acos(glm::clamp(glm::dot(a, b) / (la * lb), -1.0f, 1.0f))));
    }
    sum += minAngle;
    if (minAngle < 10.0f) ++slivers;
  }
  q.sliverPct = q.triangles ? 100.0 * slivers / q.triangles : 0;
  q.meanMinAngle = q.triangles ? sum / q.triangles : 0;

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
  for (const auto& [k, n] : edges) {
    auto it = edges.find((k << 32) | (k >> 32));
    if (it == edges.end()) ++q.openEdges;
    else if (n != 1 || it->second != 1) ++q.nonManifoldEdges;
  }
  return q;
}

double Median(std::vector<double> v)
{
  std::sort(v.begin(), v.end());
  return v[v.size() / 2];
}

}  // namespace

TEST_CASE("bench: Surface Nets vs Dual Contouring" * doctest::skip())
{
  std::printf("\n| mesher | voxel | noise | full build ms (wall) | sdf / extract / simplify ms (CPU) | edit ms (wall) | chunks rebuilt by edit |"
              " tris raw | tris final | slivers raw / final | mean min angle raw / final | hemisphere max dev (dome / crease) | open edges | non-manifold edges raw / final |\n");
  std::printf("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|\n");
  for (float noise : {0.0f, 0.3f})
    for (float voxel : {0.25f, 0.125f})
      for (MesherKind mk : {MesherKind::SurfaceNets, MesherKind::DualContouring}) {
        Layout l = MakeSpikeLayout();
        FootprintToPoints(l.chambers[0], 12);
        l.params.mesher = mk;
        l.params.voxelSize = voxel;
        l.params.noiseAmp = noise;

        // Full builds (fresh mesher each time).
        std::vector<double> full;
        RegenStats fs;
        for (int r = 0; r < 3; ++r) {
          CaveMesher m;
          fs = m.Update(l);
          full.push_back(fs.wallMs);
        }

        // Single edits: move one footprint point 1 m out and back.
        CaveMesher m;
        m.Update(l);
        std::vector<double> edits;
        int editChunks = 0;
        for (int r = 0; r < 4; ++r) {
          l.chambers[0].footprint[0].x += (r % 2 == 0) ? 1.0f : -1.0f;
          const RegenStats es = m.Update(l);
          edits.push_back(es.wallMs);
          editChunks = es.chunksRebuilt;
        }
        const Quality fin = Measure(MergeAll(m.Chunks()));

        Layout raw = l;
        raw.params.simplify = false;
        CaveMesher mr;
        mr.Update(raw);
        const Quality rq = Measure(MergeAll(mr.Chunks()));

        // Hemisphere accuracy (raw mesh, single circle chamber).
        float dome = 0, crease = 0;
        if (noise == 0.0f) {
          Layout h;
          Chamber c;
          c.id = h.NewId();
          h.chambers.push_back(c);
          h.params = raw.params;
          h.params.floorFillet = 0.0f;  // measure against the exact hemisphere
          CaveMesher mh;
          mh.Update(h);
          for (const auto& [k, chunk] : mh.Chunks())
            for (const Vertex& v : chunk.mesh.vertices) {
              const float dev = std::abs(std::max(glm::length(v.position) - 8.0f, -v.position.y));
              if (v.position.y > 2 * voxel) dome = std::max(dome, dev);
              else crease = std::max(crease, dev);
            }
        }

        char hemi[64] = "n/a (noise)";
        if (noise == 0.0f) std::snprintf(hemi, sizeof(hemi), "%.1f / %.1f cm", dome * 100, crease * 100);
        std::printf("| %s | %.3f | %.1f | %.0f | %.0f / %.0f / %.0f | %.0f | %d | %zu | %zu | %.1f%% / %.1f%% | %.1f / %.1f | %s | %zu | %zu / %zu |\n",
                    mk == MesherKind::SurfaceNets ? "SN" : "DC", voxel, noise, Median(full), fs.sdfMs, fs.extractMs, fs.simplifyMs,
                    Median(edits), editChunks, rq.triangles, fin.triangles, rq.sliverPct, fin.sliverPct, rq.meanMinAngle,
                    fin.meanMinAngle, hemi, rq.openEdges + fin.openEdges, rq.nonManifoldEdges, fin.nonManifoldEdges);
      }
}

// Cost of wall paths: full build and a single wall path edit, with 0, 1 and 4
// paths on chamber A (spike layout, SN, 0.25 m).
TEST_CASE("bench: wall paths" * doctest::skip())
{
  std::printf("\n| wall paths | full build ms | edit ms | chunks rebuilt by edit | samples evaluated (M) | extra cull margin m |\n|---|---|---|---|---|---|\n");
  for (int count : {0, 1, 4}) {
    Layout l = MakeSpikeLayout();
    for (int i = 0; i < count; ++i) {
      WallPath wp;
      wp.id = l.NewId();
      wp.s = 0.1f + 0.2f * i;
      wp.profile = {{0.0f, 0.0f}, {1.5f, i % 2 ? 1.0f : -1.0f}, {3.0f, 0.0f}};
      l.chambers[0].wallPaths.push_back(wp);
    }
    std::vector<double> full;
    RegenStats fs;
    for (int r = 0; r < 3; ++r) {
      CaveMesher m;
      fs = m.Update(l);
      full.push_back(fs.wallMs);
    }
    CaveMesher m;
    m.Update(l);
    std::vector<double> edits;
    int editChunks = 0;
    for (int r = 0; r < 4; ++r) {
      if (count > 0) l.chambers[0].wallPaths[0].profile[1].y += (r % 2 == 0) ? 0.5f : -0.5f;
      else l.chambers[0].height += (r % 2 == 0) ? 0.5f : -0.5f;
      const RegenStats es = m.Update(l);
      edits.push_back(es.wallMs);
      editChunks = es.chunksRebuilt;
    }
    const CaveSdf sdf(l);
    std::printf("| %d | %.0f | %.0f | %d | %.2f | %.2f |\n", count, Median(full), Median(edits), editChunks, fs.samplesEvaluated / 1e6,
                sdf.ExtraCullMargin(sdf.Bounds()));
  }
}

// Triangle shape after simplification, per regularisation mode (SN, 0.25 m).
TEST_CASE("bench: simplification regularisation" * doctest::skip())
{
  std::printf("\n| noise | regularize | tris final | slivers final | mean min angle final | simplify ms (CPU) |\n|---|---|---|---|---|---|\n");
  for (float noise : {0.0f, 0.3f})
    for (Regularize r : {Regularize::Off, Regularize::Light, Regularize::Full}) {
      Layout l = MakeSpikeLayout();
      FootprintToPoints(l.chambers[0], 12);
      l.params.noiseAmp = noise;
      l.params.simplifyRegularize = r;
      CaveMesher m;
      const RegenStats s = m.Update(l);
      const Quality q = Measure(MergeAll(m.Chunks()));
      std::printf("| %.1f | %s | %zu | %.1f%% | %.1f | %.0f |\n", noise, boost::describe::enum_to_string(r, "?"), q.triangles, q.sliverPct,
                  q.meanMinAngle, s.simplifyMs);
    }
}

TEST_CASE("bench: passage paths on a chamber with wall paths" * doctest::skip())
{
  // The editor asks for passage paths many times a frame (overlays, picking,
  // the dome readout); each one places both ends against the chamber wall.
  Layout l = MakeSpikeLayout();
  Chamber& a = l.chambers[0];
  for (int i = 0; i < 12; ++i) {
    const float t = 6.28318530718f * i / 12.0f;
    a.footprint.push_back(glm::vec2(std::cos(t), std::sin(t)) * a.radius);
  }
  WallPath wp;
  wp.id = l.NewId();
  wp.profile = {{0.0f, 2.5f}, {2.4f, 1.5f}, {4.8f, 1.8f}};
  a.wallPaths = {wp};
  using Clock = std::chrono::steady_clock;
  auto time = [](auto&& fn, int n) {
    const auto t0 = Clock::now();
    for (int i = 0; i < n; ++i) fn();
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count() / n;
  };
  size_t sink = 0;
  const double path = time([&] { sink += PassagePath(l, l.passages[0]).size(); }, 50);
  const double dome = time([&] { sink += static_cast<size_t>(EffectiveDomeStart(l, a)); }, 50);
  std::printf("PassagePath %.3f ms, EffectiveDomeStart %.3f ms (%zu)\n", path, dome, sink);
}

TEST_CASE("bench: surface pick raycast" * doctest::skip())
{
  const Layout l = MakeSpikeLayout();
  const CaveSdf sdf(l);
  using Clock = std::chrono::steady_clock;
  const int n = 200;
  float t = 0.0f, sum = 0.0f;
  const auto t0 = Clock::now();
  for (int i = 0; i < n; ++i) {
    const float a = 6.28318530718f * i / n;
    if (sdf.Raycast({0, 1.6f, 0}, glm::normalize(glm::vec3(std::cos(a), 0.3f * std::sin(3 * a), std::sin(a))), 500.0f, t)) sum += t;
    sdf.ElementAt(glm::vec3(0, 1.6f, 0));
  }
  std::printf("surface pick: %.3f ms per ray (%.1f)\n", std::chrono::duration<double, std::milli>(Clock::now() - t0).count() / n, sum);
}

// What five shapes (a skylight and an alcove on A, a side opening, a pillar
// and a boulder in B) cost: the full build, compiling the SDF (terrain and
// openings included), and the incremental rebuild while dragging one of A's
// footprint points.
TEST_CASE("bench: shapes" * doctest::skip())
{
  using Clock = std::chrono::steady_clock;
  auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
  for (int shapes = 0; shapes <= 5; shapes += 5) {
    Layout l = MakeSpikeLayout();
    FootprintToPoints(l.chambers[0], 12);
    if (shapes) {
      auto add = [&](ShapePreset preset, Attach attach, glm::vec3 pos = glm::vec3(0.0f)) {
        Shape s = MakeShapePreset(preset);
        s.id = l.NewId();
        s.attach = attach;
        s.pos = pos;
        l.shapes.push_back(s);
      };
      const uint32_t a = l.chambers[0].id, b = l.chambers[1].id;
      add(ShapePreset::Skylight, {AttachKind::Chamber, a, 0.0f, 1000.0f});
      add(ShapePreset::Alcove, {AttachKind::Chamber, a, 0.3f, 1.0f});
      add(ShapePreset::Skylight, {AttachKind::Chamber, b, 0.6f, 3.0f});
      l.shapes.back().primitives[0].size.y = 14.0f;
      l.shapes.back().primitives[0].pos.y = 13.0f;
      add(ShapePreset::Pillar, {}, l.chambers[1].pos + glm::vec3(3, 0, 2));
      add(ShapePreset::Boulder, {}, l.chambers[1].pos + glm::vec3(-3, 0, -2));
    }
    auto t0 = Clock::now();
    CaveMesher full;
    full.Update(l);
    const double fullMs = ms(t0);
    const glm::vec2 base = l.chambers[0].footprint[0];
    CaveMesher m;
    m.Update(l);
    const int n = 10;
    double compile = 0, rebuild = 0;
    int chunks = 0;
    for (int i = 1; i <= n; ++i) {
      l.chambers[0].footprint[0] = base + glm::vec2(1.5f * std::sin(0.4f * i), 0.0f);
      t0 = Clock::now();
      CaveSdf sdf(l);
      compile += ms(t0);
      t0 = Clock::now();
      chunks += m.Update(l).chunksRebuilt;
      rebuild += ms(t0);
    }
    std::printf("shapes %d: full build %.0f ms (%zu chunks); per drag step: SDF compile %.2f ms (uncached), incremental rebuild %.1f ms (%d chunks)\n",
                shapes, fullMs, full.Chunks().size(), compile / n, rebuild / n, chunks / n);
  }
}
