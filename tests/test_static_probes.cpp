#include <doctest/doctest.h>
#include <carver/WorldLighting.h>
#include <engine/scene/Content.h>
#include <engine/gpu/Renderer.h>
#include <engine/gpu/StaticProbeDebug.h>
#include <game/Gameplay.h>
#include <game/ModelDependencies.h>
#include <fstream>
#include <chrono>
#include <cstdlib>

using namespace cave;
using namespace cave::carver;

namespace {
void Box(Scene& scene,glm::vec3 p,glm::vec3 size) {
  Object o;
  o.id=scene.NewId();
  o.brushType=BrushType::Standalone;
  o.transform.position=p;
  o.transform.scale=size;
  scene.objects.push_back(o);
}

// The two halves only share a 2 cm divider. Keep a bright positive
// control so that an empty field cannot pass the leakage test.
void TwoRooms(Scene& scene,glm::vec3 center) {
  for(float sign:{1.f,-1.f}) {
    Box(scene,center+glm::vec3(4*sign,0,0),{.1f,4.2f,6.2f});
    Box(scene,center+glm::vec3(0,2*sign,0),{8.2f,.1f,6.2f});
    Box(scene,center+glm::vec3(0,0,3*sign),{8.2f,4.2f,.1f});
  }
  Box(scene,center,{.02f,4.2f,6.2f});
}

void CheckRooms(const SkyVolume& v,glm::vec3 center) {
  const auto dim=v.dims/glm::ivec3(4,4,1);
  unsigned dark=0,bright=0,blocked=0;
  int peak=0,leak=0;
  for(int z=0;z<dim.z;++z) for(int y=0;y<dim.y;++y) for(int x=0;x<dim.x;++x) {
    const auto p=v.origin+glm::vec3(x,y,z)*v.cell-center;
    if(std::abs(p.x)>=3.95f || std::abs(p.y)>=1.95f || std::abs(p.z)>=2.95f) continue;
    const auto start=((z*v.dims.y+4*y)*v.dims.x+x*4)*4;
    if(!v.texels[start+3]) continue;
    ++(p.x<0?dark:bright);
    if(std::abs(p.x)<v.cell && std::abs(p.y)<1.75f && std::abs(p.z)<2.75f) {
      const auto code=v.texels[start+(p.x<0?4*(2+v.dims.x*3):3)];
      CHECK(std::abs(code*(1.5f*v.cell/255)-(std::abs(p.x)-.01f))<.004f*v.cell);
      ++blocked;
    }
    for(int k=0;k<6;++k) {
      const int value=v.texels[start+4*(k%4+v.dims.x*(k/4))];
      if(p.x<0) leak=std::max(leak,value);
      else peak=std::max(peak,value);
    }
  }
  MESSAGE("Divider samples "<<dark<<"/"<<bright<<" dark peak "<<leak<<" lit peak "<<peak);
  CHECK(blocked>0);
  CHECK(dark>0);
  CHECK(bright>0);
  CHECK(peak>40);
  CHECK(leak<=1);
}

void Study(Scene& scene,const ChunkMap& chunks,glm::vec3 center,bool controls) {
  TwoRooms(scene,center);
  SurfelLighting env;
  auto& lamp=env.lights.emplace_back();
  lamp.position=center+glm::vec3(2,0,0);
  lamp.intensity=80;
  lamp.range=8;
  WorldLighting world(scene,chunks);
  std::atomic<bool> stop{true};
  REQUIRE_FALSE(world.BakeStaticProbes(env,&stop));
  stop=false;
  const auto begin=std::chrono::steady_clock::now();
  auto set=world.BakeStaticProbes(env,&stop);
  REQUIRE(set);
  REQUIRE(set->preview);
  auto& v=*set->preview;
  MESSAGE("Field "<<v.occupiedCells<<" / "<<v.texels.size()/64<<" probes, "<<v.cell<<" m, paged "<<world.Paged()<<" solve "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count()<<" s");
  CHECK(ValidSurfaceVolume(v));
  CHECK(TerrainCount(v)==0);
  CHECK(TileDetailSlots(v)==0);
  CHECK(v.texels.size()<=48*kSurfaceCells);
  CheckRooms(v,center);
  // Compare the inspector against raw GPU storage across the entire
  // field. An empty point and a black but valid probe must stay distinct.
  auto d=StaticProbeDebug::Grid(v);
  REQUIRE(d==v.dims/glm::ivec3(4,4,1));
  unsigned valid=0,missing=0,wrong=0;
  for(int z=0;z<d.z;++z) for(int y=0;y<d.y;++y) for(int x=0;x<d.x;++x) {
    const glm::ivec3 q(x,y,z);
    const auto p=StaticProbeDebug::Read(v,q);
    const auto offset=4*((z*v.dims.y+4*y)*v.dims.x+4*x);
    valid+=p.valid;
    missing+=p.state==StaticProbeDebug::Unknown || p.state==StaticProbeDebug::Error;
    if(p.valid!=(v.texels[offset+3]!=0) || p.position!=v.origin+glm::vec3(q)*v.cell) ++wrong;
    if(!p.valid) continue;
    for(int k=0;k<6;++k) {
      glm::vec3 dir(0);
      dir[k/2]=k&1?-1.f:1.f;
      const auto rgb=p.Evaluate(dir);
      for(int c=0;c<3;++c) {
        float value=v.texels[offset+4*(k%4+v.dims.x*(k/4))+c]/255.f;
        const float expected=(std::exp2(16.f*value)-1)/256;
        if(std::abs(rgb[c]-expected)>.00001f*(1+expected)) ++wrong;
      }
    }
  }
  CHECK(valid==v.occupiedCells);
  CHECK(missing==0);
  CHECK(wrong==0);
  CHECK_FALSE(StaticProbeDebug::Read(v,d).valid);
  CHECK_FALSE(StaticProbeDebug::Read(v,{-1,0,0}).valid);
  if(!controls) return;
  auto again=world.BakeStaticProbes(env);
  REQUIRE(again);
  REQUIRE(again->preview);
  CHECK(again->preview->texels==v.texels);
  auto bad=v;
  bad.dims.x-=1;
  CHECK(StaticProbeDebug::Grid(bad)==glm::ivec3(0));
  CHECK_FALSE(ValidSurfaceVolume(bad));
  bad=v;
  bad.texels.pop_back();
  CHECK_FALSE(ValidSurfaceVolume(bad));
  bad=v;
  bad.fineDepthBands=true;
  CHECK_FALSE(ValidSurfaceVolume(bad));
}
} // namespace

TEST_CASE("Static probe GI stays bounded and blocks a subcell divider") {
  Scene scene;
  Study(scene,{},glm::vec3(0),true);
}

TEST_CASE("Static probe GI inspector separates diagnostics from validity") {
  SkyVolume f;
  f.layout=SurfaceLayout::StaticProbes;
  f.cell=1;
  f.dims={8,8,2};
  f.occupiedCells=1;
  f.texels.resize(8*8*2*4);
  for(int k=0;k<6;++k) f.texels[4*(k%4+(k/4)*8)+3]=1;
  const auto sample=StaticProbeDebug::Read(f,{});
  CHECK(sample.valid);
  CHECK(sample.state==StaticProbeDebug::Unknown);
  CHECK(sample.Evaluate({1,0,0})==glm::vec3(0));
  f.texels[4*(3+3*8)]=StaticProbeDebug::Skipped;
  CHECK(StaticProbeDebug::Read(f,{}).state==StaticProbeDebug::Error);
  CHECK(StaticProbeDebug::Read(f,{}).valid);
  f.layout=SurfaceLayout::BakedTiles;
  CHECK_FALSE(StaticProbeDebug::Read(f,{}).valid);
}

TEST_CASE("Static probe GI ignores movable geometry and fits distant fixed surfaces") {
  Scene scene;
  TwoRooms(scene,{0,0,0});
  SurfelLighting env;
  env.skyTop=env.skyHorizon=glm::vec3(1);
  auto a=WorldLighting(scene,{}).BakeStaticProbes(env);
  REQUIRE(a);
  REQUIRE(a->preview);
  Box(scene,{110,110,110},{6,6,6});
  scene.objects.back().mobility=Mobility::Movable;
  auto b=WorldLighting(scene,{}).BakeStaticProbes(env);
  REQUIRE(b);
  REQUIRE(b->preview);
  CHECK(b->preview->texels==a->preview->texels);
  CHECK(b->preview->origin==a->preview->origin);
  scene.objects.back().mobility=Mobility::Static;
  auto c=WorldLighting(scene,{}).BakeStaticProbes(env);
  REQUIRE(c);
  REQUIRE(c->preview);
  const auto& field=*c->preview;
  CHECK(field.cell>a->preview->cell);
  CHECK(field.texels.size()<=4u*1024*1024);
  auto d=field.dims/glm::ivec3(4,4,1);
  bool near=false,far=false;
  for(int z=0;z<d.z;++z) for(int y=0;y<d.y;++y) for(int x=0;x<d.x;++x) {
    if(!field.texels[4*((z*field.dims.y+4*y)*field.dims.x+4*x)+3]) continue;
    const auto p=field.origin+glm::vec3(x,y,z)*field.cell;
    near|=glm::length(p)<12;
    far|=glm::length(p-glm::vec3(110))<12;
  }
  CHECK(near);
  CHECK(far);
}

TEST_CASE("Static probe GI staged thin wall controls") {
  if(!std::getenv("CARVER_STATIC_PROBE_TEST")) return;
  for(auto name:{"main","Test","BeaconCrag"}) {
    const std::string stem=std::string("build/Release/LightingChecks/PG")+name;
    Scene scene;
    Layout layout;
    REQUIRE(LoadScene(stem+".scene.json",scene));
    REQUIRE(LoadLayout(stem+".carver.json",layout));
    CaveMesher m;
    m.Update(layout);
    REQUIRE(m.Error().empty());
    const auto bounds=WorldLighting(scene,m.Chunks()).Bounds();
    auto center=(bounds.min+bounds.max)*.5f;
    center.x=bounds.max.x+6;
    MESSAGE("Static control "<<std::string(name));
    Study(scene,m.Chunks(),center,false);
    // Optional render controls live exclusively in the guarded scratch tree.
    if(std::getenv("CARVER_STATIC_PROBE_FIXTURES")) {
      const std::string tag="Wall"+std::string(name);
      const auto dst="build/Release/LightingChecks/"+tag;
      scene.lights.clear();
      auto& lamp=scene.lights.emplace_back();
      lamp.id=scene.NewId();
      lamp.position=center+glm::vec3(2,0,0);
      lamp.intensity=80;
      lamp.range=8;
      scene.render.sun.sunIntensity=0;
      scene.render.ambient=0;
      scene.render.volumetricFog=false;
      REQUIRE(SaveScene(dst+".scene.json",scene));
      REQUIRE(SaveLayout(dst+".carver.json",layout));
      std::ofstream camera("build/Release/"+tag+".camera.txt");
      camera.precision(9);
      for(float x:{-2.f,2.f}) camera<<center.x+x<<","<<center.y<<","<<center.z<<","<<(x<0?-90:90)<<",-21\n";
      REQUIRE(camera.good());
      // Build the sky signature from the same serialized snapshot and
      // fixed actor components that the editor sees on a cold start.
      Scene cold;
      Layout copy;
      REQUIRE(LoadScene(dst+".scene.json",cold));
      REQUIRE(LoadLayout(dst+".carver.json",copy));
      CaveMesher mesher;
      mesher.Update(copy);
      REQUIRE(mesher.Error().empty());
      ActorAsset player;
      REQUIRE(LoadActor("assets/player.actor.json",player));
      std::vector<ActorAsset> assets;
      for(const auto& file:std::filesystem::directory_iterator("assets")) {
        if(!file.path().string().ends_with(".actor.json")) continue;
        ActorAsset a;
        if(LoadActor(file.path().string(),a) && a.kind==ActorKind::Object) assets.push_back(std::move(a));
      }
      REQUIRE(ModelDependencies::Resolve(cold,player,assets).empty());
      std::vector<ActorDraw> draws;
      AppendBakeDraws(cold.actors,assets,draws);
      WorldLighting testWorld(cold,mesher.Chunks(),draws);
      SkyVisibilitySettings settings;
      settings.cell=.5f;
      settings.maxCells=500000;
      SkyVisibilityStats stats;
      SkyUpdate update;
      REQUIRE(testWorld.Bake(SunDirection(scene.render.sun),settings,nullptr,stats,update,
                             "build/Release/"+tag+".lighting"));
      REQUIRE_FALSE(stats.writeFailed);
    }
  }
}
