#include <doctest/doctest.h>
#include <carver/WorldLighting.h>
#include <engine/scene/Content.h>
#include <engine/scene/LevelMotion.h>
#include <engine/gpu/Renderer.h>
#include <engine/gpu/StaticProbeDebug.h>
#include <game/Gameplay.h>
#include <game/ModelDependencies.h>
#include <fstream>
#include <chrono>
#include <cstdlib>
#include <limits>

using namespace cave;
using namespace cave::carver;

TEST_CASE("Opaque probe specialization follows the final GPU view selectors") {
  FrameUniforms frame{};
  frame.surfaceMin.w=7.f;
  frame.skyParams.z=frame.shadow.w=0.f;
  CHECK(frame.ProbeLitView());
  // A compact field and all the expensive lighting features are still Lit.
  frame.surfaceScale.y=-float(23+1024*12);
  frame.shadow.x=1;
  frame.lightAudit=glm::vec4(0,1,3,1);
  frame.fogVolume.x=1;
  CHECK(frame.ProbeLitView());
  for (float layout:{0.f,1.f,3.f,5.25f,6.125f}) {
    frame.surfaceMin.w=layout;
    CHECK_FALSE(frame.ProbeLitView());
  }
  frame.surfaceMin.w=7.f;
  for (auto* selector:{&frame.lightAudit.x,&frame.skyParams.z,&frame.shadow.w,&frame.fogVolume.y}) {
    *selector=1;
    CHECK_FALSE(frame.ProbeLitView());
    *selector=0;
  }
  frame.lightAudit.x=-1;  // reflection inspection
  CHECK_FALSE(frame.ProbeLitView());
  frame.lightAudit.x=9;   // adaptive displacement
  CHECK_FALSE(frame.ProbeLitView());
}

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
  const auto dim=StaticProbeDebug::Grid(v);
  unsigned dark=0,bright=0,blocked=0;
  int peak=0,leak=0;
  for(int z=0;z<dim.z;++z) for(int y=0;y<dim.y;++y) for(int x=0;x<dim.x;++x) {
    const auto sample=StaticProbeDebug::Read(v,{x,y,z});
    if(!sample.valid) continue;
    const auto p=sample.position-center;
    if(std::abs(p.x)>=3.95f || std::abs(p.y)>=1.95f || std::abs(p.z)>=2.95f) continue;
    const bool compact=v.probeGrid.x!=0;
    const auto id=(z*dim.y+y)*dim.x+x;
    const auto slot=compact?v.texels[4*id]+256*v.texels[4*id+1]:0;
    const auto start=compact?4*(dim.x*dim.y*dim.z+24*(slot-1)):((z*v.dims.y+4*y)*v.dims.x+x*4)*4;
    ++(p.x<0?dark:bright);
    if(std::abs(p.x)<v.cell && std::abs(p.y)<1.75f && std::abs(p.z)<2.75f) {
      const auto code=v.texels[start+(p.x<0?(compact?4*6+2:4*(2+v.dims.x*3)):3)];
      CHECK(std::abs(code*(1.5f*v.cell/255)-(std::abs(p.x)-.01f))<.004f*v.cell);
      ++blocked;
    }
    for(int k=0;k<6;++k) {
      const int value=v.texels[start+4*(compact?k:k%4+v.dims.x*(k/4))];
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
  MESSAGE("Field "<<v.occupiedCells<<" / "<<(StaticProbeDebug::Grid(v).x*StaticProbeDebug::Grid(v).y*StaticProbeDebug::Grid(v).z)<<" probes, "<<v.cell<<" m, paged "<<world.Paged()<<" solve "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count()<<" s");
  CHECK(ValidSurfaceVolume(v));
  CHECK(TerrainCount(v)==0);
  CHECK(TileDetailSlots(v)==0);
  CHECK(v.texels.size()<=48*kSurfaceCells);
  CheckRooms(v,center);
  // Compare the inspector against raw GPU storage across the entire
  // field. An empty point and a black but valid probe must stay distinct.
  auto d=StaticProbeDebug::Grid(v);
  const bool compact=v.probeGrid.x!=0;
  REQUIRE(d==(compact?v.probeGrid:v.dims/glm::ivec3(4,4,1)));
  unsigned valid=0,missing=0,wrong=0;
  for(int z=0;z<d.z;++z) for(int y=0;y<d.y;++y) for(int x=0;x<d.x;++x) {
    const glm::ivec3 q(x,y,z);
    const auto p=StaticProbeDebug::Read(v,q);
    const auto id=(z*d.y+y)*d.x+x;
    const auto slot=compact?v.texels[4*id]+256*v.texels[4*id+1]:0;
    const auto offset=compact?4*(d.x*d.y*d.z+24*(slot-1)):4*((z*v.dims.y+4*y)*v.dims.x+4*x);
    valid+=p.valid;
    missing+=p.state==StaticProbeDebug::Unknown || p.state==StaticProbeDebug::Error;
    if(p.valid!=(compact?slot!=0:v.texels[offset+3]!=0) || glm::length(p.position-(v.origin+glm::vec3(q)*v.cell))>.451f*v.cell) ++wrong;
    if(!p.valid) continue;
    for(int k=0;k<6;++k) {
      glm::vec3 dir(0);
      dir[k/2]=k&1?-1.f:1.f;
      const auto rgb=p.Evaluate(dir);
      for(int c=0;c<3;++c) {
        float value=v.texels[offset+4*(compact?k:k%4+v.dims.x*(k/4))+c]/255.f;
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

TEST_CASE("Static probe placement is identical for chunk and standalone triangles") {
  for(bool compact:{false,true}) {
    Scene objects,terrain;
    ChunkMap chunks;
    chunks[ChunkKey{}].mesh=UnitMesh(PrimitiveShape::Box);
    Box(objects,{},glm::vec3(1));
    // Offset the lattice so a column lies 12.5 cm inside the +X face.
    // The remote box forces compact storage without changing that phase.
    for(auto* scene:{&objects,&terrain}) {
      Box(*scene,{1.125f,0,0},glm::vec3(.25f));
      if(compact) Box(*scene,{21.125f,21.375f,20.375f},glm::vec3(.25f));
    }
    SurfelLighting env;
    env.probeSpacingCm=50;
    env.probeRays=32;
    const auto a=WorldLighting(objects,{}).BakeStaticProbes(env);
    const auto b=WorldLighting(terrain,chunks).BakeStaticProbes(env);
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE(a->preview);
    REQUIRE(b->preview);
    const auto& x=*a->preview;
    const auto& y=*b->preview;
    REQUIRE((x.probeGrid.x!=0)==compact);
    REQUIRE(x.probeGrid==y.probeGrid);
    REQUIRE(x.origin==y.origin);
    REQUIRE(x.cell==y.cell);
    REQUIRE(x.dims==y.dims);
    const auto d=StaticProbeDebug::Grid(x);
    unsigned moved=0,differences=0;
    for(int k=0;k<d.z;++k) for(int j=0;j<d.y;++j) for(int i=0;i<d.x;++i) {
      const glm::ivec3 q(i,j,k);
      const auto left=StaticProbeDebug::Read(x,q);
      const auto right=StaticProbeDebug::Read(y,q);
      if(left.state!=right.state || left.position!=right.position ||
         left.valid!=right.valid || left.hits!=right.hits) ++differences;
      const auto p=glm::abs(x.origin+glm::vec3(q)*x.cell);
      if(!right.valid || std::max({p.x,p.y,p.z})>=.5f) continue;
      const auto dest=glm::abs(right.position);
      CHECK(std::max({dest.x,dest.y,dest.z})>.5f);
      ++moved;
    }
    CHECK(moved>0);
    CHECK(differences==0);
  }
}

TEST_CASE("Static probe GI stays bounded and blocks a subcell divider") {
  Scene scene;
  Study(scene,{},glm::vec3(0),true);
}

TEST_CASE("Static probe GI preserves constant emission and the diffuse bounce series") {
  Scene scene;
  TwoRooms(scene,{});
  auto& m=scene.materials.entries.emplace_back();
  m.baseColor.rgb=glm::vec3(.5f);
  m.emission.rgb={1,0,0};
  for(auto& o:scene.objects) {
    o.material=m.name;
    o.castShadows=false;
    o.visibleInReflectionProbes=false;
  }
  WorldLighting world(scene,{});
  SurfelLighting env;
  // Every ray in a closed cavity sees the same emission and reflectance.
  // At depth N the red radiance is 1 + 1/2 + ... + 1/2^N. The last
  // cosine continuation must still collect emission from its endpoint.
  for(int rays:{32,64,96,128,192}) for(int depth:{1,2,3,4}) {
    CAPTURE(rays);
    CAPTURE(depth);
    env.probeRays=rays;
    env.probeBounces=depth;
    const auto set=world.BakeStaticProbes(env);
    REQUIRE(set);
    REQUIRE(set->preview);
    const auto& field=*set->preview;
    const auto d=StaticProbeDebug::Grid(field);
    const float expected=2.f-std::ldexp(1.f,-depth);
    int interior=0;
    float maxError=0;
    for(int z=0;z<d.z;++z) for(int y=0;y<d.y;++y) for(int x=0;x<d.x;++x) {
      const auto probe=StaticProbeDebug::Read(field,{x,y,z});
      const auto a=glm::abs(probe.position);
      if(!probe.valid || a.x>=3.95f || a.y>=1.95f || a.z>=2.95f) continue;
      ++interior;
      CHECK(probe.hits==unsigned(rays));
      CHECK(probe.rays==unsigned(rays));
      CHECK(probe.bounces==unsigned(depth));
      for(const auto& c:probe.lobes)
        maxError=std::max(maxError,glm::length(c-glm::vec3(expected,0,0)));
    }
    REQUIRE(interior>0);
    CHECK(maxError<.03f*expected); // Half a log-encoded step is about 2.2%.
  }
}

TEST_CASE("Static probe GI compacts empty space and preserves both ends of the grid") {
  Scene scene;
  TwoRooms(scene,{});
  Box(scene,{40,40,40},{4,4,4});
  SurfelLighting env;
  env.probeSpacingCm=100;
  env.probeRays=64;
  env.probeBounces=2;
  env.skyTop=env.skyHorizon=glm::vec3(1);
  WorldLighting world(scene,{});
  const auto set=world.BakeStaticProbes(env);
  REQUIRE(set);
  REQUIRE(set->preview);
  const auto& v=*set->preview;
  REQUIRE(ValidSurfaceVolume(v));
  CHECK(v.cell==doctest::Approx(1.f));
  CHECK(v.texels.size()<=4u*1024*1024);
  const auto d=StaticProbeDebug::Grid(v);
  REQUIRE(d==v.probeGrid);
  const size_t count=size_t(d.x)*d.y*d.z;
  REQUIRE(count>65536);
  REQUIRE(count<=262144);
  std::vector<bool> seen((v.texels.size()/4-count)/24);
  unsigned active=0,errors=0;
  bool close=false,distant=false;
  for(int z=0;z<d.z;++z) for(int y=0;y<d.y;++y) for(int x=0;x<d.x;++x) {
    const auto probe=StaticProbeDebug::Read(v,{x,y,z});
    const auto* entry=&v.texels[4*((z*d.y+y)*d.x+x)];
    const unsigned slot=entry[0]+256u*entry[1];
    if(probe.valid!=(slot!=0) || probe.state==StaticProbeDebug::Error ||
       probe.state==StaticProbeDebug::Unknown) ++errors;
    if(!slot) continue;
    REQUIRE(slot<=seen.size());
    CHECK_FALSE(bool(seen[slot-1]));
    seen[slot-1]=true;
    ++active;
    const auto* data=&v.texels[4*(count+24*(slot-1))];
    CHECK(data[4*22]==StaticProbeDebug::Active);
    // Every moment carries the same pair of X/Z bounds. Bin nine
    // aliases the old dense diagnostic slot without compact addressing.
    for(int b=1;b<16;++b)
      if(data[4*(6+b)+2]!=data[4*6+2] || data[4*(6+b)+3]!=data[4*6+3]) ++errors;
    CHECK(probe.rays==64);
    CHECK(probe.bounces==2);
    CHECK(probe.hits==data[4*22+1]);
    for(int k=0;k<6;++k) for(int c=0;c<3;++c) {
      const float expected=(std::exp2(16.f*data[4*k+c]/255.f)-1)/256;
      if(std::abs(probe.lobes[k][c]-expected)>.00001f*(1+expected)) ++errors;
    }
    close|=glm::length(probe.position)<10;
    distant|=glm::length(probe.position-glm::vec3(40))<8;
  }
  CHECK(active==v.occupiedCells);
  CHECK(errors==0);
  CHECK(close);
  CHECK(distant);
  auto bad=v;
  bad.texels[0]=bad.texels[1]=255;
  CHECK(StaticProbeDebug::Read(bad,{}).state==StaticProbeDebug::Error);
  bad.probeGrid=glm::ivec3(1023);
  CHECK_FALSE(ValidSurfaceVolume(bad));
  const auto again=world.BakeStaticProbes(env);
  REQUIRE(again);
  REQUIRE(again->preview);
  CHECK(again->preview->texels==v.texels);
  env.probeSpacingCm=25;
  const auto limited=world.BakeStaticProbes(env);
  REQUIRE(limited);
  REQUIRE(limited->preview);
  CHECK(limited->preview->cell>.25f);
  CHECK(limited->preview->texels.size()<=4u*1024*1024);
  CHECK(ValidSurfaceVolume(*limited->preview));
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
  auto d=StaticProbeDebug::Grid(field);
  bool near=false,far=false;
  for(int z=0;z<d.z;++z) for(int y=0;y<d.y;++y) for(int x=0;x<d.x;++x) {
    const auto probe=StaticProbeDebug::Read(field,{x,y,z});
    if(!probe.valid) continue;
    const auto p=probe.position;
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

TEST_CASE("Static probe GI keeps weak visible corners continuous across cell edges") {
  // One valid upper corner at (1,1,0). Pass a few millionths of a cell
  // inside its Z support, then cross X=1 in both storage formats.
  for(bool compact:{false,true}) {
    CAPTURE(compact);
    SkyVolume v;
    v.layout=SurfaceLayout::StaticProbes;
    v.occupiedCells=1;
    v.dims=compact?glm::ivec3(256,256,1):glm::ivec3(12,8,2);
    v.texels.resize(size_t(v.dims.x)*v.dims.y*v.dims.z*4);
    if(compact) {
      v.probeGrid={3,2,2};
      v.texels[4*4]=1;
      v.texels[4*4+2]=255;
    }
    auto pixel=[&](int i){return v.texels.data()+4*(compact ? 12+i : 4+i%4+12*(4+i/4));};
    for(int i=0;i<6;++i) pixel(i)[3]=255;
    pixel(2)[0]=128;
    for(int i=6;i<(compact?22:15);++i) std::fill_n(pixel(i),4,255);
    if(!compact) pixel(14)[3]=0;
    REQUIRE(ValidSurfaceVolume(v));
    const glm::vec3 n(0,1,0);
    glm::vec3 rgb;
    const float expected=(std::exp2(16.f*128/255)-1)/256;
    for(float dx:{-.0001f,0.f,.0001f}) {
      REQUIRE(ReadStaticProbeGI(v,{1+dx,.5f,.999996f},n,rgb));
      CHECK(rgb.x==doctest::Approx(expected));
    }
    // A weak valid corner and a blocked corner must remain distinct.
    pixel(2)[3]=pixel(3)[3]=1;
    CHECK_FALSE(ReadStaticProbeGI(v,{1,.5f,.999996f},n,rgb));
    CHECK(rgb==glm::vec3(0));
    pixel(2)[3]=pixel(3)[3]=255;
    for(int i=6;i<(compact?22:14);++i) {
      pixel(i)[0]=pixel(i)[1]=0;
      if(!compact) pixel(i)[2]=pixel(i)[3]=0;
    }
    CHECK_FALSE(ReadStaticProbeGI(v,{1,.5f,0},n,rgb));
    CHECK(rgb==glm::vec3(0));
  }
}

TEST_CASE("Static probe GI covers standing receivers over an open floor without baking them") {
  for(bool compact:{false,true}) {
    CAPTURE(compact);
    Scene scene;
    Box(scene,{0,-.1f,0},{8,.2f,8});
    if(compact) Box(scene,{20,20,20},{1,1,1});
    SurfelLighting env;
    env.probeRays=32;
    env.probeSpacingCm=50;
    env.sunlight=glm::vec3(2);
    auto set=WorldLighting(scene,{}).BakeStaticProbes(env);
    REQUIRE(set);
    REQUIRE(set->preview);
    const auto& v=*set->preview;
    CHECK((v.probeGrid.x!=0)==compact);
    CHECK(v.cell==doctest::Approx(.5f));
    CHECK(v.texels.size()<=4u*1024*1024);
    // Deliberately no receiver geometry in the bake. Both sides of a
    // moving door and the top of a character should have a valid gather.
    for(int h=5;h<=20;++h) {
      const glm::vec3 p(.15f,h*.1f,.25f);
      glm::vec3 rgb;
      for(float side:{-1.f,1.f}) {
        REQUIRE(ReadStaticProbeGI(v,p,{0,0,side},rgb));
        CHECK(rgb.x>0);
      }
      CHECK(ReadStaticProbeGI(v,p,{0,1,0},rgb));
    }
  }
}

TEST_CASE("Static probe firefly limiting scales bright paths before averaging and preserves chroma") {
  Scene scene;
  Box(scene,{0,-.1f,0},{6,.2f,6});
  auto& m=scene.materials.entries.emplace_back();
  m.baseColor.rgb=glm::vec3(0);
  m.emission.rgb={64,16,4};
  scene.objects.back().material=m.name;
  WorldLighting world(scene,{});
  SurfelLighting env;
  env.probeRays=32;
  CHECK(env.probeFireflyClamp==0);
  const auto unbounded=world.BakeStaticProbes(env);
  REQUIRE(unbounded);
  REQUIRE(unbounded->preview);
  const auto& original=*unbounded->preview;
  for(float value:{0.f,-1.f,std::numeric_limits<float>::quiet_NaN(),256.f}) {
    env.probeFireflyClamp=value;
    const auto same=world.BakeStaticProbes(env);
    REQUIRE(same);
    REQUIRE(same->preview);
    CHECK(same->preview->texels==original.texels);
  }

  // Every floor hit has the same RGB, while other rays miss. Even lobes
  // whose *average* is below the cap must scale by the same per-hit ratio.
  env.probeFireflyClamp=2.5f;
  const auto limited=world.BakeStaticProbes(env);
  REQUIRE(limited);
  REQUIRE(limited->preview);
  const auto& field=*limited->preview;
  REQUIRE(field.occupiedCells==original.occupiedCells);
  REQUIRE(field.dims==original.dims);
  const glm::vec3 luma(.2126f,.7152f,.0722f);
  const float scale=env.probeFireflyClamp/glm::dot(m.emission.rgb,luma);
  const auto d=StaticProbeDebug::Grid(field);
  unsigned weak=0,strong=0;
  float error=0;
  for(int z=0;z<d.z;++z) for(int y=0;y<d.y;++y) for(int x=0;x<d.x;++x) {
    const auto a=StaticProbeDebug::Read(original,{x,y,z});
    const auto b=StaticProbeDebug::Read(field,{x,y,z});
    REQUIRE(a.valid==b.valid);
    REQUIRE(a.hits==b.hits);
    if(!a.valid) continue;
    for(int k=0;k<6;++k) {
      const auto value=glm::dot(a.lobes[k],luma);
      if(value<.1f) continue;
      if(value<env.probeFireflyClamp) ++weak;
      if(value>4*env.probeFireflyClamp) ++strong;
      const auto expected=scale*a.lobes[k];
      for(int c=0;c<3;++c) error=std::max(error,std::abs(b.lobes[k][c]-expected[c])/(expected[c]+.004f));
    }
  }
  CHECK(weak>0);
  CHECK(strong>0);
  CHECK(error<.05f); // Two independent half-steps of the log encoding.
}

TEST_CASE("Static probe GI staged Main terrain receiver sweep") {
  const auto* selected=std::getenv("CARVER_STATIC_PROBE_SWEEP");
  if(!selected || !*selected) return;
  std::string stem=selected;
  if(stem=="1") stem="build/Release/LightingChecks/Latest";
  if(stem.ends_with(".scene.json")) stem.resize(stem.size()-11);
  Scene scene;
  Layout layout;
  REQUIRE(LoadScene(stem+".scene.json",scene));
  REQUIRE(LoadLayout(stem+".carver.json",layout));
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  ActorAsset player;
  REQUIRE(LoadActor("assets/player.actor.json",player));
  std::vector<ActorAsset> assets;
  for(const auto& file:std::filesystem::directory_iterator("assets")) {
    if(!file.path().string().ends_with(".actor.json")) continue;
    ActorAsset asset;
    if(LoadActor(file.path().string(),asset) && asset.kind==ActorKind::Object) assets.push_back(std::move(asset));
  }
  REQUIRE(ModelDependencies::Resolve(scene,player,assets).empty());
  std::vector<ActorDraw> draws;
  AppendBakeDraws(scene.actors,assets,draws);
  WorldLighting world(scene,mesher.Chunks(),draws);
  SurfelLighting env;
  const auto& r=scene.render;
  env.sunDirection=SunDirection(r.sun);
  env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
  env.skyTop=r.sun.skyTop.rgb*r.ambient;
  env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
  env.ground=r.sun.ground.rgb*r.ambient;
  env.probeSpacingCm=r.probeSpacingCm;
  env.probeRays=r.probeRays;
  env.probeBounces=r.probeBounces;
  env.probeFireflyClamp=r.probeFireflyClamp;
  LevelMotion motion;
  motion.Build(scene);
  motion.AppendLights(scene.lights,env.lights,false);
  // Bypass the disk cache. This must measure the current placement algorithm.
  const auto set=world.BakeStaticProbes(env);
  REQUIRE(set);
  REQUIRE(set->preview);
  const auto& field=*set->preview;
  REQUIRE(ValidSurfaceVolume(field));
  CHECK(field.texels.size()<=4u*1024*1024);
  MESSAGE(stem<<" requested "<<env.probeSpacingCm<<" cm, actual "<<field.cell<<" m, rays "<<env.probeRays
          <<", bounces "<<env.probeBounces<<", clamp "<<env.probeFireflyClamp
          <<", active "<<field.occupiedCells<<", bytes "<<field.texels.size());

  struct Stats {
    unsigned samples=0,black=0,missing=0,behind=0,rejected=0;
    std::array<unsigned,StaticProbeDebug::Error+1> states{};
    glm::vec3 first{};
  };
  std::array<Stats,4> stats{};
  auto inspect=[&](glm::vec3 p,glm::vec3 n,int centroid) {
    if(p.x<3 || p.x>16 || p.z< -28 || p.z> -16 || p.y<-.25f || p.y>4) return;
    if(glm::dot(n,n)<1.e-10f) return;
    n=glm::normalize(n);
    // Include the entire low band, then the rising and curved walls above it.
    if(p.y>1 && std::abs(n.y)>.99f) return;
    auto& s=stats[centroid+(p.y>1 ? 2:0)];
    ++s.samples;
    glm::vec3 light;
    if(ReadStaticProbeGI(field,p,n,light)) {
      if(light==glm::vec3(0)) ++s.black;
      return;
    }
    if(!(s.missing+s.behind+s.rejected)) s.first=p;
    const auto q=(p-field.origin)*(1.f/field.cell)+.5f*n;
    const glm::ivec3 base(glm::floor(q));
    bool present=false,facing=false;
    for(int k=0;k<8;++k) {
      const auto ijk=base+glm::ivec3(k&1,(k>>1)&1,k>>2);
      const auto probe=StaticProbeDebug::Read(field,ijk);
      ++s.states[probe.state];
      if(!probe.valid) continue;
      present=true;
      if(glm::dot(probe.position-p,n)>0) facing=true;
    }
    if(!present) ++s.missing;
    else if(!facing) ++s.behind;
    else ++s.rejected; // moments, slabs or zero interpolation weight
  };
  for(const auto& [key,chunk]:mesher.Chunks()) {
    const auto& mesh=chunk.mesh;
    for(const auto& v:mesh.vertices) inspect(v.position,v.normal,0);
    for(size_t j=0;j+2<mesh.indices.size();j+=3) {
      const auto& a=mesh.vertices.at(mesh.indices[j]);
      const auto& b=mesh.vertices.at(mesh.indices[j+1]);
      const auto& c=mesh.vertices.at(mesh.indices[j+2]);
      inspect((a.position+b.position+c.position)/3.f,a.normal+b.normal+c.normal,1);
    }
  }
  for(unsigned i=0;i<stats.size();++i) {
    const auto& s=stats[i];
    const auto& c=s.states;
    MESSAGE((i<2?"Low band ":"Walls ")<<(i&1?"centroids":"vertices")<<": "<<s.samples<<" tested, "
            <<s.missing+s.behind+s.rejected<<" unsupported (missing "<<s.missing<<", facing "<<s.behind
            <<", visibility/weight "<<s.rejected<<"), valid black "<<s.black
            <<", unsupported corner states (skipped "<<c[StaticProbeDebug::Skipped]
            <<", solid "<<c[StaticProbeDebug::Solid]<<", close "<<c[StaticProbeDebug::TooClose]
            <<", active "<<c[StaticProbeDebug::Active]<<"), first gap ("<<s.first.x<<","<<s.first.y<<","<<s.first.z<<")");
    CHECK(s.samples>0);
    CHECK(c[StaticProbeDebug::Error]==0);
  }
}
