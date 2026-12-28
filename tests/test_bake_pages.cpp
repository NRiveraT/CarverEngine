#include <doctest/doctest.h>
#include <carver/WorldLighting.h>
#include <random>
#include <bit>
#include "../shaders/tile_depth.hlsli"
using namespace cave;
using namespace cave::carver;

namespace {
Object MakeSurface(Scene& s,glm::vec3 p,glm::vec3 size) {
  Object o;
  o.id=s.NewId();
  o.brushType=BrushType::Standalone;
  o.transform.position=p;
  o.transform.scale=size;
  return o;
}
}

TEST_CASE("35O geometry shares instances, includes final CSG and excludes moving bodies") {
  Scene s;
  Object brush;
  brush.id=s.NewId();
  s.objects.push_back(brush);
  for(int i=0;i<600;++i) {
    auto sphere=MakeSurface(s,{float(i),0,0},{1,1,1});
    sphere.shape=PrimitiveShape::Sphere;
    s.objects.push_back(sphere);
  }
  s.objects.back().mobility=Mobility::Movable;
  WorldLighting world(s,{});
  auto b=world.Counts();
  REQUIRE(b.csg>0);
  MESSAGE("Placed/unique incl final CSG = "<<b.placed<<" / "<<b.unique);
  CHECK(b.placed>500000);
  CHECK(b.models==599*UnitMesh(PrimitiveShape::Sphere).indices.size()/3);
  CHECK(b.unique==b.csg+b.models/599);
  CHECK(b.disk==0);
  std::atomic<bool> stop=true;
  CHECK_FALSE(world.Prepare(&stop));
  s.objects[1].transform.scale.x=0;
  CHECK_THROWS_AS(WorldLighting(s,{}),std::invalid_argument);
}

TEST_CASE("35O one page cache matches resident and flat rays including mirrored models") {
  Scene s;
  for(int i=0;i<3;++i) {
    auto o=MakeSurface(s,{float(i*3-3),2,0},{i==1?-1.5f:1.f,2,.8f});
    o.transform.rotationDeg={0,float(i*31),0};
    o.albedo.rgb={float(i)*.4f,.4f,.1f};
    s.objects.push_back(o);
  }
  ChunkMap chunks;
  for(int x=-1;x<1;++x) {
    auto& mesh=chunks[{x,0,0}].mesh;
    for(int j=0;j<16;++j) for(int k=0;k<20;++k) {
      if(k==0 && j==8) continue;
      auto first=uint32_t(mesh.vertices.size());
      for(auto d:{glm::vec2(0,0),glm::vec2(1,0),glm::vec2(1,1),glm::vec2(0,1)}) {
        Vertex v{};
        v.position={(x<0?-1:1)*(k+d.x)*.25f,0,(j+d.y-8)*.25f};
        v.normal={0,1,0};
        mesh.vertices.push_back(v);
      }
      for(auto i:{0,1,2,0,2,3}) mesh.indices.push_back(first+i);
    }
  }
  WorldLighting resident(s,chunks);
  BakeLimits tiny{128*1024,1<<20};
  WorldLighting disk(s,chunks,{},tiny);
  REQUIRE(disk.Paged());
  tiny.disk=0;
  CHECK_THROWS_AS(WorldLighting(s,chunks,{},tiny),std::length_error);
  WorldLighting oracle(s,chunks,{},BakeLimits{.flatReference=true});
  REQUIRE(resident.Prepare());
  REQUIRE(disk.Prepare());
  REQUIRE(oracle.Prepare());
  std::mt19937 rng(726);
  std::uniform_real_distribution<float> r(-1,1);
  for(int i=0;i<180;++i) {
    glm::vec3 p{r(rng)*5,4,r(rng)*2},d=glm::normalize(glm::vec3(.2f*r(rng),-1,.2f*r(rng)));
    float t=30;
    glm::vec3 n{},c{};
    bool hit=oracle.ClosestSurface(p,d,t,n,c);
    for(auto* w:{&resident,&disk}) {
      float length=30;
      glm::vec3 normal{},color{};
      CHECK(w->ClosestSurface(p,d,length,normal,color)==hit);
      CHECK(t==length);
      CHECK(n==normal);
      CHECK(c==color);
    }
  }
  for(auto* w:{&resident,&disk}) {
    float t=1;
    CHECK_FALSE(w->Occluded({0,.5f,.12f},{0,-1,0},t));
    t=1;
    CHECK(w->Occluded({0,.5f,-.12f},{0,-1,0},t));
  }
  SurfelLighting input;
  input.skyTop=input.skyHorizon=glm::vec3(.6f);
  auto a=resident.SolveSurfels(.8f,input);
  auto b=disk.SolveSurfels(.8f,input);
  REQUIRE(a);
  REQUIRE(b);
  REQUIRE(a->preview);
  REQUIRE(b->preview);
  CHECK(a->preview->texels==b->preview->texels);
  input.pathSamples=8;
  auto pathA=resident.SolveSurfels(.8f,input);
  auto pathB=disk.SolveSurfels(.8f,input);
  REQUIRE(pathA);
  REQUIRE(pathB);
  CHECK(pathA->preview->texels==pathB->preview->texels);
  for(size_t owner=0;owner<pathA->lighting.size();++owner)
    for(size_t j=0;j<pathA->lighting[owner].size();++j)
      CHECK(pathA->lighting[owner][j].rawIndirect==pathB->lighting[owner][j].rawIndirect);
}

namespace {
Object PlaneAt(Scene& scene,float y,float width) {
  auto plane=MakeSurface(scene,{0,y,0},{width,1,width});
  plane.shape=PrimitiveShape::Plane;
  plane.albedo.rgb=glm::vec3(.6f);
  return plane;
}
glm::vec3 Upward(const SurfelSet& set,int batch=0) {
  glm::vec3 sum{};
  for(size_t i=0;i<set.lighting[batch].size();++i)
    if(set.batches[batch]->samples[i].normal.y>.99f) sum+=set.lighting[batch][i].rawIndirect;
  return sum;
}
}

TEST_CASE("35O CPU paths separate real-time lighting and match an emissive patch integral") {
  Scene s;
  s.objects.push_back(PlaneAt(s,0,1));
  SurfelLighting input;
  input.pathSamples=64;
  input.sunlight={5,5,5};
  input.skyTop=input.skyHorizon={.1f,.1f,.1f};
  auto only=WorldLighting(s,{}).SolveSurfels(.5f,input);
  REQUIRE(only);
  CHECK(Upward(*only)==glm::vec3(0));
  CHECK(only->pathSamples==64);
  CHECK_FALSE(only->transport);
  SurfaceMaterial material;
  material.name="Emitter";
  material.emission.rgb={2,0,0};
  material.baseColor.rgb={0,0,0};
  s.materials.entries.push_back(material);
  auto lamp=PlaneAt(s,1,1);
  lamp.material=material.name;
  s.objects.push_back(lamp);
  input.sunlight=input.skyTop=input.skyHorizon=glm::vec3(0);
  input.pathSamples=2048;
  input.smoothing=0;
  auto a=WorldLighting(s,{}).SolveSurfels(.5f,input,only.get());
  REQUIRE(a);
  REQUIRE(a->preview);
  REQUIRE(a->count>0);
  for(size_t i=0;i<a->lighting.front().size();++i) {
    const auto& receiver=a->batches.front()->samples[i];
    if(receiver.normal.y<0) continue;
    double expected=0;
    for(int x=0;x<128;++x) for(int z=0;z<128;++z) {
      const double dx=(x+.5)/128-.5-receiver.position.x;
      const double dz=(z+.5)/128-.5-receiver.position.z;
      const double r2=1+dx*dx+dz*dz;
      expected+=2/(3.141592653589793*128*128*r2*r2);
    }
    const auto& out=a->lighting.front()[i];
    CHECK(std::abs(out.first.x-expected)<.025);
    CHECK(out.rawIndirect.g==0);
    CHECK(out.second==glm::vec3(0));
  }
  auto repeat=WorldLighting(s,{}).SolveSurfels(.5f,input);
  CHECK(repeat->preview->texels==a->preview->texels);
  auto wall=PlaneAt(s,.5f,2);
  wall.albedo.rgb={0,0,0};
  s.objects.push_back(wall);
  input.pathSamples=32;
  auto divided=WorldLighting(s,{}).SolveSurfels(.5f,input);
  CHECK(Upward(*divided)==glm::vec3(0));
  std::atomic<bool> stop=true;
  CHECK_FALSE(WorldLighting(s,{}).SolveSurfels(.5f,input,nullptr,&stop));
  CHECK_THROWS_AS(WorldLighting(s,{}).SolveSurfels(.001f,input),std::runtime_error);
}

TEST_CASE("35O CPU paths pick up red diffuse response at actual hits and keep deeper energy") {
  Scene s;
  auto floor=PlaneAt(s,0,3);
  floor.albedo.rgb={.7f,0,0};
  s.objects.push_back(floor);
  s.objects.push_back(PlaneAt(s,1,3));
  SurfelLighting input;
  Light light;
  light.type=LightType::Spot;
  light.position={0,.65f,0};
  light.rotationDeg={-90,0,0};
  light.spotAngleDeg=120;
  light.color.rgb=glm::vec3(1);
  input.lights={light};
  auto preview=WorldLighting(s,{}).SolveSurfels(.5f,input);
  input.pathSamples=64;
  auto result=WorldLighting(s,{}).SolveSurfels(.5f,input,preview.get());
  REQUIRE(result);
  CHECK(result->count==preview->count);
  CHECK(result->batches[0]->samples[0].position==preview->batches[0]->samples[0].position);
  CHECK(Upward(*result).x>0);
  CHECK(Upward(*result).g==0);
  glm::vec3 reflected{};
  for(const auto& l:result->lighting[1]) reflected+=l.first;
  CHECK(reflected.r>0);
  CHECK(reflected.g==0);
  input.pathDepth=8;
  auto deep=WorldLighting(s,{}).SolveSurfels(.5f,input);
  CHECK(Upward(*deep).x>=Upward(*result).x);
  CHECK(Upward(*deep).x<Upward(*result).x*1.30f);
}

TEST_CASE("35O sealed receiver stays black under exterior sun and sky until an aperture opens") {
  Scene s;
  s.objects.push_back(PlaneAt(s,0,1));
  for(float sign : {-1.f,1.f}) {
    s.objects.push_back(MakeSurface(s,{0,0,1.1f*sign},{2.6f,2.6f,.2f}));
    s.objects.push_back(MakeSurface(s,{1.1f*sign,0,0},{.2f,2.6f,2.6f}));
    s.objects.push_back(MakeSurface(s,{0,1.1f*sign,0},{2.6f,.2f,2.6f}));
  }
  SurfelLighting input;
  input.pathSamples=32;
  input.sunlight={3,3,3};
  input.skyTop=input.skyHorizon={1,1,1};
  auto solve=[&]{return WorldLighting(s,{}).SolveSurfels(.75f,input);};
  auto closed=solve();
  REQUIRE(closed);
  for(auto& l:closed->lighting.front()) {
    CHECK(l.direct==glm::vec3(0));
    CHECK(l.rawIndirect==glm::vec3(0));
  }
  s.objects.back().mobility=Mobility::Movable;
  auto open=solve();
  REQUIRE(open);
  CHECK(Upward(*open).r>0);
  s.objects.back().transform.position.x+=3;
  auto moved=solve();
  CHECK(open->preview->texels==moved->preview->texels);
  input.capturesOnly=true;
  input.pathSamples=0;
  auto refresh=WorldLighting(s,{}).SolveSurfels(.75f,input,moved.get());
  CHECK(refresh->preview==moved->preview);
  CHECK(refresh->pathSamples==32);
  input.capturesOnly=false;
  auto preview=WorldLighting(s,{}).SolveSurfels(.75f,input,moved.get(),nullptr,SurfaceLayout::Dense,true);
  REQUIRE(preview);
  CHECK(preview->pathSamples==0);
  CHECK(preview->completedPasses==1);
}

#include <carver/LightTiles.h>
#include <engine/gpu/ProbeDebug.h>
#include <thread>
#include <chrono>
#include <filesystem>
#include <fstream>

TEST_CASE("35O.2 tiled shadows and emissive bounce cross a page seam without crossing a thin sheet") {
  Scene s;
  auto floor=PlaneAt(s,0,8);
  s.objects.push_back(floor);
  SurfaceMaterial lamp;
  lamp.name="Ceiling";
  lamp.emission.rgb={2,0,0};
  lamp.baseColor.rgb={0,0,0};
  s.materials.entries.push_back(lamp);
  auto emitter=PlaneAt(s,1,8);
  emitter.material=lamp.name;
  s.objects.push_back(emitter);
  SurfelLighting input;
  input.pathSamples=16;
  input.tiles=std::make_shared<TileRequest>();
  auto baked=WorldLighting(s,{}).SolveSurfels(.5f,input);
  REQUIRE(baked);
  REQUIRE(baked->tiles);
  auto& v=*baked->preview;
  REQUIRE(ValidSurfaceVolume(v));
  CHECK(v.layout==SurfaceLayout::BakedTiles);
  CHECK(v.cell==.5f);
  float edge=v.origin.x+16*v.cell;
  SurfelLight a,b,back;
  REQUIRE(ReadSurfacePage(v,{edge-.0001f,0,.25f},{0,1,0},floor.id,a));
  REQUIRE(ReadSurfacePage(v,{edge+.0001f,0,.25f},{0,1,0},floor.id,b));
  CHECK(a.first.x>1.f);
  CHECK(a.first.y==0);
  CHECK(glm::length(a.first-b.first)<.004f);
  REQUIRE(ReadSurfacePage(v,{edge,0,.25f},{0,-1,0},floor.id,back));
  CHECK(back.first==glm::vec3(0));
  CHECK_FALSE(ReadSurfacePage(v,{edge,0,.25f},{0,1,0},0,back));
  const auto copy=v.texels;
  auto single=std::make_shared<TileRequest>();
  single->maxWorkers=1;
  auto reference=input;
  reference.tiles=single;
  std::atomic<unsigned> progress{0};
  auto serial=WorldLighting(s,{}).BakeTiles(.5f,reference,nullptr,&progress);
  REQUIRE(serial);
  CHECK(progress==100);
  CHECK(serial->preview->texels==copy);
  std::atomic<bool> cancel{true};
  CHECK_FALSE(WorldLighting(s,{}).BakeTiles(.5f,input,&cancel));
  for(int mode=6;mode<=11;++mode) {
    const auto diag=TileDiagnostic(*baked,mode);
    CHECK(ValidSurfaceVolume(*diag));
    CHECK((diag==baked->preview)==(mode>=8 && mode<=10));
  }
  CHECK(copy==v.texels);
  input.capturesOnly=true;
  input.captures.push_back({});
  auto recapture=WorldLighting(s,{}).SolveSurfels(.5f,input,baked.get());
  REQUIRE(recapture);
  CHECK(recapture->preview==baked->preview);
  CHECK(recapture->tiles==baked->tiles);
}

TEST_CASE("35O.2 tile cache resumes and rejects stale, corrupt and oversized inputs") {
  namespace fs=std::filesystem;
  auto name=fs::temp_directory_path()/("carver-tile-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  REQUIRE(fs::create_directory(name));
  struct Clean {
    fs::path dir;
    ~Clean() {
      std::error_code ec;
      for(auto file:{"test","test.lighttiles","test.lighttiles.resume"}) fs::remove(dir/file,ec);
      fs::remove(dir,ec);
    }
  } clean{name};
  Scene s;
  s.objects.push_back(PlaneAt(s,0,4));
  auto door=MakeSurface(s,{0,1,1},{1,2,.1f});
  door.mobility=Mobility::Movable;
  s.objects.push_back(door);
  auto request=std::make_shared<TileRequest>();
  request->cache=(name/"test.lighttiles").string();
  SurfelLighting input;
  input.tiles=request;
  input.pathSamples=8;
  input.skyHorizon=input.skyTop={1,.5f,.1f};
  auto baked=WorldLighting(s,{}).SolveSurfels(.25f,input);
  REQUIRE(baked);
  REQUIRE(baked->tiles);
  CHECK_FALSE(baked->tiles->restored);
  // A pre-selector scene can recover its last saved settings. An explicit
  // Approximate choice wins even when the same bake remains on disk.
  const auto path=(name/"test").string();
  Scene copy;
  s.render.hybridLighting=true;
  json old=s;
  old["render"].erase("lightingMode");
  old["render"].erase("pathBake");
  std::ofstream(path)<<old.dump();
  REQUIRE(LoadScene(path,copy));
  CHECK(copy.render.PathTraced());
  CHECK(copy.render.pathBake.samples==8);
  CHECK(copy.render.pathBake.spacingCm==25);
  copy.render.lightingMode=LightingMode::Approximate;
  REQUIRE(SaveScene(path,copy));
  REQUIRE(LoadScene(path,copy));
  CHECK_FALSE(copy.render.PathTraced());
  copy.render.lightingMode=LightingMode::PathTraced;
  copy.render.pathBake={40,89,3,.25f};
  REQUIRE(SaveScene(path,copy));
  Scene explicitMode;
  REQUIRE(LoadScene(path,explicitMode));
  CHECK(explicitMode.render.PathTraced());
  CHECK(explicitMode.render.pathBake==copy.render.pathBake);
  request->readOnly=request->matchSettings=true;
  CHECK_THROWS(WorldLighting(s,{}).BakeTiles(.4f,input));
  request->matchSettings=false;
  request->readOnly=true;
  s.objects[1].transform.position.x+=1;
  auto loaded=WorldLighting(s,{}).SolveSurfels(.5f,input);
  REQUIRE(loaded);
  CHECK(loaded->tiles->restored);
  CHECK(loaded->preview->texels==baked->preview->texels);
  CHECK(loaded->targetSpacing==.25f);
  s.objects.front().transform.position.z+=1;
  CHECK_THROWS(WorldLighting(s,{}).SolveSurfels(.25f,input));
  s.objects.front().transform.position.z-=1;
  input.sunlight.x=5;
  CHECK_THROWS(WorldLighting(s,{}).SolveSurfels(.25f,input));
  input.sunlight.x=0;
  s.objects.front().albedo.rgb.x+=.1f;
  CHECK_THROWS(WorldLighting(s,{}).SolveSurfels(.25f,input));
  s.objects.front().albedo.rgb.x=.6f;
  std::atomic<bool> cancel=true;
  CHECK_FALSE(WorldLighting(s,{}).SolveSurfels(.25f,input,nullptr,&cancel));
  REQUIRE(WorldLighting(s,{}).SolveSurfels(.25f,input)->tiles->restored);
  fs::resize_file(request->cache,64);
  CHECK_THROWS(WorldLighting(s,{}).SolveSurfels(.25f,input));
  CHECK(fs::file_size(request->cache)==64);
  request->readOnly=false;
  auto resumed=WorldLighting(s,{}).SolveSurfels(.25f,input);
  REQUIRE(resumed);
  CHECK(resumed->tiles->resumed==baked->tiles->values.size());
  CHECK(resumed->preview->texels==baked->preview->texels);
  for(auto file:{request->cache,request->cache+".resume"}) {
    std::fstream stream(file,std::ios::binary|std::ios::in|std::ios::out);
    char byte;
    stream.seekg(-1,std::ios::end);
    stream.get(byte);
    stream.seekp(-1,std::ios::end);
    stream.put(char(byte^0x55));
  }
  request->readOnly=true;
  CHECK_THROWS(WorldLighting(s,{}).SolveSurfels(.25f,input));
  request->readOnly=false;
  auto cleanBake=WorldLighting(s,{}).SolveSurfels(.25f,input);
  REQUIRE(cleanBake);
  CHECK(cleanBake->tiles->resumed==0);
  CHECK(cleanBake->preview->texels==baked->preview->texels);
  s.objects.front().transform.scale.x=1e6f;
  CHECK_THROWS(WorldLighting(s,{}).SolveSurfels(.05f,input));
}

TEST_CASE("Baked lighting covers both sides of a thin wall and its inside corner") {
  Scene s;
  s.objects.push_back(MakeSurface(s,{0,-.1f,0},{4,.2f,4}));
  s.objects.push_back(MakeSurface(s,{.01f,1,0},{.02f,2,4}));
  SurfelLighting env;
  env.tiles=std::make_shared<TileRequest>();
  env.pathSamples=4;
  auto bake=WorldLighting(s,{}).BakeTiles(.25f,env);
  REQUIRE(bake);
  int missing=0;
  for(int i=-19;i<=19;++i) for(float sign:{-1.f,1.f}) {
    SurfelLight result;
    const float z=.1f*i;
    if(!ReadSurfacePage(*bake->preview,{.01f+.011f*sign,0,z},{0,1,0},s.objects[0].id,result)) ++missing;
    if(!ReadSurfacePage(*bake->preview,{.01f+.01f*sign,.001f,z},{sign,0,0},s.objects[1].id,result)) ++missing;
  }
  CHECK(missing==0);
}

TEST_CASE("Low sky light survives a narrow horizontal opening and stays zero behind a sealed wall") {
  Scene scene;
  for(float sign:{-1.f,1.f}) {
    scene.objects.push_back(MakeSurface(scene,{0,sign*2.1f,0},{4.6f,.2f,4.6f}));
    scene.objects.push_back(MakeSurface(scene,{0,0,sign*2.1f},{4.6f,4.6f,.2f}));
  }
  scene.objects.push_back(MakeSurface(scene,{-2.1f,0,0},{.2f,4.6f,4.6f}));
  scene.objects.push_back(MakeSurface(scene,{2.1f,-.9f,0},{.2f,2.3f,4.6f}));
  scene.objects.push_back(MakeSurface(scene,{2.1f,1.3f,0},{.2f,1.8f,4.6f}));
  auto measure=[&] {
    SkyVisibilitySettings settings;
    settings.cell=.5f;
    SkyVisibilityStats stats;
    SkyUpdate update;
    auto grid=WorldLighting(scene,{}).Bake({0,1,0},settings,nullptr,stats,update);
    REQUIRE(grid);
    float sum=0;
    for(int i=-2;i<=2;++i) {
      auto spot=glm::vec3(-.75f,.25f,.5f*i+.25f);
      auto q=glm::ivec3(glm::floor((spot-grid->origin)/grid->cell));
      auto probe=ProbeDebug::Read(*grid,q);
      REQUIRE(probe.state==ProbeState::Air);
      sum+=probe.sky;
    }
    return sum;
  };
  CHECK(measure()>0);
  scene.objects.push_back(MakeSurface(scene,{2.1f,0,0},{.2f,4.6f,4.6f}));
  CHECK(measure()==0);
}

TEST_CASE("Path bake comparison on a saved atrium without writing level data") {
  const auto* path=std::getenv("CARVER_TRACE_ATRIUM");
  if(!path) return;
  Scene scene;
  REQUIRE(LoadScene(path,scene));
  WorldLighting world(scene,{});
  REQUIRE(world.TriangleCount()>200000);
  auto req=std::make_shared<TileRequest>();
  SurfelLighting env;
  const auto& r=scene.render;
  const auto& sun=r.sun;
  const float el=glm::radians(sun.elevationDeg),az=glm::radians(sun.azimuthDeg);
  env.sunDirection={std::cos(el)*std::sin(az),std::sin(el),std::cos(el)*std::cos(az)};
  env.sunlight=sun.sunColor.rgb*sun.sunIntensity;
  env.skyHorizon=sun.skyHorizon.rgb*r.ambient;
  env.skyTop=sun.skyTop.rgb*r.ambient;
  env.lights=scene.lights;
  env.pathSamples=2;
  env.tiles=req;
  REQUIRE(world.Prepare());
  MESSAGE("Triangles / paged / CPU threads = "<<world.TriangleCount()<<" / "<<world.Paged()<<" / "<<std::thread::hardware_concurrency());
  req->maxWorkers=1;
  auto serial=world.BakeTiles(.85f,env);
  REQUIRE(serial);
  MESSAGE("Points / seconds serial = "<<serial->tiles->values.size()<<" / "<<serial->tiles->seconds);
  req->maxWorkers=8;
  auto parallel=world.BakeTiles(.85f,env);
  REQUIRE(parallel);
  MESSAGE("Seconds parallel = "<<parallel->tiles->seconds);
  CHECK(serial->preview->texels==parallel->preview->texels);
}

TEST_CASE("Overlapping surfaces with one owner filter their own layer across page edges") {
  Scene s;
  ChunkMap chunks;
  for(int layer=0;layer<2;++layer) {
    const float y=.12f*layer;
    auto& mesh=chunks[ChunkKey{layer,0,0}].mesh;
    glm::vec3 up(0,1,0);
    mesh.vertices={{{-9,y,-9},up},{{9,y,-9},up},{{9,y,9},up},{{-9,y,9},up}};
    mesh.indices={0,1,2,0,2,3};
  }
  SurfelLighting env;
  env.tiles=std::make_shared<TileRequest>();
  env.pathSamples=4;
  auto bake=WorldLighting(s,chunks).BakeTiles(.85f,env);
  REQUIRE(bake);
  const auto& v=*bake->preview;
  CHECK(bake->tiles->conflicts==0);
  const float edge=v.origin.x+16*v.cell;
  for(float x:{edge-.001f,edge+.001f}) {
    SurfelLight low,high,rejected;
    REQUIRE(ReadSurfacePage(v,{x,0,.25f},{0,1,0},0,low));
    REQUIRE(ReadSurfacePage(v,{x,.12f,.25f},{0,1,0},0,high));
    CHECK(high.accessibility>.99f);
    CHECK(low.accessibility<.8f);
    CHECK_FALSE(ReadSurfacePage(v,{x,.06f,.25f},{0,1,0},0,rejected));
    CHECK_FALSE(ReadSurfacePage(v,{x,.12f,.25f},{0,-1,0},0,rejected));
  }
}

TEST_CASE("A tiny isolated sheet uses a real point and checks its owner, side and plane") {
  Scene scene;
  auto prop=PlaneAt(scene,.12f,.045f);
  prop.transform.position.x=.12f;
  prop.transform.position.z=.12f;
  scene.objects.push_back(prop);
  SurfelLighting env;
  env.tiles=std::make_shared<TileRequest>();
  env.pathSamples=4;
  auto bake=WorldLighting(scene,{}).BakeTiles(.85f,env);
  REQUIRE(bake);
  const auto& v=*bake->preview;
  REQUIRE(ValidSurfaceVolume(v));
  REQUIRE(TileDetailSlots(v)>0);
  SurfelLight light;
  auto p=prop.transform.position;
  CHECK(ReadSurfacePage(v,p,{0,1,0},prop.id,light));
  CHECK(ReadSurfacePage(v,p,{0,-1,0},prop.id,light));
  CHECK_FALSE(ReadSurfacePage(v,p,{0,1,0},prop.id+1,light));
  CHECK_FALSE(ReadSurfacePage(v,p,{1,0,0},prop.id,light));
  CHECK_FALSE(ReadSurfacePage(v,p+glm::vec3(0,.02f,0),{0,1,0},prop.id,light));
  CHECK_FALSE(ReadSurfacePage(v,p,{0,1,0},prop.id,light,false));
  SkyVolume bad=v;
  bad.texels[4*104000+3]=255;
  CHECK_FALSE(ValidSurfaceVolume(bad));
}

TEST_CASE("Curved terrain keeps illumination across triangle edges and signed tile boundaries") {
  Scene scene;
  ChunkMap chunks;
  auto& mesh=chunks[ChunkKey{0,0,0}].mesh;
  // A shallow convex roof has no occluder above it. Exhaust all subcell
  // phases, including both sides of each triangle seam.
  auto point=[](float x,float z){return glm::vec3(x,-.036f*x*x,z);};
  for(int i=-40;i<=40;++i) {
    const float x=i*.2f;
    for(float z:{-4.f,4.f}) mesh.vertices.push_back({point(x,z),glm::normalize(glm::vec3(.072f*x,1,0))});
    if(i==40) continue;
    unsigned k=(i+40)*2;
    mesh.indices.insert(mesh.indices.end(),{k,k+1,k+2,k+1,k+3,k+2});
  }
  SurfelLighting env;
  env.tiles=std::make_shared<TileRequest>();
  env.pathSamples=4;
  env.pathDepth=1;
  env.skyTop=env.skyHorizon=env.ground=glm::vec3(1);
  auto baked=WorldLighting(scene,chunks).BakeTiles(.64f,env);
  REQUIRE(baked);
  const auto& v=*baked->preview;
  unsigned miss=0,wrongSide=0;
  float minimum=1,discontinuity=0;
  for(float z:{-2.f,.05f,1.9f}) {
    float prev=1;
    for(int i=-38;i<38;++i) {
      const auto a=point(.2f*i,z),b=point(.2f*(i+1),z);
      const auto n=glm::normalize(glm::vec3(a.y-b.y,b.x-a.x,0));
      for(float t:{.001f,.3f,.7f,.999f}) {
        auto p=glm::mix(a,b,t);
        SurfelLight l;
        wrongSide+=ReadSurfacePage(v,p,-n,0,l);
        if(!ReadSurfacePage(v,p,n,0,l,false)) {++miss;continue;}
        minimum=std::min(minimum,l.accessibility);
        discontinuity=std::max(discontinuity,std::abs(prev-l.accessibility));
        prev=l.accessibility;
      }
    }
  }
  CHECK(miss==0);
  CHECK(wrongSide==0);
  CHECK(minimum>.96f);
  CHECK(discontinuity<.04f);
}

TEST_CASE("Terrain step does not interpolate a nearby parallel floor through its riser") {
  Scene scene;
  ChunkMap chunks;
  for(int i:{0,1}) {
    auto& m=chunks[ChunkKey{i,0,0}].mesh;
    float x=i?0.f:-6.f,y=i?.06f:0;
    const glm::vec3 up(0,1,0);
    m.vertices={{{x,y,-4},up},{{x+6,y,-4},up},{{x+6,y,4},up},{{x,y,4},up}};
    m.indices={0,1,2,0,2,3};
  }
  SurfelLighting env;
  env.tiles=std::make_shared<TileRequest>();
  env.pathSamples=4;
  auto baked=WorldLighting(scene,chunks).BakeTiles(.64f,env);
  REQUIRE(baked);
  const auto& v=*baked->preview;
  for(float z:{-1.1f,0.f,1.1f}) for(float sign:{-1.f,1.f}) {
    SurfelLight light;
    const glm::vec3 n(0,1,0);
    REQUIRE(ReadSurfacePage(v,{.02f*sign,sign>0?.06f:0.f,z},n,0,light));
    CHECK_FALSE(ReadSurfacePage(v,{.02f*sign,.03f,z},n,0,light));
  }
}


TEST_CASE("35P packed receiver crosses the old support cliff without losing either bounce") {
  SkyVolume v;
  v.layout=SurfaceLayout::BakedTiles;
  v.cell=.64f;
  v.dims={120,120,10};
  v.pageCount=144;
  v.texels.resize(4*120*120*10);
  constexpr unsigned stride=14400,slots=256;
  auto word=[&](unsigned at,unsigned value){std::memcpy(v.texels.data()+4*at,&value,4);};
  word(TILE_DETAIL_COUNT,slots);
  // A single +Y tap at lattice (.5,.5). The projected key and owner are zero.
  const auto bucket=(TileDetailHash(0x85ebca6bu,0,0)&32767u)*3;
  word(bucket+2,1u|(1u<<16));
  const auto primary=8*stride+121;
  word(primary,0xff000000u); // Black is a real sample.
  auto put=[&](unsigned x,unsigned z,unsigned rgb,unsigned second) {
    const unsigned h=TileDetailHash(x,z,0)&(slots-1);
    const unsigned base=9*stride-3*slots+3*h;
    word(base,x);
    word(base+1,z);
    word(base+2,0xff000000u|rgb);
    word(base+stride+1,32u|(32u<<6)|(32u<<12)|(64u<<18)|(127u<<25));
    word(base+stride+2,0xff000000u|second);
  };
  put(2,5,128,96);
  REQUIRE(ValidSurfaceVolume(v));
  auto read=[&](float x,float z,TileReconstruction& info) {
    SurfelLight light;
    bool hit=ReadSurfacePage(v,v.cell*glm::vec3(x,.125f,z),{0,1,0},0,light,true,&info);
    CHECK(hit==(info.coverage>0));
    return glm::vec2(light.first.x,light.second.x)*info.coverage;
  };
  TileReconstruction a,b;
  const auto l=read(.5f,1.4898432f,a);
  const auto r=read(.50071f,1.4906963f,b);
  CHECK(a.support>.01f);
  CHECK(b.support<.01f);
  CHECK(a.coverage>.999f);
  CHECK(b.coverage>.999f);
  CHECK(l.x>.5f);
  CHECK(l.y>.1f);
  CHECK(glm::length(l-r)<.01f);
  CHECK(read(.5f,.5f,a)==glm::vec2(0));
  CHECK(a.source==TILE_PRIMARY);
  CHECK(a.coverage==1);
  // Clear primary, then cross to and from a missing cell. The estimated
  // displayed signal must meet even when the detail colors differ.
  word(primary,0);
  put(2,0,128,128);
  const auto left=read(.74999f,.125f,a);
  const auto right=read(.75001f,.125f,b);
  CHECK(a.source==TILE_DETAIL);
  CHECK(b.source==TILE_NEIGHBOUR);
  CHECK(glm::length(left-right)<.001f);
  CHECK(read(.8125f,.125f,a)==glm::vec2(0));
  CHECK(a.source==TILE_MISSING);
  put(3,0,0,0);
  const auto before=read(.74999f,.125f,a);
  const auto after=read(.75001f,.125f,b);
  CHECK(glm::length(before-after)<.001f);
  CHECK(before.x>0.f);
  CHECK(before.x<left.x);
  CHECK(read(.875f,.125f,b)==glm::vec2(0));
  CHECK(b.coverage==1);
  CHECK(b.source==TILE_DETAIL);
  CHECK(TileNeighbour(.1f,.1f)==0);
  CHECK(TileNeighbour(.1f,.10001f)<.0001f);
  CHECK(TileNeighbour(.25f,.4f)==0);
}

TEST_CASE("35P strict planes reject near parallel sheets and taper to zero") {
  CHECK(TilePlaneWeight(.5f*TILE_DEPTH_STEP,0,0,false)==1);
  CHECK(TilePlaneWeight(.008f,0,.1f,false)>0);
  CHECK(TilePlaneWeight(.009f,0,.1f,false)==0);
  CHECK(TilePlaneWeight(.01f,0,.1f,true)>0);
  CHECK(TilePlaneWeight(TILE_SHEET_LIMIT,0,1,true)==0);
  CHECK_FALSE(TileDetailFits(.93f,.01f,.02f,.1f,true));
  CHECK_FALSE(TileDetailFits(1,.021f,.021f,.1f,true));
  CHECK_FALSE(TileDetailFits(1,0,.15f,.1f,true));
  Scene scene;
  ChunkMap chunks;
  for(int i:{0,1}) {
    auto& m=chunks[ChunkKey{i,0,0}].mesh;
    const float y=.03f*i;
    const glm::vec3 n(0,1,0);
    m.vertices={{{-4,y,-4},n},{{4,y,-4},n},{{4,y,4},n},{{-4,y,4},n}};
    m.indices={0,1,2,0,2,3};
  }
  SurfelLighting env;
  env.tiles=std::make_shared<TileRequest>();
  env.pathSamples=2;
  auto bake=WorldLighting(scene,chunks).BakeTiles(.64f,env);
  REQUIRE(bake);
  const auto& v=*bake->preview;
  SurfelLight low,high;
  REQUIRE(ReadSurfacePage(v,{0,0,0},{0,1,0},0,low));
  REQUIRE(ReadSurfacePage(v,{0,.03f,0},{0,1,0},0,high));
  CHECK(low.accessibility<high.accessibility);
  TileReconstruction info;
  CHECK_FALSE(ReadSurfacePage(v,{0,.015f,0},{0,1,0},0,low,true,&info));
  CHECK(info.source==TILE_REJECTED);
  CHECK_FALSE(ReadSurfacePage(v,{0,.03f,0},{0,-1,0},0,low));
}

TEST_CASE("35P valid detail cannot reduce reconstructed coverage") {
  for(float support:{0.f,.0001f,.01f,.035f,.15f,.25f,1.f}) {
    float prev=0;
    for(unsigned i=0;i<=32;++i) {
      float c=float(i)/32,p=TilePrimaryWeight(support),r=TileReliability(support);
      float coverage=TileCoverage(r,c);
      CHECK(coverage>=prev);
      CHECK(coverage<=1);
      CHECK(TilePrimaryShare(r,p,c)+TileFillWeight(p,c)==doctest::Approx(coverage));
      prev=coverage;
    }
    CHECK(prev==1.f);
  }
}

TEST_CASE("35Q packed terrain keeps dark receivers black across a thin barrier and shares true seams") {
  Scene scene;
  const glm::vec3 up(0,1,0);
  SurfaceMaterial lamp;
  lamp.name="Emitter";
  lamp.emission.rgb={2,0,0};
  lamp.baseColor.rgb={0,0,0};
  scene.materials.entries.push_back(lamp);
  auto glow=PlaneAt(scene,1,6);
  glow.material=lamp.name;
  scene.objects.push_back(glow);
  // Both receivers face up, have owner zero, and are closer than one
  // sample. The opaque divider stays between them in both band modes.
  scene.objects.push_back(MakeSurface(scene,{0,.04f,0},{6,.02f,6}));
  ChunkMap chunks;
  for(int j=0;j<3;++j) {
    const float x=j==2?0.f:-.25f,y=j==0?0.f:.08f;
    auto& m=chunks[ChunkKey{j,0,0}].mesh;
    m.vertices={{{x,y,-.2f},up},{{x+.25f,y,-.2f},up},{{x+.25f,y,.2f},up},{{x,y,.2f},up}};
    m.indices={0,2,1,0,3,2};
  }
  WorldLighting world(scene,chunks);
  world.CaptureTerrain(chunks);
  SurfelLighting env;
  env.pathSamples=32;
  env.pathDepth=2;
  env.smoothing=1;
  env.tiles=std::make_shared<TileRequest>();
  for(float spacing:{.64f,.25f}) {
    auto result=world.BakeTiles(spacing,env);
    REQUIRE(result);
    const auto& v=*result->preview;
    REQUIRE(ValidSurfaceVolume(v));
    REQUIRE(v.terrain.size()==3);
    REQUIRE(TerrainCount(v)==12);
    const unsigned slab=14400*((v.dims.z-8)/2);
    auto pixel=[&](unsigned i,unsigned band) {
      const auto offset=4*(8*14400+TerrainStart(v)+i+band*slab);
      return glm::uvec4(v.texels[offset],v.texels[offset+1],v.texels[offset+2],v.texels[offset+3]);
    };
    for(unsigned i=0;i<12;++i) {
      // Both projected and independently traced endpoints decode to
      // unit validity. Traced endpoints must have an actual sample.
      const unsigned id=result->tiles->index[TerrainStart(v)+i];
      CHECK(pixel(i,0).w==(id ? 254u:255u));
      if(i<4) {
        CHECK(glm::uvec3(pixel(i,0))==glm::uvec3(0));
        CHECK(glm::uvec3(pixel(i,1))==glm::uvec3(0));
      } else CHECK(pixel(i,0).x>0u);
    }
    for(unsigned band:{0u,1u}) {
      CHECK(pixel(5,band)==pixel(8,band));
      CHECK(pixel(6,band)==pixel(11,band));
    }
  }
}

TEST_CASE("35Q cache validates vertex order independently from triangle positions") {
  Scene scene;
  ChunkMap chunks;
  auto& m=chunks[ChunkKey{0,0,0}].mesh;
  const glm::vec3 up(0,1,0);
  m.vertices={{{0,0,0},up},{{1,0,0},up},{{1,0,1},up},{{0,0,1},up}};
  m.indices={0,2,1,0,3,2};
  SurfelLighting env;
  env.pathSamples=2;
  auto request=std::make_shared<TileRequest>();
  env.tiles=request;
  namespace fs=std::filesystem;
  const auto name=fs::temp_directory_path()/("carver-anchor-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".lighttiles");
  request->cache=name.string();
  struct Clean {
    fs::path path;
    ~Clean() {
      std::error_code ec;
      fs::remove(path,ec);
      fs::remove(path.string()+".resume",ec);
    }
  } clean{name};
  auto run=[&] {
    WorldLighting w(scene,chunks);
    w.CaptureTerrain(chunks);
    return w.BakeTiles(.5f,env);
  };
  REQUIRE(run()->tiles->mappedVertices==4);
  request->readOnly=true;
  REQUIRE(run()->tiles->mappedVertices==4);
  std::swap(m.vertices[0],m.vertices[1]);
  for(auto& i:m.indices) if(i<2) i=1-i;
  auto stale=run();
  REQUIRE(stale->tiles->restored);
  CHECK(stale->preview->terrain.empty());
  CHECK(stale->tiles->lodChunks==0);
  request->readOnly=false;
  auto fresh=run();
  CHECK_FALSE(fresh->tiles->restored);
  CHECK(fresh->tiles->mappedVertices==4);
}

TEST_CASE("35R faint bounce survives packing without brightening the sealed side") {
  Scene scene;
  auto floor=PlaneAt(scene,0,4);
  scene.objects.push_back(floor);
  SurfaceMaterial lamp;
  lamp.name="Faint";
  lamp.emission.rgb={.00001f,0,0};
  lamp.baseColor.rgb={0,0,0};
  scene.materials.entries.push_back(lamp);
  auto glow=PlaneAt(scene,1,8);
  glow.material=lamp.name;
  scene.objects.push_back(glow);
  SurfelLighting env;
  env.pathSamples=64;
  env.pathDepth=2;
  env.tiles=std::make_shared<TileRequest>();
  auto baked=WorldLighting(scene,{}).BakeTiles(.5f,env);
  REQUIRE(baked);
  const auto& field=*baked->preview;
  REQUIRE(field.preciseBounce);
  SurfelLight l;
  REQUIRE(ReadSurfacePage(field,{.25f,0,.25f},{0,1,0},floor.id,l));
  CHECK(l.first.x>.000003f);
  CHECK(l.first.x<.00002f);
  CHECK(l.first.y==0.f);
  REQUIRE(ReadSurfacePage(field,{.25f,0,.25f},{0,-1,0},floor.id,l));
  CHECK(l.first+l.second==glm::vec3(0));
  auto copy=field.texels;
  auto loss=TileDiagnostic(*baked,int(TileView::Loss));
  REQUIRE(loss!=baked->preview);
  CHECK(loss->texels.size()==copy.size());
  CHECK(field.texels==copy);
  bool retained=false,black=false;
  for(unsigned i=0;i<baked->tiles->index.size();++i) if(baked->tiles->index[i]) {
    const auto at=4*(8*14400+i);
    CHECK(copy[at+3]==loss->texels[at+3]);
    retained|=loss->texels[at+1]==220;
    black|=loss->texels[at]==0 && loss->texels[at+1]==0 && loss->texels[at+2]==0;
  }
  CHECK(retained);
  CHECK(black);
}

TEST_CASE("35R curved imports bind whole original meshes by placement without terrain") {
  Scene s;
  ModelAsset model;
  model.name="Round";
  model.revision="test1";
  model.mesh=std::make_shared<MeshData>(MakePrimitive(PrimitiveShape::Sphere));
  model.slots.push_back({"All","",uint32_t(model.mesh->indices.size())});
  s.models.push_back(model);
  SurfaceMaterial masked;
  masked.name="Leaves";
  masked.alphaMask=true;
  s.materials.entries.push_back(masked);
  for(unsigned i=0;i<6;++i) {
    auto o=MakeSurface(s,{float(i*2),0,0},{i==1?-.5f:1.f,.7f,.9f});
    o.model=model.name;
    if(i==2) o.mobility=Mobility::Movable;
    if(i==3) o.affectsGI=false;
    if(i==4) o.material=masked.name;
    if(i==5) o.transform.scale.x=6;
    s.objects.push_back(o);
  }
  SurfelLighting env;
  env.pathSamples=2;
  env.tiles=std::make_shared<TileRequest>();
  WorldLighting world(s,{});
  world.CaptureTerrain({},&s,.5f);
  auto result=world.BakeTiles(.5f,env);
  REQUIRE(result);
  const auto& v=*result->preview;
  REQUIRE(v.terrain.empty());
  REQUIRE(v.mappedImports.size()==2);
  CHECK(TerrainCount(v)==2*model.mesh->vertices.size());
  for(size_t i=0;i<2;++i) {
    const auto& r=v.mappedImports[i];
    CHECK(r.owner==s.objects[i].id);
    CHECK(r.model==ToMatrix(s.objects[i].transform));
    CHECK(r.count==model.mesh->vertices.size());
    CHECK(r.first==i*r.count);
    // The primitive generator leaves redundant pole entries in its
    // vertex buffer. All vertices referenced by the draw need coverage.
    for(auto j:model.mesh->indices)
      REQUIRE(result->tiles->index[TerrainStart(v)+r.first+j]>0);
  }
}

TEST_CASE("35R cut brush shares one measured record across smooth corners only") {
  Scene s;
  auto brush=MakeSurface(s,{0,0,0},{2,2,2});
  brush.brushType=BrushType::Additive;
  brush.shape=PrimitiveShape::Sphere;
  s.objects.push_back(brush);
  auto hole=MakeSurface(s,{0,0,0},{.6f,3,.6f});
  hole.shape=PrimitiveShape::Cylinder;
  hole.brushType=BrushType::Subtractive;
  hole.cut.inherit=false;
  s.objects.push_back(hole);
  SurfaceMaterial mask;
  mask.name="mask"; mask.alphaMask=true;
  s.materials.entries.push_back(mask);
  auto masked=brush;
  masked.id=s.NewId();
  masked.transform.position.x=3;
  masked.faceMaterials.positiveX=mask.name;
  s.objects.push_back(masked);
  auto geometry=s.Geometry();
  auto m=geometry->surfaces.at(brush.id);
  WorldLighting world(s,{});
  world.CaptureTerrain({},&s,.5f);
  SurfelLighting env;
  env.pathSamples=4;
  env.tiles=std::make_shared<TileRequest>();
  env.skyTop=env.skyHorizon=glm::vec3(1);
  const auto result=world.BakeTiles(.5f,env);
  REQUIRE(result);
  const auto& v=*result->preview;
  REQUIRE(v.mappedImports.size()==2);
  CHECK(v.mappedImports.back().owner==hole.id);
  REQUIRE(v.mappedImports.back().refined);
  const auto& r=v.mappedImports.front();
  REQUIRE(r.brush);
  CHECK(r.brushMesh.lock()==m);
  CHECK(r.owner==brush.id);
  REQUIRE(r.count==m->vertices.size());
  const auto base=TerrainStart(v)+r.first;
  unsigned joined=0;
  const unsigned stride=14400u*((v.dims.z-8)/2);
  REQUIRE(4*(8*14400+base+r.count+stride)<=v.texels.size());
  for(unsigned i=0;i<r.count;++i) {
    auto index=result->tiles->index[base+i];
    REQUIRE(index>0);
    for(unsigned j=0;j<i;++j) if(result->tiles->index[base+j]==index) {
      CHECK(m->vertices[i].position==m->vertices[j].position);
      for(unsigned k:{0u,stride}) for(unsigned c=0;c<4;++c)
        REQUIRE(v.texels[4*(8*14400+base+i+k)+c]==v.texels[4*(8*14400+base+j+k)+c]);
      ++joined;
      break;
    }
  }
  CHECK(joined>r.count/2);
  s.objects[1].transform.position.x=.2f;
  CHECK(r.brushMesh.lock()!=s.Geometry()->surfaces.at(brush.id));
}

TEST_CASE("35R round brush shading follows the transformed gradient and keeps flat caps") {
  Scene scene;
  auto shape=MakeSurface(scene,{2,1,-1},{1,2,1.4f});
  shape.brushType=BrushType::Additive;
  shape.transform.rotationDeg={21,10,43};
  for(auto primitive:{PrimitiveShape::Sphere,PrimitiveShape::Cylinder,PrimitiveShape::Box}) {
    shape.shape=primitive;
    scene.objects={shape};
    auto m=scene.Geometry()->surfaces.at(shape.id);
    std::vector<Vertex> out(m->vertices.size());
    CopyBrushVertices(out.data(),*m,shape);
    unsigned curved=0,caps=0;
    const auto rotation=RotationMatrix(shape.transform.rotationDeg);
    const auto size=shape.transform.scale;
    for(size_t k=0;k<out.size();++k) {
      const auto& v=m->vertices[k];
      CHECK(out[k].position==v.position);
      if(primitive==PrimitiveShape::Box) { REQUIRE(out[k].normal==v.normal); continue; }
      auto p=glm::transpose(rotation)*(v.position-shape.transform.position);
      if(primitive==PrimitiveShape::Cylinder) {
        if(std::abs(glm::dot(v.normal,rotation[1]))>.99f) {
          ++caps;
          REQUIRE(out[k].normal==v.normal);
          continue;
        }
        p.y=0;
      }
      if(glm::dot(v.normal,out[k].normal)<.99999f) ++curved;
      CHECK(glm::dot(glm::normalize(rotation*(p/size/size)),out[k].normal)>.9999f);
    }
    if(primitive!=PrimitiveShape::Box) CHECK(curved>60);
    if(primitive==PrimitiveShape::Cylinder) CHECK(caps>0);
  }
}

TEST_CASE("35R bore subdivisions are paired, respect the rim and fit the shared budget") {
  Scene s;
  auto box=MakeSurface(s,{0,0,0},{3,2,3});
  box.brushType=BrushType::Additive;
  auto hole=MakeSurface(s,{0,0,0},{.8f,4,.8f});
  hole.shape=PrimitiveShape::Cylinder;
  hole.brushType=BrushType::Subtractive;
  hole.cut.inherit=false;
  hole.transform.rotationDeg={13,24,8};
  s.objects={box,hole};
  bool expectWall=true;
  SUBCASE("rotated bore") {}
  SUBCASE("35S identical evaluated CSG topology from another tool") {
    // Hold the Boolean result fixed while varying the source metadata.
    // The receiver planner must depend only on the resulting surfaces.
    auto evaluated=std::make_shared<WorldGeometry>(*s.Geometry());
    s.objects.back().shape=PrimitiveShape::Box;
    evaluated->inputs=s.objects;
    s.geometry=evaluated;
    REQUIRE(s.Geometry()==evaluated);
  }
  SUBCASE("long material seam") {s.objects.back().faceMaterials.positiveX="other"; expectWall=false;}
  SUBCASE("capacity exhausted") {
    // Short cylinders already fit without splits. They must retain
    // priority over the longer bore even though they come after it.
    for(int i=0;i<11;++i) {
      auto stub=MakeSurface(s,{float(3+i),0,0},{.3f,.3f,.3f});
      stub.brushType=BrushType::Additive;
      stub.shape=PrimitiveShape::Cylinder;
      s.objects.push_back(stub);
    }
    expectWall=false;
  }
  const auto original=s.Geometry()->surfaces.at(hole.id);
  WorldLighting world(s,{});
  world.CaptureTerrain({},&s,.5f);
  SurfelLighting env;
  env.pathSamples=2;
  env.tiles=std::make_shared<TileRequest>();
  env.skyTop=env.skyHorizon=glm::vec3(1);
  const auto result=world.BakeTiles(.5f,env);
  REQUIRE(result);
  const auto& v=*result->preview;
  CHECK(TerrainCount(v)<=4096);
  if(s.objects.size()>2) CHECK(TerrainCount(v)>3900);
  auto wall=std::find_if(v.mappedImports.begin(),v.mappedImports.end(),[&](const auto& r){return r.owner==hole.id;});
  REQUIRE((wall!=v.mappedImports.end())==expectWall);
  if(!expectWall) {
    // Without eligible long edges, the v28 layout must give exactly
    // the same samples and packed atlas as the new layout.
    WorldLighting previous(s,{});
    previous.CaptureTerrain({},&s,.5f,nullptr,bakefile::brushes);
    auto old=previous.BakeTiles(.5f,env);
    REQUIRE(old);
    CHECK(old->preview->texels==v.texels);
    CHECK(old->tiles->index==result->tiles->index);
    return;
  }
  REQUIRE(wall->refined);
  CHECK(wall->brushMesh.lock()==original);
  auto& m=*wall->refined;
  REQUIRE(m.vertices.size()>original->vertices.size());
  CHECK(wall->count==m.vertices.size());
  unsigned total=0;
  for(auto n:m.faceCounts) total+=n;
  CHECK(total==m.indices.size());
  using Bits=std::array<uint32_t,3>;
  auto boundary=[](const MeshData& mesh,float limit) {
    std::map<std::pair<Bits,Bits>,unsigned> unmatched;
    for(size_t k=0;k<mesh.indices.size();++k) {
      const auto a=mesh.vertices[mesh.indices[k]].position;
      const auto b=mesh.vertices[mesh.indices[k%3==2?k-2:k+1]].position;
      REQUIRE(glm::distance(a,b)<=limit);
      auto from=std::bit_cast<Bits>(a),to=std::bit_cast<Bits>(b);
      auto mate=unmatched.find({to,from});
      if(mate==unmatched.end()) ++unmatched[{from,to}];
      else if(!--mate->second) unmatched.erase(mate);
    }
    return unmatched;
  };
  CHECK(boundary(*original,5.f)==boundary(m,.5f));
  std::vector<Vertex> out(m.vertices.size());
  CopyBrushVertices(out.data(),m,hole);
  for(auto v:out) CHECK(glm::dot(v.normal,v.position)<-.38f);
  s.objects.back().transform.position.x=.2f;
  CHECK(wall->brushMesh.lock()!=s.Geometry()->surfaces.at(hole.id));
}

TEST_CASE("35R path probes see direct sky above supported floors and reuse lighting on edits") {
  Scene scene;
  for(float x:{-6.f,6.f})
    scene.objects.push_back(MakeSurface(scene,{x,-.25f,0},{4,.5f,4}));
  SurfelLighting env;
  env.automatic=true;
  env.pathSamples=4;
  env.pathDepth=1;
  env.tiles=std::make_shared<TileRequest>();
  env.skyHorizon=env.skyTop=glm::vec3(2);
  auto set=WorldLighting(scene,{}).SolveSurfels(.5f,env);
  REQUIRE(set);
  REQUIRE(set->tiles);
  REQUIRE(set->reflections);
  const auto& f=*set->reflections;
  REQUIRE(f.Valid());
  bool left=false,right=false;
  for(unsigned i=0;i<f.count;++i) {
    const auto p=f.data[4*i];
    CHECK(p.y>.29f);
    left|=p.x<-4;
    right|=p.x>4;
    const auto& down=f.data[f.header+i*f.stride+3*f.faceSize+16*f.side+16];
    CHECK(down.w<4.f);
    CHECK(down.x>.1f);
  }
  CHECK(left);
  CHECK(right);
  env.capturesOnly=true;
  env.tiles.reset();
  auto refresh=WorldLighting(scene,{}).SolveSurfels(.5f,env,set.get());
  REQUIRE(refresh);
  REQUIRE(refresh->reflections);
  CHECK(refresh->reflections->reused==f.count);
  CHECK(refresh->preview==set->preview);
  CHECK(refresh->reflections->data==f.data);
}


TEST_CASE("35S lighting is constant in layout across a triangle and independent of primitive labels") {
  // No built-in mesh. A bent strip, a broad triangle and an independent
  // flat one sit in the same draw. The latter shares a point, not an edge.
  for(float angle:{0.f,44.999f,45.f,45.001f,137.f}) {
    Scene scene;
    ModelAsset asset;
    asset.name="Strip";
    asset.revision="geometry1";
    auto m=std::make_shared<MeshData>();
    m->vertices={{{0,0,0},{0,1,0}},{{0,0,.6f},{0,1,0}},{{.4f,.1f,0},{-.3f,.95f,0}},
                 {{.4f,.1f,.6f},{-.3f,.95f,0}},{{0,1,0},{0,1,0}},{{0,1,2},{0,1,0}},
                 {{2,1,0},{0,1,0}},{{0,0,0},{0,1,0}},{{-.2f,0,0},{0,1,0}},{{0,0,-.2f},{0,1,0}}};
    m->indices={0,1,2,2,1,3,4,5,6,7,8,9};
    asset.mesh=m;
    asset.slots.push_back({"All","",unsigned(m->indices.size())});
    scene.models.push_back(asset);
    auto a=MakeSurface(scene,{2,.1f,1},{1.f,.7f,1.f});
    a.model=asset.name;
    a.transform.rotationDeg={8,angle,-3};
    scene.objects.push_back(a);
    auto b=a;
    b.id=scene.NewId();
    b.transform.position.x=-2;
    b.transform.scale.z=2.1f; // a long edge excludes the entire strip
    scene.objects.push_back(b);
    WorldLighting world(scene,{});
    world.CaptureTerrain({},&scene,.5f);
    SurfelLighting env;
    env.pathSamples=2;
    env.tiles=std::make_shared<TileRequest>();
    const auto result=world.BakeTiles(.5f,env);
    REQUIRE(result);
    const auto& v=*result->preview;
    REQUIRE(v.mappedImports.size()==1);
    const auto& r=v.mappedImports.front();
    REQUIRE(r.owner==a.id);
    REQUIRE(r.count==m->vertices.size());
    for(unsigned i=0;i<r.count;++i) {
      const auto at=TerrainStart(v)+r.first+i;
      CHECK((result->tiles->index.at(at)>0)==(i<4));
      CHECK((v.texels.at(4*(8*14400+at)+3)>0)==(i<4));
    }
  }
}

TEST_CASE("35S generated topology keeps flat caps separate and joins the pole and UV seam") {
  Scene s;
  for(auto kind:{PrimitiveShape::Sphere,PrimitiveShape::Cylinder,PrimitiveShape::Box}) {
    auto o=MakeSurface(s,{float(s.objects.size()*4),0,0},{1.6f,.65f,1.4f});
    o.shape=kind;
    o.transform.rotationDeg={31,-27,60};
    s.objects.push_back(o);
  }
  WorldLighting world(s,{});
  world.CaptureTerrain({},&s,.5f);
  SurfelLighting env;
  env.pathSamples=2;
  env.tiles=std::make_shared<TileRequest>();
  const auto result=world.BakeTiles(.5f,env);
  REQUIRE(result);
  const auto& v=*result->preview;
  REQUIRE(v.mappedImports.size()==2);
  for(const auto& r:v.mappedImports) {
    REQUIRE(r.unit);
    auto index=[&](unsigned i){return result->tiles->index.at(TerrainStart(v)+r.first+i);};
    const auto& m=*r.unit;
    std::vector<bool> referenced(r.count);
    for(auto vertex:m.indices) referenced.at(vertex)=true;
    unsigned split=0,seams=0,active=0;
    for(unsigned i=0;i<r.count;++i) {
      const auto& a=m.vertices[i];
      if(!referenced[i]) continue;
      if(r.unit==&UnitMesh(PrimitiveShape::Sphere)) REQUIRE(index(i)>0);
      active+=index(i)>0;
      for(unsigned j=0;j<i;++j) {
        if(!referenced[j]) continue;
        const auto& b=m.vertices[j];
        if(glm::distance(a.position,b.position)>1.e-6f) continue;
        if(glm::dot(a.normal,b.normal)>.96f && index(i)) {++seams; split+=index(i)!=index(j);}
      }
    }
    for(unsigned k=0;k<m.indices.size();k+=3) {
      const bool selected=index(m.indices[k])!=0;
      REQUIRE((index(m.indices[k+1])!=0)==selected);
      REQUIRE((index(m.indices[k+2])!=0)==selected);
    }
    CAPTURE(active); CAPTURE(seams); CAPTURE(split);
    CHECK(seams>0);
    CHECK(split==0);
    if(r.unit==&UnitMesh(PrimitiveShape::Sphere)) CHECK(active>=r.count-2);
    else { CHECK(active>0); CHECK(active<r.count); }
  }
}

TEST_CASE("35S tied page lookup is stable and cannot fall through to an unrelated face") {
  for(float d:{-.0005f,0.f,.0005f}) {
    const unsigned tie=TileAxes(.7071f+d,.0003f,.7071f);
    CHECK(tie==5u);
    CHECK(TileAxis(tie)==2u);
    CHECK(TileAxis(tie&~4u)==0u);
  }
  CHECK(TileAxes(.71f,.01f,.704f)==1u);
  CHECK(TileAxes(.57735f,.57735f,.57735f)==7u);
}

TEST_CASE("35S vertex allocation is bounded and invariant under placement order") {
  Scene s;
  for(int i=0;i<24;++i) {
    auto o=MakeSurface(s,{float(i%6*3),float(i/6*3),0},glm::vec3(i==23?2.f:.3f));
    o.shape=PrimitiveShape::Sphere;
    s.objects.push_back(o);
  }
  const auto important=s.objects.back().id;
  auto check=[&]() {
    WorldLighting world(s,{});
    world.CaptureTerrain({},&s,.5f);
    SurfelLighting env;
    env.pathSamples=1;
    env.tiles=std::make_shared<TileRequest>();
    auto result=world.BakeTiles(.5f,env);
    REQUIRE(result);
    const auto& v=*result->preview;
    std::vector<uint32_t> ids;
    for(auto& r:v.mappedImports) ids.push_back(r.owner);
    REQUIRE(!ids.empty());
    CHECK(ids.front()==important);
    CHECK(ids.size()<s.objects.size());
    CHECK(TerrainCount(v)<=12000);
    return ids;
  };
  const auto first=check();
  std::reverse(s.objects.begin(),s.objects.end());
  CHECK(first==check());
}


TEST_CASE("35S overlapping surfaces trace exposed receivers and preserve a sealed control") {
  // A partial intersection across a curved component. Moving the same
  // geometry into a closed room must never borrow the outdoor sky.
  for(bool sealed:{false,true}) {
    Scene scene;
    scene.objects.push_back(MakeSurface(scene,{0,-.25f,0},{4,.5f,4}));
    if(sealed) {
      scene.objects.push_back(MakeSurface(scene,{0,2,0},{4,.15f,4}));
      for(float side:{-1.f,1.f}) {
        scene.objects.push_back(MakeSurface(scene,{1.8f*side,1,0},{.10f,2.4f,4}));
        scene.objects.push_back(MakeSurface(scene,{0,1,1.8f*side},{4,2.4f,.10f}));
      }
    }
    auto draw=MakeSurface(scene,{0,.335f,0},{.55f,.70f,.37f});
    draw.shape=PrimitiveShape::Cylinder;
    draw.transform.rotationDeg.y=26;
    scene.objects.push_back(draw);
    WorldLighting world(scene,{});
    world.CaptureTerrain({},&scene,.5f);
    SurfelLighting env;
    env.tiles=std::make_shared<TileRequest>();
    env.pathDepth=1;
    env.pathSamples=32;
    env.skyTop=env.skyHorizon=glm::vec3(.4f);
    env.sunlight=glm::vec3(0);
    const auto result=world.BakeTiles(.5f,env);
    REQUIRE(result);
    const auto& v=*result->preview;
    REQUIRE(v.mappedImports.size()==1);
    const auto& r=v.mappedImports[0];
    unsigned bottom=0,lit=0;
    for(unsigned i=0;i<r.count;++i) {
      const auto& p=r.unit->vertices[i];
      if(p.position.y>=0 || std::abs(p.normal.y)>.5f) continue;
      const auto id=result->tiles->index.at(TerrainStart(v)+r.first+i);
      REQUIRE(id>0);
      ++bottom;
      lit+=result->tiles->values.at(id-1).raw[1]>0;
    }
    REQUIRE(bottom>=32);
    CHECK(lit==(sealed ? 0u:bottom));
  }
}

TEST_CASE("35W linear tile interpolation keeps black endpoints and legacy curves") {
  SkyVolume v;
  v.layout=SurfaceLayout::BakedTiles;
  v.cell=1.f;
  v.dims={120,120,10};
  v.pageCount=144;
  v.texels.resize(4*120*120*10);
  constexpr unsigned stride=14400, left=8*stride+121, right=left+1;
  auto word=[&](unsigned at,unsigned value){std::memcpy(v.texels.data()+4*at,&value,4);};
  const auto bucket=(TileDetailHash(0x85ebca6bu,0,0)&32767u)*3;
  // A black sample next to a coloured one, opposite AO at the two ends.
  // At z=1 their contributions must have equal weight on the +Y chart.
  for(bool depthTest:{false,true}) {
    word(bucket+2,1u|(1u<<16)|(unsigned(depthTest)<<19));
    const unsigned depth=TILE_DEPTH_BIAS+unsigned(std::lround(-TILE_DEPTH_MIN/TILE_DEPTH_STEP));
    const unsigned alpha=depthTest ? depth>>3 : 255u;
    const unsigned low=depthTest ? (depth&7u)<<5 : 0u;
    word(left,alpha<<24);
    word(right,(alpha<<24)|148u);
    word(left+stride,low<<24);
    word(right+stride,((low|(depthTest?31u:255u))<<24)|(130u<<8));
    auto read=[&](float z) {
      SurfelLight result;
      REQUIRE(ReadSurfacePage(v,{.5f,0,z},{0,1,0},0,result));
      return result;
    };
    v.preciseBounce=true;
    const auto black=read(.5f), lit=read(1.5f), middle=read(1.f);
    CHECK(black.first==glm::vec3(0));
    CHECK(black.second==glm::vec3(0));
    REQUIRE(lit.first.r>.1f);
    REQUIRE(lit.second.g>.03f);
    CHECK(middle.first.r==doctest::Approx(.5f*lit.first.r));
    CHECK(middle.second.g==doctest::Approx(.5f*lit.second.g));
    CHECK(middle.accessibility==doctest::Approx(.5f));
    v.preciseBounce=false;
    CHECK(read(1.f).first.r==doctest::Approx((std::exp2(12.f*74.f/255.f)-1.f)/64.f));
  }
  CHECK(TileTransfer(false,0)==0);
  CHECK(TileTransfer(true,0)==TILE_LINEAR_RGB);
  CHECK(TileTransfer(true,18)==TILE_LINEAR_RGB);
  CHECK(TileTransfer(true,19)==0);
  for(float mode:{10.f,11.f,15.f}) CHECK(TileTransfer(true,mode)==TILE_LINEAR_WORD);
}
