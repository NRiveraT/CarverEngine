// A level with a mountain is cooked from the land of its plan, or not at all.
#include <doctest/doctest.h>
#include <carver/CaveMesh.h>
#include <carver/LandStore.h>
#include <carver/Layout.h>
#include <carver/Mountain.h>
#include <carver/RegionCook.h>
#include <engine/Paths.h>
#include <engine/scene/Scene.h>
#include <land/LandFile.h>
#include <land/LandSolver.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <tuple>
#include <vector>

namespace {
using namespace cave;
using namespace cave::carver;
namespace fs=std::filesystem;

// The plan of the acceptance probe `mountain`. With a seed of its own, a case has a plan that nothing else in this
// program has made a land for: the store of finished lands is one for all cases.
std::string Plan(int seed) { return "size 64\npoints 256\nedge 4\nrain .5\ncrest 20 30 9  40 30 12\nseed "+std::to_string(seed)+"\n"; }

// The land of Plan(4100), solved once: about a second. Cases with another plan give these heights the key of theirs,
// which is all that makes a land the land of a plan.
const land::Land& Solved() {
  static const auto solved=land::Solve(land::LandPlan::Read(Plan(4100)));
  REQUIRE(solved);
  return solved->land;
}
std::shared_ptr<const LandMap> LandOf(const std::string& plan) {
  const auto key=LandStore::PlanKey(plan);
  return std::make_shared<LandMap>(land::LandFile(Solved(),key),key);
}

// Ground some metres up that rises half a metre across its 64 m: a land that is not the mountain. It stands in while a
// mountain is made, or it is the land of another plan. (Ground that is level to the millimetre has no unit of height,
// and its file is not read back.)
land::Land Plateau(float height) {
  land::Land a;
  a.points=17;
  a.step=4;
  a.feature=64;
  for (auto* map : {&a.flow,&a.loose,&a.wear,&a.stream,&a.road}) map->assign(17*17,0.f);
  a.height.resize(17*17);
  for (int i=0;i<17*17;++i) a.height[i]=height+(i%17)/32.f;
  return a;
}

std::string Bytes(const fs::path& file) {
  std::ifstream in(file,std::ios::binary);
  REQUIRE(in);
  return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

// The highest point that a package draws.
float Top(const RegionCook& package) {
  float top=-1e9f;
  std::string error;
  for (size_t i=0;i<package.Entries().size();++i) {
    ChunkMesh region;
    REQUIRE_MESSAGE(package.Read(i,region,error),error);
    for (const auto& v : region.mesh.vertices) top=std::max(top,v.position.y);
  }
  return top;
}

// Every region of a package: where it is, what is drawn there and what is walked on.
using Surface=std::vector<std::tuple<int,int,int,uint64_t,uint64_t>>;
Surface SurfaceOf(const RegionCook& package) {
  Surface out;
  for (const auto& e : package.Entries()) out.emplace_back(e.key.x,e.key.y,e.key.z,e.hash,e.collisionHash);
  return out;
}

// A level with the mountain "Hill" of the probe, in a folder of its own. The land file of the mountain has a full
// path into that folder, so nothing here reads or writes the project. The rock is coarse: a metre is enough to tell
// a mountain from level ground.
struct MountainLevel {
  fs::path dir;
  std::string package, text;
  Layout layout;
  Scene scene;
  explicit MountainLevel(int seed):text(Plan(seed)) {
    dir=fs::temp_directory_path()/("CarverMountainCook-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(seed));
    std::error_code outside;
    const auto fromProject=fs::relative(dir,ProjectRoot(),outside);
    REQUIRE((outside || fromProject.empty() || *fromProject.begin()==".."));
    REQUIRE(fs::create_directory(dir));
    package=(dir/"hill.scene.json.regions").string();
    const land::Preset preset{"Hill","",text.c_str()};
    DressLevel(scene,layout,preset);
    auto hill=MakeMountain(preset,{0,0,0});
    hill.id=layout.NewId();
    hill.terrain.relief.land=(dir/"hill.land").generic_string();
    layout.shapes.push_back(hill);
    layout.params.voxelSize=1;
    REQUIRE(fs::path(Relief().land).is_absolute());
    REQUIRE(fs::path(Relief().land).parent_path()==fs::path(dir.generic_string()));
    REQUIRE(fs::path(package).parent_path()==dir);
  }
  ~MountainLevel() {
    LandStore::EndPreview(Relief());
    std::error_code ec;
    fs::remove_all(dir,ec);
  }
  MountainRelief& Relief() { return layout.shapes.front().terrain.relief; }
  uint64_t Revision() const { return RegionCook::Revision(layout,{}); }
  // Why the level has no revision, or nothing when it has one. Streamed Play asks for the revision before it opens
  // the cooked regions (RegionPlayer::Start), so it starts on no level that has none.
  std::string NoRevision() const {
    try { Revision(); } catch (const std::exception& e) { return e.what(); }
    return {};
  }
  bool Cook(std::string& error) const { return RegionCook::Cook(package,layout,{},error,&scene); }
  // What lies in the folder of the level.
  std::vector<std::string> Files() const {
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(dir)) names.push_back(entry.path().filename().string());
    std::sort(names.begin(),names.end());
    return names;
  }
  // What a package holds is the level: every region as the mesher makes it now, drawn and walked on.
  void HoldsTheLevel(const RegionCook& cooked) const {
    CaveMesher reference;
    reference.Update(layout);
    REQUIRE(reference.Error().empty());
    REQUIRE(cooked.Entries().size()==reference.Chunks().size());
    std::string error;
    for (size_t i=0;i<cooked.Entries().size();++i) {
      CAPTURE(i);
      const auto found=reference.Chunks().find(cooked.Entries()[i].key);
      REQUIRE(found!=reference.Chunks().end());
      const auto& source=found->second;
      ChunkMesh region;
      REQUIRE_MESSAGE(cooked.Read(i,region,error),error);
      CHECK(region.mesh.indices==source.mesh.indices);
      CHECK(region.collisionHash==source.collisionHash);
      CHECK(region.CollisionIndices()==source.CollisionIndices());
      REQUIRE(region.mesh.vertices.size()==source.mesh.vertices.size());
      bool same=true;
      for (size_t j=0;j<region.mesh.vertices.size();++j)
        same &= region.mesh.vertices[j].position==source.mesh.vertices[j].position &&
                region.mesh.vertices[j].normal==source.mesh.vertices[j].normal;
      CHECK(same);
    }
  }
  // Cooked now, the package opens for this level, shows the mountain and holds the level.
  void CooksTheMountain() {
    std::string error;
    REQUIRE_MESSAGE(Cook(error),error);
    RegionCook cooked;
    REQUIRE_MESSAGE(cooked.Open(package,Revision(),error),error);
    CHECK(Top(cooked)>8);
    HoldsTheLevel(cooked);
  }
};
}

TEST_CASE("Standalone terrain requires the solved mountain and never writes a package")
{
  MountainLevel f(4201);
  REQUIRE_FALSE(LandStore::Finished(f.Relief()));
  REQUIRE(LandStore::For(f.Relief())->highest<1);
  const auto missing=f.NoRevision();
  REQUIRE_FALSE(missing.empty());
  CHECK_THROWS_WITH(BuildLevelTerrain(f.layout,{}),missing.c_str());
  LandStore::Finish(f.Relief(),LandOf(f.text));
  const auto terrain=BuildLevelTerrain(f.layout,{});
  REQUIRE(terrain.field);
  REQUIRE_FALSE(terrain.chunks.empty());
  float top=0;
  for (const auto& [key,chunk]:terrain.chunks) {
    REQUIRE_FALSE(chunk.CollisionIndices().empty());
    for (const auto index:chunk.CollisionIndices())
      top=std::max(top,chunk.mesh.vertices.at(index).position.y);
  }
  CHECK(top>8);
  CHECK(f.Files().empty());
}

TEST_CASE("Mountain cook: the land of its plan gives the mountain, drawn and walked on")
{
  MountainLevel f(4100);
  LandStore::Finish(f.Relief(),LandOf(f.text));
  f.CooksTheMountain();
  CHECK(f.Files()==std::vector<std::string>{"hill.scene.json.regions"});
}

TEST_CASE("Mountain cook: only active solved mountains need a new cook for corrected interpolation")
{
  MountainLevel f(4114);
  const auto land=LandOf(f.text);
  LandStore::Finish(f.Relief(),land);
  REQUIRE(f.layout.shapes.size()==1);
  REQUIRE(f.layout.fromBuildings.empty());
  // Recreate the previous version 5 revision for this fixture. Its unique folder is part of the layout.
  // There is no paint or building cut, just the layout without plants and, when active, the solved land id.
  const auto previous=[&](bool sampled) {
    auto saved=json(f.layout);
    saved["shapes"][0]["terrain"].erase("plants");
    uint64_t h=14695981039346656037ull;
    for (unsigned char byte:saved.dump()) h=(h^byte)*1099511628211ull;
    if (sampled)
      for (int shift=0;shift<64;shift+=8) h=(h^uint8_t(land->id>>shift))*1099511628211ull;
    return h;
  };
  CHECK(f.Revision()!=previous(true));
  f.layout.shapes.front().layer.enabled=false;
  CHECK(f.Revision()==previous(false));
  f.layout.shapes.front().layer.enabled=true;
  f.Relief().enabled=false;
  CHECK(f.Revision()==previous(false));
}

TEST_CASE("Mountain cook: without the land of its plan nothing is cooked")
{
  MountainLevel f(4101);
  REQUIRE_FALSE(LandStore::Finished(f.Relief()));
  REQUIRE(LandStore::For(f.Relief())->highest<1); // level ground stands in
  std::string error;
  CHECK_FALSE(f.Cook(error));
  CHECK(error.find("\"Hill\"")!=std::string::npos);
  CHECK(error.find("not finished")!=std::string::npos);
  // The way without the editor, ready to copy: the name of a level can have spaces.
  CHECK(error.find("--land \""+f.Relief().land+".txt\"")!=std::string::npos);
  CHECK(f.Files().empty());
  CHECK(f.NoRevision()==error);
  // The land arrives. Now the level cooks, and what is cooked is the mountain.
  LandStore::Finish(f.Relief(),LandOf(f.text));
  f.CooksTheMountain();
}

TEST_CASE("Mountain cook: a changed plan whose land is not made yet leaves the regions cooked before in place")
{
  MountainLevel f(4102);
  LandStore::Finish(f.Relief(),LandOf(f.text));
  f.CooksTheMountain();
  const auto good=Bytes(f.package);
  const auto before=f.Revision();

  f.Relief().plan=Plan(4103); // somebody changes the mountain, and the editor shows the one of before meanwhile
  REQUIRE_FALSE(LandStore::Finished(f.Relief()));
  REQUIRE(LandStore::For(f.Relief())->file.key==LandStore::PlanKey(f.text));
  std::string error;
  CHECK_FALSE(f.Cook(error));
  CHECK(error.find("\"Hill\"")!=std::string::npos);
  CHECK(Bytes(f.package)==good);
  CHECK(f.Files()==std::vector<std::string>{"hill.scene.json.regions"});
  CHECK(f.NoRevision().find("\"Hill\"")!=std::string::npos);
  RegionCook kept;
  CHECK_MESSAGE(kept.Open(f.package,before,error),error);

  // The new mountain is made. The regions of the one before are not the level any more, and a cook replaces them.
  LandStore::Finish(f.Relief(),LandOf(Plan(4103)));
  REQUIRE(f.NoRevision().empty());
  CHECK(f.Revision()!=before);
  RegionCook old;
  CHECK_FALSE(old.Open(f.package,f.Revision(),error));
  CHECK(error=="Cooked regions do not match this level.");
  f.CooksTheMountain();
  CHECK(Bytes(f.package)!=good);
}

TEST_CASE("Mountain cook: a land file of another plan is not taken")
{
  MountainLevel f(4104);
  const auto other=LandStore::PlanKey(Plan(4105));
  land::LandFile(Plateau(3),other).Write(f.Relief().land);
  const auto file=Bytes(f.Relief().land);
  REQUIRE(LandStore::For(f.Relief())->file.key==other); // what the editor shows until the mountain is made
  std::string error;
  CHECK_FALSE(f.Cook(error));
  CHECK(error.find("\"Hill\"")!=std::string::npos);
  CHECK(f.Files()==std::vector<std::string>{"hill.land"});
  CHECK(Bytes(f.Relief().land)==file);
  CHECK(f.NoRevision()==error);
}

TEST_CASE("Mountain cook: a land that stands in while the mountain is made is not taken")
{
  MountainLevel f(4106);
  LandStore::Preview(f.Relief(),std::make_shared<LandMap>(land::LandFile(Plateau(3),0),77));
  REQUIRE(LandStore::For(f.Relief())->id==77);
  std::string error;
  CHECK_FALSE(f.Cook(error));
  CHECK(error.find("\"Hill\"")!=std::string::npos);
  CHECK(f.Files().empty());
  CHECK(f.NoRevision()==error);
  LandStore::Finish(f.Relief(),LandOf(f.text));
  f.CooksTheMountain();
}

TEST_CASE("Mountain cook: a plan with a mistake is named, and nothing is cooked")
{
  MountainLevel f(4107);
  f.Relief().plan+="rian 2\n";
  std::string error;
  CHECK_FALSE(f.Cook(error));
  CHECK(error.find("\"Hill\"")!=std::string::npos);
  CHECK(error.find("rian")!=std::string::npos);
  CHECK(f.Files().empty());
  CHECK(f.NoRevision()==error);
}

TEST_CASE("Mountain cook: a mountain that is switched off needs no land")
{
  MountainLevel f(4108);
  f.Relief().enabled=false;
  REQUIRE(f.NoRevision().empty());
  std::string error;
  REQUIRE_MESSAGE(f.Cook(error),error);
  RegionCook cooked;
  REQUIRE_MESSAGE(cooked.Open(f.package,f.Revision(),error),error);
  CHECK(Top(cooked)<1);
  f.HoldsTheLevel(cooked);
}

TEST_CASE("Mountain cook: the land of the plan is read from its file when nothing else holds it")
{
  MountainLevel onDisk(4109), inMemory(4110);
  land::LandFile(Solved(),LandStore::PlanKey(onDisk.text)).Write(onDisk.Relief().land);
  LandStore::Finish(inMemory.Relief(),LandOf(inMemory.text));
  onDisk.CooksTheMountain();
  inMemory.CooksTheMountain();
  std::string error;
  RegionCook a,b;
  REQUIRE_MESSAGE(a.Open(onDisk.package,onDisk.Revision(),error),error);
  REQUIRE_MESSAGE(b.Open(inMemory.package,inMemory.Revision(),error),error);
  CHECK(SurfaceOf(a)==SurfaceOf(b));
}

TEST_CASE("Mountain cook: a mountain without a plan is made from its file, and another file is another level")
{
  MountainLevel f(4111);
  f.Relief().plan.clear();
  std::string error;
  CHECK_FALSE(f.Cook(error));
  CHECK(error.find("\"Hill\"")!=std::string::npos);
  CHECK(error.find("hill.land")!=std::string::npos);
  CHECK(f.Files().empty());
  CHECK(f.NoRevision()==error);

  land::LandFile(Solved(),501).Write(f.Relief().land);
  f.CooksTheMountain();
  const auto before=f.Revision();
  RegionCook first;
  REQUIRE_MESSAGE(first.Open(f.package,before,error),error);
  const auto old=SurfaceOf(first);

  // The file is made anew from another text, a moment later.
  const auto written=fs::last_write_time(f.Relief().land);
  land::LandFile(Plateau(3),502).Write(f.Relief().land);
  fs::last_write_time(f.Relief().land,written+std::chrono::seconds(2));
  CHECK(f.Revision()!=before);
  RegionCook stale;
  CHECK_FALSE(stale.Open(f.package,f.Revision(),error));
  CHECK(error=="Cooked regions do not match this level.");
  REQUIRE_MESSAGE(f.Cook(error),error);
  RegionCook again;
  REQUIRE_MESSAGE(again.Open(f.package,f.Revision(),error),error);
  CHECK(SurfaceOf(again)!=old);
  CHECK(Top(again)<5);
  f.HoldsTheLevel(again);
}

TEST_CASE("Mountain cook: rock that is handed over counts only with the land it was made from")
{
  MountainLevel f(4112);
  // The editor has built the rock while a land stood in: the mountain was still being made.
  LandStore::Preview(f.Relief(),std::make_shared<LandMap>(land::LandFile(Plateau(3),0),77));
  CaveMesher early;
  early.Update(f.layout);
  REQUIRE(early.Error().empty());
  REQUIRE(early.LastSdf());
  // The mountain is finished, and the editor still shows the rock of before.
  LandStore::Finish(f.Relief(),LandOf(f.text));
  std::string error;
  CHECK_FALSE(RegionCook::Cook(f.package,f.layout,{},error,&f.scene,&early.Chunks(),early.LastSdf().get()));
  CHECK(error.find("\"Hill\"")!=std::string::npos);
  CHECK(f.Files().empty());
  // Rock without the field it was made from says nothing about its land.
  CHECK_FALSE(RegionCook::Cook(f.package,f.layout,{},error,&f.scene,&early.Chunks()));
  CHECK(error.find("\"Hill\"")!=std::string::npos);
  CHECK(f.Files().empty());

  // Built again, the rock is the mountain, and the cook takes it as it is.
  CaveMesher now;
  now.Update(f.layout);
  REQUIRE(now.Error().empty());
  REQUIRE(now.LastSdf());
  REQUIRE_MESSAGE(RegionCook::Cook(f.package,f.layout,{},error,&f.scene,&now.Chunks(),now.LastSdf().get()),error);
  RegionCook cooked;
  REQUIRE_MESSAGE(cooked.Open(f.package,f.Revision(),error),error);
  CHECK(Top(cooked)>8);
  f.HoldsTheLevel(cooked);
}

TEST_CASE("Mountain cook: rock of a level without a solved mountain is handed over as before")
{
  MountainLevel f(4113);
  f.Relief().land.clear(); // the relief that is generated from its settings: no land, no file
  CaveMesher rock;
  rock.Update(f.layout);
  REQUIRE(rock.Error().empty());
  std::string error;
  REQUIRE_MESSAGE(RegionCook::Cook(f.package,f.layout,{},error,&f.scene,&rock.Chunks()),error);
  RegionCook cooked;
  REQUIRE_MESSAGE(cooked.Open(f.package,f.Revision(),error),error);
  f.HoldsTheLevel(cooked);
}
