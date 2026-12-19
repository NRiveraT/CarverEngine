// A long run of mixed edits, as in an editor session: after each, the
// incremental rebuild must give exactly the chunks a fresh build gives (a
// chunk left stale next to a rebuilt one leaves a crack in the shell, and the
// sun's shadow map sees through cracks). CAVE_EDIT_LAYOUT=<file> runs it on a
// saved layout instead of the built-in one.
#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/Route.h>
#include <carver/Shapes.h>

#include <cstdio>
#include <cstdlib>
#include <random>

using namespace cave;
using namespace cave::carver;

namespace {

Layout TwoChambers()
{
  Layout l;
  for (int i = 0; i < 2; ++i) {
    Chamber c;
    c.id = l.NewId();
    c.name = i == 0 ? "A" : "B";
    c.pos = glm::vec3(i * 30.0f, 0.0f, i * -8.0f);
    l.chambers.push_back(c);
  }
  l.passages.push_back(MakePassage(l, l.chambers[0], l.chambers[1]));
  return l;
}

// Chunks with different triangles or vertex positions than the fresh build.
int Mismatches(const CaveMesher& a, const CaveMesher& fresh)
{
  int bad = 0;
  if (a.Chunks().size() != fresh.Chunks().size()) ++bad;
  for (const auto& [key, chunk] : fresh.Chunks()) {
    auto it = a.Chunks().find(key);
    if (it == a.Chunks().end()) {
      ++bad;
      continue;
    }
    const MeshData& m = it->second.mesh;
    bool same = m.indices == chunk.mesh.indices && m.vertices.size() == chunk.mesh.vertices.size();
    for (size_t i = 0; same && i < m.vertices.size(); ++i) same = m.vertices[i].position == chunk.mesh.vertices[i].position;
    if (!same) ++bad;
  }
  return bad;
}

}  // namespace

TEST_CASE("A long run of mixed edits rebuilds the same chunks as a full build")
{
  Layout l = TwoChambers();
  if (const char* path = std::getenv("CAVE_EDIT_LAYOUT")) REQUIRE(LoadLayout(path, l));
  REQUIRE(!l.chambers.empty());
  std::mt19937 rng(7);
  std::uniform_real_distribution<float> u(-1.0f, 1.0f);
  CaveMesher incremental;
  incremental.Update(l);
#ifdef NDEBUG
  constexpr int kSteps = 24;
#else
  constexpr int kSteps = 6;  // Debug builds the cave ~10x slower
#endif
  for (int step = 0; step < kSteps; ++step) {
    Chamber& c = l.chambers[rng() % l.chambers.size()];
    const char* what = "";
    switch (step % 6) {
    case 0:
      c.pos += glm::vec3(u(rng) * 2.0f, 0.0f, u(rng) * 2.0f);
      what = "move a chamber";
      break;
    case 1:
      c.radius = std::max(4.0f, c.radius + u(rng) * 1.5f);
      what = "resize a chamber";
      break;
    case 2: {  // a free shaft or skylight up through the ground
      Shape s = MakeShapePreset(rng() % 2 ? ShapePreset::Shaft : ShapePreset::Skylight);
      s.id = l.NewId();
      s.alignToNormal = false;
      s.pos = c.pos + glm::vec3(u(rng) * 3.0f, c.height * 0.5f, u(rng) * 3.0f);
      l.shapes.push_back(s);
      what = "add an opening";
      break;
    }
    case 3:
      if (!l.shapes.empty()) l.shapes.back().pos += glm::vec3(u(rng) * 2.0f, 0.0f, u(rng) * 2.0f);
      what = "move a shape";
      break;
    case 4:
      if (!l.passages.empty() && !l.passages[0].points.empty()) l.passages[0].points[0].pos += glm::vec3(u(rng), u(rng) * 0.5f, u(rng));
      what = "move a passage point";
      break;
    case 5:
      if (l.shapes.size() > 1 && rng() % 2) l.shapes.erase(l.shapes.begin());
      else c.height = std::max(5.0f, c.height + u(rng));
      what = "remove a shape / chamber height";
      break;
    }
    const RegenStats s = incremental.Update(l);
    CaveMesher fresh;
    fresh.Update(l);
    const int bad = Mismatches(incremental, fresh);
    if (bad) std::printf("edit %d (%s): %d chunks differ from a full build (%d rebuilt)\n", step, what, bad, s.chunksRebuilt);
    CHECK(bad == 0);
  }
}
