#include <doctest/doctest.h>

#include <carver/Checks.h>
#include <carver/PassageGeometry.h>
#include <carver/Sdf.h>
#include <carver/Shapes.h>

#include <cstdio>
#include <memory>

using namespace cave;
using namespace cave::carver;

namespace {

CheckReport Check(const Layout& l, const glm::vec3& start)
{
  CheckInput in;
  in.layout = l;
  in.sdf = std::make_shared<CaveSdf>(l);
  in.playerStart = start;
  CheckReport r = RunChecks(in);
  for (const CheckIssue& i : r.issues) MESSAGE(IssueKindName(i.kind), ": ", i.text);
  return r;
}

int Count(const CheckReport& r, IssueKind kind, uint32_t element = 0)
{
  int n = 0;
  for (const CheckIssue& i : r.issues)
    if (i.kind == kind && (element == 0 || std::find(i.elements.begin(), i.elements.end(), element) != i.elements.end())) ++n;
  return n;
}

const glm::vec3 kStartA{0.0f, 0.1f, 0.0f};  // the spike's chamber A floor centre

// A passage on its own (no chambers): through the points, 3 x 3 m.
Layout FreePassage(std::vector<glm::vec3> points)
{
  Layout l;
  Passage p;
  p.id = l.NewId();
  for (const glm::vec3& v : points) p.points.push_back({v, 3.0f, 3.0f});
  l.passages.push_back(p);
  return l;
}

}  // namespace

TEST_CASE("Checks: the spike layout is one space with no issues")
{
  const Layout l = MakeSpikeLayout();
  const CheckReport r = Check(l, kStartA);
  CHECK_FALSE(r.cancelled);
  CHECK(r.components == 1);
  CHECK(r.startComponent == 0);
  CHECK(r.issues.empty());
  REQUIRE(r.reachable.size() == 3);
  for (const auto& [id, ok] : r.reachable) CHECK(ok);
  CHECK(r.volume > 2000.0f);
  REQUIRE(r.chambers.size() == 2);
  CHECK(r.chambers[0].floorArea == doctest::Approx(3.14159f * 64.0f).epsilon(0.01));
}

TEST_CASE("Checks: without the passage, chamber B is cut off")
{
  Layout l = MakeSpikeLayout();
  l.passages.clear();
  const CheckReport r = Check(l, kStartA);
  CHECK(r.components == 2);
  CHECK(Count(r, IssueKind::Isolated, l.chambers[1].id) == 1);
  CHECK(Count(r, IssueKind::Isolated, l.chambers[0].id) == 0);
}

TEST_CASE("Checks: the player start outside the cave is an error")
{
  const CheckReport r = Check(MakeSpikeLayout(), glm::vec3(0.0f, 50.0f, 0.0f));
  CHECK(r.startComponent == -1);
  CHECK(Count(r, IssueKind::NoStart) == 1);
  CHECK(Count(r, IssueKind::Isolated) == 0);  // judged against the largest space instead
}

TEST_CASE("Checks: a passage through a chamber it isn't attached to")
{
  Layout l = MakeSpikeLayout();
  const std::vector<PassagePoint> path = PassagePath(l, l.passages[0]);
  Chamber c;
  c.id = l.NewId();
  c.name = "C";
  c.radius = 4.0f;
  c.height = 5.0f;
  c.pos = path[path.size() / 2].pos - glm::vec3(0.0f, 1.0f, 0.0f);
  l.chambers.push_back(c);
  const CheckReport r = Check(l, kStartA);
  CHECK(r.components == 1);
  CHECK(Count(r, IssueKind::Touches, c.id) == 1);
  CHECK(Count(r, IssueKind::Touches, l.passages[0].id) == 1);
  CHECK(Count(r, IssueKind::Isolated) == 0);
}

TEST_CASE("Checks: a fill across the passage blocks it")
{
  Layout l = MakeSpikeLayout();
  const std::vector<CenterlineSample> S = SampleCenterline(PassagePath(l, l.passages[0]), 0.5f);
  Shape s;
  s.id = l.NewId();
  s.name = "Plug";
  s.mode = ShapeMode::Fill;
  s.pos = CenterlineAt(S, S.back().dist * 0.5f).p;
  Primitive sphere;
  sphere.size = glm::vec3(4.0f);
  s.primitives.push_back(sphere);
  l.shapes.push_back(s);
  const CheckReport r = Check(l, kStartA);
  CHECK(r.components == 2);
  CHECK(Count(r, IssueKind::Isolated, l.chambers[1].id) == 1);
  CHECK(Count(r, IssueKind::Split, l.passages[0].id) == 1);
  CHECK(Count(r, IssueKind::TooNarrow, l.passages[0].id) == 1);  // blocked on its centre line
}

TEST_CASE("Checks: a fill at a passage mouth seals it from the chamber")
{
  Layout l = MakeSpikeLayout();
  const std::vector<CenterlineSample> S = SampleCenterline(PassagePath(l, l.passages[0]), 0.5f);
  Shape s;
  s.id = l.NewId();
  s.mode = ShapeMode::Fill;
  s.pos = CenterlineAt(S, S.back().dist - kInside - 1.0f).p;  // just inside B's mouth
  Primitive plug;
  plug.size = glm::vec3(3.5f);  // the whole 3 x 3 m section
  s.primitives.push_back(plug);
  l.shapes.push_back(s);
  const CheckReport r = Check(l, kStartA);
  CHECK(Count(r, IssueKind::Sealed, l.chambers[1].id) == 1);
  CHECK(Count(r, IssueKind::Isolated, l.chambers[1].id) == 1);
}

TEST_CASE("Checks: a skylight is a planned opening")
{
  Layout l;
  Chamber c;
  c.id = l.NewId();
  l.chambers.push_back(c);
  Shape s = MakeShapePreset(ShapePreset::Skylight);
  s.id = l.NewId();
  s.attach = {AttachKind::Chamber, c.id, 0.0f, 100.0f};
  l.shapes.push_back(s);
  const CheckReport r = Check(l, glm::vec3(0.0f, 0.1f, 0.0f));
  CHECK(r.openings == 1);
  CHECK(r.components == 1);
  CHECK(Count(r, IssueKind::UnplannedOpening) == 0);
  CHECK(Count(r, IssueKind::ThinRock) == 0);
  CHECK(Count(r, IssueKind::Isolated) == 0);
}

TEST_CASE("Checks: a tunnel with free ends may open to the outside")
{
  Layout l = NewWorld();
  Shape hill = MakeShapePreset(ShapePreset::Box);
  hill.id = l.NewId();
  hill.mode = ShapeMode::Fill;
  hill.primitives.front().size = glm::vec3(6.0f);
  l.shapes.push_back(hill);
  Passage p;
  p.id = l.NewId();
  p.points = {{{-9, -2, 0}, 2, 2.5f}, {{9, -2, 0}, 2, 2.5f}};
  l.passages.push_back(p);
  const CheckReport r = Check(l, glm::vec3(0.0f, -1.9f, 0.0f));
  CHECK(Count(r, IssueKind::UnplannedOpening) == 0);
  CHECK(Count(r, IssueKind::ThinRock) == 0);
}

TEST_CASE("Checks: thin rock between two separate chambers")
{
  Layout l;
  Chamber a, b;
  a.id = l.NewId();
  b.id = l.NewId();
  b.pos = {16.3f, 0.0f, 0.0f};  // walls 0.3 m apart
  l.chambers = {a, b};
  const CheckReport r = Check(l, glm::vec3(0.0f, 0.1f, 0.0f));
  CHECK(r.components == 2);
  CHECK(Count(r, IssueKind::ThinRock) == 1);
  CHECK(Count(r, IssueKind::Isolated, b.id) == 1);
  for (const CheckIssue& i : r.issues)
    if (i.kind == IssueKind::ThinRock) CHECK(std::abs(i.pos.x - 8.15f) < 0.5f);

  // 2 m apart: no warning.
  l.chambers[1].pos.x = 18.0f;
  CHECK(Count(Check(l, glm::vec3(0.0f, 0.1f, 0.0f)), IssueKind::ThinRock) == 0);
}

TEST_CASE("Checks: passage length and walk time")
{
  const Layout l = MakeSpikeLayout();
  const CheckReport r = Check(l, kStartA);
  REQUIRE(r.passages.size() == 1);
  const std::vector<CenterlineSample> S = SampleCenterline(PassagePath(l, l.passages[0]), 0.05f);
  const float mouthToMouth = S.back().dist - 2.0f * kInside;
  CHECK(r.passages[0].length == doctest::Approx(mouthToMouth).epsilon(0.01));
  CHECK(r.passages[0].walkSeconds == doctest::Approx(r.passages[0].length / PlayerDims{}.walkSpeed));
  CHECK(r.totalLength == doctest::Approx(r.passages[0].length));
  // 2.5 m wide, 2.8 m high in the middle; 3 x 3 at the ends.
  CHECK(r.passages[0].minHeight > 2.6f);
  CHECK(r.passages[0].minHeight < 3.1f);
  CHECK(r.passages[0].minWidth > 1.5f);
  CHECK(r.passages[0].maxSlopeDeg < 15.0f);  // 1 m up over ~10 m, between level lead-ins
}

Severity LowSeverity(const CheckReport& r, uint32_t id)
{
  for (const CheckIssue& i : r.issues)
    if (i.kind == IssueKind::TooLow && !i.elements.empty() && i.elements[0] == id) return i.severity;
  return Severity::Info;
}

TEST_CASE("Checks: a passage lower than standing but not crouching is crouch only")
{
  Layout l = MakeSpikeLayout();
  Passage& p = l.passages[0];
  p.height = 1.5f;
  for (PassagePoint& pt : p.points) pt.height = 1.5f;
  const CheckReport r = Check(l, kStartA);  // PlayerDims{}: 1.8 m standing, 1.1 m crouched
  CHECK(Count(r, IssueKind::TooLow, p.id) == 1);
  CHECK(LowSeverity(r, p.id) == Severity::Warning);
  REQUIRE(r.passages.size() == 1);
  CHECK(r.passages[0].minHeight < 1.6f);
}

TEST_CASE("Checks: a passage too low even crouching")
{
  Layout l = MakeSpikeLayout();
  Passage& p = l.passages[0];
  p.height = 0.9f;
  for (PassagePoint& pt : p.points) pt.height = 0.9f;
  const CheckReport r = Check(l, kStartA);
  CHECK(Count(r, IssueKind::TooLow, p.id) == 1);
  CHECK(LowSeverity(r, p.id) == Severity::Error);
}

TEST_CASE("Checks: a steep passage")
{
  Layout l = MakeSpikeLayout();
  l.passages[0].points[0].pos.y += 12.0f;
  const CheckReport r = Check(l, kStartA);
  CHECK(Count(r, IssueKind::Steep, l.passages[0].id) == 1);
  REQUIRE(r.passages.size() == 1);
  CHECK(r.passages[0].maxSlopeDeg > 35.0f);
}

TEST_CASE("Checks: the view along a passage is shorter round a bend")
{
  const CheckReport straight = Check(FreePassage({{0, 0, 0}, {20, 0, 0}, {40, 0, 0}}), glm::vec3(2.0f, 0.1f, 0.0f));
  const CheckReport bend = Check(FreePassage({{0, 0, 0}, {20, 0, 0}, {20, 0, 20}}), glm::vec3(2.0f, 0.1f, 0.0f));
  REQUIRE(straight.passages.size() == 1);
  REQUIRE(bend.passages.size() == 1);
  CHECK(straight.passages[0].minSight < 0.0f);  // nothing blocks it
  CHECK(bend.passages[0].minSight > 0.0f);
  CHECK(bend.passages[0].minSight < 15.0f);
  CHECK(straight.issues.empty());
}

TEST_CASE("Checks: cancelling returns early")
{
  CheckInput in;
  in.layout = MakeSpikeLayout();
  in.sdf = std::make_shared<CaveSdf>(in.layout);
  std::atomic<bool> cancel{true};
  const CheckReport r = RunChecks(in, &cancel);
  CHECK(r.cancelled);
}

