#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/PassageGeometry.h>
#include <carver/Route.h>
#include <carver/Sdf.h>

#include <meshoptimizer.h>

#include <cmath>
#include <cstdio>
#include <unordered_map>

using namespace cave;
using namespace cave::carver;

namespace {

Chamber MakeChamber(Layout& l, const char* name, glm::vec3 pos, float radius = 8.0f)
{
  Chamber c;
  c.id = l.NewId();
  c.name = name;
  c.pos = pos;
  c.radius = radius;
  l.chambers.push_back(c);
  return c;
}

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

TEST_CASE("RDP keeps the simplified line within tolerance")
{
  std::vector<glm::vec2> line;
  for (int i = 0; i <= 100; ++i) line.push_back({i * 0.2f, std::sin(i * 0.2f) * 3.0f});
  const std::vector<size_t> kept = SimplifyRdp(line, 0.25f);
  CHECK(kept.front() == 0);
  CHECK(kept.back() == line.size() - 1);
  CHECK(kept.size() < line.size() / 3);
  for (size_t j = 0; j + 1 < kept.size(); ++j)
    for (size_t i = kept[j]; i <= kept[j + 1]; ++i) {
      const glm::vec2 a = line[kept[j]], b = line[kept[j + 1]], p = line[i];
      const glm::vec2 d = b - a;
      const float dist = std::abs(d.x * (p.y - a.y) - d.y * (p.x - a.x)) / glm::length(d);
      CHECK(dist <= 0.25f + 1e-4f);
    }
}

TEST_CASE("Routing goes around a chamber in the way, with clearance")
{
  Layout l;
  const Chamber a = MakeChamber(l, "A", {0, 0, 0});
  const Chamber b = MakeChamber(l, "B", {50, 0, 0});
  const Chamber c = MakeChamber(l, "C", {25, 0, 1}, 7.0f);  // right in between
  Passage p = MakePassage(l, a, b);
  const RouteResult r = RoutePassage(l, p);
  std::printf("route: %s (%.1f ms)\n", r.message.c_str(), r.ms);
  REQUIRE(r.ok);
  p.points = r.points;
  // Every centre-line sample keeps the passage's half-width + clearance from C's wall
  // (less a cell of grid error).
  for (const CenterlineSample& s : SampleCenterline(PassagePath(l, p), 0.25f)) {
    const float fromC = glm::length(glm::vec2(s.p.x - c.pos.x, s.p.z - c.pos.z)) - c.radius;
    CHECK(fromC > 0.5f * p.width + 1.0f - 1.0f);
  }
}

TEST_CASE("Attached ends are level at the mouth: no dip below the chamber floor")
{
  Layout l = MakeSpikeLayout();
  l.params.simplify = false;
  CaveMesher m;
  m.Update(l);
  float lowest = 1e9f;
  glm::vec3 where(0.0f);
  for (const auto& [k, chunk] : m.Chunks())
    for (const Vertex& v : chunk.mesh.vertices)
      if (v.position.y < lowest) {
        lowest = v.position.y;
        where = v.position;
      }
  std::printf("lowest cave vertex: %.3f m at (%.2f, %.2f) (floors at 0)\n", lowest, where.x, where.z);
  CHECK(lowest > -0.02f);  // M1 measured -0.12 m under the passage start
}

TEST_CASE("Passage ends follow their chamber when it moves or turns")
{
  Layout l = MakeSpikeLayout();
  const glm::vec3 mouthBefore = AttachGeometry(l, l.passages[0].fromAttach, glm::vec3(0)).mouth;
  l.chambers[0].pos += glm::vec3(0, 2, 3);
  const glm::vec3 moved = AttachGeometry(l, l.passages[0].fromAttach, glm::vec3(0)).mouth;
  CHECK(glm::distance(moved, mouthBefore + glm::vec3(0, 2, 3)) < 1e-3f);
  l.chambers[0].yawDeg = 90.0f;
  const glm::vec3 turned = AttachGeometry(l, l.passages[0].fromAttach, glm::vec3(0)).mouth;
  // Still on A's wall (8 m from its centre), but turned a quarter round.
  CHECK(glm::length(glm::vec2(turned.x - l.chambers[0].pos.x, turned.z - l.chambers[0].pos.z)) == doctest::Approx(8.0f).epsilon(0.01));
  CHECK(glm::distance(turned, moved) > 5.0f);
}

TEST_CASE("A branch off a passage meshes without holes")
{
  Layout l = MakeSpikeLayout();
  const Chamber c = MakeChamber(l, "C", {17, 0, 14});
  Passage branch;
  branch.id = l.NewId();
  branch.fromAttach = {AttachKind::Passage, l.passages[0].id, 18.0f, 0.0f};  // 18 m along A-B
  branch.toAttach = {AttachKind::Chamber, c.id, FacingS(c, {17, 0, -6}), 0.0f};
  branch.to = c.id;
  l.passages.push_back(branch);
  const std::vector<PassagePoint> path = PassagePath(l, l.passages.back());
  REQUIRE(path.size() == 4);
  CaveMesher m;
  m.Update(l);
  const MeshData mesh = MergeAll(m.Chunks());
  CHECK(mesh.indices.size() > 3000);
  CHECK(OpenEdges(mesh) == 0);
}

TEST_CASE("Files from before attaches migrate their end points to attaches")
{
  const json old = json::parse(R"({ "chambers": [
      { "id": 1, "name": "A", "pos": [0,0,0], "radius": 8 },
      { "id": 2, "name": "B", "pos": [36,0,0], "radius": 8 } ],
    "passages": [ { "id": 3, "from": 1, "to": 2, "points": [
      { "pos": [6,0,0], "width": 3, "height": 3 }, { "pos": [18,1,0], "width": 2.5, "height": 2.8 }, { "pos": [30,0,0], "width": 3, "height": 3 } ] } ],
    "nextId": 4 })");
  Layout l;
  old.get_to(l);
  MigrateLayout(l);
  const Passage& p = l.passages[0];
  CHECK(p.fromAttach.kind == AttachKind::Chamber);
  CHECK(p.toAttach.kind == AttachKind::Chamber);
  REQUIRE(p.points.size() == 1);  // only the middle point stays a control point
  CHECK(p.points[0].pos.x == doctest::Approx(18.0f));
  // A faces +x, B faces -x.
  CHECK(AttachGeometry(l, p.fromAttach, glm::vec3(0)).mouth.x == doctest::Approx(8.0f).epsilon(0.01));
  CHECK(AttachGeometry(l, p.toAttach, glm::vec3(0)).mouth.x == doctest::Approx(28.0f).epsilon(0.01));
}

TEST_CASE("Ends clear a chamber wall moved by wall paths: the opening is the passage's own")
{
  // A's wall paths push the wall 2.5 m in at the floor (then lean back), or
  // bulge it 2 m out. The passage must still run through the wall as it
  // stands: open all the way from inside the room, with its ends past the wall.
  for (const float sign : {1.0f, -1.0f}) {
    CAPTURE(sign);
    Layout l;
    const Chamber a = MakeChamber(l, "A", {0, 0, 0});
    const Chamber b = MakeChamber(l, "B", {36, 0, 0});
    WallPath wp;
    wp.id = l.NewId();
    wp.profile = sign > 0 ? std::vector<glm::vec2>{{0.0f, 2.5f}, {2.4f, 1.5f}, {4.8f, 1.8f}}
                          : std::vector<glm::vec2>{{0.0f, -2.0f}, {3.0f, -2.0f}, {5.0f, 0.0f}};
    l.chambers[0].wallPaths = {wp};
    Passage p;
    p.id = l.NewId();
    p.from = a.id;
    p.to = b.id;
    p.fromAttach = {AttachKind::Chamber, a.id, 0.0f, 0.0f};  // facing +x
    p.toAttach = {AttachKind::Chamber, b.id, 0.5f, 0.0f};    // facing -x
    l.passages = {p};

    Layout roomsOnly = l;
    roomsOnly.passages.clear();
    const CaveSdf all(l), rooms(roomsOnly);
    const AttachFrame g = AttachGeometry(l, p.fromAttach, glm::vec3(36, 0, 0), 0, {p.width, p.height});
    const glm::vec3 up(0, 1, 0);
    CHECK(rooms.Eval(g.inside + up) < -0.5f);  // the inner end is well inside the room
    CHECK(rooms.Eval(g.leadIn + up) > 0.5f);   // the lead-in is out in the rock
    CHECK(std::abs(rooms.Eval(g.mouth + up * 0.2f)) < 0.3f);  // on the wall

    // Open all along the centre line, at walking height and near the ceiling,
    // from the room centre out to the middle of the passage.
    int closed = 0;
    for (float x = 0.0f; x <= 18.0f; x += 0.1f)
      for (const float y : {1.0f, 2.2f})
        if (all.Eval({x, y, 0.0f}) >= 0.0f) ++closed;
    CHECK(closed == 0);
    // The opening is the passage's section: just outside the wall, open
    // within the ellipse and closed outside it (beyond the blend).
    const float wallX = g.mouth.x;
    int wrong = 0;
    for (float side = -3.0f; side <= 3.0f; side += 0.25f)
      for (float y = 0.25f; y <= 4.5f; y += 0.25f) {
        const float r = std::sqrt((side / (0.5f * p.width)) * (side / (0.5f * p.width)) + (y / p.height) * (y / p.height));
        const float d = all.Eval({wallX + 1.0f, y, side});
        if (r < 0.85f && d >= 0.0f) ++wrong;
        if (r > 1.35f && d < 0.0f) ++wrong;
      }
    CHECK(wrong == 0);
  }
}

TEST_CASE("Footprint inradius: the coarse-to-fine search matches brute force")
{
  // A circle, and a bean shape with two lobes (two local maxima).
  Chamber circle, bean;
  for (int i = 0; i < 12; ++i) {
    const float t = 6.28318530718f * i / 12.0f;
    circle.footprint.push_back(glm::vec2(std::cos(t), std::sin(t)) * 8.0f);
    const float r = 8.0f - 3.5f * std::pow(std::abs(std::sin(t)), 3.0f);
    bean.footprint.push_back(glm::vec2(std::cos(t) * 1.6f, std::sin(t)) * r);
  }
  for (const Chamber* c : {&circle, &bean}) {
    const std::vector<glm::vec2> o = ChamberOutline(*c);
    float brute = 0.0f;
    for (float y = -12.0f; y <= 12.0f; y += 0.05f)
      for (float x = -14.0f; x <= 14.0f; x += 0.05f) brute = std::max(brute, -SdPolygon(o, {x, y}));
    CHECK(FootprintInradius(o) == doctest::Approx(brute).epsilon(0.01));
  }
}

TEST_CASE("Surface picking: the ray finds the cave surface and the element it belongs to")
{
  const Layout l = MakeSpikeLayout();  // A at the origin (r 8, h 8), B at (34, 0, -12), passage between
  const CaveSdf sdf(l);
  const uint32_t a = l.chambers[0].id, b = l.chambers[1].id, p = l.passages[0].id;

  // From A's centre, away from the passage: the wall at ~8 m belongs to A.
  float t = 0.0f;
  REQUIRE(sdf.Raycast({0, 1.5f, 0}, {-1, 0, 0}, 100.0f, t));
  CHECK(t == doctest::Approx(8.0f).epsilon(0.03));
  CHECK(sdf.ElementAt(glm::vec3(-t + 0.15f, 1.5f, 0)) == a);

  // From high above A, looking down: through the rock, in at the dome, onto A's floor.
  REQUIRE(sdf.Raycast({0, 30, 0}, {0, -1, 0}, 100.0f, t));
  CHECK(t == doctest::Approx(30.0f).epsilon(0.01));
  CHECK(sdf.ElementAt({0, 0.15f, 0}) == a);

  // The middle of the passage is the passage's; B's centre is B's.
  const glm::vec3 mid = l.passages[0].points[0].pos + glm::vec3(0, 1, 0);
  CHECK(sdf.ElementAt(mid) == p);
  CHECK(sdf.ElementAt(l.chambers[1].pos + glm::vec3(0, 1, 0)) == b);

  // Into the rock from outside with nothing behind: no hit.
  CHECK_FALSE(sdf.Raycast({0, 30, 0}, {0, 1, 0}, 100.0f, t));
}
