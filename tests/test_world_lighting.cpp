#include <cstdio>
#include <glm/gtc/packing.hpp>
#include <engine/gpu/ProbeDebug.h>
#include <engine/ViewOptions.h>
#include <carver/ProbeFilter.h>
#include <carver/ProbeUpdates.h>
#include <doctest/doctest.h>
#include <carver/WorldLighting.h>
#include <engine/Paths.h>
#include <engine/scene/Picking.h>
#include <engine/scene/ModelUse.h>
#include <engine/scene/FogFloor.h>
#include <engine/scene/ActorPick.h>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace cave;
using namespace cave::carver;
#include <engine/scene/Content.h>
#include <engine/scene/TextureDetail.h>

TEST_CASE("Detail mip chains fit the material budget and evict invisible pages") {
  DetailPool pool;
  TextureDemand d;
  for (int i=0;i<22;i++) {
    d.Add(i,false,1);
    auto [page,slot]=pool.Next(d);
    REQUIRE(page==2*i);
    pool.pages[slot]=page;
  }
  d.Add(27,true,1.05f);
  CHECK(pool.Next(d).first==-1);
  d.score[6]=0;
  auto [page,slot]=pool.Next(d);
  CHECK(page==55);
  CHECK(pool.pages[slot]==6);
  pool.failed[55]=true;
  CHECK(pool.Next(d).first==-1);
  auto chain=TextureDetail::Read("l:slate_normal.png",true);
  REQUIRE(chain.blocks.size()==TextureDetail::bytes);
  size_t offset=0;
  for (unsigned side=512;side>=4;side/=2) {
    REQUIRE(offset+side*side<=chain.blocks.size());
    CHECK(chain.blocks[offset]>=chain.blocks[offset+1]);
    offset+=side*side;
  }
  CHECK(offset==chain.blocks.size());
}

#include <carver/PaintAtlas.h>
TEST_CASE("Paint atlas tiles share gutters, survive eviction and separate sheets")
{
  PaintField paint;
  for (int i=0;i<6;i++) REQUIRE(paint.Add({{0,0,.5f},{0,1,0},.6f,.25f,"layer"+std::to_string(i)}));
  auto up=[](float x,float z){return PaintAtlas::Point{{x,0,z},{0,1,0}};};
  PaintAtlas atlas;
  PaintAtlas::Key left{1,0,-1,0},right{1,0,0,0};
  REQUIRE(atlas.Raster(left,paint,"base",up));
  REQUIRE(atlas.Raster(right,paint,"base",up));
  auto a=atlas.Find(left)->Sample(1,.5f);
  REQUIRE(a.size()==7);
  CHECK(a==atlas.Find(right)->Sample(0,.5f));
  float total=0;
  for (auto& [id,amount]:a) total+=amount;
  CHECK(total==doctest::Approx(1.f));
  PaintAtlas::Key back{1,1,0,0};
  REQUIRE(atlas.Raster(back,paint,"base",[](float x,float z){return PaintAtlas::Point{{x,-.01f,z},{0,-1,0}};}));
  CHECK(atlas.Find(back)->Sample(0,.5f).size()==1);
  for(int x=1;x<=256;x++) REQUIRE(atlas.Raster({1,0,x,0},paint,"base",up));
  CHECK(atlas.Size()==PaintAtlas::maxPages);
  CHECK(atlas.PlaneCount()<=PaintAtlas::maxPlanes);
  CHECK(atlas.Find(left)==nullptr);
  REQUIRE(atlas.Raster(left,paint,"base",up));
  CHECK(atlas.Find(left)->Sample(1,.5f)==a);
}


TEST_CASE("Carver paint survives retessellation and signed tile seams with six independent layers")
{
  MeshData sample;
  sample.vertices={{{0,0,0},{0,1,0}},{{.1f,0,0},{0,1,0}},{{0,0,.1f},{0,1,0}},{{5,0,0},{0,1,0}}};
  sample.indices={0,1,2,1,2,3};
  PaintField preview;
  REQUIRE(preview.Add({{0,0,0},{0,1,0},1,1,"wet",false}));
  auto runs=PaintRuns(sample,preview);
  REQUIRE(runs.size()==2);
  CHECK(runs.front().slot=="wet");
  CHECK(runs.back().first==3);
  CHECK(runs.back().slot.empty());
  PaintField field;
  glm::vec3 center(-1,0,1),up(0,1,0);
  for (int i=0;i<6;i++) REQUIRE(field.Add({center,up,.4f,.2f,std::to_string(i)}));
  const auto left=field.Sample(center-glm::vec3(.0001f,0,0),up,"rock");
  const auto right=field.Sample(center+glm::vec3(.0001f,0,0),up,"rock");
  REQUIRE(left.size()==7);
  float total=0;
  for (auto& [key,w]:left) {
    CHECK(w>0);
    CHECK(std::abs(right.at(key)-w)<.00001f);
    total+=w;
  }
  CHECK(std::abs(total-1)<.00001f);
  CHECK(field.Sample(center-up*.01f,-up,"rock").size()==1);
  PaintField rebuilt;
  for (auto& s:json(field.Stamps()).get<std::vector<PaintStamp>>()) REQUIRE(rebuilt.Add(s));
  CHECK(rebuilt.Sample(center,up,"rock")==field.Sample(center,up,"rock"));
  REQUIRE(rebuilt.Add({center,up,.4f,1.f,"4",true}));
  CHECK(rebuilt.Sample(center,up,"rock").count("4")==0);
  PaintField full;
  for (int i=0;i<89;i++) REQUIRE(full.Add({center,up,4.f,1.f,"wet"}));
  CHECK_FALSE(full.Add({center,up,4.f,1.f,"wet"}));
  CHECK(full.Stamps().size()==89);
}


TEST_CASE("Project conversion keeps cache identity, scene overrides and cancellation isolated")
{
  auto file=ProjectRoot()/"assets/models/Signal.glb";
  ImportProgress progress;
  auto first=ConvertContent(file,"Beacon",1,"12345",false,progress);
  INFO(first.error);
  REQUIRE(first.error.empty());
  auto& a=first.asset;
  REQUIRE(a.materials.size()==2);
  REQUIRE_FALSE(a.nodes.empty());
  int firstMesh=-1;
  for (int i=0;i<int(a.nodes.size());++i) if (a.nodes[i].mesh>=0 && a.nodes[i].active) {firstMesh=i;break;}
  REQUIRE(firstMesh>=0);
  auto part=ConvertContent(file,"Part",1,"",false,progress,firstMesh);
  REQUIRE(part.error.empty());
  CHECK(part.asset.selectedNode==firstMesh);
  CHECK_FALSE(ConvertContent(file,"Part",1,"",false,progress,99999).error.empty());
  Scene scene;
  std::string message;
  REQUIRE(AttachContent(scene,a,message));
  scene.models.front().slots[0].material="User slot";
  scene.materials.entries[0].roughness=.175f;
  auto updated=ConvertContent(file,"Beacon",2,a.model.assetId,false,progress);
  REQUIRE(updated.error.empty());
  CHECK(updated.asset.model.revision!=a.model.revision);
  REQUIRE(AttachContent(scene,updated.asset,message));
  CHECK(scene.models.size()==1);
  CHECK(scene.models.front().slots[0].material=="User slot");
  CHECK(scene.materials.entries[0].roughness==.175f);
  auto persisted=json(scene).get<Scene>();
  CHECK(persisted.models.front().assetId==a.model.assetId);
  CHECK(persisted.materials.entries.front().assetId==a.materials.front().surface.assetId);
  CHECK(persisted.materials.entries.front().shaderId=="builtin/standard");
  progress.cancel=true;
  CHECK_FALSE(ConvertContent(file,"Beacon",1,"12345",false,progress).error.empty());
  auto broken=updated.asset;
  broken.materials.clear();
  CHECK_FALSE(AttachContent(scene,broken,message));
  CHECK(scene.models.front().slots[0].material=="User slot");
}

TEST_CASE("Saved static atrium contributes to the probe and continuous surface bake") {
  auto path=std::getenv("CARVER_BAKE_SCENE");
  if (!path) return;
  Scene level;
  std::string error;
  INFO(error);
  REQUIRE(LoadScene(path,level,&error));
  auto& r=level.render;
  auto& s=r.sun;
  const auto el=glm::radians(s.elevationDeg),az=glm::radians(s.azimuthDeg);
  glm::vec3 sun(std::cos(el)*std::sin(az),std::sin(el),std::cos(el)*std::cos(az));
  SurfelLighting lights{sun,s.sunColor.rgb*s.sunIntensity,s.skyTop.rgb*r.ambient,s.skyHorizon.rgb*r.ambient,
                        level.lights,r.bounceSmoothing,r.adaptiveLighting};
  {
    WorldLighting world(level,{});
    REQUIRE(world.TriangleCount()>200000);
    SkyVisibilitySettings settings;
    settings.cell=.5f;settings.maxCells=500000;
    SkyVisibilityStats stats; SkyUpdate update;
    auto probes=world.Bake(sun,settings,nullptr,stats,update);
    REQUIRE(probes);
    CHECK(stats.traced>0);
    std::printf("Atrium probe cells %zu, triangles %zu\n",size_t(stats.cells),world.TriangleCount());
    std::fflush(stdout);
  }
  std::shared_ptr<const SurfelSet> result;
  // One coarse preview, a full pilot and at most one density replan
  // before the two accumulated passes on a fixed surfel distribution.
  for (int pass=-1; pass<=2; pass++) {
    WorldLighting world(level,{});
    const float preview=world.PreviewSpacing(r.surfelSpacing);
    REQUIRE(preview>r.surfelSpacing);
    result=world.SolveSurfels(pass<0?preview:r.surfelSpacing,lights,pass>0?result.get():nullptr,nullptr,SurfaceLayout::Continuous,pass>0);
    REQUIRE(result);
    REQUIRE(result->preview);
    CHECK(result->preview->pageCount>0);
    CHECK(ValidSurfaceVolume(*result->preview));
    if (pass<=0) CHECK(result->completedPasses==1);
    if (pass>0) CHECK(result->densityPlanned);
    size_t covered=0,lit=0;
    for (auto& batch:result->batches) for (auto& point:batch->samples) {
      SurfelLight read{};
      if (!ReadSurfacePage(*result->preview,point.position,point.normal,batch->owner.id,read)) continue;
      ++covered;
      if (glm::length(read.first+read.second)>0) ++lit;
    }
    std::printf("Atrium covered %zu, indirect light %zu\n",covered,lit);
    CHECK(covered>result->count/2);
    CHECK(lit>result->count/10);
    CHECK(result->count<=SurfelSet::limit);
    std::printf("Atrium pass %d: %zu surfels, %u pages, %u completed\n",pass,result->count,result->preview->pageCount,result->completedPasses);
    std::fflush(stdout);
    if (result->completedPasses==2) break;
  }
  CHECK(result->completedPasses==2);
}

TEST_CASE("Local Sponza GLB and linked glTF respect level residency")
{
  for (const char* key:{"CARVER_SPONZA","CARVER_SPONZA_LINKED"}) {
    const char* file=std::getenv(key);
    if (!file) continue;
    ImportProgress progress;
    auto report=ConvertContent(file,"Sponza",1,"",true,progress);
    INFO(report.error);
    REQUIRE(report.error.empty());
    REQUIRE(report.asset.indices==786801);
    REQUIRE(report.asset.images>=68);
    auto result=ConvertContent(file,"Sponza",1,report.asset.model.assetId,false,progress);
    INFO(result.error);
    REQUIRE(result.error.empty());
    auto& a=result.asset;
    REQUIRE(a.materials.size()==25);
    CHECK(a.masked>0);
    CHECK(a.textures.size()>12);
    CHECK(a.model.Geometry()->vertices.size()==report.asset.vertices);
    std::string message;
    Scene scene;
    {
      REQUIRE(std::filesystem::exists(ProjectRoot()/"phase15-fixture.txt"));
      REQUIRE(PublishContent(a,message));
      SurfaceMaterial wet;
      wet.name="Wet rock";
      wet.roughness=.08f;
      REQUIRE(SaveSurface(wet,message));
      auto id=wet.assetId;
      wet.name="Polished rock";
      REQUIRE(SaveSurface(wet,message));
      CHECK(ReadSurface(id).name==wet.name);
      MaterialLibrary paints;
      REQUIRE(UseSurface(paints,id,message));
      REQUIRE(UseSurface(paints,id,message));
      CHECK(paints.entries.size()==1);
      CHECK(paints.entries.front().roughness==.08f);
    paints.entries.front().name="Renamed";
    auto byId=paints.Resolve("asset://"+id,glm::vec3(1),Projection::Authored,0,glm::mat4(1),*paints.Pages());
    CHECK(byId.params.pbr.x==.08f);
      auto ids=ContentIndex();
      REQUIRE(std::find(ids.begin(),ids.end(),a.model.assetId)!=ids.end());
      auto saved=ReadContent(a.model.assetId);
      CHECK(saved.textures==a.textures);
      REQUIRE(saved.model.Geometry()!=nullptr);
      CHECK(saved.model.Geometry()->indices.size()==a.model.Geometry()->indices.size());
      a=std::move(saved);
    }
    INFO(message);
    REQUIRE(AttachContent(scene,a,message));
    auto pages=scene.materials.Pages();
    CHECK_FALSE(pages->overflow);
    CHECK(pages->names.size()>12);
    CHECK(pages->pixels.size()<=6*1024*1024);
    // Isolate each imported mask on a UV quad. Other atrium geometry
    // cannot accidentally hide a false hit or a false miss.
    unsigned tested=0;
    for (const auto& src:a.materials) if (src.alpha=="MASK") {
      auto m=scene.materials.Resolve(src.surface.name,glm::vec3(1),Projection::Authored,0,glm::mat4(1),*pages);
      REQUIRE(m.params.variation.w==doctest::Approx(1+src.cutoff));
      REQUIRE(m.params.layers.x>=0);
      Scene fixture;
      fixture.materials=scene.materials;
      auto quad=std::make_shared<MeshData>();
      for (int k=0;k<4;++k) {
        glm::vec2 uv(float(k%2),float(k/2));
        quad->vertices.push_back({{uv.x,0,uv.y},{0,1,0},glm::packHalf2x16(uv)});
      }
      quad->indices={0,2,1,1,2,3};
      ModelAsset model;
      model.name="Mask";
      model.slots.push_back({"test",src.surface.name,6});
      model.mesh=quad;
      fixture.models.push_back(model);
      Object panel;
      panel.brushType=BrushType::Standalone;
      panel.model=model.name;
      fixture.objects.push_back(panel);
      WorldLighting world(fixture,{});
      REQUIRE(world.TriangleCount()==2);
      auto set=world.GenerateSurfels(.06f);
      REQUIRE(set);
      REQUIRE(set->batches.size()==1);
      REQUIRE(set->count==set->batches.front()->samples.size());
      REQUIRE(set->count>0);
      for (const auto& sample:set->batches.front()->samples) {
        auto p=sample.position;
        CHECK(pages->SampleRGBA(m.params.layers.x,{p.x,p.z}).a*m.params.tint.a>=src.cutoff-.0001f);
      }
      SkyVisibilityStats stats;
      SkyUpdate update;
      REQUIRE(world.Bake({0,1,0},{},nullptr,stats,update));
      int hits=0,holes=0;
      for(int y=0;y<32;y++) for(int x=0;x<32;x++) {
        glm::vec2 uv((x+.31f)/32,(y+.47f)/32);
        float alpha=pages->SampleRGBA(m.params.layers.x,uv).a*m.params.tint.a;
        if (std::abs(alpha-src.cutoff)<.001f) continue;
        bool covered=alpha>=src.cutoff;
        float d=2;
        REQUIRE(world.Occluded({uv.x,1,uv.y},{0,-1,0},d)==covered);
        d=2;
        glm::vec3 n,c;
        REQUIRE(world.ClosestSurface({uv.x,1,uv.y},{0,-1,0},d,n,c)==covered);
        covered ? ++hits : ++holes;
      }
      std::printf("Mask %s: %d covered, %d open\n",src.surface.name.c_str(),hits,holes);
      CHECK(hits>0);
      CHECK(holes>0);
      ++tested;
    }
    REQUIRE(tested>0);
    int normals=0;
    for (auto& source:a.materials) {
      auto& m=source.surface;
      if (m.normalMap.empty()) continue;
      auto surface=scene.materials.Resolve(m.name,glm::vec3(1),Projection::Authored,0,glm::mat4(1),*pages);
      REQUIRE(surface.params.layers.y>=0);
      CHECK(surface.params.pbr.z>0);
      auto blocks=TextureDetail::Read("l:"+m.normalMap,true);
      REQUIRE(blocks.blocks.size()==TextureDetail::bytes);
      ++normals;
    }
    REQUIRE(normals>0);
    std::printf("Verified %d normal bindings\n",normals);
    scene.models.front().completeMaps=false;
    for (auto& m:scene.materials.entries) m.normalMap.clear();
    auto legacyPath=(ProjectRoot()/"levels/legacy.scene.json").string();
    REQUIRE(SaveScene(legacyPath,scene));
    Scene upgraded;
    REQUIRE(LoadScene(legacyPath,upgraded,&message));
    REQUIRE(upgraded.models.at(0).completeMaps);
    CHECK(std::count_if(upgraded.materials.entries.begin(),upgraded.materials.entries.end(),
      [](auto& m){return !m.normalMap.empty();})==normals);
    REQUIRE(AttachContent(scene,a,message));
    CHECK(std::count_if(scene.materials.entries.begin(),scene.materials.entries.end(),
      [](auto& m){return !m.normalMap.empty();})==normals);
    Object box;
    box.brushType=BrushType::Standalone;
    box.model="Sponza";
    const auto& first=scene.models.front().slots.front();
    box.AssignSlot(first.key,"Wet Rock");
    CHECK(box.SlotName(first.key,first.material)=="Wet Rock");
    CHECK(first.material!="Wet Rock");
    CHECK(json(box).get<Object>().SlotName(first.key,first.material)=="Wet Rock");
    REQUIRE(ModelPlacementsFit(scene,nullptr,&box));
    scene.objects.push_back(box);
    CHECK_FALSE(ModelPlacementsFit(scene,nullptr,&box));
    std::printf("Sponza %zu bytes, %zu vertices, %zu indices, %zu textures, %zu alpha slots, %zu resident pages\n",
        a.bytes,a.vertices,a.indices,a.textures.size(),a.masked,pages->names.size());
  }
}


namespace {
Object Box(uint32_t id, BrushType mode, glm::vec3 p, glm::vec3 size)
{
  Object box;
  box.id = id;
  box.brushType = mode;
  box.transform.position = p;
  box.transform.scale = size;
  box.collides = false;
  return box;
}

TEST_CASE("Mist follows Carver slopes, CSG cuts and static models within the box")
{
  Scene s;
  auto& r=s.render;
  r.volumetricFog=true;
  r.screenSpaceFog=true;
  r.fogSteps=12; r.fogHistoryWeight=.75f;
  r.normalizedFog=true; r.adaptiveFog=false; r.nearSunShadows=false;
  s.lights.emplace_back().fogScattering=.25f;
  s.lights.back().lightsFog=false;
  r.fogSunAnisotropy=.42f;
  r.fogLampAnisotropy=.15f;
  auto& z=r.fogZones.emplace_back();
  z.id=44;
  z.transform.scale={10,10,10};
  z.wind={1,0,-3};
  s.objects={Box(1,BrushType::Additive,{0,0,0},{12,1,12}),
             Box(2,BrushType::Subtractive,{0,0,0},{3,3,3}),
             Box(3,BrushType::Standalone,{3,2,0},{2,1,4})};
  ChunkMap chunks;
  auto& mesh=chunks[ChunkKey{}].mesh;
  mesh.vertices={{{-5,1,-4},{0,1,0}},{{-5,1,4},{0,1,0}},{{-1,3,0},{0,1,0}}};
  mesh.indices={0,1,2};
  FogFloorCache cache;
  cache.Update(1,s,chunks);
  auto height=[&](int x){return cache.entries[0].floor.rows[8*4+x/4][x%4];};
  CHECK(height(7)==0);
  CHECK(height(10)==doctest::Approx(.55f));
  CHECK(height(12)==doctest::Approx(.75f));
  CHECK(height(3)>height(1));
  s.objects[2].transform.position.y=3;
  cache.Update(2,s,chunks);
  CHECK(height(12)==doctest::Approx(.85f));
  z.transform.position.y=20;
  cache.Update(2,s,chunks);
  CHECK(height(12)==0);
  auto copy=json(s).get<Scene>();
  REQUIRE(copy.render.fogZones.size()==1);
  CHECK(copy.render.fogZones[0].wind==z.wind);
  CHECK(copy.render.volumetricFog);
  CHECK(copy.render.screenSpaceFog);
  CHECK(copy.render.fogSteps==12);
  CHECK(copy.render.fogHistoryWeight==.75f);
  CHECK(copy.render.normalizedFog);
  CHECK_FALSE(copy.render.adaptiveFog);
  CHECK_FALSE(copy.render.nearSunShadows);
  REQUIRE(copy.lights.size()==s.lights.size());
  CHECK_FALSE(copy.lights.back().lightsFog);
  CHECK(copy.lights.back().fogScattering==.25f);
  CHECK(copy.render.fogSunAnisotropy==r.fogSunAnisotropy);
  CHECK(copy.render.fogLampAnisotropy==r.fogLampAnisotropy);
  CHECK_FALSE(Scene{}.render.volumetricFog);
}

constexpr glm::vec3 up(0, 1, 0);
struct Result {
  SkyUpdate update;
  SkyVisibilityStats stats;
  std::shared_ptr<SkyVolume> volume;

  Result(const Scene& scene, const ChunkMap& chunks = {}, const Result* old = nullptr,
         const std::string& path = {}, glm::vec3 sun = up)
  {
    if (old) update.previous = old->update.next;
    SkyVisibilitySettings settings;
    settings.rays = 8;
    settings.maxCells = 32000;
    volume = WorldLighting(scene, chunks).Bake(sun, settings, nullptr, stats, update, path);
  }

  int channel(glm::vec3 p, int c = 1) const
  {
    REQUIRE(volume);
    const auto& v = *volume;
    const auto i = glm::ivec3(glm::floor((p - v.origin) / v.cell));
    REQUIRE(glm::all(glm::greaterThanEqual(i, glm::ivec3(0))));
    REQUIRE(glm::all(glm::lessThan(i, v.dims)));
    return v.texels[4 * ((size_t(i.z) * v.dims.y + i.y) * v.dims.x + i.x) + c];
  }
};
}  // namespace

TEST_CASE("World bake uses the actual cut, transformed standalone panel and Carver chunks together")
{
  Layout layout;
  Chamber chamber;
  chamber.id = layout.NewId();
  chamber.pos = {-14, 0, 0};
  chamber.radius = 4;
  chamber.height = 5;
  layout.chambers.push_back(chamber);
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE_FALSE(mesher.Chunks().empty());
  Scene scene;
  scene.objects = {Box(1, BrushType::Additive, {4, 4, 0}, {12, 1, 10}),
                   Box(2, BrushType::Subtractive, {4, 4, 0}, {4, 4, 4})};
  Result hole(scene, mesher.Chunks());
  CHECK(hole.channel({-14, 1, 0}) == 0);
  CHECK(hole.channel({-14, 1, 0}, 0) == 0);
  CHECK(hole.channel({1, 1, 0}) == 0);
  CHECK(hole.channel({4, 1, 0}) == 255);
  auto cover = Box(3, BrushType::Standalone, {4, 4, 0}, {4, 4, 1});
  cover.shape = PrimitiveShape::Plane;
  cover.transform.scale = {4, 1, 4};
  scene.objects.push_back(cover);
  Result closed(scene, mesher.Chunks(), &hole);
  CHECK(closed.channel({4, 1, 0}) == 0);
  CHECK(closed.channel({4, 3, 0}, 0) < hole.channel({4, 3, 0}, 0));
  CHECK(closed.stats.reused > 0);
  Result full(scene, mesher.Chunks());
  REQUIRE(full.volume);
  CHECK(closed.volume->texels == full.volume->texels);
  scene.objects.back().transform.rotationDeg.x = 90;
  Result rotated(scene, mesher.Chunks(), &closed);
  CHECK(rotated.channel({4, 1, 0}) == 255);
  scene.objects.pop_back();
  Result removed(scene, mesher.Chunks(), &rotated);
  REQUIRE(removed.volume);
  CHECK(removed.volume->texels == hole.volume->texels);
}

TEST_CASE("Standalone-only and CSG-only levels bake without a cave")
{
  Scene scene;
  CHECK_FALSE(Result(scene).volume);
  scene.objects.push_back(Box(1, BrushType::Standalone, {150, 4, -20}, {6, 1, 6}));
  Result box(scene);
  CHECK(box.channel({150, 2, -20}) == 0);
  CHECK(box.channel({150, 5, -20}) == 255);
  scene.objects.front().brushType = BrushType::Additive;
  Result solid(scene);
  CHECK(solid.channel({150, 2, -20}) == 0);
  scene.objects.push_back(Box(2, BrushType::Subtractive, {150, 4, -20}, {3, 3, 3}));
  Result opening(scene, {}, &solid);
  CHECK(opening.channel({150, 2, -20}) == 255);
  scene.MoveObject(2, 1, false);
  Result reordered(scene, {}, &opening);
  CHECK(reordered.channel({150, 2, -20}) == 0);
}

TEST_CASE("World volume bounds, cancellation and cache validation")
{
  Scene scene;
  scene.objects.push_back(Box(1, BrushType::Standalone, {0, 0, 0}, {4, 1, 4}));
  WorldLighting world(scene, {});
  SkyVisibilityStats stats;
  SkyUpdate update;
  std::atomic<bool> cancelled{true};
  CHECK_FALSE(world.Bake(up, {}, &cancelled, stats, update));
  CHECK_FALSE(update.next);
  SkyVisibilitySettings small;
  small.maxCells = 512;
  auto grid = WorldGrid({{-500, -3, -8}, {500, 3, 8}}, small);
  REQUIRE(grid);
  CHECK(grid->dims.x * grid->dims.y * grid->dims.z <= small.maxCells);
  CHECK(grid->cell > 1);

  namespace fs = std::filesystem;
  auto dir = fs::temp_directory_path() / ("CarverLight-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  REQUIRE(fs::create_directory(dir));
  const auto path = (dir / "sample.lighting").string();
  Result first(scene, {}, nullptr, path);
  REQUIRE(first.volume);
  REQUIRE_FALSE(first.stats.writeFailed);
  Result cached(scene, {}, nullptr, path);
  REQUIRE(cached.volume);
  CHECK(cached.stats.diskHit);
  CHECK(first.volume->texels == cached.volume->texels);
  REQUIRE(ProbeDebug::Available(*cached.volume));
  REQUIRE(first.volume->probes.size() == cached.volume->probes.size());
  CHECK(std::equal(first.volume->probes.begin(), first.volume->probes.end(), cached.volume->probes.begin(),
                   [](auto a, auto b) { return a.state == b.state && a.Face() == b.Face(); }));
  std::ofstream(path, std::ios::binary | std::ios::trunc) << "incomplete";
  Result repaired(scene, {}, nullptr, path);
  CHECK_FALSE(repaired.stats.diskHit);
  scene.objects.front().transform.position.y += 0.1f;
  Result changed(scene, {}, nullptr, path);
  CHECK_FALSE(changed.stats.diskHit);
  Result turned(scene, {}, nullptr, path, {1, 1, 0});
  CHECK_FALSE(turned.stats.diskHit);
  fs::remove(path);
  fs::remove(dir);
}

TEST_CASE("Single sided Carver roof rejects rock probes regardless of triangle winding")
{
  ChunkMap chunks;
  auto& mesh = chunks[ChunkKey{}].mesh;
  const glm::vec3 air(0, -1, 0);
  mesh.vertices = {{{-8,0,-8},air}, {{8,0,-8},air}, {{8,0,8},air}, {{-8,0,8},air}};
  mesh.indices = {0,1,2, 0,2,3};
  Result roof(Scene{}, chunks);
  REQUIRE(roof.volume);
  CHECK(roof.channel({0,-0.5f,0}, 3) == 255);
  CHECK(roof.channel({0,-0.5f,0}, 1) == 0);
  CHECK(roof.channel({0,-0.5f,0}, 2) == 0);
  for (int channel = 0; channel < 4; ++channel)
    CHECK(roof.channel({0,0.5f,0}, channel) == 0);
  mesh.indices = {2,1,0, 3,2,0};
  Result flipped(Scene{}, chunks);
  REQUIRE(flipped.volume);
  CHECK(flipped.volume->texels == roof.volume->texels);
  // Changing only the normals must invalidate the solid-side classification.
  for (auto& vertex : mesh.vertices) vertex.normal = -air;
  Result floor(Scene{}, chunks, &flipped);
  CHECK(floor.channel({0,0.5f,0}, 3) == 255);
  CHECK(floor.channel({0,0.5f,0}, 1) == 255);
  CHECK(floor.channel({0,-0.5f,0}, 3) == 0);
}

TEST_CASE("A thin two-sided standalone roof blocks bounce without claiming surrounding air")
{
  Scene scene;
  auto plane = Box(1, BrushType::Standalone, {0,0,0}, {12,1,12});
  plane.shape = PrimitiveShape::Plane;
  scene.objects.push_back(plane);
  Result roof(scene);
  CHECK(roof.channel({0,-0.5f,0}, 3) == 255);
  CHECK(roof.channel({0,0.5f,0}, 1) == 255);
  CHECK(roof.channel({0,-0.5f,0}, 1) == 0);
  CHECK(roof.channel({0,-0.5f,0}, 2) == 0);
}

TEST_CASE("Buried chamber walls stay dark across the shader interpolation footprint")
{
  Layout layout;
  Chamber room;
  room.id = layout.NewId();
  room.shell.mode = RockMode::Buried;
  room.radius = 5;
  room.height = 6;
  layout.chambers.push_back(room);
  CaveMesher mesher;
  mesher.Update(layout);
  Result baked(Scene{}, mesher.Chunks());
  REQUIRE(baked.volume);
  const auto& v = *baked.volume;
  int samples = 0, leaked = 0, valid = 0;
  for (const auto& [key, chunk] : mesher.Chunks()) {
    for (const auto& vertex : chunk.mesh.vertices) {
      const auto p = vertex.position + vertex.normal * std::min(0.5f, 0.55f * v.cell);
      const auto base = glm::ivec3(glm::floor((p - v.origin) / v.cell - 0.5f));
      bool air = false, light = false;
      for (int corner = 0; corner < 8; ++corner) {
        const auto c = base + glm::ivec3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
        const auto offset = 4 * ((size_t(c.z) * v.dims.y + c.y) * v.dims.x + c.x);
        air |= v.texels.at(offset + 3) != 0;
        light |= v.texels.at(offset) || v.texels.at(offset + 1) || v.texels.at(offset + 2);
      }
      ++samples;
      if (air) ++valid;
      if (light) ++leaked;
    }
  }
  CHECK(samples > 0);
  CHECK(valid == samples);
  CHECK(leaked == 0);
}

TEST_CASE("Carver floor, CSG roof opening and standalone cover share indirect visibility")
{
  ChunkMap chunks;
  auto& mesh = chunks[ChunkKey{}].mesh;
  mesh.vertices = {{{-8,0,-8},up}, {{8,0,-8},up}, {{8,0,8},up}, {{-8,0,8},up}};
  mesh.indices = {0,1,2, 0,2,3};
  Result floor(Scene{}, chunks);
  const glm::vec3 low(0.5f, 0.5f, 0.5f);
  CHECK(floor.channel(low, 0) < floor.channel({0,2.5f,0}, 0));
  CHECK(floor.channel(low, 1) == 255);
  CHECK(floor.channel(low, 2) > floor.channel({0,2.5f,0}, 2));

  Scene scene;
  scene.objects = {Box(1, BrushType::Additive, {0,5,0}, {16,1,16}),
                   Box(2, BrushType::Subtractive, {0,5,0}, {6,3,6})};
  Result open(scene, chunks);
  CHECK(open.channel(low, 2) > 0);
  auto cover = Box(3, BrushType::Standalone, {0,5,0}, {8,1,8});
  cover.shape = PrimitiveShape::Plane;
  scene.objects.push_back(cover);
  Result covered(scene, chunks, &open);
  CHECK(covered.channel(low, 2) == 0);
  Result full(scene, chunks);
  REQUIRE(full.volume);
  CHECK(covered.volume->texels == full.volume->texels);
}

TEST_CASE("Standalone and CSG floors both reflect sunlight and occlude ambient sky")
{
  for (auto mode : {BrushType::Standalone, BrushType::Additive}) {
    Scene scene;
    scene.objects.push_back(Box(1, mode, {0,-0.5f,0}, {12,1,12}));
    Result floor(scene);
    CHECK(floor.channel({0,0.5f,0}, 0) < 255);
    CHECK(floor.channel({0,0.5f,0}, 2) > 0);
    CHECK(floor.channel({0,2.5f,0}, 2) < floor.channel({0,0.5f,0}, 2));
  }
}

TEST_CASE("Repainting CSG and standalone reflectors updates both indirect light paths")
{
  for (auto mode : {BrushType::Standalone, BrushType::Additive}) {
    Scene scene;
    scene.objects.push_back(Box(1, mode, {0,-0.5f,0}, {12,1,12}));
    scene.objects[0].albedo.rgb = {1,0,0};
    Result red(scene);
    REQUIRE(red.volume);
    const auto& v = *red.volume;
    const int stride = 4 * v.dims.x * v.dims.y * v.dims.z;
    REQUIRE(v.texels.size() == size_t(stride) * 4);
    scene.objects[0].albedo.rgb = {0,0,1};
    Result blue(scene, {}, &red);
    Result full(scene);
    REQUIRE(blue.volume);
    REQUIRE(full.volume);
    CHECK(blue.volume->texels == full.volume->texels);
    const glm::vec3 p(0.5f);
    for (int offset : {stride, 2*stride}) {
      CHECK(red.channel(p, offset) > 0);
      CHECK(red.channel(p, offset+2) == 0);
      CHECK(blue.channel(p, offset) == 0);
      CHECK(blue.channel(p, offset+2) > 0);
    }
    CHECK(red.channel(p, 1) == blue.channel(p, 1));
    CHECK(red.channel(p, stride+3) > 0);
    CHECK(red.channel(p, 2*stride+3) > 0);
    CHECK(red.channel(p, 3*stride+1) > red.channel(p, 3*stride));
  }
}

TEST_CASE("Closed faces block both directions but only the exterior reflects")
{
  for (auto mode : {BrushType::Standalone, BrushType::Additive}) {
    Scene scene;
    auto panel = Box(1, mode, {3,0,0}, {4,1,2});
    panel.transform.rotationDeg.z = 90;
    panel.albedo.rgb = {0.2f, 0.4f, 1};
    scene.objects.push_back(panel);
    WorldLighting world(scene, {});
    SkyUpdate update;
    SkyVisibilityStats stats;
    REQUIRE(world.Bake(up, {}, nullptr, stats, update));
    CHECK(stats.triangles == world.TriangleCount());
    glm::vec3 normal{}, color{};
    const glm::vec3 right(1,0,0);
    float distance = 10;
    REQUIRE(world.ClosestSurface({0,0,0}, right, distance, normal, color));
    CHECK(distance == doctest::Approx(2.5));
    CHECK(normal.x < -0.999f);
    CHECK(color == panel.albedo.rgb);
    distance = 10;
    REQUIRE(world.ClosestSurface({3,0,0}, right, distance, normal, color));
    CHECK(distance == doctest::Approx(0.5));
    CHECK(normal == glm::vec3(0));
    CHECK(color == glm::vec3(0));
  }
}

TEST_CASE("The interior wall of a CSG through-cut faces the opening and records the cutter color")
{
  Scene scene;
  scene.objects = {Box(1, BrushType::Additive, {}, {8,4,8}),
                   Box(2, BrushType::Subtractive, {}, {2,8,2})};
  scene.objects.back().albedo.rgb = {1,0,0};
  WorldLighting world(scene, {});
  SkyUpdate update;
  SkyVisibilityStats stats;
  REQUIRE(world.Bake(up, {}, nullptr, stats, update));
  float distance = 10;
  CHECK_FALSE(world.Occluded({}, up, distance));
  Result cut(scene);
  CHECK(cut.channel({0.5f,0.5f,0.5f}, 3) == 255);
  CHECK(cut.channel({1.5f,0.5f,0.5f}, 3) == 0);
  glm::vec3 normal{}, color{};
  REQUIRE(world.ClosestSurface({}, {1,0,0}, distance, normal, color));
  CHECK(distance == doctest::Approx(1));
  CHECK(normal.x < -0.999f);
  CHECK(color == glm::vec3(1,0,0));
}

TEST_CASE("Standalone sheets reflect from either side and the grid records world spacing")
{
  Scene scene;
  auto sheet = Box(1, BrushType::Standalone, {-7,0,4}, {8,1,8});
  sheet.shape = PrimitiveShape::Plane;
  scene.objects.push_back(sheet);
  WorldLighting world(scene, {});
  SkyUpdate update;
  SkyVisibilityStats stats;
  SkyVisibilitySettings settings;
  settings.cell = 0.5f;
  auto grid = world.Bake(up, settings, nullptr, stats, update);
  REQUIRE(grid);
  CHECK(grid->cell == 0.5f);
  CHECK(grid->dims == update.next->dims);
  CHECK(grid->origin == update.next->origin);
  CHECK(stats.cells == grid->dims.x * grid->dims.y * grid->dims.z);
  CHECK(grid->texels.size() == size_t(stats.cells) * SkyVolume::worldStride);
  for (float side : {-1.f, 1.f}) {
    glm::vec3 normal{}, color{};
    float distance = 3;
    REQUIRE(world.ClosestSurface({-7,side,4}, -side * up, distance, normal, color));
    CHECK(distance == doctest::Approx(1));
    CHECK(normal.y * side > 0.999f);
  }
  settings.maxCells = 512;
  const auto bounds = world.Bounds();
  auto capped = WorldGrid(bounds, settings);
  REQUIRE(capped);
  CHECK(capped->cell > settings.cell);
  CHECK(capped->dims.x * capped->dims.y * capped->dims.z <= settings.maxCells);
  CHECK(glm::all(glm::lessThanEqual(capped->origin, bounds.min)));
  CHECK(glm::all(glm::greaterThanEqual(capped->origin + glm::vec3(capped->dims) * capped->cell, bounds.max)));
  settings.cell = 0;
  CHECK_FALSE(WorldGrid(bounds, settings));
}

TEST_CASE("Standalone solid interiors carry no interpolation weight")
{
  Scene scene;
  scene.objects.push_back(Box(1, BrushType::Standalone, {}, {4,4,4}));
  Result box(scene);
  CHECK(box.channel({1.5f,0.5f,0.5f}, 3) == 0);
  CHECK(box.channel({2.5f,0.5f,0.5f}, 3) == 255);
}

TEST_CASE("A ray along the split of a standalone face still finds the entry")
{
  Scene scene;
  scene.objects.push_back(Box(1, BrushType::Standalone, {}, {4,4,4}));
  WorldLighting world(scene, {});
  SkyUpdate update;
  SkyVisibilityStats stats;
  REQUIRE(world.Bake(up, {}, nullptr, stats, update));
  for (float x : {-0.00001f, 0.f, 0.00001f}) {
    glm::vec3 normal{}, color{};
    bool inside = false;
    float distance = 10;
    REQUIRE(world.ClosestSurface({x,3,0}, -up, distance, normal, color, &inside));
    CHECK_FALSE(inside);
    CHECK(distance == doctest::Approx(1));
    CHECK(normal.y > 0.999f);
  }
}

TEST_CASE("Probe inspector decodes exact centers, reflected color, face and relighting normal")
{
  Scene scene;
  scene.objects.push_back(Box(1, BrushType::Additive, {0,-1,0}, {10,2,10}));
  scene.objects[0].albedo.rgb = {0,1,0};
  Result floor(scene);
  REQUIRE(floor.volume);
  const auto& v = *floor.volume;
  REQUIRE(ProbeDebug::Available(v));
  const auto q = glm::ivec3(glm::floor((glm::vec3(0.5f) - v.origin) / v.cell));
  const auto p = ProbeDebug::Read(v, q);
  CHECK(p.position == glm::vec3(0.5f));
  CHECK(p.valid);
  CHECK(p.state == ProbeState::Air);
  CHECK(p.sun == 1);
  CHECK(p.sky == doctest::Approx(floor.channel(p.position, 0) / 255.f));
  CHECK(p.reflected.g > 0);
  CHECK(p.reflected.r == 0);
  CHECK(p.tint.g > 0);
  CHECK(p.face == up);
  CHECK(p.normal.y > 0.99f);
  CHECK(p.distance == doctest::Approx(0.5f).epsilon(0.08));
  const auto interior = ProbeDebug::Read(v, q - glm::ivec3(0,1,0));
  CHECK_FALSE(interior.valid);
  CHECK(interior.state == ProbeState::Solid);
  CHECK_FALSE(ProbeDebug::Read(v, v.dims).valid);
  SkyVolume truncated = v;
  truncated.probes.pop_back();
  CHECK_FALSE(ProbeDebug::Available(truncated));
}

TEST_CASE("Model import, cached geometry, slots, reimport, UV bake and picking")
{
  auto dir=ProjectRoot()/"assets"/"models";
  Scene s;
  std::string error;
  auto load=[&](const char* file,float scale) {
    bool ok=ImportModel(s,dir/file,"Signal",scale,error);
    INFO(error);
    REQUIRE(ok);
  };
  load("Signal.gltf",1);
  REQUIRE(s.models.size()==1);
  auto& model=s.models.front();
  REQUIRE(model.slots.size()==2);
  REQUIRE(model.Geometry());
  CHECK(model.Geometry()->indices.size()==72);
  CHECK(s.materials.Pages()->names.size()==1);
  auto key=model.revision;
  model.slots[1].material="Blue";
  auto& m=s.materials.entries.emplace_back();
  m.name="Blue";
  m.baseColor.rgb={0,0,1};
  load("Signal.glb",1);
  CHECK(s.models.front().revision==key);
  REQUIRE(s.models.front().slots[1].material=="Blue");
  CHECK_FALSE(ImportModel(s,dir/"Signal.bin","Signal",1,error));
  CHECK(s.models.front().revision==key);
  auto& o=s.objects.emplace_back(Box(7,BrushType::Standalone,{},glm::vec3(1)));
  o.model="Signal";
  o.collides=true;
  auto saved=json(s).get<Scene>();
  REQUIRE(saved.models[0].Geometry());
  auto source=MakeObjectActor("Prop");
  auto& part=std::get<MeshPart>(source.components.front());
  part.model="Signal";
  part.offset={1,0,0};
  part.scale=glm::vec3(1);
  auto& prop=saved.actors.emplace_back();
  prop.id=10;
  prop.asset="Prop";
  prop.transform.position={4,0,0};
  float bound=1.5f;
  uint32_t selected=0;
  CHECK_FALSE(PickActor(saved,{source},{5,3,0},-up,bound,selected));
  bound=4;
  REQUIRE(PickActor(saved,{source},{5,3,0},-up,bound,selected));
  CHECK(selected==10);
  CHECK(bound==doctest::Approx(1.75f));
  StaticMesh collision;
  REQUIRE(ModelCollision(saved,saved.objects[0],collision));
  REQUIRE(collision.indices.size()==72);
  Physics physics;
  REQUIRE(physics.Init());
  physics.SetStaticMeshes({collision});
  RayHit hit;
  REQUIRE(physics.Raycast({0,3,0},-up,10,hit));
  CHECK(hit.distance==doctest::Approx(1.75f));
  saved.objects[0].collides=false;
  CHECK_FALSE(ModelCollision(saved,saved.objects[0],collision));
  float distance=10;
  uint32_t id=0;
  REQUIRE(RaycastObjects(saved,{0,3,0},-up,distance,id));
  CHECK(id==7);
  CHECK(distance==doctest::Approx(1.75f));
  WorldLighting lighting(saved,{});
  auto donors=lighting.GenerateSurfels(.2f);
  REQUIRE(donors->batches.size()==2);
  CHECK(donors->batches[1]->samples[0].diffuse==glm::vec3(0,0,1));
  SkyVisibilityStats stats;
  SkyUpdate update;
  REQUIRE(lighting.Bake(up,{},nullptr,stats,update));
  glm::vec3 normal,color;
  distance=10;
  REQUIRE(lighting.ClosestSurface({0,3,0},-up,distance,normal,color));
  CHECK(color==glm::vec3(0,0,1));
  distance=10;
  REQUIRE(lighting.ClosestSurface({0,.5f,2},{0,0,-1},distance,normal,color));
  const auto pages=saved.materials.Pages();
  auto base=pages->Sample(0,{.5f,.5f});
  CHECK(glm::length(color-base*glm::vec3(.4f,.5f,.7f))<.001f);
  load("Signal.glb",2);
  CHECK(s.models[0].revision!=key);
  CHECK(s.objects[0].model=="Signal");
  REQUIRE(RaycastObjects(s,{0,3,0},-up,distance,id));
  CHECK(distance==doctest::Approx(.5f));
}

TEST_CASE("Shared material survives scene reload and shades cave, cuts and standalone donors")
{
  ChunkMap chunks;
  auto& mesh = chunks[ChunkKey{-1,0,3}].mesh;
  mesh.vertices = {{{-5,0,0},up},{{-3,0,0},up},{{-3,0,2},up}};
  mesh.indices = {0,1,2};
  Scene s;
  s.objects = {Box(1,BrushType::Additive,{}, {6,2,6}),Box(2,BrushType::Subtractive,{}, {2,4,2}),
               Box(3,BrushType::Standalone,{10,1,0},{2,1,2})};
  auto& m=s.materials.entries.emplace_back();
  m.baseColor.rgb={1,.5f,.25f};
  m.metallic=.5f;
  m.emission.rgb={0,1,0};
  s.materials.rock=m.name;
  for (auto& o:s.objects) o.material=m.name;
  auto loaded=json(s).get<Scene>();
  WorldLighting world(loaded,chunks);
  auto first=world.GenerateSurfels(.5f);
  REQUIRE(first->batches.size()==4);
  for (const auto& batch:first->batches) {
    REQUIRE_FALSE(batch->samples.empty());
    CHECK(batch->samples.front().diffuse==glm::vec3(.5f,.25f,.125f));
    CHECK(batch->samples.front().emission==glm::vec3(0,1,0));
  }
  SkyVisibilityStats stats;
  SkyUpdate update;
  SkyVisibilitySettings settings;
  settings.rays=8;
  REQUIRE(world.Bake(up,settings,nullptr,stats,update));
  glm::vec3 normal,color;
  float distance=10;
  REQUIRE(world.ClosestSurface({10,4,0},-up,distance,normal,color));
  CHECK(color==glm::vec3(.5f,.25f,.125f));
  loaded.materials.entries[0].metallic=1;
  auto edited=WorldLighting(loaded,chunks).GenerateSurfels(.5f,first.get());
  for (auto& batch:edited->batches) CHECK(batch->samples.front().diffuse==glm::vec3(0));
}

TEST_CASE("Local CSG face assignments follow rotation and invalidate the correct surface")
{
  Scene s;
  auto& box=s.objects.emplace_back(Box(1,BrushType::Additive,{0,0,0},{2,2,2}));
  box.transform.rotationDeg={0,0,90};
  box.albedo.rgb={0,1,0};
  auto& m=s.materials.entries.emplace_back();
  m.baseColor.rgb={1,0,0};
  box.faceMaterials.positiveX=m.name;
  auto geometry=s.Geometry();
  const auto& mesh=*geometry->surfaces.at(1);
  size_t sum=0;
  for (const auto count:mesh.faceCounts) sum+=count;
  CHECK(sum==mesh.indices.size());
  REQUIRE(mesh.faceCounts[0]>0);
  WorldLighting world(s,{});
  auto samples=world.GenerateSurfels(.25f);
  REQUIRE(samples->batches.size()==1);
  int top=0,other=0;
  for (const auto& sample:samples->batches[0]->samples) {
    if (sample.normal.y>.99f) {
      ++top;
      REQUIRE(sample.diffuse==glm::vec3(1,0,0));
    } else {
      ++other;
      REQUIRE(sample.diffuse==glm::vec3(0,1,0));
    }
  }
  CHECK(top>0);
  CHECK(other>0);
  box.faceMaterials.positiveX.clear();
  CHECK(s.Geometry()==geometry);
  auto reset=WorldLighting(s,{}).GenerateSurfels(.25f,samples.get());
  CHECK(reset->batches[0]!=samples->batches[0]);
}

TEST_CASE("Project Slate pages decode once and texture both probe and surfel samples")
{
  Scene scene;
  auto& m=scene.materials.entries.emplace_back();
  m.baseMap="slate_base.png";
  m.ormMap="slate_orm.png";
  m.normalMap="slate_normal.png";
  m.projection=Projection::XZ;
  scene.materials.entries.push_back(scene.materials.entries.front());
  scene.materials.entries.back().name="Other";
  auto pages=scene.materials.Pages();
  REQUIRE(pages->errors.empty());
  REQUIRE(pages->names.size()==3);
  CHECK(scene.materials.Pages()==pages);
  CHECK(pages->pixels.size()==3*TexturePages::side*TexturePages::side*4);
  auto& floor=scene.objects.emplace_back(Box(1,BrushType::Standalone,{}, {2,1,2}));
  floor.material="Stone";
  auto ref=scene.materials.Resolve(floor.material,{1,1,1},Projection::Primitive,0,glm::mat4(1),*pages);
  WorldLighting world(scene,{});
  auto samples=world.GenerateSurfels(.25f);
  REQUIRE(samples->batches.size()==1);
  const auto& donor=samples->batches.front()->samples.front();
  CHECK(donor.diffuse==ref.Evaluate(*pages,donor.position,donor.normal).diffuse);
  SkyVisibilityStats stats;
  SkyUpdate update;
  REQUIRE(world.Bake(up,{},nullptr,stats,update));
  glm::vec3 normal,color;
  float distance=10;
  REQUIRE(world.ClosestSurface({.25f,2,.5f},-up,distance,normal,color));
  CHECK(color==ref.Evaluate(*pages,{.25f,.5f,.5f},up).diffuse);
  CHECK(glm::length(color-ref.Evaluate(*pages,{.5f,.5f,.5f},up).diffuse)>.001f);
}

TEST_CASE("Texture pages wrap, respect UV offsets and bound missing assets")
{
  MaterialLibrary library;
  auto& m=library.entries.emplace_back();
  m.baseMap="stripe.png";
  m.projection=Projection::XZ;
  TexturePages pages;
  pages.names={"s:stripe.png"};
  const auto side=TexturePages::side;
  pages.pixels.resize(side*side*4);
  for (unsigned i=0;i<side*side;++i) pages.pixels[4*i+(i%side<side/2 ? 0 : 1)]=255;
  auto sample=[&] {
    return library.Resolve(m.name,glm::vec3(0),Projection::Dominant,0,glm::mat4(1),pages)
      .Evaluate(pages,{-.75f,0,.5f},up).diffuse;
  };
  CHECK(sample()==glm::vec3(1,0,0));
  m.offsetU=.5f;
  CHECK(sample()==glm::vec3(0,1,0));
  for(unsigned i=0;i<TexturePages::limit+1;++i)
    library.entries.emplace_back().baseMap="../missing"+std::to_string(i);
  auto failed=library.Pages();
  CHECK(failed->overflow);
  CHECK(failed->requested.size()==TexturePages::limit);
  CHECK_FALSE(failed->errors.empty());
}

TEST_CASE("Surfel density follows surface area and survives edits by owner")
{
  ChunkMap chunks;
  auto& mesh = chunks[ChunkKey{-1,0,3}].mesh;
  mesh.vertices = {{{-5,0,0},up}, {{-3,0,0},up}, {{-3,0,2},up}, {{-5,0,2},up}};
  mesh.indices = {0,1,2, 0,2,3};
  Scene scene;
  scene.objects = {Box(1, BrushType::Additive, {}, {6,2,6}),
                   Box(2, BrushType::Subtractive, {}, {2,4,2}),
                   Box(3, BrushType::Standalone, {10,1,0}, {2,1,2})};
  scene.objects.back().shape = PrimitiveShape::Plane;
  scene.objects[1].albedo.rgb = {1,0,0};
  auto first = WorldLighting(scene,chunks).GenerateSurfels(0.25f);
  REQUIRE(first);
  REQUIRE(first->batches.size() == 4);
  CHECK_FALSE(first->limited);
  CHECK(first->area == doctest::Approx(4 + 64 + 48 + 16 + 8));
  CHECK(first->count == 140*16);
  const auto& caveBatch = *first->batches[0];
  CHECK(caveBatch.owner.x == -1);
  CHECK(caveBatch.owner.z == 3);
  CHECK(caveBatch.samples.size() == 64);
  CHECK(caveBatch.samples.front().normal == up);
  const auto& cut = *first->batches[2];
  CHECK(cut.owner.id == 2);
  CHECK(cut.albedo == glm::vec3(1,0,0));
  bool inward = true;
  for (auto& sample : cut.samples)
    inward &= glm::dot(sample.normal, sample.position) < -0.99f;
  CHECK(inward);
  const auto& sheet = *first->batches[3];
  REQUIRE(sheet.samples.size() == 128);
  CHECK(sheet.samples.front().position.y == doctest::Approx(1));
  CHECK(sheet.samples[0].normal == -sheet.samples[1].normal);
  CHECK(sheet.samples[0].position == sheet.samples[1].position);
  scene.objects.back().transform.position.y += 2;
  auto edited = WorldLighting(scene,chunks).GenerateSurfels(0.25f, first.get());
  REQUIRE(edited);
  CHECK(edited->reused == first->count - 128);
  CHECK(edited->batches[0] == first->batches[0]);
  CHECK(edited->batches[3]->samples.front().position.y == doctest::Approx(3));
  scene.objects.pop_back();
  auto removed = WorldLighting(scene,chunks).GenerateSurfels(0.25f, edited.get());
  CHECK(removed->batches.size() == 3);
  CHECK(removed->reused == removed->count);
}

TEST_CASE("Surfel generation respects cancellation, input bounds and density budget")
{
  Scene scene;
  scene.objects = {Box(5, BrushType::Standalone, {}, {100,1,100})};
  scene.objects[0].shape = PrimitiveShape::Plane;
  WorldLighting world(scene,{});
  std::atomic<bool> cancel{true};
  CHECK_FALSE(world.GenerateSurfels(0.1f,nullptr,&cancel));
  CHECK_THROWS(world.GenerateSurfels(0));
  auto bounded = world.GenerateSurfels(0.1f);
  REQUIRE(bounded);
  CHECK(bounded->limited);
  CHECK(bounded->count <= SurfelSet::limit);
  CHECK(bounded->count > 0);
  CHECK(bounded->batches[0]->samples[0].area * bounded->count == doctest::Approx(20000));
}
namespace {
void AddPanel(Scene& scene, ChunkMap& chunks, SurfelSource type, int id, float x, float y, float width, bool floor)
{
  if (type == SurfelSource::Carver) {
    auto& mesh = chunks[ChunkKey{id,0,0}].mesh;
    const auto n = floor ? up : -up;
    const float l = x-width/2, r = x+width/2;
    mesh.vertices = {{{l,y,-2},n},{{r,y,-2},n},{{r,y,2},n},{{l,y,2},n}};
    mesh.indices = {0,1,2,0,2,3};
  } else {
    const bool sheet = type == SurfelSource::Standalone;
    auto o = Box(id, sheet ? BrushType::Standalone : BrushType::Additive,
                 {x,y+(sheet ? 0.f : floor ? -0.25f : 0.25f),0},{width,0.5f,4});
    if (sheet) o.shape = PrimitiveShape::Plane;
    o.albedo.rgb = floor ? glm::vec3(1,0,0) : glm::vec3(1);
    scene.objects.push_back(o);
  }
}
}  // namespace

TEST_CASE("Each geometry type reflects into both others and receives a second bounce")
{
  using Source = SurfelSource;
  for (int donor = 0; donor < 3; ++donor) {
    CAPTURE(donor);
    Scene scene;
    ChunkMap chunks;
    AddPanel(scene,chunks,Source(donor),1,0,0,4,true);
    AddPanel(scene,chunks,Source((donor+1)%3),2,-1,2,2,false);
    AddPanel(scene,chunks,Source((donor+2)%3),3,1,2,2,false);
    SurfelLighting input;
    Light spot;
    spot.type = LightType::Spot;
    spot.position = {0,1,0};
    spot.rotationDeg = {-90,0,0};
    spot.spotAngleDeg = 110;
    spot.color.rgb = glm::vec3(1);
    input.lights.push_back(spot);
    auto set = WorldLighting(scene,chunks).SolveSurfels(0.25f,input);
    REQUIRE(set);
    REQUIRE(set->lighting.size() == 3);
    REQUIRE(set->preview);
    CHECK(ValidSurfaceVolume(*set->preview));
    glm::vec3 direct(0), first(0), second(0);
    for (size_t b = 0; b < set->batches.size(); ++b) {
      const auto& batch = *set->batches[b];
      REQUIRE(set->lighting[b].size() == batch.samples.size());
      glm::vec3 received(0), returned(0), source(0);
      for (size_t i = 0; i < batch.samples.size(); ++i) {
        const auto& s = batch.samples[i];
        const auto& v = set->lighting[b][i];
        direct += v.direct * batch.albedo * s.area;
        first += v.first * s.area;
        second += v.second * s.area;
        if (s.normal.y < -0.99f) {
          received += v.first;
          source += v.direct;
        }
        if (s.normal.y > 0.99f) returned += v.second;
      }
      if (batch.owner.source == Source(donor)) {
        CHECK(returned.r > 0);
      } else {
        CHECK(source == glm::vec3(0));
        CHECK(received.r > 0);
        if (Source(donor) == Source::Carver) CHECK(received.g > 0);
        else CHECK(received.g == 0);
      }
    }
    CHECK(glm::all(glm::lessThanEqual(first,direct + 0.001f)));
    CHECK(glm::all(glm::lessThanEqual(second,first + 0.001f)));

    // Reusing surface locations must never reuse irradiance after lights change.
    input.lights.front().enabled = false;
    auto dark = WorldLighting(scene,chunks).SolveSurfels(0.25f,input,set.get());
    REQUIRE(dark);
    CHECK(dark->reused == set->count);
    float energy = 0;
    for (auto& batch : dark->lighting)
      for (auto& v : batch) energy += glm::length(v.direct + v.first + v.second);
    CHECK(energy == 0);
  }
}

TEST_CASE("Transport invalidation matches a clean bake after insertion, relocation and removal")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Standalone,3,0,2,4,false);
  SurfelLighting input;
  input.skyTop = glm::vec3(1);
  input.skyHorizon = glm::vec3(0.25f);
  Light lamp;
  lamp.position = {0,1,0};
  input.lights.push_back(lamp);
  auto solve = [&](const SurfelSet* prior) {
    return WorldLighting(scene,chunks).SolveSurfels(0.25f,input,prior,nullptr,SurfaceLayout::Continuous);
  };
  auto prior = solve(nullptr);
  REQUIRE(prior);
  auto compare = [&] {
    auto incremental = solve(prior.get());
    auto clean = solve(nullptr);
    REQUIRE(incremental);
    REQUIRE(clean);
    REQUIRE(incremental->preview);
    REQUIRE(clean->preview);
    CHECK(incremental->preview->texels == clean->preview->texels);
    REQUIRE(incremental->lighting.size() == clean->lighting.size());
    float worst = 0;
    for (size_t b = 0; b < clean->lighting.size(); ++b) {
      REQUIRE(incremental->lighting[b].size() == clean->lighting[b].size());
      for (size_t i = 0; i < clean->lighting[b].size(); ++i) {
        const auto& a = incremental->lighting[b][i];
        const auto& c = clean->lighting[b][i];
        worst = std::max(worst,glm::distance(a.direct,c.direct)+glm::distance(a.first,c.first)
                        +glm::distance(a.second,c.second)+std::abs(a.accessibility-c.accessibility));
      }
    }
    CHECK(worst < 1e-6f);
    prior = incremental;
  };
  input.lights[0].position.x = 1;
  input.skyTop = glm::vec3(0.4f);
  compare();
  CHECK(prior->reusedPaths == prior->count);
  AddPanel(scene,chunks,SurfelSource::CSG,2,0,3,2,false);
  compare();
  CHECK(prior->reusedPaths > 0);
  CHECK(prior->reusedPaths < prior->reused);
  scene.objects.back().transform.position.y = 1;
  compare();
  scene.objects.pop_back();
  compare();
}

TEST_CASE("Shared edges block both ray directions across all geometry sources")
{
  for (auto kind : {SurfelSource::Carver,SurfelSource::CSG,SurfelSource::Standalone}) {
    Scene scene;
    ChunkMap chunks;
    AddPanel(scene,chunks,kind,1,0,0,4,true);
    WorldLighting world(scene,chunks);
    REQUIRE(world.SolveSurfels(0.5f,SurfelLighting{}));
    for (float side : {-1.f,1.f}) {
      for (int i = -7; i <= 7; ++i) {
        const float x = i*0.25f;
        float distance = 4;
        CHECK(world.Occluded({x,side,x},-side*up,distance));
      }
      float distance = 4;
      CHECK_FALSE(world.Occluded({2.1f,side,0},-side*up,distance));
    }
  }
}

TEST_CASE("Progressive passes retain bounded preview paths and reset on changed geometry")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Standalone,2,0,1,2,false);
  AddPanel(scene,chunks,SurfelSource::CSG,3,0,2,4,false);
  SurfelLighting env;
  env.skyTop = env.skyHorizon = glm::vec3(1);
  auto solve = [&](const SurfelSet* prior, bool refine) {
    return WorldLighting(scene,chunks).SolveSurfels(.5f,env,prior,nullptr,SurfaceLayout::Continuous,refine);
  };
  auto first = solve(nullptr,false);
  REQUIRE(first);
  auto next = first;
  for (unsigned pass = 2; pass <= 8; ++pass) {
    next = solve(next.get(),true);
    REQUIRE(next);
    CHECK(next->completedPasses == pass);
    REQUIRE(next->preview);
    CHECK(next->preview->pageCapacity == 4000);
    CHECK(next->preview->pageCount <= next->preview->pageCapacity);
    CHECK(next->preview->occupiedCells > 0);
    unsigned filled = 0;
    for (unsigned j=0; j<next->preview->pageCount; ++j)
      filled += next->preview->texels[32768*12+j];
    CHECK(filled == next->preview->occupiedCells);
    CHECK(next->transportBytes <= (8u<<20));
    CHECK(next->transport == first->transport);
    CHECK(next->reusedPaths == 0);
    CHECK(next->count == first->count);
  }
  bool changed = false;
  for (size_t b = 0; b < next->lighting.size(); ++b)
    for (size_t i = 0; i < next->lighting[b].size(); ++i)
      changed |= next->lighting[b][i].accessibility != first->lighting[b][i].accessibility;
  CHECK(changed);
  CHECK(first->completedPasses == 1);
  env.skyTop = env.skyHorizon = glm::vec3(0);
  auto dark = solve(next.get(),false);
  REQUIRE(dark);
  CHECK(dark->completedPasses == 1);
  CHECK(dark->reusedPaths == dark->count);
  for (const auto& batch : dark->lighting)
    for (const auto& sample : batch) CHECK(sample.first == glm::vec3(0));
  chunks.clear();
  auto edited = solve(dark.get(),true);
  REQUIRE(edited);
  CHECK(edited->completedPasses == 1);
}

TEST_CASE("Variance filtering reduces indirect outliers without changing direct or AO")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Standalone,2,0,2,4,false);
  SurfelLighting env;
  Light lamp;
  lamp.position = {0,0.35f,0};
  env.lights.push_back(lamp);
  env.smoothing = 0;
  auto raw = WorldLighting(scene,chunks).SolveSurfels(0.25f,env);
  REQUIRE(raw);
  env.smoothing = 1;
  auto smooth = WorldLighting(scene,chunks).SolveSurfels(0.25f,env,raw.get());
  REQUIRE(smooth);
  double before = 0, after = 0;
  glm::vec3 energy(0);
  for (size_t b = 0; b < raw->lighting.size(); ++b) {
    for (size_t i = 0; i < raw->lighting[b].size(); ++i) {
      const auto& r = raw->lighting[b][i];
      const auto& s = smooth->lighting[b][i];
      REQUIRE(r.direct == s.direct);
      REQUIRE(r.accessibility == s.accessibility);
      CHECK(r.rawIndirect == r.first+r.second);
      CHECK(std::isfinite(s.variance));
      CHECK(s.variance >= 0);
      before += glm::dot(r.first,r.first);
      after += glm::dot(s.first,s.first);
      energy += (s.first-r.first)*raw->batches[b]->samples[i].area;
    }
  }
  CHECK(after < before);
  CHECK(glm::length(energy) < 0.0001f);
}

TEST_CASE("Opaque partition blocks point light and transport through both passes")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::CSG,2,0,2,4,false);
  AddPanel(scene,chunks,SurfelSource::Standalone,3,0,1,6,true);
  SurfelLighting input;
  Light light;
  light.position = {0,0.5f,0};
  input.lights.push_back(light);
  auto set = WorldLighting(scene,chunks).SolveSurfels(0.3f,input);
  REQUIRE(set);
  REQUIRE(set->lighting.size() == 3);
  CHECK(set->lighting[0][0].direct.r > 0);
  float leaked = 0;
  for (const auto& v : set->lighting[1]) leaked += glm::length(v.direct + v.first + v.second);
  CHECK(leaked == 0);
  std::atomic<bool> cancel{true};
  CHECK_FALSE(WorldLighting(scene,chunks).SolveSurfels(0.25f,input,nullptr,&cancel));
}

TEST_CASE("Open surface receives sunlight and sky without self reflection")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,2,true);
  SurfelLighting input;
  input.sunlight = {1,2,3};
  input.skyHorizon = input.skyTop = glm::vec3(0.25f);
  auto set = WorldLighting(scene,chunks).SolveSurfels(0.5f,input);
  REQUIRE(set);
  const auto& v = set->lighting.at(0).at(0);
  CHECK(v.direct == glm::vec3(1.25f,2.25f,3.25f));
  CHECK(v.accessibility == 1);
  CHECK(v.first == glm::vec3(0));
  CHECK(v.second == glm::vec3(0));
}
TEST_CASE("Hybrid volume separates sheet sides, bounce layers and black coverage")
{
  SurfelSet set;
  set.targetSpacing = 0.25f;
  set.area = 0.125;
  set.count = 2;
  auto batch = std::make_shared<SurfelBatch>();
  const glm::vec3 p(-2.25f,1,3);
  batch->samples = {{p,up,0.0625f},{p,-up,0.0625f}};
  set.batches.push_back(batch);
  set.lighting.resize(1);
  set.lighting[0].resize(2);
  set.lighting[0][0].direct = {0,50,0};
  set.lighting[0][0].accessibility = 0.4f;
  set.lighting[0][0].first = {0.2f,0,0};
  set.lighting[0][0].second = {0,0,0.1f};
  const auto grid = ReconstructSurfels(set);
  REQUIRE(grid);
  REQUIRE(ValidSurfaceVolume(*grid));
  const auto dims = grid->dims / glm::ivec3(3,2,2);
  const auto q = glm::ivec3(glm::floor((p-grid->origin)/grid->cell));
  auto read = [&](int axis, int side, int c, int layer = 0) {
    const auto x = q.x + axis * dims.x, y = q.y + side * dims.y;
    return grid->texels.at(4*((size_t(q.z+layer*dims.z)*grid->dims.y+y)*grid->dims.x+x)+c);
  };
  auto decode = [](int code) { return (std::exp2(12.f*code/255.f)-1.f)/64.f; };
  CHECK(read(1,0,3) == 255);
  CHECK(decode(read(1,0,0)) == doctest::Approx(0.2).epsilon(0.03));
  CHECK(read(1,0,1) == 0);
  CHECK(read(1,0,2) == 0);
  CHECK(read(1,0,0,1) == 0);
  CHECK(decode(read(1,0,2,1)) == doctest::Approx(0.1).epsilon(0.03));
  CHECK(read(1,0,3,1) == 102);
  CHECK(read(1,1,2,1) == 0);
  CHECK(read(1,1,3) == 255);
  CHECK(read(1,1,0) == 0);
  CHECK(read(1,1,2) == 0);
  CHECK(read(0,0,3) == 0);
  CHECK(read(2,1,3) == 0);
  batch->samples[1].position = glm::vec3(100);
  const auto large = ReconstructSurfels(set);
  REQUIRE(large);
  CHECK(large->cell > set.targetSpacing);
  CHECK(large->texels.size() <= 8000000);
  CHECK(large->texels.size() == size_t(large->dims.x)*large->dims.y*large->dims.z*4);
  std::atomic<bool> cancel{true};
  CHECK_FALSE(ReconstructSurfels(set,&cancel));
  set.lighting.clear();
  CHECK_FALSE(ReconstructSurfels(set));
}
TEST_CASE("Surface upload rejects malformed and over-budget layouts before staging")
{
  SkyVolume v;
  v.dims = {3,2,2};
  v.texels.resize(48);
  CHECK(ValidSurfaceVolume(v));
  v.texels.pop_back();
  CHECK_FALSE(ValidSurfaceVolume(v));
  v.dims = {2,2,2};
  v.texels.resize(32);
  CHECK_FALSE(ValidSurfaceVolume(v));
  v.dims = {3,2,-2};
  CHECK_FALSE(ValidSurfaceVolume(v));
  v.dims = {300,200,32};
  v.texels.resize(4*12*kSurfaceCells);
  CHECK(ValidSurfaceVolume(v));
  v.dims.z += 2;
  v.texels.resize(4*300*200*34);
  CHECK_FALSE(ValidSurfaceVolume(v));
  v.dims = {300,200,32};
  v.texels.resize(4*12*kSurfaceCells);
  v.cell = 0;
  CHECK_FALSE(ValidSurfaceVolume(v));
}
TEST_CASE("Compare sparse bricks and projected surface pages on the same solved mixed scene")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::CSG,2,-1,2,2,false);
  AddPanel(scene,chunks,SurfelSource::Standalone,3,1,2,2,false);
  SurfelLighting env;
  Light lamp;
  lamp.position = {0,1,0};
  env.lights.push_back(lamp);
  auto set = WorldLighting(scene,chunks).SolveSurfels(0.2f,env);
  REQUIRE(set);
  for (auto layout : {SurfaceLayout::SparseBricks,SurfaceLayout::VirtualLightmaps,SurfaceLayout::Continuous}) {
    auto field = PackSurfacePages(*set,layout);
    REQUIRE(field);
    REQUIRE(ValidSurfaceVolume(*field));
    CHECK(field->texels.size() <= 7680000);
    size_t hits = 0;
    double error = 0, energy = 0;
    for (size_t b = 0; b < set->batches.size(); ++b) {
      auto& batch = *set->batches[b];
      for (size_t i = 0; i < batch.samples.size(); ++i) {
        auto& s = batch.samples[i];
        SurfelLight read{};
        if (ReadSurfacePage(*field,s.position,s.normal,batch.owner.id,read)) ++hits;
        const auto& l = set->lighting[b][i];
        const auto expected = l.first+l.second;
        const auto delta = expected-read.first-read.second;
        energy += glm::dot(expected,expected);
        error += glm::dot(delta,delta);
      }
    }
    REQUIRE(energy > 0);
    std::printf("%s: %u pages, %zu bytes, %.3f m, %zu/%zu hits, relative RMS %.4f\n",
        layout == SurfaceLayout::SparseBricks ? "Bricks" : (layout == SurfaceLayout::Continuous ? "Continuous" : "Lightmaps"),field->pageCount,
        field->texels.size(),field->cell,hits,set->count,std::sqrt(error/energy));
    CHECK(hits == set->count);
    CHECK(error < energy*0.25);
    std::atomic<bool> stop{true};
    CHECK_FALSE(PackSurfacePages(*set,layout,&stop));
  }
}

TEST_CASE("Paged lookup preserves opposite sides, empty pages and virtual owner separation")
{
  SurfelSet set;
  set.count = 4;
  set.area = 0.16;
  set.targetSpacing = 0.2f;
  for (uint32_t id : {1u,2u}) {
    auto b = std::make_shared<SurfelBatch>();
    b->owner = {SurfelSource::Standalone,id};
    const glm::vec3 p(-1,float(id)*0.02f,2);
    b->samples = {{p,up,0.04f},{p,-up,0.04f}};
    set.batches.push_back(b);
    set.lighting.emplace_back(2);
    set.lighting.back()[0].first = {float(id),0,0};
    set.lighting.back()[1].second = {0,0,1};
  }
  for (auto mode : {SurfaceLayout::SparseBricks, SurfaceLayout::VirtualLightmaps, SurfaceLayout::Continuous}) {
    auto v = PackSurfacePages(set,mode);
    REQUIRE(v);
    const auto p = set.batches[0]->samples[0].position;
    SurfelLight l;
    REQUIRE(ReadSurfacePage(*v,p,up,1,l));
    CHECK(l.second.b == 0);
    if (mode == SurfaceLayout::VirtualLightmaps) {
      CHECK(l.first.r == doctest::Approx(1).epsilon(0.03));
      CHECK_FALSE(ReadSurfacePage(*v,p,up,3,l));
    }
    REQUIRE(ReadSurfacePage(*v,p,-up,1,l));
    CHECK(l.first.r == 0);
    CHECK(l.second.b == doctest::Approx(1).epsilon(0.03));
    CHECK_FALSE(ReadSurfacePage(*v,glm::vec3(400),up,1,l));
    auto invalid = *v;
    invalid.pageCount = 999999;
    CHECK_FALSE(ValidSurfaceVolume(invalid));
  }
}


// Independent trilinear lookup in the unmodified Dense 4A atlas.
static SurfelLight DenseReference(const SkyVolume& v, glm::vec3 p, glm::vec3 n)
{
  const auto dims = v.dims / glm::ivec3(3,2,2);
  const auto q = (p-v.origin)/v.cell - 0.5f;
  const auto f = glm::fract(q);
  glm::vec4 layers[2]{glm::vec4(0),glm::vec4(0)};
  for (int axis = 0; axis < 3; ++axis) {
    for (int k = 0; k < 8; ++k) {
      const glm::ivec3 bit(k&1,(k>>1)&1,k>>2);
      const auto w = glm::mix(1.f-f,f,glm::vec3(bit));
      auto cell = glm::ivec3(glm::floor(q))+bit;
      REQUIRE(glm::all(glm::greaterThanEqual(cell,glm::ivec3(0))));
      REQUIRE(glm::all(glm::lessThan(cell,dims)));
      cell.x += axis*dims.x;
      if (n[axis]<0) cell.y += dims.y;
      for (int layer = 0; layer < 2; ++layer) {
        const auto index = ((cell.z+layer*dims.z)*v.dims.y+cell.y)*v.dims.x+cell.x;
        for (int c = 0; c < 4; ++c)
          layers[layer][c] += v.texels[4*index+c]*w.x*w.y*w.z*n[axis]*n[axis];
      }
    }
  }
  REQUIRE(layers[0].w > 2.55f);
  SurfelLight l;
  l.first = (glm::exp2(12.f*glm::vec3(layers[0])/layers[0].w)-1.f)/64.f;
  l.second = (glm::exp2(12.f*glm::vec3(layers[1])/layers[0].w)-1.f)/64.f;
  l.accessibility = layers[1].w/layers[0].w;
  return l;
}

TEST_CASE("Adaptive detail preserves base coverage and fades at brick boundaries")
{
  SurfelSet set;
  set.targetSpacing = .25f;
  auto batch = std::make_shared<SurfelBatch>();
  set.batches.push_back(batch);
  auto& lights = set.lighting.emplace_back();
  for (int x=0; x<25; ++x) for (int z=0; z<16; ++z) {
    batch->samples.push_back({{x*.125f,0,z*.125f},up,.015625f});
    auto& light = lights.emplace_back();
    light.first = glm::vec3(x < 8 ? .05f : 1.f);
    light.second = glm::vec3(.125f);
  }
  set.count = lights.size();
  set.area = set.count*.015625;
  auto base = PackSurfacePages(set,SurfaceLayout::Continuous);
  REQUIRE(base);
  CHECK(base->detailPages == 0);
  set.adaptive = true;
  auto fine = PackSurfacePages(set,SurfaceLayout::Continuous);
  REQUIRE(fine);
  REQUIRE(ValidSurfaceVolume(*fine));
  CHECK(fine->detailPages > 0);
  CHECK(fine->pageCount == base->pageCount+fine->detailPages);
  CHECK(fine->cell == base->cell);
  CHECK(fine->texels.size() <= 120u*120*128*4);
  auto read = [&](const SkyVolume& v, float x) {
    SurfelLight l;
    REQUIRE(ReadSurfacePage(v,{x,0,1},up,0,l));
    CHECK(std::abs(l.second.x-.125f) < .01f);
    return l.first.x;
  };
  CHECK(read(*fine,1.f) > read(*base,1.f));
  for (float x : {.5f,1.5f,2.5f}) {
    CHECK(std::abs(read(*fine,x-.00001f)-read(*fine,x+.00001f)) < .001f);
    CHECK(std::abs(read(*fine,x)-read(*base,x)) < .001f);
  }
  for (auto& l : lights) l.first = glm::vec3(.3f);
  auto flat = PackSurfacePages(set,SurfaceLayout::Continuous);
  REQUIRE(flat);
  CHECK(flat->detailPages == 0);
  std::atomic<bool> cancel{true};
  CHECK_FALSE(PackSurfacePages(set,SurfaceLayout::Continuous,&cancel));
}

TEST_CASE("Adaptive quotas favor contrast, fit the hard cap and freeze for refinement")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Carver,2,6,0,4,true);
  WorldLighting world(scene,chunks);
  for (float spacing : {.25f,.01f}) {
    auto uniform = world.GenerateSurfels(spacing);
    REQUIRE(uniform);
    SurfelSet pilot = *uniform;
    for (const auto& b : pilot.batches) pilot.lighting.emplace_back(b->samples.size());
    for (size_t i=0; i<pilot.lighting[0].size()/2; ++i)
      pilot.lighting[0][i].first = glm::vec3(1);
    auto planned = world.GenerateSurfels(spacing,&pilot,nullptr,true);
    REQUIRE(planned);
    REQUIRE(planned->densityPlanned);
    CHECK(planned->count <= SurfelSet::limit);
    CHECK(planned->batches[0]->samples.size() > planned->batches[1]->samples.size());
    auto locked = *planned;
    for (const auto& b : locked.batches) locked.lighting.emplace_back(b->samples.size());
    auto frozen = world.GenerateSurfels(spacing,&locked,nullptr,true);
    CHECK(frozen->batches == planned->batches);
  }
}

TEST_CASE("Continuous sparse matches Dense between samples and across brick faces, edges and corners")
{
  SurfelSet set;
  set.targetSpacing = 0.25f;
  auto batch = std::make_shared<SurfelBatch>();
  set.batches.push_back(batch);
  set.lighting.emplace_back();
  // Offset centers from brick planes. Sweep through a dominant-axis change.
  for (int i = 0; i <= 9; ++i) {
    const float t = float(i);
    const auto n = glm::normalize(glm::vec3(1.f,0.5f+t/8,-0.7f));
    batch->samples.push_back({glm::vec3(-1.9375f+t*0.25f),n,0.0625f});
    SurfelLight l;
    l.first = {0.2f+t/10,0.4f,0.1f};
    l.second = {0.1f,0.3f,0.5f-t/25};
    l.accessibility = 0.2f+t/16;
    set.lighting[0].push_back(l);
  }
  set.count = batch->samples.size();
  set.area = set.count*0.0625;
  auto dense = ReconstructSurfels(set);
  auto sparse = PackSurfacePages(set,SurfaceLayout::Continuous);
  REQUIRE(dense);
  REQUIRE(sparse);
  REQUIRE(dense->cell == sparse->cell);
  REQUIRE(glm::all(glm::equal(dense->origin,sparse->origin)));
  auto sample = [&](glm::vec3 p) {
    const auto n = glm::normalize(glm::vec3(1,1+p.x+1,-0.7f));
    SurfelLight l;
    REQUIRE(ReadSurfacePage(*sparse,p,n,0,l));
    const auto ref = DenseReference(*dense,p,n);
    CHECK(glm::distance(l.first,ref.first)<0.0001f);
    CHECK(glm::distance(l.second,ref.second)<0.0001f);
    CHECK(std::abs(l.accessibility-ref.accessibility)<0.0001f);
    return l;
  };
  for (int i = 0; i < 72; ++i) sample(glm::vec3(-1.9375f+i/32.f));
  for (int plane : {4,8}) {
    const auto corner = sparse->origin+glm::vec3(plane*sparse->cell);
    for (int mask = 1; mask < 8; ++mask) {
      const glm::vec3 dir(mask&1,(mask>>1)&1,mask>>2);
      const auto p = corner+(1.f-dir)*0.04f;
      const auto a = sample(p-dir*0.00001f);
      const auto b = sample(p+dir*0.00001f);
      CHECK(glm::distance(a.first,b.first)<0.001f);
      CHECK(glm::distance(a.second,b.second)<0.001f);
      CHECK(std::abs(a.accessibility-b.accessibility)<0.001f);
    }
  }
}

TEST_CASE("Curved Carver chamber with a cut wall and prop retains surfel coverage in all paged layouts")
{
  Layout layout;
  Chamber chamber;
  chamber.id = layout.NewId();
  chamber.radius = 4;
  chamber.height = 5;
  chamber.shell.mode = RockMode::Buried;
  layout.chambers.push_back(chamber);
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE_FALSE(mesher.Chunks().empty());
  Scene scene;
  scene.objects = {Box(1,BrushType::Additive,{0,2,0},{5,4,0.2f}),
                   Box(2,BrushType::Subtractive,{0,1,0},{2,3,1}),
                   Box(3,BrushType::Standalone,{-1,1,2},{1,1,1})};
  SurfelLighting env;
  Light lamp;
  lamp.position = {0,2,2};
  env.lights.push_back(lamp);
  auto set = WorldLighting(scene,mesher.Chunks()).SolveSurfels(0.2f,env);
  REQUIRE(set);
  env.adaptive = true;
  auto adaptiveSolve = [&](const SurfelSet* prior) {
    return WorldLighting(scene,mesher.Chunks()).SolveSurfels(.2f,env,prior,nullptr,SurfaceLayout::Continuous,prior != nullptr);
  };
  auto pilot = adaptiveSolve(nullptr);
  REQUIRE(pilot);
  auto planned = adaptiveSolve(pilot.get());
  REQUIRE(planned);
  REQUIRE(planned->densityPlanned);
  REQUIRE(planned->preview);
  CHECK(planned->preview->detailPages > 0);
  CHECK(planned->preview->pageCount <= 4000);
  CHECK(planned->count <= SurfelSet::limit);
  CHECK(planned->transportBytes <= (8u<<20));
  CHECK(planned->count <= pilot->count+pilot->count/2);
  auto refined = adaptiveSolve(planned.get());
  REQUIRE(refined);
  CHECK(refined->batches == planned->batches);
  CHECK(refined->completedPasses == planned->completedPasses+1);
  auto plain = *refined;
  plain.adaptive = false;
  auto reference = PackSurfacePages(plain,SurfaceLayout::Continuous);
  REQUIRE(reference);
  double coarseError = 0, fineError = 0;
  for (size_t b=0; b<refined->batches.size(); ++b) {
    const auto& batch = *refined->batches[b];
    for (size_t i=0; i<batch.samples.size(); ++i) {
      const auto& sample = batch.samples[i];
      SurfelLight base, fine;
      REQUIRE(ReadSurfacePage(*reference,sample.position,sample.normal,batch.owner.id,base));
      REQUIRE(ReadSurfacePage(*refined->preview,sample.position,sample.normal,batch.owner.id,fine));
      const auto& solved = refined->lighting[b][i];
      auto error = [&](const SurfelLight& l) {
        auto d = l.first+l.second-solved.first-solved.second;
        return glm::dot(d,d);
      };
      coarseError += error(base);
      fineError += error(fine);
    }
  }
  REQUIRE(coarseError > 0);
  std::printf("Detail versus same samples base RMS ratio %.4f\n",std::sqrt(fineError/coarseError));
  CHECK(fineError < coarseError);
  std::printf("Adaptive mixed scene: %zu surfels, %u detail / %u total pages, %.4f m base, %zu bytes\n",
      refined->count,refined->preview->detailPages,refined->preview->pageCount,refined->preview->cell,refined->preview->texels.size());
  for (int interior : {4,6,8}) {
    const auto fit = MeasureBricks(*set,interior);
    REQUIRE(fit.pages > 0);
    CHECK(fit.pages <= fit.capacity);
    CHECK(fit.cell >= set->targetSpacing);
    std::printf("Brick fit %d: %u/%u at %.4f m\n",interior,fit.pages,fit.capacity,fit.cell);
  }
  for (auto layoutMode : {SurfaceLayout::SparseBricks,SurfaceLayout::VirtualLightmaps,SurfaceLayout::Continuous}) {
    const auto v = PackSurfacePages(*set,layoutMode);
    REQUIRE(v);
    REQUIRE(ValidSurfaceVolume(*v));
    double error = 0, energy = 0;
    size_t hits = 0;
    for (size_t b = 0; b < set->batches.size(); ++b) {
      const auto& batch = *set->batches[b];
      for (size_t i = 0; i < batch.samples.size(); ++i) {
        const auto& s = batch.samples[i];
        SurfelLight read;
        if (ReadSurfacePage(*v,s.position,s.normal,batch.owner.id,read)) ++hits;
        const auto& l = set->lighting[b][i];
        const auto expected = l.first + l.second;
        const auto delta = expected - read.first - read.second;
        energy += glm::dot(expected,expected);
        error += glm::dot(delta,delta);
      }
    }
    REQUIRE(energy > 0);
    std::printf("Chamber %s: %u pages, %zu bytes, %.3f m, %zu/%zu hits, relative RMS %.4f\n",
        layoutMode == SurfaceLayout::SparseBricks ? "bricks" : (layoutMode == SurfaceLayout::Continuous ? "continuous" : "lightmaps"),v->pageCount,
        v->texels.size(),v->cell,hits,set->count,std::sqrt(error/energy));
    CHECK(hits == set->count);
    CHECK(error < energy*0.25);
  }
}
TEST_CASE("Material parent IDs survive rename and preserve independent field overrides") {
  MaterialLibrary library;
  SurfaceMaterial a;
  a.name="Stone"; a.assetId="11"; a.baseColor.rgb={.25f,.5f,.75f};
  auto b=a; b.assetId="22"; b.parentId="11"; b.name="Damp";
  b.roughness=.15f; b.SetOverride("roughness",true);
  auto c=b; c.assetId="33"; c.parentId="22"; c.name="Gloss";
  c.overrides.clear(); c.opacity=.4f; c.SetOverride("opacity",true);
  library.entries={c,b,a};
  library=json(library).get<MaterialLibrary>();
  library.entries[2].name="Limestone";
  library.entries[2].baseColor.rgb.x=.7f;
  auto pages=library.Pages();
  auto response=library.Resolve("asset://33",{},Projection::XY,0,glm::mat4(1),*pages);
  CHECK(response.params.pbr.x==.15f);
  CHECK(response.params.tint.w==.4f);
  CHECK(response.Evaluate(*pages,{},glm::vec3(0,1,0)).diffuse.x==doctest::Approx(.7f));
  library.entries[1].SetOverride("roughness",false);
  CHECK(library.Effective(library.entries[0]).roughness==a.roughness);
  CHECK(library.entries[2].opacity==1);
  std::string issue;
  library.entries[2].parentId="33";
  library.Effective(library.entries[0],&issue);
  CHECK_FALSE(issue.empty());
  library.entries[2].parentId="404";
  library.Effective(library.entries[0],&issue);
  CHECK_FALSE(issue.empty());
  library.entries[2].parentId.clear();
  library.entries[0].normalMap="absent.png";
  CHECK(library.Pages()->errors.empty());
  library.entries[0].SetOverride("normalMap",true);
  CHECK_FALSE(library.Pages()->errors.empty());
}

TEST_CASE("Project material instances load ancestors and reject cycles atomically") {
  // Isolated project only. Never write a test fixture into the user's catalog.
  if (!std::filesystem::exists(ProjectRoot()/"phase20-fixture.txt")) return;
  std::string message;
  SurfaceMaterial wet;
  wet.name="Polished rock";
  wet.roughness=.08f;
  REQUIRE(SaveSurface(wet,message));
  auto id=wet.assetId;
  SurfaceMaterial instance;
  instance.name="Glazed";
  instance.parentId=id;
  instance.metallic=.6f;
  instance.SetOverride("metallic",true);
  REQUIRE(SaveSurface(instance,message));
  MaterialLibrary fresh;
  REQUIRE(UseSurface(fresh,instance.assetId,message));
  REQUIRE(fresh.entries.size()==2);
  auto surface=fresh.Effective(fresh.entries.back());
  CHECK(surface.roughness==.08f);
  CHECK(surface.metallic==.6f);
  wet.parentId=instance.assetId;
  CHECK_FALSE(SaveSurface(wet,message));
  CHECK(ReadSurface(id).parentId.empty());

  REQUIRE(std::filesystem::remove(ProjectRoot()/"assets"/"catalog"/(id+".surface")));
  MaterialLibrary untouched;
  CHECK_FALSE(UseSurface(untouched,instance.assetId,message));
  CHECK(untouched.entries.empty());
}

TEST_CASE("Color grade and independent reflection probes survive scene serialization") {
  Scene s;
  s.render.grade.strength=.22f;
  s.render.grade.contrast=1.2f;
  s.render.screenReflections=true;
  s.render.autoReflections=false;
  ReflectionProbe probe;
  probe.id=s.NewId();
  probe.transform.position={1,2,3};
  probe.transform.rotationDeg={0,40,0};
  s.render.reflectionProbes.push_back(probe);
  auto copy=json(s).get<Scene>();
  CHECK(copy.render.grade.strength==.22f);
  CHECK(copy.render.grade.contrast==1.2f);
  CHECK(copy.render.screenReflections);
  CHECK_FALSE(copy.render.autoReflections);
  REQUIRE(copy.render.reflectionProbes.size()==1);
  CHECK(copy.render.reflectionProbes[0].transform.rotationDeg.y==40);
  CHECK(copy.render.reflectionProbes[0].id==probe.id);
  auto legacy=json(s);
  for(auto key:{"reflectionProbes","grade","autoReflections","screenReflections"}) legacy["render"].erase(key);
  auto old=legacy.get<Scene>();
  CHECK(old.render.autoReflections);
  CHECK_FALSE(old.render.screenReflections);
  CHECK(old.render.grade.contrast==1.f);
}

TEST_CASE("Baked reflection fields retain manual priority, geometry distances and HDR sky") {
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::CSG,2,-1,2,2,false);
  AddPanel(scene,chunks,SurfelSource::Standalone,3,1,2,2,false);
  SurfelLighting env;
  env.skyTop=env.skyHorizon=glm::vec3(3);
  ReflectionProbe probe;
  probe.transform.position={0,1,0};
  env.captures.push_back(probe);
  auto data=WorldLighting(scene,chunks).SolveSurfels(.35f,env);
  REQUIRE(data);
  REQUIRE(data->reflections);
  const auto& field=*data->reflections;
  REQUIRE(field.Valid());
  REQUIRE(field.count==1);
  CHECK(field.carverHits[0]>0);
  CHECK(field.data[0]==glm::vec4(0,1,0,1));
  auto texel=[&](unsigned face,unsigned x,unsigned y) {
    return field.data[ReflectionField::header+face*ReflectionField::faceSize+y*32+x];
  };
  CHECK(texel(0,16,16).x==doctest::Approx(3.f));
  CHECK(texel(3,16,16).w==doctest::Approx(1.f).epsilon(.01));
  CHECK(texel(2,16,8).w<1.3f);
  CHECK(texel(2,16,24).w<1.3f);
  CHECK(field.data.back().w>0);
  env.capturesOnly=true;
  env.captures[0].transform.rotationDeg.y=45;
  probe.transform.position.x=1;
  env.captures.push_back(probe);
  auto moved=WorldLighting(scene,chunks).SolveSurfels(.35f,env,data.get());
  REQUIRE(moved);
  REQUIRE(moved->reflections);
  CHECK(moved->reflections->count==2);
  CHECK(moved->preview==data->preview);
  CHECK(moved->transport==data->transport);
  CHECK(moved->reflections->data[1]!=field.data[1]);
  CHECK(std::equal(field.data.begin()+ReflectionField::header,field.data.end(),
                   moved->reflections->data.begin()+ReflectionField::header));
  env.captures.resize(1);
  env.capturesOnly=false;
  env.automatic=true;
  env.captures[0].enabled=false;
  auto automatic=WorldLighting(scene,chunks).SolveSurfels(.35f,env);
  REQUIRE(automatic->reflections);
  CHECK(automatic->reflections->Valid());
  CHECK(automatic->reflections->data[0].w==0);
  CHECK(automatic->reflections->count<=ReflectionField::limit);
  std::atomic<bool> cancel=true;
  CHECK_FALSE(WorldLighting(scene,chunks).SolveSurfels(.35f,env,nullptr,&cancel));
}

TEST_CASE("Baked reflection moves an enclosed origin without moving its influence box") {
  Scene scene;
  ChunkMap chunks;
  auto sphere=Box(1,BrushType::Standalone,{0,0,0},{1,1,1});
  sphere.shape=PrimitiveShape::Sphere;
  scene.objects.push_back(sphere);
  SurfelLighting env;
  ReflectionProbe probe;
  probe.transform.position={.16f,-.14f,-.31f};
  env.captures.push_back(probe);
  auto data=WorldLighting(scene,chunks).SolveSurfels(.2f,env);
  REQUIRE(data);
  REQUIRE(data->reflections);
  auto& field=*data->reflections;
  CHECK(field.relocated==1);
  REQUIRE(field.excludedOwner[0]==1);
  for(unsigned face=0;face<6;++face)
    CHECK(field.data[ReflectionField::header+face*ReflectionField::faceSize].w==60000.f);
  CHECK(glm::length(glm::vec3(field.data[0]))>.5f);
  for(int k=0;k<3;++k) CHECK(field.data[1+k].w==probe.transform.position[k]);
}

TEST_CASE("Viewport diagnostics persist a single selection and Lit clears it") {
  CHECK(DiagnosticFor(ViewMode::Lit)==nullptr);
  CHECK(DiagnosticFor(ViewMode::ReflectionEnvironment)->reflection==4);
  CHECK(DiagnosticFor(ViewMode::CapturedFaces)->reflection==5);
  CHECK(DiagnosticFor(ViewMode::FogDepth)->fog==6);
  CHECK(DiagnosticFor(ViewMode::LightSamples)->light==4);
  for(const auto& d:diagnosticViews) {
    ViewportSettings settings;
    settings.mode=d.mode;
    auto saved=json(settings).dump();
    auto loaded=json::parse(saved).get<ViewportSettings>();
    REQUIRE(loaded.mode==d.mode);
    CHECK(DiagnosticFor(loaded.mode)==&d);
    CHECK((int(d.reflection!=0)+int(d.light!=0)+int(d.fog!=0))==1);
  }
}

// Approach each of the twelve edges from both faces. The endpoints
// also approach each of the eight corners from all three directions.
static float CheckCubeEdges(const glm::vec4* cube,float roughness)
{
  float worst=0;
  for(int axis=0;axis<3;++axis) for(int a:{-1,1}) for(int b:{-1,1})
    for(int i=-32;i<=32;++i) {
      glm::vec3 d(0);
      d[axis]=float(a);
      d[(axis+1)%3]=float(b);
      d[(axis+2)%3]=i/32.f;
      auto x=d,y=d;
      x[axis]*=1.000001f;
      y[(axis+1)%3]*=1.000001f;
      auto left=probe::Sample(cube,x,roughness*5);
      auto right=probe::Sample(cube,y,roughness*5);
      float error=glm::length(left-right)/std::max(1.f,std::max(glm::length(left),glm::length(right)));
      REQUIRE(std::isfinite(error));
      worst=std::max(error,worst);
    }
  CHECK(worst<.00025f);
  return worst;
}

TEST_CASE("GGX preserves uniform HDR and depth and filters across cube faces") {
  std::vector<glm::vec4> cube(ReflectionField::stride,glm::vec4(4,2,1,17));
  auto original=cube;
  CHECK_FALSE(probe::Prefilter(cube.data(),[]{return true;}));
  CHECK(cube==original);
  REQUIRE(probe::Prefilter(cube.data(),[]{return false;}));
  for(const auto& c:cube) {
    CHECK(glm::length(glm::vec3(c)-glm::vec3(4,2,1))<.0001f);
    CHECK(c.w==17);
  }
  for(unsigned i=0;i<cube.size();++i)
    cube[i]=glm::vec4(i<ReflectionField::faceSize?1.f:0.f);
  REQUIRE(probe::Prefilter(cube.data(),[]{return false;}));
  CHECK(probe::Sample(cube.data(),{1,1,0},0).x==doctest::Approx(.5f));
  CHECK(probe::Sample(cube.data(),{1,1,1},0).x==doctest::Approx(1.f/3));
  CHECK(probe::Sample(cube.data(),{1,0,0},0).x==1.f);
  CHECK(probe::Sample(cube.data(),{0,1,0},5).x>0);
  for(int i=0;i<=10;++i) CheckCubeEdges(cube.data(),.1f*i);
}

TEST_CASE("Local reflection receiver scene") {
  const auto path=std::getenv("CARVER_REFLECTION_SCENE");
  if(!path) return;
  Scene scene;
  std::string error;
  REQUIRE_MESSAGE(LoadScene(path,scene,&error),error);
  WorldLighting world(scene,{});
  REQUIRE(world.TriangleCount()>0);
  SurfelLighting env;
  env.automatic=scene.render.autoReflections;
  env.captures=scene.render.reflectionProbes;
  const auto& render=scene.render;
  const auto& sun=render.sun;
  float el=glm::radians(sun.elevationDeg), az=glm::radians(sun.azimuthDeg);
  env.sunDirection={std::cos(el)*std::sin(az),std::sin(el),std::cos(el)*std::cos(az)};
  env.sunlight=sun.sunColor.rgb*sun.sunIntensity;
  env.skyTop=sun.skyTop.rgb*render.ambient;
  env.skyHorizon=sun.skyHorizon.rgb*render.ambient;
  env.ground=sun.ground.rgb*render.ambient;
  env.lights=scene.lights;
  env.capturePass=2;
  auto data=world.SolveSurfels(world.PreviewSpacing(render.surfelSpacing),env,nullptr,nullptr,SurfaceLayout::Continuous);
  REQUIRE(data);
  REQUIRE(data->reflections);
  const auto& field=*data->reflections;
  REQUIRE(field.Valid());
  for(unsigned i=0;i<field.count;++i) {
    auto p=field.data[4*i];
    const auto* cube=field.data.data()+ReflectionField::header+ReflectionField::stride*i;
    std::printf("Seam errors, roughness 0.0 to 1.0:");
    for(int r=0;r<=10;++r) std::printf(" %.2g",CheckCubeEdges(cube,r*.1f));
    std::printf("\n");
    int blocked=0,black=0,back=0;
    for(int face=0;face<6;++face) for(int y=0;y<32;++y) for(int x=0;x<32;++x) {
      auto c=field.data[ReflectionField::header+ReflectionField::stride*i+face*ReflectionField::faceSize+y*32+x];
      REQUIRE(std::isfinite(c.x+c.y+c.z+c.w));
      if(c.w>=60000) continue;
      ++blocked;
      if(c.x+c.y+c.z<.00001f) ++black;
      glm::vec3 d(0),n,color;
      d[face/2]=face%2?-1.f:1.f;
      d[(face/2+1)%3]=(2.f*x+1)/32-1;
      d[(face/2+2)%3]=(2.f*y+1)/32-1;
      float t=60000;
      bool inside=false;
      if(world.ClosestSurface(glm::vec3(p),glm::normalize(d),t,n,color,&inside) && inside) ++back;
    }
    std::printf("Capture %u at %.3f %.3f %.3f: %d/6144 hits, %d inside, %d black\n",i,p.x,p.y,p.z,blocked,back,black);
  }
}

TEST_CASE("Reflection preview survives intermediate GI passes and refreshes on completion") {
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  SurfelLighting env;
  env.capturePass=4;
  env.automatic=true;
  std::shared_ptr<const SurfelSet> previous;
  for(unsigned pass=1;pass<=4;++pass) {
    auto next=WorldLighting(scene,chunks).SolveSurfels(.3f,env,previous.get(),nullptr,
                                                        SurfaceLayout::Continuous,pass>1);
    REQUIRE(next);
    REQUIRE(next->reflections);
    REQUIRE(next->completedPasses==pass);
    if(previous) CHECK((next->reflections==previous->reflections)==(pass<4));
    previous=next;
  }
}

TEST_CASE("Probe edits coalesce and stale completion cannot consume a new request") {
  ProbeUpdates updates;
  RenderSettings settings;
  REQUIRE(updates.Observe(settings,1));
  updates.Begin();
  settings.reflectionProbes.emplace_back().id=91;
  REQUIRE(updates.Observe(settings,10));
  CHECK_FALSE(updates.Publish());
  updates.Begin();
  settings.reflectionProbes.front().transform.position.z+=2;
  REQUIRE(updates.Observe(settings,20));
  CHECK_FALSE(updates.Publish());
  CHECK_FALSE(updates.Ready(139));
  CHECK(updates.Ready(140));
  updates.Begin();
  CHECK(updates.Publish());
  settings.reflectionProbes.front().name="Atrium";
  CHECK_FALSE(updates.Observe(settings,150));
  settings.reflectionProbes.front().enabled=false;
  CHECK(updates.Observe(settings,160));
  settings.reflectionProbes.clear();
  CHECK(updates.Observe(settings,170));
  settings.autoReflections=false;
  CHECK(updates.Observe(settings,180));
}

TEST_CASE("Local Sponza probe add and move reuse the preview without a world rebake") {
  const auto path=std::getenv("CARVER_PROBE_EDIT_SCENE");
  if(!path) return;
  Scene scene;
  std::string error;
  REQUIRE_MESSAGE(LoadScene(path,scene,&error),error);
  auto& r=scene.render;
  REQUIRE(r.reflectionProbes.size()>=2);
  ProbeUpdates queue;
  SurfelLighting env;
  env.skyTop=r.sun.skyTop.rgb*r.ambient;
  env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
  env.ground=r.sun.ground.rgb*r.ambient;
  env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
  env.capturePass=2;
  env.adaptive=true;
  std::shared_ptr<const SurfelSet> prior;
  auto update=[&](uint64_t now) {
    REQUIRE(queue.Observe(r,now));
    REQUIRE(queue.Ready(now+120));
    queue.Begin();
    env.automatic=queue.automatic;
    env.captures=queue.probes;
    env.capturesOnly=bool(prior);
    WorldLighting snapshot(scene,{});
    REQUIRE(snapshot.TriangleCount()>200000);
    auto next=snapshot.SolveSurfels(snapshot.PreviewSpacing(r.surfelSpacing),env,prior.get(),nullptr,SurfaceLayout::Continuous);
    REQUIRE(next);
    REQUIRE(next->reflections);
    REQUIRE(next->reflections->Valid());
    CHECK(next->completedPasses==1);
    REQUIRE(queue.Publish());
    CHECK_FALSE(queue.Pending());
    const auto& field=*next->reflections;
    std::printf("Sponza probes %u, reused %u\n",field.count,field.reused);
    if(prior) {
      CHECK(next->transport==prior->transport);
      CHECK(next->preview==prior->preview);
      CHECK(next->batches==prior->batches);
      CHECK(field.reused>=2);
      const auto& changed=r.reflectionProbes.back();
      REQUIRE(field.probeId[2]==changed.id);
      CHECK(glm::vec3(field.data[8])==changed.transform.position);
      if(prior->reflections->probeId[2]==changed.id) {
        auto first=field.data.begin()+ReflectionField::header+2*ReflectionField::stride;
        CHECK_FALSE(std::equal(first,first+ReflectionField::stride,prior->reflections->data.begin()+ReflectionField::header+2*ReflectionField::stride));
      }
    }
    prior=next;
  };
  r.reflectionProbes.resize(2);
  update(0);
  ReflectionProbe added;
  added.id=scene.NewId();
  added.transform.position={-7,2,-3};
  r.reflectionProbes.push_back(added);
  update(200);
  r.reflectionProbes.back().transform.position.x+=1;
  update(400);
}

TEST_CASE("Carver chamber captures contain rock and nonzero reflected light") {
  Layout layout;
  Scene scene;
  if(auto path=std::getenv("CARVER_REFLECTION_LAYOUT")) {
    REQUIRE(LoadLayout(path,layout));
    if(auto level=std::getenv("CARVER_REFLECTION_LEVEL")) REQUIRE(LoadScene(level,scene));
  } else {
    Chamber chamber;
    chamber.id=layout.NewId();
    layout.chambers.push_back(chamber);
    Light lamp;
    lamp.position=chamber.pos+glm::vec3(0,1,0);
    lamp.intensity=30;
    lamp.range=15;
    scene.lights.push_back(lamp);
  }
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(!mesher.Chunks().empty());
  WorldLighting world(scene,mesher.Chunks());
  const auto& r=scene.render;
  auto& sun=r.sun;
  const float el=glm::radians(sun.elevationDeg),az=glm::radians(sun.azimuthDeg);
  SurfelLighting env;
  env.sunDirection={std::cos(el)*std::sin(az),std::sin(el),std::cos(el)*std::cos(az)};
  env.sunlight=sun.sunColor.rgb*sun.sunIntensity;
  env.skyTop=sun.skyTop.rgb*r.ambient;
  env.skyHorizon=sun.skyHorizon.rgb*r.ambient;
  env.ground=sun.ground.rgb*r.ambient;
  env.lights=scene.lights;
  env.automatic=true;
  env.captures=r.reflectionProbes;
  auto data=world.SolveSurfels(world.PreviewSpacing(r.surfelSpacing),env,nullptr,nullptr,SurfaceLayout::Continuous);
  REQUIRE(data);
  REQUIRE(data->reflections);
  auto& field=*data->reflections;
  unsigned rock=0,lit=0;
  for(unsigned k=0;k<field.count;++k) {
    const auto* cube=field.data.data()+ReflectionField::header+ReflectionField::stride*k;
    unsigned bright=0;
    for(unsigned face=0;face<6;++face) for(unsigned i=0;i<1024;++i) {
      auto texel=cube[ReflectionField::faceSize*face+i];
      if(texel.w<60000 && texel.x+texel.y+texel.z>.00001f) ++bright;
    }
    std::printf("Probe %u: Carver hits %u, lit geometry %u\n",k,field.carverHits[k],bright);
    if(field.data[k*4].w==0) {
      rock+=field.carverHits[k];
      lit+=bright;
    }
  }
  CHECK(rock>0);
  CHECK(lit>0);
}
