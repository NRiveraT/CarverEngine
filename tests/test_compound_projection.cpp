#include <doctest/doctest.h>
#include <carver/CompoundProjection.h>
#include <carver/SculptProjection.h>

using namespace cave::carver;

namespace {
Shape SculptedPair()
{
  Shape s;
  s.mode=ShapeMode::Fill;
  s.primitives.resize(2);
  for (auto& part:s.primitives) {
    part.kind=PrimitiveKind::Box;
    part.size=glm::vec3(.5f);
    part.smooth=0;
  }
  s.primitives[0].pos.x=-.5f;
  s.primitives[1].pos.x=.75f;
  s.sculpt.spacing=.125f;
  auto& block=s.sculpt.blocks.emplace_back();
  block.values[0]=256;
  block.values[2]=-128;
  return s;
}
} // namespace

TEST_CASE("Editing one compound member splits shared blocks without requantizing detail")
{
  const auto source=SculptedPair();
  auto moved=source;
  moved.primitives[1].pos.x+=2.f;
  REQUIRE(ReprojectCompound(source,moved));
  REQUIRE(moved.sculpt.blocks.size()==2);
  const SculptField result(moved.sculpt);
  CHECK(result.Sample({0,0,0})==doctest::Approx(.0625f));
  CHECK(result.Sample({.25f,0,0})==0.f);
  CHECK(result.Sample({2.25f,0,0})==doctest::Approx(-.03125f));
  auto restored=moved;
  restored.primitives=source.primitives;
  REQUIRE(ReprojectCompound(moved,restored));
  const SculptField back(restored.sculpt);
  CHECK(back.Sample({0,0,0})==doctest::Approx(.0625f));
  CHECK(back.Sample({.25f,0,0})==doctest::Approx(-.03125f));
}

TEST_CASE("The exposed cutter surface follows a rotated nonuniform edit")
{
  auto s=SculptedPair();
  s.primitives[0].size=glm::vec3(5);
  auto& cut=s.primitives[1];
  cut.kind=PrimitiveKind::Sphere;
  cut.op=CombineOp::Subtract;
  cut.pos=glm::vec3(0);
  cut.size=glm::vec3(1);
  s.sculpt.blocks[0].x=2;
  s.sculpt.blocks[0].values[2]=0;
  auto moved=s;
  moved.primitives[1].stretch.x=2.f;
  moved.primitives[1].rotationDeg.z=90.f;
  moved.primitives[1].pos.x=1.f;
  REQUIRE(ReprojectCompound(s,moved));
  const SculptField result(moved.sculpt);
  CHECK(result.Sample({1,0,0})==0.f);
  CHECK(result.Sample({1,2,0})==doctest::Approx(.0625f));
}

TEST_CASE("Overwritten or shared detail and changed topology leave the sculpt intact")
{
  auto s=SculptedPair();
  SUBCASE("a different component covers a stationary node") {
    auto moved=s;
    moved.primitives[1].pos.x=.25f;
    CHECK_FALSE(ReprojectCompound(s,moved));
    CHECK(moved.sculpt.blocks==s.sculpt.blocks);
    CHECK(moved.sculpt.grids==s.sculpt.grids);
  }
  SUBCASE("a join blends both operands") {
    s.primitives[1].smooth=.5f;
    auto moved=s;
    moved.primitives[1].pos.x+=2.f;
    CHECK_FALSE(ReprojectCompound(s,moved));
    CHECK(moved.sculpt.blocks==s.sculpt.blocks);
  }
  SUBCASE("the original owner was deleted") {
    auto moved=s;
    moved.primitives.pop_back();
    CHECK_FALSE(ReprojectCompound(s,moved));
    CHECK(moved.sculpt.blocks==s.sculpt.blocks);
  }
}

TEST_CASE("A compound split observes the shared level cap and skips a whole-object scale")
{
  auto before=NewWorld();
  auto& shape=before.shapes.emplace_back(SculptedPair());
  shape.id=before.NewId();
  auto edited=before;
  SUBCASE("a split cannot displace an existing world stroke") {
    edited.sculpt.spacing=.125f;
    for (int x=0;x<int(SculptLayer::limit)-1;++x) {
      auto& block=edited.sculpt.blocks.emplace_back();
      block.x=x;
      block.values[0]=1;
    }
    edited.shapes.front().primitives[1].pos.x+=2;
    const auto report=ReprojectSculpts(before,edited);
    CHECK(report.skipped==1);
    CHECK(report.firstSkipped==shape.id);
    CHECK(edited.shapes.front().sculpt.blocks==shape.sculpt.blocks);
    CHECK(edited.SculptBlockCount()==SculptLayer::limit);
  }
  SUBCASE("a resize has already carried the strokes") {
    auto& resized=edited.shapes.front();
    ResizeCompound(resized,{2,1,3});
    const auto report=ReprojectSculpts(before,edited);
    CHECK(report.skipped==0);
    CHECK(report.transferred==0);
    CHECK(SculptField(resized.sculpt).Sample({.5f,0,0})==doctest::Approx(-.03125f));
  }
}
