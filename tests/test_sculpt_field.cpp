#include <doctest/doctest.h>
#include <carver/SculptField.h>

#include <limits>
#include <stdexcept>

using namespace cave::carver;

namespace {
using Edit=SculptField::Change;
using Outcome=SculptField::Result;
SculptField MakeSculpt(float spacing=.25f)
{
  SculptLayer layer;
  layer.spacing=spacing;
  return SculptField(layer);
}
} // namespace

TEST_CASE("Sculpt blocks interpolate across signed coordinates and combine detail bands")
{
  auto field=MakeSculpt();
  CHECK(field.Empty());
  CHECK(field.Level(1.5f)==0);
  CHECK(field.Level(1.51f)==1);
  CHECK(MakeSculpt(.001f).Pitch(MakeSculpt(.001f).Level(32.f))>=32.f/6.f);

  const Edit across[]={{{-1,0,0},.25f},{{0,0,0},.75f},{{-4,-4,-4},-.25f}};
  REQUIRE(field.Apply(0,across,3)==Outcome::Changed);
  REQUIRE(field.Data().blocks.size()==3);
  CHECK(field.Sample({-.125f,0,0})==doctest::Approx(.5f));
  CHECK(field.Sample({-.125f,.125f,.125f})==doctest::Approx(.125f));
  CHECK(field.Sample({-1,-1,-1})==doctest::Approx(-.25f));
  CHECK(field.Sample({-1.25f,-1,-1})==0.f);

  const Edit broad[]={{{0,0,0},-.5f}};
  REQUIRE(field.Apply(1,broad,4)==Outcome::Changed);
  CHECK(field.Sample({0,0,0})==doctest::Approx(.25f));
  CHECK(field.Sample({-.125f,0,0})==doctest::Approx(.125f));
}

TEST_CASE("Repeated brush motion edits the same sparse storage without consuming objects")
{
  auto field=MakeSculpt();
  const Edit add[]={{{0,0,0},.25f/512.f}};
  for (int pass=0;pass<5000;++pass) REQUIRE(field.Apply(0,add,1)==Outcome::Changed);
  REQUIRE(field.Data().blocks.size()==1);
  CHECK(field.Sample({0,0,0})==doctest::Approx(5000.f*.25f/512.f));
  auto level=NewWorld();
  level.sculpt=field.Data();
  CHECK(level.SculptBlockCount()==1);
  CHECK(level.shapes.empty());
  CHECK(level.PrimitiveCount()==0);
}

TEST_CASE("A rejected sculpt dab is atomic and an erased block frees its allowance")
{
  auto field=MakeSculpt();
  const Edit seed[]={{{0,0,0},.25f}};
  REQUIRE(field.Apply(0,seed,1)==Outcome::Changed);
  const auto before=field.Data().blocks;
  const Edit overBudget[]={{{0,0,0},.25f},{{4,0,0},.25f}};
  CHECK(field.Apply(0,overBudget,1)==Outcome::Full);
  const Edit overflow[]={{{0,0,0},.25f},{{1,0,0},16.f}};
  CHECK(field.Apply(0,overflow,1)==Outcome::Full);
  const Edit invalid[]={{{0,0,0},.25f},{{1,0,0},std::numeric_limits<float>::infinity()}};
  CHECK(field.Apply(0,invalid,1)==Outcome::Full);
  CHECK(field.Data().blocks==before);
  const Edit move[]={{{0,0,0},-.25f},{{4,0,0},.25f}};
  REQUIRE(field.Apply(0,move,1)==Outcome::Changed);
  CHECK(field.Data().blocks.size()==1);
  CHECK(field.Sample({0,0,0})==0.f);
  CHECK(field.Sample({1,0,0})==doctest::Approx(.25f));
  const Edit clear[]={{{4,0,0},-.25f}};
  CHECK(field.Apply(0,clear,1)==Outcome::Changed);
  CHECK(field.Empty());
  CHECK_FALSE(field.Bounds().Valid());
}

TEST_CASE("Sculpt footprint changes stay local across draft, undo and mute")
{
  auto committed=MakeSculpt();
  const Edit both[]={{{0,0,0},.25f},{{400,0,0},.25f}};
  REQUIRE(committed.Apply(0,both,2)==Outcome::Changed);
  auto draft=committed;
  const Edit nearby[]={{{0,0,0},.125f}};
  REQUIRE(draft.Apply(0,nearby,2)==Outcome::Changed);
  CHECK(committed.Sample({0,0,0})==doctest::Approx(.25f));
  CHECK(draft.Sample({0,0,0})==doctest::Approx(.375f));
  std::vector<Aabb> dirty;
  draft.ChangesSince(&committed,dirty,.5f);
  REQUIRE(dirty.size()==1);
  CHECK(dirty[0].min.x==doctest::Approx(-.75f));
  CHECK(dirty[0].max.x==doctest::Approx(1.5f));
  dirty.clear();
  committed.ChangesSince(&draft,dirty,0);
  REQUIRE(dirty.size()==1);
  auto hidden=committed.Data();
  hidden.enabled=false;
  const SculptField muted(hidden);
  CHECK(muted.Sample({0,0,0})==0.f);
  dirty.clear();
  muted.ChangesSince(&committed,dirty,0);
  CHECK(dirty.size()==2);
  dirty.clear();
  committed.ChangesSince(&muted,dirty,0);
  CHECK(dirty.size()==2);
}

TEST_CASE("Object and world sculpt samples survive serialization independently of primitive budgets")
{
  Layout layout=NewWorld();
  auto field=MakeSculpt();
  const Edit edit[]={{{-1,0,0},.25f}};
  REQUIRE(field.Apply(0,edit,1)==Outcome::Changed);
  layout.sculpt=field.Data();
  layout.shapes.emplace_back().sculpt=field.Data();
  layout.passages.emplace_back().sculpt=field.Data();
  layout.chambers.emplace_back().sculpt=field.Data();
  layout.passages.back().sculpt.enabled=false;
  auto saved=cave::json(layout);
  const auto restored=saved.get<Layout>();
  CHECK(cave::json(restored)==saved);
  CHECK(restored.SculptBlockCount()==4);
  CHECK(restored.PrimitiveCount()==0);
  auto legacy=saved;
  legacy.erase("sculpt");
  for (const char* key:{"chambers","passages","shapes"}) legacy[key][0].erase("sculpt");
  CHECK(legacy.get<Layout>().SculptBlockCount()==0);

  auto bad=saved;
  bad["sculpt"]["blocks"][0]["values"][0]=32768;
  CHECK_THROWS_AS(bad.get<Layout>(),std::invalid_argument);
  bad=saved;
  bad["sculpt"]["blocks"].push_back(saved["sculpt"]["blocks"][0]);
  CHECK_THROWS_AS(bad.get<Layout>(),std::invalid_argument);
  bad=saved;
  bad["passages"][0]["sculpt"]["blocks"][0]["level"]=-1;
  CHECK_THROWS_AS(bad.get<Layout>(),std::invalid_argument);
  // Reject a level that exceeds the shared limit before decoding any
  // sample arrays, even if no single layer is over budget.
  bad=saved;
  bad["sculpt"]["blocks"]=cave::json::array();
  bad["sculpt"]["blocks"][SculptLayer::limit-1]=nullptr;
  CHECK_THROWS_AS(bad.get<Layout>(),std::length_error);
}

TEST_CASE("Legacy sculpt blocks default to local metres and invalid grids fail before indexing")
{
  auto field=MakeSculpt();
  const Edit seed[]={{{0,0,0},.25f}};
  REQUIRE(field.Apply(0,seed,1)==Outcome::Changed);
  auto legacy=cave::json(field.Data());
  legacy.erase("grids");
  legacy["blocks"][0].erase("grid");
  auto layer=legacy.get<SculptLayer>();
  CHECK(SculptField(layer).Sample({0,0,0})==doctest::Approx(.25f));
  CHECK_FALSE(layer.Scale({1,0,1}));
  CHECK(layer.grids.empty());
  REQUIRE(layer.Scale({1,2,.5f}));
  auto saved=cave::json(layer);
  auto bad=saved;
  bad["blocks"][0]["grid"]=2;
  CHECK_THROWS_AS(bad.get<SculptLayer>(),std::invalid_argument);
  bad=saved;
  bad["grids"][0]["x"]=glm::vec3(0);
  CHECK_THROWS_AS(bad.get<SculptLayer>(),std::invalid_argument);
  bad=saved;
  bad["grids"].push_back(saved["grids"][0]);
  CHECK_THROWS_AS(bad.get<SculptLayer>(),std::invalid_argument);
}
