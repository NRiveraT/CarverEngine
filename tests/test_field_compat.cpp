#include <doctest/doctest.h>
#include <carver/Sdf.h>
#include <carver/Shapes.h>
#include <bit>
#include <cstdlib>
#include <map>
#include <filesystem>
using namespace cave::carver;

namespace {
uint64_t FieldSignature(const Layout& l)
{
  CaveSdf sdf(l);
  uint64_t hash=1469598103934665603ull;
  for (int x=-10;x<=10;x++) for (int z=-10;z<=10;z++) for (int y=-4;y<=8;y++) {
    const glm::vec3 p(x*1.27f+.125f,y*1.125f,z*1.47f+.033f);
    hash=(hash^std::bit_cast<uint32_t>(sdf.Eval(p)))*1099511628211ull;
    hash=(hash^uint64_t(sdf.ExteriorAir(p)))*1099511628211ull;
  }
  return hash;
}
}
TEST_CASE("35 legacy field signatures")
{
  // Recorded in the Windows Release build before the background refactor.
  // The project-level comparison is opt-in since user levels are editable.
  auto check=[](const char* name,const Layout& l){
    static const std::map<std::string,uint64_t> expected{
      {"spike",2602181282165789718ull},{"Box",548962475585195377ull},
      {"Surface Path",12720276747288898519ull},{"Landmass",12711335400558613263ull},
      {"shell",15091637330103927007ull},{"main",746584776232222613ull},
      {"BobOmbBattlefield",18213377928662138839ull},{"ThreeKnolls",17544672498369384890ull},
      {"Sponza",3815962538991153507ull},{"CarverTesting",17041482958593478333ull},
      {"portal",15719001323280699590ull},{"shell-trail",6799409138346569793ull},
      {"Test",5065930843762859511ull},{"Imports",3815962538991153507ull},
      {"BeaconCrag",10973825781831242231ull}};
    INFO(name);
    CHECK(l.background==Background::Legacy);
    if (std::getenv("CARVER_CHECK_35_BASELINE")) CHECK(FieldSignature(l)==expected.at(name));
    Layout saved=l;saved.version=4;
    CHECK(FieldSignature(saved)==FieldSignature(l));
  };
  check("spike",MakeSpikeLayout());
  Layout l;
  for (auto kind:{ShapePreset::Box,ShapePreset::SurfacePath,ShapePreset::Landmass}) {
    auto shape=MakeShapePreset(kind);
    shape.id=l.NewId();shape.mode=ShapeMode::Fill;shape.floorCut=false;
    shape.terrain.solidPath=kind==ShapePreset::SurfacePath;
    l.shapes={shape};
    check(ShapePresetName(kind),l);
  }
  l.shapes.clear();
  Chamber c;
  c.id=l.NewId();
  c.shell.mode=RockMode::Exposed;
  l.chambers.push_back(c);
  check("shell",l);
  if (!std::getenv("CARVER_CHECK_35_BASELINE")) return;
  for (const char* name:{"main","BobOmbBattlefield","ThreeKnolls","Sponza","CarverTesting","portal","shell-trail","Test","Imports","BeaconCrag"}) {
    const auto path=std::string("levels/")+name+".carver.json";
    if (!std::filesystem::exists(path)) continue;
    Layout loaded;
    REQUIRE(LoadLayout(path,loaded));
    check(name,loaded);
  }
}

TEST_CASE("35D new levels have explicit empty space and independent rooms")
{
  Layout world=NewWorld();
  world.params.noiseAmp=0;
  auto box=MakeShapePreset(ShapePreset::Box);
  box.mode=ShapeMode::Fill;box.id=world.NewId();box.floorCut=false;
  box.primitives.front().size=glm::vec3(14);
  box.primitives.front().pos={};
  world.shapes.push_back(box);
  REQUIRE(CaveSdf(world).Eval({0,2,0})>0);
  Chamber room;room.id=world.NewId();room.height=5;room.radius=4;
  world.chambers.push_back(room);
  CaveSdf withRoom(world);
  CHECK(withRoom.Eval({0,2,0})<0);
  CHECK(withRoom.Eval({10,2,0})>0);
  CHECK(withRoom.Eval({60,0,0})<0);
  float t=0;
  REQUIRE(withRoom.Raycast({50,2,0},{-1,0,0},80,t));
  CHECK(t==doctest::Approx(36).epsilon(.02));
  room.pos.x=80;room.id=world.NewId();room.shell.mode=RockMode::Exposed;
  world.chambers.push_back(room);
  auto mixed=CaveSdf(world);
  CHECK(mixed.Eval({80,2,0})<0);
  CHECK(mixed.Eval({80,-1,0})>0);
  CHECK(mixed.Eval({10,2,0})==withRoom.Eval({10,2,0}));
  CHECK(mixed.Eval({60,0,0})<0);
  auto cut=MakeShapePreset(ShapePreset::Box);
  cut.mode=ShapeMode::Carve;cut.id=world.NewId();cut.floorCut=false;
  cut.pos={9,2,0};cut.primitives.front().pos={};
  world.shapes.insert(world.shapes.begin(),cut);
  REQUIRE(world.orderedShapes);
  CHECK(CaveSdf(world).Eval({9,2,0})>0);
  auto old = cave::json(world);
  old.erase("orderedShapes");
  old.erase("standaloneBase");
  auto legacy = old.get<Layout>();
  CHECK_FALSE(legacy.orderedShapes);
  CHECK(CaveSdf(legacy).Eval({9,2,0})<0);
  std::swap(world.shapes.front(),world.shapes.back());
  CHECK(CaveSdf(world).Eval({9,2,0})<0);
  CHECK(CaveSdf(world).Eval({60,0,0})<0);
  world.background=Background::Rock;
  CHECK(CaveSdf(world).Eval({60,0,0})>0);
}
