#include <doctest/doctest.h>
#include <carver/RegionCook.h>
#include <carver/RegionLightingData.h>
#include <glm/gtc/packing.hpp>
#include <carver/RegionPlan.h>
#include <algorithm>
#include <carver/LevelFiles.h>
#include <carver/Sdf.h>
#include <carver/Shapes.h>
#include <carver/SharedCuts.h>
#include <carver/SolidMesh.h>
#include <engine/scene/Scene.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <tuple>

namespace {
using namespace cave;
using namespace cave::carver;
namespace fs = std::filesystem;

struct RegionFixture {
  fs::path dir;
  std::string package;
  Layout layout = NewWorld();
  std::vector<PaintStamp> stamps;
  RegionFixture() {
    dir=fs::temp_directory_path()/("CarverRegions-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    REQUIRE(fs::create_directory(dir));
    package=(dir/"test.scene.json.regions").string();
    auto form=MakeShapePreset(ShapePreset::Landmass);
    form.id=layout.NewId();
    form.terrain.material="stone";
    form.terrain.depth=4;
    layout.shapes.push_back(form);
    layout.params.voxelSize=.5f;
    PaintStamp snow;
    snow.materialId="snow";
    snow.radius=3;
    stamps.push_back(snow);
  }
  ~RegionFixture() { std::error_code ec; fs::remove_all(dir,ec); }
};
}

TEST_CASE("37K cook round trips render, paint and collision by region")
{
  RegionFixture f;
  std::string error;
  REQUIRE_MESSAGE(RegionCook::Cook(f.package,f.layout,f.stamps,error),error);
  RegionCook package;
  const auto revision=RegionCook::Revision(f.layout,f.stamps);
  REQUIRE_MESSAGE(package.Open(f.package,revision,error),error);
  CHECK(package.Spacing()==f.layout.params.voxelSize);
  CaveMesher reference;
  reference.Update(f.layout,f.stamps);
  REQUIRE(reference.Error().empty());
  REQUIRE_FALSE(package.Entries().empty());
  REQUIRE(package.Entries().size()==reference.Chunks().size());
  PaintField paint;
  for (const auto& stamp:f.stamps) REQUIRE(paint.Add(stamp));
  for (size_t i=0;i<package.Entries().size();++i) {
    const auto& source=reference.Chunks().at(package.Entries()[i].key);
    ChunkMesh cooked;
    REQUIRE_MESSAGE(package.Read(i,cooked,error),error);
    CHECK(cooked.collisionHash==source.collisionHash);
    CHECK(cooked.CollisionIndices()==source.CollisionIndices());
    CHECK(cooked.mesh.indices==source.mesh.indices);
    REQUIRE(cooked.mesh.vertices.size()==source.mesh.vertices.size());
    bool identical=true;
    for (size_t j=0;j<cooked.mesh.vertices.size();++j) {
      const auto& a=cooked.mesh.vertices[j];
      const auto& b=source.mesh.vertices[j];
      identical &= a.position==b.position && a.normal==b.normal && a.texcoord==b.texcoord;
    }
    CHECK(identical);
    CHECK(cooked.palette.names==source.palette.names);
    CHECK(cooked.palette.overflow==source.palette.overflow);
    auto runs=source.palette.Active()?source.terrainSlots:PaintRuns(source.mesh,paint,source.terrainSlots);
    REQUIRE(cooked.terrainSlots.size()==runs.size());
    for (size_t j=0;j<runs.size();++j) {
      CHECK(cooked.terrainSlots[j].first==runs[j].first);
      CHECK(cooked.terrainSlots[j].count==runs[j].count);
      CHECK(cooked.terrainSlots[j].slot==runs[j].slot);
    }
  }
  f.stamps[0].radius=0;
  CHECK_FALSE(RegionCook::Cook(f.package,f.layout,f.stamps,error));
  CHECK(package.Open(f.package,revision,error));
  CHECK_FALSE(package.Open(f.package,RegionCook::Revision(f.layout,f.stamps),error));
}

TEST_CASE("37K region corruption leaves the prior loaded mesh intact")
{
  RegionFixture f;
  std::string error;
  REQUIRE_MESSAGE(RegionCook::Cook(f.package,f.layout,f.stamps,error),error);
  RegionCook package;
  const auto revision=RegionCook::Revision(f.layout,f.stamps);
  REQUIRE(package.Open(f.package,revision,error));
  ChunkMesh chunk;
  REQUIRE(package.Read(0,chunk,error));
  const auto previous=chunk.mesh.indices;
  {
    std::fstream edit(f.package,std::ios::binary|std::ios::in|std::ios::out);
    REQUIRE(edit.good());
    const auto start=std::streamoff(package.Entries().front().offset);
    edit.seekg(start);
    char value=char(edit.get() ^ 1);
    edit.seekp(start);
    edit.put(value);
  }
  CHECK_FALSE(package.Read(0,chunk,error));
  CHECK(chunk.mesh.indices==previous);
  fs::resize_file(f.package,16);
  CHECK_FALSE(package.Open(f.package,revision,error));
  CHECK_FALSE(package.Read(0,chunk,error));
  CHECK(chunk.mesh.indices==previous);
}

TEST_CASE("37K base and detail pages preserve material coverage and survive independent damage")
{
  RegionFixture f;
  // Leave enough planar interiors for the cooker to collapse. A separate island
  // around a single sample is below the proxy threshold and must share one page.
  f.layout.params.simplify=false;
  auto& ground=f.layout.shapes.front();
  ground.pos={.25f,2.25f,.25f};
  ground.blend=0;
  ground.terrain.skirt=0;
  f.stamps.front().center={5.f,2.25f,5.f};
  auto island=ground;
  island.id=f.layout.NewId();
  island.pos={24.f,4.25f,24.f};
  island.terrain.depth=.5f;
  island.pathPoints={{-.3f,0,-.3f},{.3f,0,-.3f},{.3f,0,.3f},{-.3f,0,.3f}};
  f.layout.shapes.push_back(island);

  std::string error;
  REQUIRE_MESSAGE(RegionCook::Cook(f.package,f.layout,f.stamps,error),error);
  RegionCook package;
  REQUIRE_MESSAGE(package.Open(f.package,RegionCook::Revision(f.layout,f.stamps),error),error);
  const auto n=package.Entries().size();
  REQUIRE(n>1);
  REQUIRE(package.Base().size()==n);
  size_t proxy=n,shared=n,total=0;
  bool painted=false;
  for(size_t i=0;i<n;++i) {
    const auto& base=package.Base()[i];
    const auto& fine=package.Entries()[i];
    CAPTURE(i);
    REQUIRE(base.key==fine.key);
    total+=base.Charge();
    ChunkMesh a,b;
    REQUIRE_MESSAGE(package.ReadBase(i,a,error),error);
    REQUIRE_MESSAGE(package.Read(i,b,error),error);
    REQUIRE(a.mesh.indices.size()==base.indices);
    REQUIRE(a.mesh.vertices.size()==base.vertices);
    REQUIRE_FALSE(a.mesh.indices.empty());
    CHECK(a.collisionHash==base.collisionHash);
    CHECK(CollisionFingerprint(a)==base.collisionHash);
    CHECK(CollisionFingerprint(b)==fine.collisionHash);
    REQUIRE_FALSE(a.CollisionIndices().empty());
    CHECK(a.CollisionIndices().size()%3==0);
    CHECK(*std::max_element(a.CollisionIndices().begin(),a.CollisionIndices().end())<a.mesh.vertices.size());
    REQUIRE(a.palette.names==b.palette.names);
    CHECK(a.palette.overflow==b.palette.overflow);
    CHECK(base.coat0==a.palette.names[0].size());
    CHECK(base.coat1==a.palette.names[1].size());
    if (b.palette.Active() && !b.palette.names[1].empty()) {
      REQUIRE(b.palette.names[0]=="snow");
      REQUIRE(b.palette.names[1]=="stone");
      // A geometric simplifier alone can delete an entire flat brush
      // stroke. Every sample on this gradient must survive on the proxy.
      for (const auto& v:b.mesh.vertices) {
        const float amount=glm::unpackHalf2x16(v.texcoord).x;
        if (amount<=0 || amount>=1) continue;
        painted=true;
        CHECK(std::any_of(a.mesh.vertices.begin(),a.mesh.vertices.end(),[&](const auto& u) {
          return u.position==v.position && u.texcoord==v.texcoord;
        }));
      }
    }
    REQUIRE(a.terrainSlots.size()==b.terrainSlots.size());
    uint32_t covered=0;
    for(size_t j=0;j<a.terrainSlots.size();++j) {
      const auto& run=a.terrainSlots[j];
      CHECK(run.first==covered);
      CHECK(run.count>0);
      CHECK(run.count%3==0);
      CHECK(run.slot==b.terrainSlots[j].slot);
      covered+=run.count;
    }
    CHECK(covered==base.indices);
    if(base.offset==fine.offset) {
      CHECK(base==fine);
      CHECK(a.mesh.indices==b.mesh.indices);
      CHECK(a.CollisionIndices()==b.CollisionIndices());
      if(fine.indices<192) shared=i;
    } else {
      CHECK(base.bytes<fine.bytes);
      CHECK(base.indices<fine.indices);
      CHECK(base.vertices<=fine.vertices);
      CHECK(base.offset==fine.offset+fine.bytes);
      // No unreachable vertices should remain in the compact array.
      std::vector<bool> referenced(base.vertices);
      for(auto j:a.mesh.indices) {
        REQUIRE(j<referenced.size());
        referenced[j]=true;
      }
      CHECK(std::all_of(referenced.begin(),referenced.end(),[](bool used){return used;}));
      if(base.vertices<fine.vertices) proxy=i;
    }
  }
  REQUIRE(painted);
  REQUIRE(proxy<n);
  REQUIRE(shared<n);

  RegionPlan plan;
  plan.Init(package);
  plan.Select(package,island.pos,f.layout.shapes.front().pos);
  CHECK(plan.baseline==total);
  CHECK(plan.desired<=kTerrainBytes);
  CHECK_FALSE(plan.slots[shared].wanted);
  CHECK(plan.slots[proxy].wanted);
  const auto requests=plan.Next(package,total);
  CHECK(std::find(requests.begin(),requests.end(),shared)==requests.end());
  CHECK(plan.Next(package,kTerrainBytes).empty());

  auto damage=[&](const RegionCook::Entry& page) {
    std::fstream edit(f.package,std::ios::binary|std::ios::in|std::ios::out);
    REQUIRE(edit.good());
    const auto address=std::streamoff(page.offset+page.bytes-1);
    edit.seekg(address);
    const int value=edit.get();
    REQUIRE(edit.good());
    edit.seekp(address);
    edit.put(char(value^1));
    edit.flush();
    REQUIRE(edit.good());
  };

  // Read errors must leave the last usable page in place. Payload
  // corruption after Open cannot be caught by directory checks alone.
  ChunkMesh out;
  REQUIRE(package.Read(proxy,out,error));
  const auto priorIndices=out.mesh.indices;
  const auto priorHash=out.collisionHash;
  const auto priorNames=out.palette.names;
  damage(package.Base()[proxy]);
  CHECK_FALSE(package.ReadBase(proxy,out,error));
  CHECK_FALSE(error.empty());
  CHECK(out.mesh.indices==priorIndices);
  CHECK(CollisionFingerprint(out)==priorHash);
  CHECK(out.palette.names==priorNames);
  REQUIRE(package.Read(proxy,out,error));
  damage(package.Entries()[proxy]);
  CHECK_FALSE(package.Read(proxy,out,error));
  CHECK(out.mesh.indices==priorIndices);
  REQUIRE(package.ReadBase(shared,out,error));
  const auto islandHash=out.collisionHash;
  damage(package.Entries()[shared]);
  CHECK_FALSE(package.ReadBase(shared,out,error));
  CHECK_FALSE(package.Read(shared,out,error));
  CHECK(CollisionFingerprint(out)==islandHash);
  CHECK_FALSE(package.ReadBase(n,out,error));
}

TEST_CASE("37K cooked palettes bound both names and reject invalid coverage atomically")
{
  RegionFixture f;
  f.stamps.front().materialId=std::string(192,'s');
  CaveMesher mesher;
  mesher.Update(f.layout,f.stamps);
  REQUIRE(mesher.Error().empty());
  auto chunks=mesher.Chunks();
  auto pair=std::find_if(chunks.begin(),chunks.end(),[](const auto& item) {
    return item.second.palette.Active() && !item.second.palette.names[1].empty();
  });
  REQUIRE(pair!=chunks.end());
  auto& chunk=pair->second;
  const auto original=chunk.palette.names;
  CHECK(std::max(original[0].size(),original[1].size())==192);
  std::string error;
  auto cook=[&]{return RegionCook::Cook(f.package,f.layout,f.stamps,error,nullptr,&chunks);};
  REQUIRE_MESSAGE(cook(),error);
  chunk.palette.names[1]=std::string(193,'m');
  CHECK_FALSE(cook());
  chunk.palette.names[1]=chunk.palette.names[0];
  CHECK_FALSE(cook());
  chunk.palette.names=original;
  chunk.mesh.vertices.front().texcoord=glm::packHalf2x16(glm::vec2(.75f,.75f));
  CHECK_FALSE(cook());

  RegionCook package;
  REQUIRE_MESSAGE(package.Open(f.package,RegionCook::Revision(f.layout,f.stamps),error),error);
  const auto& entries=package.Entries();
  auto it=std::find_if(entries.begin(),entries.end(),[&](const auto& e){return e.key==pair->first;});
  REQUIRE(it!=entries.end());
  const size_t index=size_t(it-entries.begin());
  ChunkMesh restored;
  REQUIRE_MESSAGE(package.Read(index,restored,error),error);
  CHECK(restored.palette.names==original);
  REQUIRE_MESSAGE(package.ReadBase(index,restored,error),error);
  CHECK(restored.palette.names==original);
}

TEST_CASE("37K both region tiers fall back to hard material ranges on palette overflow")
{
  RegionFixture f;
  // Two weak coats plus the underlying stone trigger overflow without
  // changing which material wins the fallback ranges.
  f.stamps.front().strength=.1f;
  auto sand=f.stamps.front();
  sand.materialId="sand";
  f.stamps.push_back(sand);
  std::string error;
  REQUIRE_MESSAGE(RegionCook::Cook(f.package,f.layout,f.stamps,error),error);
  RegionCook package;
  REQUIRE_MESSAGE(package.Open(f.package,RegionCook::Revision(f.layout,f.stamps),error),error);
  bool found=false;
  for (size_t i=0;i<package.Entries().size();++i) {
    if (!package.Entries()[i].overflow) continue;
    found=true;
    ChunkMesh a,b;
    REQUIRE_MESSAGE(package.Read(i,a,error),error);
    REQUIRE_MESSAGE(package.ReadBase(i,b,error),error);
    for (const auto* chunk:{&a,&b}) {
      CHECK(chunk->palette.overflow);
      CHECK_FALSE(chunk->palette.Active());
      REQUIRE_FALSE(chunk->terrainSlots.empty());
      CHECK(std::all_of(chunk->mesh.vertices.begin(),chunk->mesh.vertices.end(),
                        [](const auto& v){return v.texcoord==0;}));
    }
  }
  CHECK(found);
}

TEST_CASE("37K a change in terrain blend contrast invalidates the lighting metadata")
{
  Scene scene;
  scene.render.lightingMode=LightingMode::StaticProbes;
  scene.materials.terrainContrast=0;
  const auto flat=BuildRegionLighting(scene,{});
  REQUIRE_FALSE(flat.empty());
  scene.materials.terrainContrast=1;
  CHECK(BuildRegionLighting(scene,{})!=flat);
}

// ---------------------------------------------------------------------------------------------------------------------
// Cuts of buildings that reach the rock. The scene holds them. The layout file does not.

namespace {
constexpr glm::vec3 inSlab{-10,0,0};

// Every region of a package: where it is, what is drawn there and what is walked on.
using Surface=std::vector<std::tuple<int,int,int,uint64_t,uint64_t>>;
Surface SurfaceOf(const RegionCook& package)
{
  Surface out;
  for (const auto& e:package.Entries()) out.emplace_back(e.key.x,e.key.y,e.key.z,e.hash,e.collisionHash);
  return out;
}

// A slab of rock with a door of a building cut through it, as in the acceptance probe `door`. The slab is 12 m wide
// around x = -10, and the door runs along x through its middle.
struct CutFixture {
  fs::path dir;
  std::string package;
  Layout layout=NewWorld();
  Scene scene;
  CutFixture() {
    dir=fs::temp_directory_path()/("CarverCut-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    REQUIRE(fs::create_directory(dir));
    package=(dir/"door.scene.json.regions").string();
    layout.params.noiseAmp=0;
    layout.params.voxelSize=.5f;
    Rock(inSlab,6);
    Object door;
    door.id=scene.NewId();
    door.name="Door";
    door.brushType=BrushType::Subtractive;
    door.transform.position={-2,0,0};
    door.transform.scale={40,2,2};
    scene.objects.push_back(door);
    Settle();
  }
  ~CutFixture() { std::error_code ec; fs::remove_all(dir,ec); }
  uint32_t Rock(glm::vec3 at,float half) {
    auto slab=MakeShapePreset(ShapePreset::Box);
    slab.id=layout.NewId();
    slab.mode=ShapeMode::Fill;
    slab.pos=at;
    slab.primitives.front().size=glm::vec3(half);
    layout.shapes.push_back(slab);
    return slab.id;
  }
  Object& Door() { return scene.objects.front(); }
  void Settle() { SettleOrder(scene,layout); ShareCuts(scene,layout); }
  uint64_t Revision() const { return RegionCook::Revision(layout,{}); }
  bool Solid(glm::vec3 p) const { return CaveSdf(layout).Eval(p)>0; }
  bool Cook(std::string& error) const { return RegionCook::Cook(package,layout,{},error,&scene); }

  // What a package holds is the level: every region as the mesher makes it now, drawn and walked on.
  void SameAsLevel(const RegionCook& cooked) const {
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

  // The level is another one for its cooked regions. Those of before are refused. Cooked again, they hold the level
  // as it is now, and that is not what they held before.
  void IsAnotherLevel(uint64_t before,const Surface& old) {
    const auto after=Revision();
    CHECK(after!=before);
    std::string error;
    RegionCook stale;
    CHECK_FALSE(stale.Open(package,after,error));
    CHECK(error=="Cooked regions do not match this level.");
    REQUIRE_MESSAGE(Cook(error),error);
    RegionCook again;
    REQUIRE_MESSAGE(again.Open(package,after,error),error);
    CHECK(SurfaceOf(again)!=old);
    SameAsLevel(again);
  }
};
}

TEST_CASE("Building cut: when it moves, the regions cooked before are refused, and cooked again they hold the level")
{
  CutFixture f;
  std::string error;
  REQUIRE_MESSAGE(f.Cook(error),error);
  const auto before=f.Revision();
  RegionCook fresh;
  REQUIRE_MESSAGE(fresh.Open(f.package,before,error),error);
  f.SameAsLevel(fresh);
  REQUIRE_FALSE(f.Solid(inSlab));  // the door is open there
  const auto old=SurfaceOf(fresh);

  f.Door().transform.position.z=4;
  f.Settle();
  REQUIRE(f.Solid(inSlab));        // and closed after it moved away
  f.IsAnotherLevel(before,old);
}

TEST_CASE("Building cut: turned off, taken away or given another target, it makes the regions cooked before invalid")
{
  CutFixture f;
  // A second rock on the way of the door, placed after it: the door leaves it whole.
  const glm::vec3 inPillar{8,0,0};
  const auto pillar=f.Rock(inPillar,3);
  f.Settle();
  std::string error;
  REQUIRE_MESSAGE(f.Cook(error),error);
  const auto before=f.Revision();
  RegionCook fresh;
  REQUIRE_MESSAGE(fresh.Open(f.package,before,error),error);
  REQUIRE_FALSE(f.Solid(inSlab));
  REQUIRE(f.Solid(inPillar));
  const auto old=SurfaceOf(fresh);

  SUBCASE("turned into a solid") {
    f.Door().brushType=BrushType::Additive;
    f.Settle();
    CHECK(f.Solid(inSlab));
  }
  SUBCASE("taken away") {
    f.scene.objects.clear();
    f.Settle();
    CHECK(f.Solid(inSlab));
  }
  SUBCASE("kept to the buildings") {
    f.Door().cut.scope=CutScope::Buildings;
    f.Settle();
    CHECK(f.Solid(inSlab));
  }
  SUBCASE("given the other rock alone") {
    f.Door().cut.scope=CutScope::OneRock;
    f.Door().cut.target=pillar;
    f.Settle();
    CHECK(f.Solid(inSlab));
    CHECK_FALSE(f.Solid(inPillar));
  }
  SUBCASE("given a look of its own for the inside") {
    f.Door().cut.inherit=false;
    f.Door().material="brick";
    f.Settle();
    CHECK_FALSE(f.Solid(inSlab));
  }
  f.IsAnotherLevel(before,old);
}

TEST_CASE("Building cut: a new name, and what the buildings do among themselves, leave the cooked regions valid")
{
  CutFixture f;
  std::string error;
  REQUIRE_MESSAGE(f.Cook(error),error);
  const auto before=f.Revision();

  f.Door().name="Garden door";
  Object wall;  // a building beside the rock
  wall.id=f.scene.NewId();
  wall.transform.position={20,0,6};
  wall.transform.scale={4,4,1};
  f.scene.objects.push_back(wall);
  Object window;  // a cut that keeps to the buildings, in the middle of the rock
  window.id=f.scene.NewId();
  window.brushType=BrushType::Subtractive;
  window.cut.scope=CutScope::Buildings;
  window.transform.position=inSlab+glm::vec3(0,4,0);
  window.transform.scale={2,2,2};
  f.scene.objects.push_back(window);
  f.Settle();
  CHECK(f.Revision()==before);
  f.scene.objects.back().transform.position.y=-4;
  f.scene.objects[1].transform.position.x=24;
  f.Settle();
  CHECK(f.Revision()==before);

  // Valid, and rightly so: the rock is the same.
  RegionCook same;
  REQUIRE_MESSAGE(same.Open(f.package,f.Revision(),error),error);
  f.SameAsLevel(same);
}

TEST_CASE("Building cut: one with an outline of its own counts by what it is made from")
{
  CutFixture f;
  const auto square=BrushProfile::Preset(ProfileKind::Extrude);
  f.Door().profile=square;
  f.Settle();
  REQUIRE(f.layout.fromBuildings.size()==1);
  const auto first=f.layout.fromBuildings.front().primitives.front().mesh;  // held, so that its place stays taken
  REQUIRE(first);
  const auto before=f.Revision();

  // Another outline is another cut.
  f.Door().profile=BrushProfile::Preset(ProfileKind::Wedge);
  f.Settle();
  REQUIRE(f.layout.fromBuildings.front().primitives.front().mesh);
  CHECK(f.Revision()!=before);

  // The same outline, made once more after its solid was forgotten, is the same cut. More sizes than are kept.
  const auto size=f.Door().transform.scale;
  f.Door().profile=square;
  for (int i=1;i<=300;++i) {
    f.Door().transform.scale.y=size.y+.01f*float(i);
    f.Settle();
  }
  f.Door().transform.scale=size;
  f.Settle();
  const auto again=f.layout.fromBuildings.front().primitives.front().mesh;
  REQUIRE(again);
  REQUIRE(again!=first);
  CHECK(f.Revision()==before);

  // On another machine the points of such a solid can come out different in their last digit. The cut is the same
  // one there, and another one where it is made from something else.
  auto& solid=f.layout.fromBuildings.front().primitives.front().mesh;
  const std::vector<glm::vec3> points{{0,0,0},{1,0,0},{0,1,0},{0,0,1}};
  const std::vector<uint32_t> triangles{0,2,1,0,1,3,1,2,3,0,3,2};
  solid=std::make_shared<SolidMesh>(points,triangles,again->Source());
  CHECK(f.Revision()==before);
  solid=std::make_shared<SolidMesh>(points,triangles,"another cut");
  CHECK(f.Revision()!=before);
}

TEST_CASE("Building cut: regions cooked before these cuts counted are refused")
{
  CutFixture f;
  std::string error;
  REQUIRE_MESSAGE(f.Cook(error),error);
  RegionCook fresh;
  REQUIRE_MESSAGE(fresh.Open(f.package,f.Revision(),error),error);
  // Such a package cannot say which cuts of buildings it was cooked with: its revision is that of the layout and the
  // paint alone, and a level has the same one after its door was taken away. Its format, the second word of the
  // file, was 4.
  {
    std::fstream edit(f.package,std::ios::binary|std::ios::in|std::ios::out);
    REQUIRE(edit.good());
    const uint32_t format=4;
    edit.seekp(4);
    edit.write(reinterpret_cast<const char*>(&format),sizeof format);
    edit.flush();
    REQUIRE(edit.good());
  }
  RegionCook old;
  CHECK_FALSE(old.Open(f.package,f.Revision(),error));
  CHECK(error=="Terrain package is out of date. Cook the regions again.");
}

TEST_CASE("Building cut: a saved level whose cut moved refuses the regions cooked before when it is opened again")
{
  CutFixture f;
  // The level and its regions beside each other, as Play with streamed terrain finds them.
  const LevelFiles files{(f.dir/"door.scene.json").string(),(f.dir/"door.carver.json").string()};
  REQUIRE(files.scene+".regions"==f.package);
  std::string error;
  REQUIRE_MESSAGE(files.Save(f.scene,f.layout,error),error);
  Scene scene;
  Layout layout;
  REQUIRE_MESSAGE(files.Load(scene,layout,error),error);
  REQUIRE(CaveSdf(layout).Eval(inSlab)<0);
  REQUIRE_MESSAGE(RegionCook::Cook(f.package,layout,scene.rockPaint,error,&scene),error);
  RegionCook fresh;
  REQUIRE_MESSAGE(fresh.Open(f.package,RegionCook::Revision(layout,scene.rockPaint),error),error);

  REQUIRE(scene.objects.size()==1);
  scene.objects.front().transform.position.z=4;
  REQUIRE_MESSAGE(files.Save(scene,layout,error),error);
  Scene later;
  Layout rock;
  REQUIRE_MESSAGE(files.Load(later,rock,error),error);
  REQUIRE(CaveSdf(rock).Eval(inSlab)>0);  // the level that Play gets has the rock closed there
  RegionCook stale;
  CHECK_FALSE(stale.Open(f.package,RegionCook::Revision(rock,later.rockPaint),error));
  CHECK(error=="Cooked regions do not match this level.");
}
