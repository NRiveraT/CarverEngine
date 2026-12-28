#include <doctest/doctest.h>
#include <engine/gpu/AutoExposure.h>
#include <engine/gpu/ForwardGrid.h>
#include <engine/gpu/LightBudget.h>
#include <glm/gtc/matrix_transform.hpp>
#include <engine/gpu/RenderPreferences.h>
#include <engine/gpu/RockShell.h>
#include <engine/gpu/SurfaceSet.h>
#include <limits>
#include <memory>

using namespace cave;

TEST_CASE("Device render settings round-trip independently of a level and import v27")
{
  RenderPreferences p;
  p.vsync=false;
  p.fpsLimit=60;
  p.quality=RenderQuality::Laptop();
  p.quality.displacement=p.quality.bloom=p.quality.specularAA=false;
  p.quality.volumetricFog=p.quality.screenReflections=false;
  p.path.hiz=false;
  p.quality.clusterError=1.75f;
  p.distances={90,50,12};
  p.scale={RenderScale::Custom,72,.66f};
  CHECK(RenderPreferences::Parse(p.Serialize())==p);

  // A setting that no longer exists does not cost the others.
  CHECK(RenderPreferences::Parse(R"({"version":1,"path":{"useBounds":false,"fastPCSS":true}})").path.fastPCSS);

  const auto old=RenderPreferences::Parse("4 8 1 1 0 1 6 1 1 0 27 0 1 1 0 0\n");
  RenderPreferences expected;
  expected.quality=RenderQuality::Laptop();
  expected.quality.tessellation=true; // Older profiles had no independent switch.
  expected.path.fastPCSS=true;
  expected.path.camera=expected.path.lod=expected.path.lights=expected.path.importedClusters=false;
  CHECK(old==expected);

  // Settings from before antialiasing keep a Laptop profile light.
  auto antialias=[](const char* text) {return RenderPreferences::Parse(text).quality.antialias;};
  CHECK(antialias(R"({"version":1,"quality":{"divisor":4,"maxSteps":8}})")==RenderQuality::Smaa1x);
  CHECK(RenderPreferences::Parse(R"({"version":1,"quality":{"divisor":4,"maxSteps":8}})").quality.anisotropy==4);
  // A desktop with coarse fog keeps the full set.
  CHECK(RenderPreferences::Parse(R"({"version":1,"quality":{"divisor":4,"maxSteps":64}})").quality.ambientOcclusion==RenderQuality::HalfOcclusion);
  CHECK(RenderPreferences::Parse(R"({"version":1,"quality":{"divisor":4,"maxSteps":8}})").quality.ambientOcclusion==RenderQuality::NoOcclusion);
  CHECK(antialias(R"({"version":1,"quality":{"divisor":4,"maxSteps":8,"antialias":3}})")==RenderQuality::Filmic);
  CHECK(antialias(R"({"version":1,"quality":{"divisor":2}})")==RenderQuality::Filmic);

  // The allowed error moved into the preset. A chosen value stays, the old default does not
  // hold a Laptop profile at the detail of a desktop.
  auto error=[](const char* text) {return RenderPreferences::Parse(text).quality.clusterError;};
  CHECK(error(R"({"version":1,"quality":{"divisor":4,"maxSteps":8}})")==2);
  CHECK(error(R"({"version":1,"quality":{"divisor":4,"maxSteps":8},"path":{"error":1.0}})")==2);
  CHECK(error(R"({"version":1,"quality":{"divisor":4,"maxSteps":8},"path":{"error":0.5}})")==.5f);
  CHECK(error(R"({"version":1,"quality":{"divisor":4,"maxSteps":8,"clusterError":1.0},"path":{"error":3.0}})")==1);
  CHECK(error(R"({"version":1,"quality":{"divisor":2}})")==1);

  // So do settings from before the shadow maps had sizes.
  auto maps=[](const char* text) {
    const auto q=RenderPreferences::Parse(text).quality;
    return glm::ivec2(q.sunTexels,q.lampTexels);
  };
  CHECK(maps(R"({"version":1,"quality":{"divisor":4,"maxSteps":8}})")==glm::ivec2(1024,2048));
  CHECK(maps(R"({"version":1,"quality":{"divisor":4,"maxSteps":8,"sunTexels":3072,"lampTexels":4096}})")==glm::ivec2(3072,4096));
  CHECK(maps(R"({"version":1,"quality":{"divisor":2}})")==glm::ivec2(2048,4096));
  // Only sizes the menu offers, never more than was asked for.
  CHECK(maps(R"({"version":1,"quality":{"divisor":2,"sunTexels":3000,"lampTexels":5000}})")==glm::ivec2(2048,4096));
  CHECK(maps(R"({"version":1,"quality":{"divisor":2,"sunTexels":-4,"lampTexels":99999}})")==glm::ivec2(1024,8192));
}

TEST_CASE("Invalid device settings fall back safely and cannot raise resource ceilings")
{
  for (const char* text:{"", "{", R"({"version":2,"vsync":false})", R"({"version":1,"fpsLimit":"bad"})",
                         "4 8 1 1 0 1 6 1 1 0 27 0 1 1"})
    CHECK(RenderPreferences::Parse(text)==RenderPreferences{});
  CHECK(RenderPreferences::Parse(std::string(16384,' ')+R"({"version":1,"vsync":false})")==RenderPreferences{});
  auto p=RenderPreferences::Parse(R"({"version":1,"fpsLimit":999,"quality":{"divisor":0,"maxSteps":100,"detailPages":90,"antialias":7,"anisotropy":99,"ambientOcclusion":9},
    "scale":{"mode":9,"percent":10,"sharpness":6},"path":{"error":-1},"distances":{"lightEnd":-3,"shadowEnd":90000,"fade":0}})");
  CHECK(p.fpsLimit==240);
  CHECK(p.scale.mode==RenderScale::Native);
  CHECK(p.scale.percent==50);
  CHECK(p.scale.sharpness==1);
  CHECK(p.quality.divisor==2);
  CHECK(p.quality.maxSteps==64);
  CHECK(p.quality.antialias==RenderQuality::Filmic);
  CHECK(p.quality.anisotropy==16);
  CHECK(p.quality.ambientOcclusion==RenderQuality::FullOcclusion);
  CHECK(p.quality.detailPages==22);
  CHECK(p.quality.clusterError==.25f);
  CHECK(p.distances.lightEnd==0);
  CHECK(p.distances.shadowEnd==10000);
  CHECK(p.distances.fade==.1f);
  p.distances={std::numeric_limits<float>::infinity(),0,std::numeric_limits<float>::quiet_NaN()};
  p.Sanitize();
  CHECK(p.distances==LocalLightDistances{});
}

TEST_CASE("Fog uses the selected ratio at native, wide and odd scene sizes") {
  RenderQuality q;
  CHECK(q.ScreenSize(1920,1080)==glm::ivec2(960,540));
  CHECK(q.ScreenSize(2724,1067)==glm::ivec2(1362,534));
  CHECK(q.ScreenSize(3440,1440)==glm::ivec2(1720,720));
  CHECK(q.ScreenSize(3840,2160)==glm::ivec2(1920,1080));
  CHECK(RenderQuality::ScreenBytes(960,540)+12*1024*1024<=36*1024*1024);
  CHECK(RenderQuality::ScreenBytes(1720,720)>=48ull*1720*720);
  CHECK(RenderQuality::ScreenBytes(1720,720)<48ull*1720*720+3*65536);
  CHECK(RenderQuality::Balanced().ScreenSize(3440,1440)==glm::ivec2(1147,480));
  CHECK(RenderQuality::Laptop().ScreenSize(3440,1440)==glm::ivec2(860,360));
  CHECK(q.maxSteps==64);
}

TEST_CASE("Fog storage drops spare capacity before declining an exact grid")
{
  using Size=glm::ivec2;
  constexpr uint64_t MiB=1024*1024;
  const Size wide{1720,720}, base{960,540}, dock{1001,511};
  const auto plan=[&](Size rays,uint64_t headroom,Size current={},bool telemetry=true,bool glass=false) {
    return RenderQuality::ScreenCapacity(rays,wide,current,telemetry,glass,
        [&](uint64_t charge){return charge<=headroom;});
  };
  const auto full=RenderQuality::ScreenBytes(wide.x,wide.y);
  const auto exact=RenderQuality::ScreenBytes(dock.x,dock.y);
  CHECK(plan(wide,full+20*MiB)==wide);
  CHECK(plan(wide,full+20*MiB-1)==Size(0));
  CHECK(plan(wide,full+8*MiB,{},true,true)==wide);
  CHECK(plan(wide,0,wide)==wide);
  CHECK(plan(wide,0,base)==Size(0));
  CHECK(plan(wide,256*MiB,{},false)==Size(0));
  CHECK(plan(base,0,{},false)==base);
  CHECK(plan(dock,exact+20*MiB)==dock);
  CHECK(plan(dock,exact+20*MiB-1)==Size(0));
  const auto padded=plan(dock,256*MiB);
  CHECK(glm::all(glm::greaterThanEqual(padded,dock)));
  CHECK(glm::all(glm::lessThan(padded,wide)));
  CHECK(plan(dock,0,padded)==padded);
  CHECK(plan(base,256*MiB,wide).x==base.x);
  CHECK(plan(Size(1721,720),256*MiB)==Size(0));
}

TEST_CASE("FSR input stays within the window and determines the screen fog size") {
  RenderScale scale;
  CHECK(scale.Input(1920,1080)==glm::ivec2(1920,1080));
  scale.mode=RenderScale::UltraQuality;
  CHECK(scale.Input(1920,1080)==glm::ivec2(1477,831));
  scale.mode=RenderScale::Quality;
  const auto scene=scale.Input(1920,1080);
  CHECK(scene==glm::ivec2(1280,720));
  CHECK(RenderQuality{}.ScreenSize(scene.x,scene.y)==glm::ivec2(640,360));
  scale.mode=RenderScale::Balanced;
  CHECK(scale.Input(1920,1080)==glm::ivec2(1129,635));
  scale.mode=RenderScale::Performance;
  CHECK(scale.Input(1920,1080)==glm::ivec2(960,540));
  scale.mode=RenderScale::Custom;
  CHECK(scale.Input(1920,1080)==glm::ivec2(1440,810));
  for (scale.mode=RenderScale::Native;scale.mode<=RenderScale::Custom;++scale.mode) {
    glm::ivec2 previous{0};
    for (int i=1;i<=3840;i+=7) {
      const auto current=scale.Input(i,i/2+1);
      REQUIRE(glm::all(glm::greaterThanEqual(current,previous)));
      REQUIRE(glm::all(glm::lessThanEqual(current,glm::ivec2(i,i/2+1))));
      REQUIRE(glm::all(glm::greaterThan(current,glm::ivec2(0))));
      previous=current;
    }
  }
  CHECK(RenderScale::TargetBytes(1920,1080)>=4ull*1920*1080);
  CHECK(RenderScale::TargetBytes(1920,1080)<4ull*1920*1080+65536);
}

TEST_CASE("Local lights and shadows fade independently and stop at their cutoff")
{
  LocalLightDistances d;
  CHECK(d.Evaluate(20000).light==1);
  CHECK(d.Evaluate(20000).shadow==1);
  d={80,40,10};
  CHECK(d.Evaluate(30).shadow==1);
  CHECK(d.Evaluate(32.5f).shadow==.84375f); // Smoothstep at 75%.
  CHECK(d.Evaluate(40).shadow==0);
  CHECK(d.Evaluate(40).light==1);
  CHECK(d.Evaluate(75).light==.5f);
  CHECK(d.Evaluate(80).light==0);
  d={0,5,10};
  CHECK(d.Evaluate(0).shadow==1);
  CHECK(d.Evaluate(2.5f).shadow==.5f);
  CHECK(d.Evaluate(50).shadow==0);
  CHECK(d.Evaluate(50).light==1);
}

TEST_CASE("Culled lamps preserve player priority, baked range and atlas addresses")
{
  SubmittedLights kept;
  // Player 0..1, actors 2..3, baked 4..7, then editor lights.
  for (unsigned i:{1u,3u,4u,7u,8u}) CHECK(kept.Keep(i,2,4,8)==(i==1));
  CHECK(kept.players==1);
  CHECK(kept.sceneBegin==2);
  CHECK(kept.sceneEnd==4);
  for (int face=0;face<=52;++face) for (float strength:{0.f,.13f,.5f,.99f,1.f}) {
    float address=SubmittedLights::ShadowAddress(face,strength);
    CHECK(int(address)==face);
    CHECK(std::abs(1.f-2.f*glm::fract(address)-strength)<.00001f);
  }
}

TEST_CASE("Distant axis masks retain all 256 lights at bin boundaries and reject unrelated bins")
{
  const auto domain=DistantLightDomain::Fit({-512,-32,2048},{512,96,2304});
  auto grid=std::make_unique<ForwardGrid>();
  auto position=[](unsigned i) {
    return glm::vec3(-512+float(i%16)*64+32,-32+float(i/16)*8+4,2048+float(i%32)*8+4);
  };
  for (unsigned i=0;i<256;++i) grid->InsertDistant(domain,glm::vec4(position(i),2.f),i);
  auto candidates=[&](glm::vec3 p,unsigned word) {
    const auto b=glm::ivec3(glm::clamp(domain.Project(p),0.f,63.f));
    return grid->distant[b.x][word] & grid->distant[64+b.y][word] & grid->distant[128+b.z][word];
  };
  for (unsigned i=0;i<256;++i) {
    const auto p=position(i);
    const unsigned bit=1u<<(i%32);
    for (int axis=0;axis<3;++axis) for (float offset:{-2.f,0.f,2.f}) {
      auto q=p;
      q[axis]+=offset;
      CHECK(candidates(q,i/32)==bit);
    }
    CHECK(candidates(p+glm::vec3(0,0,p.z<2176 ? 12.f : -12.f),i/32)==0);
  }
}

TEST_CASE("Terrain relief switches preserve authored height, normal maps and instance inheritance")
{
  MaterialLibrary lib;
  lib.entries.resize(2);
  auto& base=lib.entries[0];
  base=json::parse(R"({"name":"Base","assetId":"1","ormMap":"rock","ormHeight":true,
                      "normalMap":"normal","reliefCm":4})").get<SurfaceMaterial>();
  CHECK(base.displacement); // Legacy level.
  auto& cliff=lib.entries[1];
  cliff.name="Cliff";
  cliff.parentId="1";
  cliff.reliefCm=8;
  cliff.SetOverride("reliefCm",true);
  lib.cliff.enabled=true;
  lib.cliff.material=cliff.name;
  TexturePages pages;
  pages.names={"l:rock","l:normal"};
  auto material=[&] {return lib.Resolve("Base",{1,1,1},Projection::Triplanar,0,glm::mat4(1),pages).params;};
  auto shell=[&] {return RockShellUniforms::Make({},material(),lib.ResolveCliff(pages),{});};
  CHECK(shell().Pad()==doctest::Approx(.02f));
  base.displacement=false;
  CHECK(shell().Pad()==0);
  CHECK(material().layers.y==1);
  CHECK(material().emission.w==doctest::Approx(.04f)); // Same stone shading, no negative relief depth.
  CHECK(material().variation.z<0); // Height blending stays available.
  cliff.displacement=true;
  cliff.SetOverride("displacement",true);
  CHECK(shell().baseInfo.x==0);
  CHECK(shell().Pad()==doctest::Approx(.02f));
  const auto saved=json(lib).get<MaterialLibrary>();
  CHECK_FALSE(saved.entries.front().displacement);
  CHECK(saved.entries.front().reliefCm==4);
  CHECK(saved.Effective(saved.entries.back()).displacement);
  base.displacement=true;
  cliff.displacement=false;
  CHECK(shell().cliffInfo.x==0);
  CHECK(shell().Pad()==doctest::Approx(.01f));
}

TEST_CASE("Tessellation can stop while displacement stays enabled")
{
  RenderQuality q;
  CHECK(q.SubdivisionActive());
  q.tessellation=false;
  CHECK(q.ReliefActive());
  CHECK_FALSE(q.SubdivisionActive());
  q.tessellation=true;
  q.displacement=false;
  CHECK_FALSE(q.ReliefActive());
  CHECK_FALSE(q.SubdivisionActive());
  q.displacement=true;
  q.detail=false;
  CHECK_FALSE(q.ReliefActive());
  CHECK_FALSE(q.SubdivisionActive());
}

TEST_CASE("Auto exposure brings the scene to middle grey and ignores glints and black")
{
  const auto bin=[](float luminance) {
    return size_t((std::log2(luminance)-AutoExposure::lowest)*AutoExposure::binsPerStop)+1;
  };
  AutoExposure::Bins bins{};
  float gain=7;
  CHECK_FALSE(AutoExposure::Measure(bins,gain));
  bins[0]=1000; // black alone says nothing
  CHECK_FALSE(AutoExposure::Measure(bins,gain));
  CHECK(gain==7);
  bins[bin(.18f)]=1000;
  REQUIRE(AutoExposure::Measure(bins,gain));
  CHECK(std::abs(gain)<.1f);
  bins={};
  bins[bin(.045f)]=1000;
  bins[bin(8000.f)]=40; // a glint within the brightest twentieth
  REQUIRE(AutoExposure::Measure(bins,gain));
  CHECK(std::abs(gain-2)<.1f);

  AutoExposure eye;
  CHECK(eye.Gain()==1);
  eye.Adapt(9,3,.016f); // the first image starts adapted, within the limit
  CHECK(eye.stops==3);
  eye.Adapt(-9,3,.016f);
  const float down=3-eye.stops;
  CHECK(down>0);
  CHECK(eye.stops>-3);
  AutoExposure dark;
  dark.Adapt(-3,3,.016f);
  dark.Adapt(9,3,.016f);
  CHECK(dark.stops+3<down); // slower toward darkness
  // Two half steps land where one whole step does.
  AutoExposure one,two;
  one.Adapt(0,3,0);
  two.Adapt(0,3,0);
  one.Adapt(2,3,.1f);
  two.Adapt(2,3,.05f);
  two.Adapt(2,3,.05f);
  CHECK(std::abs(one.stops-two.stops)<1e-4f);
}

TEST_CASE("The strongest lamps have the shadow faces, and give them up without a jump")
{
  int without=9;
  const auto share=[&](std::vector<float> values,std::vector<int> faces,int limit) {
    auto s=LightBudget::Share(values,faces,limit,without);
    int used=0;
    for (size_t i=0;i<s.size();++i) used+=s[i]>0 ? faces[i] : 0;
    CHECK(used<=limit);
    return s;
  };
  using Shares=std::vector<float>;
  CHECK(share({},{},52)==Shares{});
  CHECK(without==0);
  // With room for all of them every shadow is whole, however weak its lamp.
  CHECK(share({5,0,.001f,3},{6,6,1,6},52)==Shares{1,0,1,1});
  CHECK(without==0);
  // The list order does not matter, the values do.
  CHECK(share({1,20,9,30},{6,6,6,6},18)==Shares{0,1,1,1});
  CHECK(without==1);
  CHECK(share({1,20,9,30},{6,6,6,6},12)==Shares{0,1,0,1});
  CHECK(without==2);
  // The last lamp in and the first one out both have almost no shadow.
  auto s=share({9,4.01f,4},{6,6,6},12);
  CHECK(s[0]==1);
  CHECK(s[1]>0);
  CHECK(s[1]<.02f);
  s=share({9,4,4.01f},{6,6,6},12);
  CHECK(s[1]==0);
  CHECK(s[2]<.02f);
}

TEST_CASE("Contact shadow lamps change over without a jump")
{
  const auto none=LightBudget::ChooseContacts({},3);
  CHECK(none.lamps==glm::ivec4(-1,-1,-1,0));
  const float few[]={0,2,0,5};
  auto c=LightBudget::ChooseContacts(few,3);
  CHECK(c.lamps==glm::ivec4(3,1,-1,2));
  CHECK(c.strength==glm::vec4(1,1,0,0));
  CHECK(LightBudget::ChooseContacts(few,0).lamps.w==0);
  // The last lamp in and the first one out both have almost no strength.
  const float before[]={9,8,4.01f,4},after[]={9,8,4,4.01f};
  c=LightBudget::ChooseContacts(before,3);
  CHECK(c.lamps==glm::ivec4(0,1,2,3));
  CHECK(c.strength.x==1);
  CHECK(c.strength.z<.02f);
  c=LightBudget::ChooseContacts(after,3);
  CHECK(c.lamps==glm::ivec4(0,1,3,3));
  CHECK(c.strength.z<.02f);
}

TEST_CASE("A level with too many lamps keeps the ones that matter")
{
  const auto view=Frustum::FromViewProjection(glm::perspectiveRH_ZO(1.f,1.f,.1f,500.f)*
      glm::lookAtRH(glm::vec3(0),glm::vec3(0,0,-1),glm::vec3(0,1,0)));
  std::vector<Light> lamps(300);
  for (size_t i=0;i<lamps.size();++i) {
    lamps[i].position={0,0,-300};
    lamps[i].range=4;
  }
  lamps[1].position={0,0,200}; // a player lamp behind the eye
  lamps[290].position={0,0,-6};
  lamps[295].position={0,0,6}; // beside the last one, but out of view
  lamps[299].intensity=0;
  std::vector<const Light*> list;
  for (const auto& l:lamps) list.push_back(&l);
  std::vector<float> fade(lamps.size(),1.f);
  unsigned skipped=9;
  auto keep=LightBudget::Choose(list,fade,2,256,{0,0,0},view,skipped);
  CHECK(std::count(keep.begin(),keep.end(),true)==256);
  CHECK(skipped==43);
  CHECK(keep[0]);
  CHECK(keep[1]);
  CHECK(keep[290]);
  CHECK(keep[295]);
  CHECK_FALSE(keep[299]);
  CHECK(LightBudget::Importance(lamps[290],{0,0,0},view)>LightBudget::Importance(lamps[295],{0,0,0},view));
  auto close=lamps[290],away=close;
  close.range=away.range=20;
  away.position.z=-9;
  CHECK(LightBudget::Importance(close,{0,0,0},view)>1.05f*LightBudget::Importance(away,{0,0,0},view));
  fade[290]=0;
  keep=LightBudget::Choose(list,fade,2,256,{0,0,0},view,skipped);
  CHECK_FALSE(keep[290]);
  // With room for all of them no lamp that gives light is dropped.
  keep=LightBudget::Choose(list,fade,2,400,{0,0,0},view,skipped);
  CHECK(skipped==0);
  CHECK(std::count(keep.begin(),keep.end(),true)==298);
}

TEST_CASE("Only glass filters lamp shadows itself once the shadow image exists")
{
  using S=SurfaceSet;
  S set;
  char ids[64];
  int next=0;
  const auto make=[&] {return reinterpret_cast<S::Pipeline>(&ids[next++]);};
  for (int view=0;view<S::Views;++view) {
    for (auto source:{S::Single,S::Record}) set.forward[S::Solid][source][view]=make();
    for (int source=0;source<S::Sources;++source) set.image[S::Solid][source][view]=make();
  }
  set.forward[S::Cutout][S::Single][S::General]=make();
  set.forward[S::Glass][S::Single][S::General]=make();
  CHECK(set.ForwardReady());
  CHECK_FALSE(set.ImageReady());
  set.image[S::Cutout][S::Single][S::Lit]=make();
  CHECK(set.ImageReady());
  const auto check=[&] {
    for (auto view:{S::Lit,S::Probe}) {
      for (auto source:{S::Single,S::Record,S::Run}) {
        const auto solid=set.Pick(true,S::Solid,source,view);
        CHECK(solid.pipeline);
        CHECK_FALSE(solid.filters);
      }
      CHECK_FALSE(set.Pick(true,S::Cutout,S::Single,view).filters);
      CHECK(set.Pick(true,S::Glass,S::Single,view).filters);
      CHECK(set.Pick(false,S::Solid,S::Single,view).filters);
    }
  };
  check();
  // Faster versions still compiling fall back without leaving the image.
  for (int source=0;source<S::Sources;++source) set.image[S::Solid][source][S::Lit]=set.image[S::Solid][source][S::Probe]=nullptr;
  check();
  CHECK(set.ImageReady());
  set.image[S::Solid][S::Record][S::General]=nullptr;
  CHECK_FALSE(set.ImageReady());
}

TEST_CASE("The strongest lamps get the shadow pass, four to a layer")
{
  using B=LightBudget;
  const auto none=B::Strongest({});
  for (auto& layer:none) CHECK(layer==glm::ivec4(-1));
  const float few[]={0,3,0,5};
  CHECK(B::Strongest(few)[0]==glm::ivec4(3,1,-1,-1));
  CHECK(B::Strongest(few)[1]==glm::ivec4(-1));
  std::vector<float> many(20,1.f);
  many[17]=9;
  many[4]=0;
  const auto best=B::Strongest(many);
  CHECK(best[0]==glm::ivec4(17,0,1,2));
  CHECK(best[1]==glm::ivec4(3,5,6,7));
  CHECK(best[2]==glm::ivec4(8,9,10,11));
  // Contact shadows find a lamp's channel again.
  CHECK(B::Channel(best,17)==0);
  CHECK(B::Channel(best,5)==5);
  CHECK(B::Channel(best,11)==11);
  CHECK(B::Channel(best,4)==-1);
  CHECK(B::Channel(best,-1)==-1);
  CHECK(B::Channel(none,-1)==-1);
}
