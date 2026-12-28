#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/Exterior.h>
#include <carver/Shapes.h>
#include <carver/Sdf.h>
#include <carver/Surface.h>

#include <meshoptimizer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <unordered_map>

using namespace cave;
using namespace cave::carver;

namespace {

// One hemisphere chamber, r = 8, height 8, floor at y = 0.
Layout OneChamber()
{
  Layout l;
  Chamber c;
  c.id = l.NewId();
  l.chambers.push_back(c);
  return l;
}

Shape& AddShape(Layout& l, ShapePreset preset)
{
  Shape s = MakeShapePreset(preset);
  s.id = l.NewId();
  l.shapes.push_back(s);
  return l.shapes.back();
}

// A skylight on top of the chamber's dome.
Shape& AddSkylight(Layout& l)
{
  Shape& s = AddShape(l, ShapePreset::Skylight);
  s.attach = {AttachKind::Chamber, l.chambers[0].id, 0.0f, 100.0f};
  return s;
}

Primitive Prim(PrimitiveKind k, glm::vec3 size, glm::vec3 pos = glm::vec3(0.0f), CombineOp op = CombineOp::Union, float smooth = 0.0f)
{
  Primitive p;
  p.kind = k;
  p.size = size;
  p.pos = pos;
  p.op = op;
  p.smooth = smooth;
  return p;
}

// Ends of edges used by one triangle only (positions welded first).
std::vector<glm::vec3> OpenEdgePoints(const ChunkMap& chunks)
{
  MeshData m;
  for (const auto& [key, chunk] : chunks) {
    const uint32_t base = static_cast<uint32_t>(m.vertices.size());
    m.vertices.insert(m.vertices.end(), chunk.mesh.vertices.begin(), chunk.mesh.vertices.end());
    for (uint32_t i : chunk.mesh.indices) m.indices.push_back(base + i);
  }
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
  std::vector<glm::vec3> welded(pos.size());  // remap gives new (welded) indices
  for (size_t i = 0; i < pos.size(); ++i) welded[remap[i]] = pos[i];
  std::vector<glm::vec3> out;
  for (const auto& [k, n] : edges)
    if (!edges.count((k << 32) | (k >> 32))) {
      out.push_back(welded[k >> 32]);
      out.push_back(welded[k & 0xffffffffu]);
    }
  return out;
}

}  // namespace

TEST_CASE("Primitives give exact distances")
{
  const float r = 0.0f;
  CHECK(SdPrimitive(PrimitiveKind::Sphere, {1, 0, 0}, r, {3, 0, 0}) == doctest::Approx(2.0f));
  CHECK(SdPrimitive(PrimitiveKind::Box, {1, 2, 3}, r, {3, 0, 0}) == doctest::Approx(2.0f));
  CHECK(SdPrimitive(PrimitiveKind::Box, {1, 2, 3}, r, {0, 0, 0}) == doctest::Approx(-1.0f));
  CHECK(SdPrimitive(PrimitiveKind::Box, {1, 1, 1}, r, {2, 2, 1}) == doctest::Approx(std::sqrt(2.0f)));
  CHECK(SdPrimitive(PrimitiveKind::Box, {1, 1, 1}, 0.5f, {1, 1, 0}) == doctest::Approx(0.5f * std::sqrt(2.0f) - 0.5f));  // rounded corner
  CHECK(SdPrimitive(PrimitiveKind::Capsule, {1, 2, 0}, r, {0, 5, 0}) == doctest::Approx(2.0f));
  CHECK(SdPrimitive(PrimitiveKind::Capsule, {1, 2, 0}, r, {3, 1, 0}) == doctest::Approx(2.0f));
  CHECK(SdPrimitive(PrimitiveKind::Cylinder, {1, 2, 0}, r, {0, 4, 0}) == doctest::Approx(2.0f));
  CHECK(SdPrimitive(PrimitiveKind::Cylinder, {1, 2, 0}, r, {3, 0, 0}) == doctest::Approx(2.0f));
  CHECK(SdPrimitive(PrimitiveKind::Cylinder, {1, 2, 0}, r, {0, 0, 2}) == doctest::Approx(1.0f));
  CHECK(SdPrimitive(PrimitiveKind::Cylinder, {1, 2, 0}, r, {2, 3, 0}) == doctest::Approx(std::sqrt(2.0f)));
  CHECK(SdPrimitive(PrimitiveKind::Torus, {3, 1, 0}, r, {3, 0, 0}) == doctest::Approx(-1.0f));
  CHECK(SdPrimitive(PrimitiveKind::Torus, {3, 1, 0}, r, {0, 0, 0}) == doctest::Approx(2.0f));
  CHECK(SdPrimitive(PrimitiveKind::Cone, {2, 1, 0}, r, {0, -3, 0}) == doctest::Approx(2.0f));  // below the base
  CHECK(SdPrimitive(PrimitiveKind::Cone, {2, 1, 0}, r, {0, 3, 0}) == doctest::Approx(2.0f));   // above the apex
  CHECK(SdPrimitive(PrimitiveKind::Ellipsoid, {2, 2, 2}, r, {5, 0, 0}) == doctest::Approx(3.0f));  // a sphere: exact
  CHECK(SdPrimitive(PrimitiveKind::Ellipsoid, {3, 1, 2}, r, {0, 3, 0}) == doctest::Approx(2.0f).epsilon(0.01));  // on an axis
}

// A 1-Lipschitz field is never more than the distance to its own surface
// (|f(p) - f(surface)| <= distance): what brick culling relies on.
TEST_CASE("Primitives and their combinations are 1-Lipschitz")
{
  std::mt19937 rng(11);
  std::uniform_real_distribution<float> u(-1.0f, 1.0f), sz(0.3f, 3.0f), ang(-180.0f, 180.0f);
  float worst = 0.0f;
  for (int shape = 0; shape < 200; ++shape) {
    std::vector<Primitive> prims;
    const int n = 1 + shape % 4;
    for (int i = 0; i < n; ++i) {
      Primitive p = Prim(static_cast<PrimitiveKind>((shape + i) % 7), {sz(rng), sz(rng), sz(rng)}, {u(rng) * 2, u(rng) * 2, u(rng) * 2},
                         static_cast<CombineOp>(i == 0 ? 0 : (shape + i) % 3), std::abs(u(rng)) * 1.5f);
      p.rotationDeg = {ang(rng), ang(rng), ang(rng)};
      p.rounding = std::abs(u(rng)) * 0.5f;
      prims.push_back(p);
    }
    const std::vector<CompiledPrimitive> c = CompilePrimitives(prims);
    for (int k = 0; k < 400; ++k) {
      const glm::vec3 p(u(rng) * 6, u(rng) * 6, u(rng) * 6);
      const glm::vec3 d = glm::normalize(glm::vec3(u(rng), u(rng), u(rng)) + glm::vec3(1e-3f)) * 0.02f;
      const float slope = std::abs(EvalPrimitives(c, p + d) - EvalPrimitives(c, p)) / 0.02f;
      worst = std::max(worst, slope);
    }
  }
  std::printf("shapes: steepest field slope %.4f\n", worst);
  CHECK(worst <= 1.01f);
}

TEST_CASE("Each primitive kind is 1-Lipschitz")
{
  std::mt19937 rng(5);
  std::uniform_real_distribution<float> u(-1.0f, 1.0f), sz(0.2f, 4.0f);
  for (int kind = 0; kind < 7; ++kind) {
    float worst = 0.0f;
    glm::vec3 worstP(0.0f), worstSize(0.0f);
    for (int n = 0; n < 20000; ++n) {
      const glm::vec3 size(sz(rng), sz(rng), sz(rng));
      const float rounding = kind == 1 || kind == 3 ? std::abs(u(rng)) : 0.0f;
      const glm::vec3 p(u(rng) * 6, u(rng) * 6, u(rng) * 6);
      const glm::vec3 d = glm::normalize(glm::vec3(u(rng), u(rng), u(rng)) + glm::vec3(1e-3f)) * 0.01f;
      const auto k = static_cast<PrimitiveKind>(kind);
      const float slope = std::abs(SdPrimitive(k, size, rounding, p + d) - SdPrimitive(k, size, rounding, p)) / 0.01f;
      if (slope > worst) worst = slope, worstP = p, worstSize = size;
    }
    std::printf("primitive %d: steepest slope %.4f at (%.2f %.2f %.2f) size (%.2f %.2f %.2f)\n", kind, worst, worstP.x, worstP.y, worstP.z,
                worstSize.x, worstSize.y, worstSize.z);
    CHECK(worst <= 1.01f);
  }
}

TEST_CASE("Union, subtract and intersect in list order")
{
  auto eval = [](std::vector<Primitive> prims, glm::vec3 p) { return EvalPrimitives(CompilePrimitives(prims), p); };
  // A hollow ball: rock inside the inner sphere, open in the shell.
  const std::vector<Primitive> hollow{Prim(PrimitiveKind::Sphere, {2, 0, 0}), Prim(PrimitiveKind::Sphere, {1, 0, 0}, {}, CombineOp::Subtract)};
  CHECK(eval(hollow, {0, 0, 0}) == doctest::Approx(1.0f));
  CHECK(eval(hollow, {1.5f, 0, 0}) == doctest::Approx(-0.5f));
  CHECK(eval(hollow, {3, 0, 0}) == doctest::Approx(1.0f));
  // A lens: two spheres' overlap.
  const std::vector<Primitive> lens{Prim(PrimitiveKind::Sphere, {2, 0, 0}, {-1, 0, 0}), Prim(PrimitiveKind::Sphere, {2, 0, 0}, {1, 0, 0}, CombineOp::Intersect)};
  CHECK(eval(lens, {0, 0, 0}) == doctest::Approx(-1.0f));
  CHECK(eval(lens, {-2.5f, 0, 0}) > 0.0f);  // in the left sphere only
  // Smooth union fills the gap between two spheres; sharp doesn't.
  std::vector<Primitive> two{Prim(PrimitiveKind::Sphere, {1, 0, 0}, {-1.1f, 0, 0}), Prim(PrimitiveKind::Sphere, {1, 0, 0}, {1.1f, 0, 0})};
  CHECK(eval(two, {0, 0, 0}) > 0.0f);
  two[1].smooth = 1.0f;
  CHECK(eval(two, {0, 0, 0}) < 0.0f);
  // Subtracting first takes from nothing: still nothing.
  CHECK(eval({Prim(PrimitiveKind::Sphere, {1, 0, 0}, {}, CombineOp::Subtract)}, {0, 0, 0}) > 1e8f);
}

TEST_CASE("Terrain covers the cave by rockThickness and falls away at the slope")
{
  Layout l = OneChamber();
  const Exterior& ex = l.exterior;
  TerrainGrid t;
  t.Build(l);
  REQUIRE(!t.Empty());
  for (float x = -7.5f; x <= 7.5f; x += 0.5f)
    for (float z = -7.5f; z <= 7.5f; z += 0.5f)
      if (x * x + z * z < 7.5f * 7.5f) REQUIRE(t.Height(x, z) >= 8.0f + ex.rockThickness - 1e-3f);
  const float tanS = std::tan(glm::radians(ex.slopeDeg));
  for (float r = 12.0f; r <= 30.0f; r += 2.0f)
    for (int a = 0; a < 16; ++a) {
      const float ang = a * 0.3926991f;
      const float x = r * std::cos(ang), z = r * std::sin(ang);
      const float limit = 8.0f + ex.rockThickness + ex.noiseAmp - (r - 8.0f - 1.5f) * tanS;
      CHECK(t.Height(x, z) <= limit + 0.05f);
    }
  l.exterior.useBaseHeight = true;
  l.exterior.baseHeight = 3.0f;
  l.exterior.noiseAmp = 0.0f;
  t.Build(l);
  CHECK(t.Height(40.0f, 0.0f) == doctest::Approx(3.0f));
}

TEST_CASE("Terrain air field is a lower bound on the distance to the ground")
{
  Layout l = OneChamber();
  l.exterior.noiseAmp = 3.0f;
  TerrainGrid t;
  t.Build(l);
  std::mt19937 rng(7);
  std::uniform_real_distribution<float> u(-25.0f, 25.0f), dy(-4.0f, 4.0f);
  float worst = -1e9f;
  for (int n = 0; n < 300; ++n) {
    const float x = u(rng), z = u(rng);
    const glm::vec3 p(x, t.Height(x, z) + dy(rng), z);
    float best = 1e9f;
    for (float gx = x - 5.0f; gx <= x + 5.0f; gx += 0.1f)
      for (float gz = z - 5.0f; gz <= z + 5.0f; gz += 0.1f) best = std::min(best, glm::distance(p, glm::vec3(gx, t.Height(gx, gz), gz)));
    if (best > 4.5f) continue;
    worst = std::max(worst, std::abs(t.Air(p)) - best);
  }
  std::printf("terrain air: Lipschitz bound %.3f (measured %.3f), worst overestimate %.4f m\n", t.Lipschitz(), t.MeasuredLipschitz(), worst);
  CHECK(t.MeasuredLipschitz() <= t.Lipschitz());
  CHECK(worst <= 0.02f);
}

TEST_CASE("A carve shape with a floor is cut at its own y = 0 and joins a chamber's floor")
{
  Layout l = OneChamber();
  Shape& s = AddShape(l, ShapePreset::Empty);
  s.primitives = {Prim(PrimitiveKind::Sphere, {5, 0, 0})};
  s.pos = {10.0f, 0.0f, 0.0f};  // overlaps the chamber's wall by 3 m
  CaveSdf sdf(l);
  CHECK(sdf.Eval({12.0f, 2.0f, 0.0f}) < 0.0f);   // in the half sphere
  CHECK(sdf.Eval({12.0f, -0.5f, 0.0f}) > 0.0f);  // below its floor
  CHECK(sdf.Eval({10.0f, 4.5f, 0.0f}) < 0.0f);
  CHECK(sdf.Eval({10.0f, 5.5f, 0.0f}) > 0.0f);
  // One flat floor across the junction: no groove, no step.
  for (float x = 4.0f; x <= 13.0f; x += 0.25f) {
    float t = 0.0f;
    REQUIRE(sdf.Raycast({x, 1.5f, 0.0f}, {0, -1, 0}, 5.0f, t));
    CHECK(std::abs(1.5f - t) < 0.03f);
  }
  CHECK(sdf.ElementAt({13.0f, 1.0f, 0.0f}) == s.id);
  // The mesh is closed.
  l.params.voxelSize = 0.5f;
  CaveMesher mesher;
  mesher.Update(l);
  CHECK(OpenEdgePoints(mesher.Chunks()).empty());
}

TEST_CASE("A fill shape is rock, and the cave around it stays closed")
{
  Layout l = OneChamber();
  Shape& s = AddShape(l, ShapePreset::Pillar);
  s.pos = {2.0f, 0.0f, 1.0f};
  CaveSdf sdf(l);
  CHECK(sdf.Eval({2.0f, 3.0f, 1.0f}) > 0.0f);
  CHECK(sdf.Eval({4.0f, 3.0f, 1.0f}) < 0.0f);
  CHECK(sdf.Eval({-3.0f, 3.0f, 0.0f}) < 0.0f);
  CHECK(sdf.ElementAt({3.0f, 3.0f, 1.0f}) == s.id);  // on its surface
  l.params.voxelSize = 0.5f;
  CaveMesher mesher;
  mesher.Update(l);
  CHECK(OpenEdgePoints(mesher.Chunks()).empty());
}

TEST_CASE("A skylight shape opens from the chamber to the sky")
{
  Layout l = OneChamber();
  const Shape& s = AddSkylight(l);
  CaveSdf sdf(l);
  REQUIRE(sdf.Terrain());
  CaveSdf::ShapeInfo info;
  REQUIRE(sdf.FindShape(s.id, info));
  REQUIRE(info.opens);
  CHECK(info.frame.origin.y == doctest::Approx(8.0f).epsilon(0.02));
  CHECK(info.frame.rot[1].y > 0.99f);
  CHECK(std::abs(info.exit.y - 8.0f - l.exterior.rockThickness) <= l.exterior.noiseAmp + 0.5f);
  CHECK(glm::length(glm::vec2(info.exit.x, info.exit.z)) < 0.5f);  // more of it is out where the ground is lower
  for (float y = 4.0f; y <= info.exit.y + 2.0f; y += 0.1f) REQUIRE(sdf.Eval(glm::vec3(0.0f, y, 0.0f)) < 0.0f);
  const float gx = info.exit.x + 10.0f, gz = info.exit.z;
  const float gh = sdf.Terrain()->Height(gx, gz);
  CHECK(sdf.Eval(glm::vec3(gx, gh + 1.0f, gz)) < 0.0f);
  CHECK(sdf.Eval(glm::vec3(gx, gh - 1.0f, gz)) > 0.0f);
  const float fx = info.exit.x + l.exterior.meshRadius + 5.0f;
  CHECK(sdf.Eval(glm::vec3(fx, sdf.Terrain()->Height(fx, gz) + 1.0f, gz)) > 0.0f);
  CHECK(sdf.ElementAt(glm::vec3(0.0f, 10.0f, 0.0f)) == s.id);
}

TEST_CASE("Carver keeps the bend where a skylight meets a dome")
{
  Layout l = OneChamber();
  l.params.voxelSize = .25f;
  l.params.simplifyError = .5f;
  auto& cut = AddSkylight(l);
  cut.blend = .25f;
  cut.primitives.front().pos.x += .31f;  // off the grid, crossing chunk boundaries
  CaveSdf field(l);
  unsigned places = 0, wrong = 0, raw = 0, reduced = 0, borders = 0;
  for (int y : {0, 1}) for (int z : {-1, 0}) for (int x : {-1, 0}) {
    const auto chunk = BuildChunk(field, l.params, {x, y, z}, nullptr, true);
    const auto& result = chunk.mesh;
    raw += chunk.rawTriangles;
    reduced += unsigned(result.indices.size()/3);
    CHECK(chunk.CollisionIndices().size() <= 4096*3);
    auto kept = [&](glm::vec3 p) {
      return std::any_of(result.vertices.begin(), result.vertices.end(),
                         [&](const Vertex& v){ return v.position == p; });
    };
    for (auto p : chunk.lockedVertices) {
      ++borders;
      REQUIRE(kept(p));
    }
    // A triangle across the rim can lie close to the rock and still be lit wrongly. Compare the light it draws with the
    // light of the field, in its middle and halfway along its sides.
    for (size_t i=0; i<result.indices.size(); i+=3) {
      const Vertex* v[3];
      for (unsigned k=0; k<3; ++k) v[k] = &result.vertices[result.indices[i+k]];
      const auto middle = (v[0]->position+v[1]->position+v[2]->position)/3.f;
      if (middle.y < 7 || glm::distance(middle, glm::vec3(0,8,0)) > 2.5f) continue;
      for (const auto& w : {glm::vec3(1/3.f), glm::vec3(.5f,.5f,0), glm::vec3(0,.5f,.5f), glm::vec3(.5f,0,.5f)}) {
        const auto drawn = glm::normalize(v[0]->normal*w.x+v[1]->normal*w.y+v[2]->normal*w.z);
        const auto slope = -field.Gradient(v[0]->position*w.x+v[1]->position*w.y+v[2]->position*w.z, .01f*l.params.voxelSize);
        ++places;
        wrong += glm::dot(drawn, slope) < .94f*glm::length(slope);  // 20 degrees
      }
    }
  }
  MESSAGE("rim: ", places, " places, ", wrong, " lit wrongly, ", reduced, " of ", raw, " triangles");
  CHECK(borders > 0);
  CHECK(places > 1000);
  CHECK(wrong < places/100);
  CHECK(reduced < raw/2);
}

TEST_CASE("A side opening runs out of a wall; a buried shape doesn't open")
{
  Layout l = OneChamber();
  l.chambers[0].autoDomeStart = false;  // vertical walls up to 4 m, top at 12
  l.chambers[0].domeStart = 4.0f;
  l.chambers[0].height = 12.0f;
  Shape& s = AddShape(l, ShapePreset::Skylight);
  s.attach = {AttachKind::Chamber, l.chambers[0].id, 0.25f, 2.0f};
  s.primitives[0].size.y = 14.0f;  // 27 m: through ~20 m of rock
  s.primitives[0].pos.y = 13.0f;
  const uint32_t sid = s.id;  // (AddShape below moves the shapes)
  Shape& buried = AddShape(l, ShapePreset::Alcove);
  buried.attach = {AttachKind::Chamber, l.chambers[0].id, 0.6f, 1.0f};
  CaveSdf sdf(l);
  CaveSdf::ShapeInfo info, alcove;
  REQUIRE(sdf.FindShape(sid, info));
  REQUIRE(sdf.FindShape(buried.id, alcove));
  REQUIRE(info.opens);
  CHECK(!alcove.opens);
  const glm::vec3 dir = info.frame.rot[1];
  CHECK(std::abs(dir.y) < 0.05f);  // a vertical wall: the normal is horizontal
  CHECK(glm::length(glm::vec2(info.frame.origin.x, info.frame.origin.z)) == doctest::Approx(8.0f).epsilon(0.02));
  const float depth = glm::distance(info.frame.origin, info.exit);
  CHECK(depth > 15.0f);
  for (float t = 0.0f; t <= depth; t += 0.1f) REQUIRE(sdf.Eval(info.frame.origin + dir * t) < 0.0f);
  // The alcove: level floor (y = up), recessed into the wall (z outward).
  CHECK(alcove.frame.rot[1].y > 0.999f);
  CHECK(glm::dot(alcove.frame.rot[2], glm::normalize(glm::vec3(alcove.frame.origin.x, 0, alcove.frame.origin.z))) > 0.99f);
  CHECK(sdf.Eval(alcove.frame.ToWorld({0.0f, 1.0f, 1.5f})) < 0.0f);  // in the niche, behind the wall
  CHECK(sdf.Eval(alcove.frame.ToWorld({0.0f, -0.5f, 1.5f})) > 0.0f);  // under its floor
  // Exactly one exterior patch.
  int patches = 0;
  for (const SdfElement& e : sdf.Elements()) patches += (e.id & kExteriorIdBit) ? 1 : 0;
  CHECK(patches == 1);
}

TEST_CASE("Shapes leave the field unchanged away from them, and follow their chamber")
{
  Layout plain = MakeSpikeLayout();
  CaveSdf a(plain);
  CHECK(a.Terrain() == nullptr);
  CHECK(a.Elements().size() == plain.chambers.size() + plain.passages.size());

  Layout shaped = plain;
  AddSkylight(shaped);
  Shape& pillar = AddShape(shaped, ShapePreset::Pillar);
  pillar.pos = shaped.chambers[1].pos + glm::vec3(2, 0, 0);
  CaveSdf b(shaped);
  REQUIRE(b.Elements().size() == a.Elements().size() + 3);  // skylight + its exterior patch + pillar
  std::mt19937 rng(3);
  const Aabb box = a.Bounds();
  int compared = 0;
  for (int n = 0; n < 2000; ++n) {
    const glm::vec3 p(std::uniform_real_distribution<float>(box.min.x, box.max.x)(rng),
                      std::uniform_real_distribution<float>(box.min.y, box.max.y)(rng),
                      std::uniform_real_distribution<float>(box.min.z, box.max.z)(rng));
    bool near = false;
    for (size_t i = a.Elements().size(); i < b.Elements().size(); ++i) near |= b.Elements()[i].inflated.Distance(p) <= 0.0f;
    if (near) continue;
    ++compared;
    const float va = a.Eval(p), vb = b.Eval(p);
    REQUIRE((va < 0.0f) == (vb < 0.0f));
    if (va < 0.5f) REQUIRE(vb == va);
  }
  CHECK(compared > 500);

  ShapeFrame before, after;
  REQUIRE(ShapeFrameOf(shaped, shaped.shapes[0], before));
  shaped.chambers[0].pos += glm::vec3(5.0f, 1.0f, 0.0f);
  REQUIRE(ShapeFrameOf(shaped, shaped.shapes[0], after));
  CHECK(glm::distance(after.origin - before.origin, glm::vec3(5.0f, 1.0f, 0.0f)) < 1e-3f);
  // Its chamber gone: no frame (the editor detaches it first).
  shaped.chambers.erase(shaped.chambers.begin());
  CHECK(!ShapeFrameOf(shaped, shaped.shapes[0], after));
}

TEST_CASE("Shape frames round-trip through pos and rotation")
{
  Layout l = OneChamber();
  Shape s = MakeShapePreset(ShapePreset::Alcove);
  s.attach = {AttachKind::Chamber, l.chambers[0].id, 0.3f, 2.0f};
  s.alignToNormal = true;
  ShapeFrame attach;
  REQUIRE(ShapeAttachFrame(l, s, attach));
  ShapeFrame want;
  want.origin = {1.0f, 3.0f, -2.0f};
  want.rot = RotationFromEulerDeg({20.0f, -70.0f, 35.0f});
  SetShapeWorldFrame(s, attach, want);
  ShapeFrame got;
  REQUIRE(ShapeFrameOf(l, s, got));
  CHECK(glm::distance(got.origin, want.origin) < 1e-4f);
  for (int i = 0; i < 3; ++i) CHECK(glm::distance(got.rot[i], want.rot[i]) < 1e-4f);
}

TEST_CASE("Surface attach round-trips a point on the wall")
{
  Layout l = MakeSpikeLayout();
  const Chamber& c = l.chambers[0];
  for (float s : {0.1f, 0.4f, 0.8f})
    for (float hgt : {1.0f, 3.0f}) {
      glm::vec3 p, n;
      REQUIRE(SurfacePoint(l, {AttachKind::Chamber, c.id, s, hgt}, 0.0f, p, n));
      float around = 0.0f;
      const Attach back = SurfaceAttach(l, AttachKind::Chamber, c.id, p, around);
      CHECK(back.s == doctest::Approx(s).epsilon(0.01));
      CHECK(back.height == doctest::Approx(hgt).epsilon(0.02));
    }
  const Passage& p = l.passages[0];
  glm::vec3 q, n;
  REQUIRE(SurfacePoint(l, {AttachKind::Passage, p.id, 4.0f, 0.0f}, 90.0f, q, n));
  CHECK(n.y > 0.9f);
  float around = 0.0f;
  const Attach back = SurfaceAttach(l, AttachKind::Passage, p.id, q, around);
  CHECK(back.s == doctest::Approx(4.0f).epsilon(0.05));
  CHECK(around == doctest::Approx(90.0f).epsilon(0.05));
}

TEST_CASE("A cave with an opening meshes closed except the exterior patch's outer ring")
{
  Layout l = OneChamber();
  l.params.voxelSize = 0.5f;
  l.exterior.meshRadius = 10.0f;
  AddSkylight(l);
  CaveMesher mesher;
  mesher.Update(l);
  CaveSdf sdf(l);
  CaveSdf::ShapeInfo info;
  REQUIRE(sdf.FindShape(l.shapes[0].id, info));
  const std::vector<glm::vec3> open = OpenEdgePoints(mesher.Chunks());
  CHECK(!open.empty());
  float worst = 0.0f, lowest = 1e9f;
  for (const glm::vec3& p : open) {
    worst = std::max(worst, std::abs(glm::distance(p, info.patchCenter) - l.exterior.meshRadius));
    lowest = std::min(lowest, p.y);
  }
  std::printf("opening mesh: %zu open edge ends, worst %.3f m off the ring, lowest at y %.2f\n", open.size(), worst, lowest);
  CHECK(worst <= 3.0f * l.params.voxelSize);
  CHECK(lowest > 8.0f);
}

TEST_CASE("Editing shapes rebuilds the same chunks as a full build")
{
  Layout l = OneChamber();
  l.params.voxelSize = 0.5f;
  l.exterior.meshRadius = 10.0f;
  AddSkylight(l);
  Shape& alcove = AddShape(l, ShapePreset::Alcove);
  alcove.attach = {AttachKind::Chamber, l.chambers[0].id, 0.5f, 1.0f};
  CaveMesher incremental;
  incremental.Update(l);
  auto check = [&](const char* what) {
    const RegenStats s = incremental.Update(l);
    std::printf("shape edit (%s): %d chunks rebuilt\n", what, s.chunksRebuilt);
    CHECK(s.chunksRebuilt > 0);
    CaveMesher fresh;
    fresh.Update(l);
    REQUIRE(fresh.Chunks().size() == incremental.Chunks().size());
    for (const auto& [key, chunk] : fresh.Chunks()) {
      auto it = incremental.Chunks().find(key);
      REQUIRE(it != incremental.Chunks().end());
      CHECK(it->second.mesh.indices == chunk.mesh.indices);
    }
  };
  l.shapes[0].primitives[0].size.x = 2.0f;
  check("radius");
  l.shapes[1].primitives.push_back(Prim(PrimitiveKind::Box, {0.5f, 3, 0.5f}, {0, 0, 0.8f}, CombineOp::Subtract, 0.2f));
  check("subtract a box");
  l.shapes[1].mode = ShapeMode::Fill;
  check("to fill");
  l.shapes[1].attach.s = 0.7f;
  check("moved along the wall");
  FootprintToPoints(l.chambers[0], 12);
  check("to points");
  l.chambers[0].footprint[3] *= 1.3f;
  check("footprint point");
  l.exterior.rockThickness = 8.0f;
  check("rock thickness");
  l.shapes.clear();
  check("removed");
}

TEST_CASE("Version 1 holes load as capsule shapes")
{
  Layout l = OneChamber();
  const std::filesystem::path path = std::filesystem::temp_directory_path() / "cave_test_holes_v1.json";
  json j = l;
  j["version"] = 1;
  j.erase("shapes");
  j["holes"] = json::parse(R"([{"id": 7, "name": "Old", "attach": {"kind": "Chamber", "id": 1, "s": 0.2, "height": 100.0},
                               "aroundDeg": 90.0, "autoDir": true, "radius": 1.75, "points": []}])");
  std::ofstream(path) << j.dump();
  Layout loaded;
  std::string error;
  REQUIRE(LoadLayout(path.string(), loaded, &error));
  std::filesystem::remove(path);
  CHECK(loaded.version == 3);
  REQUIRE(loaded.shapes.size() == 1);
  const Shape& s = loaded.shapes[0];
  CHECK(s.id == 7);
  CHECK(loaded.nextId > 7);
  CHECK(s.name == "Old");
  CHECK(s.mode == ShapeMode::Carve);
  CHECK(!s.floorCut);
  CHECK(s.attach.kind == AttachKind::Chamber);
  REQUIRE(s.primitives.size() == 2);  // 1 m inside the cave to the surface, then out past the ground
  for (const Primitive& p : s.primitives) {
    CHECK(p.kind == PrimitiveKind::Capsule);
    CHECK(p.size.x == doctest::Approx(1.75f));
  }
  CaveSdf sdf(loaded);
  CaveSdf::ShapeInfo info;
  REQUIRE(sdf.FindShape(7, info));
  CHECK(info.opens);
  for (float y = 4.0f; y <= info.exit.y + 1.5f; y += 0.1f) REQUIRE(sdf.Eval(glm::vec3(0.0f, y, 0.0f)) < 0.0f);
  CHECK(sdf.Eval(glm::vec3(2.2f, 11.0f, 0.0f)) > 0.0f);  // rock beside the tube
}

TEST_CASE("An exposed chamber has independent wall, floor and roof thickness")
{
  Layout l = OneChamber();
  l.params.noiseAmp = 0;
  auto& shell = l.chambers.front().shell;
  shell.mode = RockMode::Exposed;
  shell.variation = 0;
  CaveSdf sdf(l);
  CHECK(sdf.Eval({0, 2, 0}) < 0);
  CHECK(sdf.Eval({10, 2, 0}) > 0);
  CHECK(sdf.Eval({12, 2, 0}) < 0);
  CHECK(sdf.Eval({0, -3, 0}) > 0);
  CHECK(sdf.Eval({0, -5, 0}) < 0);
  CHECK(sdf.Eval({0, 13, 0}) > 0);
  CHECK(sdf.Eval({0, 15, 0}) < 0);
  float t = 0;
  REQUIRE(sdf.Raycast({18, 2, 0}, {-1, 0, 0}, 30, t));
  CHECK(t == doctest::Approx(7).epsilon(.01));
}

TEST_CASE("A horizontal cylinder opens through a finite wall and seals with increased cover")
{
  auto l = OneChamber();
  l.params.voxelSize = .5f;
  l.params.noiseAmp = 0;
  auto& shell = l.chambers.front().shell;
  shell.mode = RockMode::Exposed;
  shell.variation = 0;
  auto& cut = AddShape(l, ShapePreset::Cylinder);
  cut.pos = {8, 2, 0};
  cut.rotationDeg.z = -90;
  CaveSdf sdf(l);
  CaveSdf::ShapeInfo info;
  REQUIRE(sdf.FindShape(cut.id, info));
  CHECK(info.opens);
  float t = 0;
  CHECK_FALSE(sdf.Raycast({0, 2, 0}, {1, 0, 0}, 20, t));
  CaveMesher mesh;
  mesh.Update(l);
  CHECK_FALSE(mesh.Chunks().empty());
  CHECK(OpenEdgePoints(mesh.Chunks()).empty());
  shell.wall = 7;
  CaveSdf sealed(l);
  REQUIRE(sealed.FindShape(cut.id, info));
  CHECK_FALSE(info.opens);
  CHECK(sealed.Eval({14, 2, 0}) > 0);
}

TEST_CASE("A curved free path carves an exit and round trips")
{
  auto l = OneChamber();
  l.chambers[0].shell.mode = RockMode::Exposed;
  auto& path = AddShape(l, ShapePreset::Path);
  path.pathPoints = {{6, 2, 0}, {9, 2, 2}, {14, 2, 2}};
  auto saved = cave::json(l).get<Layout>();
  REQUIRE(saved.shapes.front().pathPoints == path.pathPoints);
  CaveSdf sdf(saved);
  CHECK(sdf.Eval({9, 2, 2}) < 0);
  CaveSdf::ShapeInfo info;
  REQUIRE(sdf.FindShape(path.id, info));
  CHECK(info.opens);
}

TEST_CASE("Buried and exposed rock can coexist with an exposed passage")
{
  auto l = OneChamber();
  auto& buried = l.chambers.front();
  buried.pos.x = -40;
  Chamber exposed;
  exposed.shell.mode = RockMode::Exposed;
  exposed.id = l.NewId();
  l.chambers.push_back(exposed);
  Passage passage;
  passage.id = l.NewId();
  passage.shell.mode = RockMode::Exposed;
  passage.points = {{{0, 0, 0}, 3, 3}, {{20, 0, 0}, 3, 3}};
  l.passages.push_back(passage);
  CaveSdf sdf(l);
  REQUIRE(sdf.Terrain());
  CHECK(sdf.Eval({-40, 10, 0}) > 0);
  CHECK(sdf.Eval({15, 1, 0}) < 0);
  CHECK(sdf.Eval({15, 1, 3}) > 0);
  CHECK(sdf.Eval({15, 1, 8}) < 0);
}
