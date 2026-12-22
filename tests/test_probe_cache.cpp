#include <doctest/doctest.h>
#include <carver/WorldLighting.h>
#include <carver/ProbeUpdates.h>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace cave;
using namespace cave::carver;

namespace {
namespace fs=std::filesystem;
using State=ProbeCacheState;
struct ProbeLevel {
  Scene scene;
  SurfelLighting input;
  const fs::path folder=fs::temp_directory_path()/("carver-probes-"+
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  const std::string path=(folder/"fixture.scene.json.probegi").string();
  const std::string cubes=path+".reflections";

  void Add(glm::vec3 position,glm::vec3 size) {
    Object object;
    object.id=scene.NewId();
    object.brushType=BrushType::Standalone;
    object.transform.position=position;
    object.transform.scale=size;
    scene.objects.push_back(object);
  }
  ProbeLevel() {
    Add({0,-1.1f,0},{6,.2f,6});
    Add({-2,1,0},{.2f,4,6});
    input.sunlight={1,.5f,.25f};
    input.skyHorizon=input.skyTop={.4f,.3f,.1f};
    input.probeRays=32;
    input.probeSpacingCm=100;
    input.captures.emplace_back().id=17;
    REQUIRE(fs::create_directory(folder));
  }
  ~ProbeLevel() {
    std::error_code ec;
    fs::remove(cubes,ec);
    fs::remove(path,ec);
    fs::remove(folder,ec);
  }
  // Reconstruct the world on each open. No in-memory reuse can mask a disk miss.
  std::shared_ptr<const SurfelSet> Open(const SurfelSet* prior=nullptr,bool force=false) {
    input.capturesOnly=prior!=nullptr;
    auto result=WorldLighting(scene,{}).SolveStaticLighting(input,prior,nullptr,nullptr,path,force);
    REQUIRE(result);
    REQUIRE(result->preview);
    REQUIRE(ValidSurfaceVolume(*result->preview));
    if(input.captures.front().enabled) {
      REQUIRE(result->reflections);
      REQUIRE(result->reflections->Valid());
      CHECK(result->reflections->probeId[0]==17);
    }
    return result;
  }
};
} // namespace

TEST_CASE("Shadow maps, static GI and reflection visibility are independent") {
  ProbeLevel level;
  level.input.sunlight=level.input.skyTop=level.input.skyHorizon=glm::vec3(0);
  level.Add({0,0,1.5f},{2,2,.2f});
  auto& o=level.scene.objects.back();
  auto& lamp=level.scene.materials.entries.emplace_back();
  lamp.name="Flame";
  lamp.emission.rgb={1,0,0};
  lamp.emissionStrength=4;
  o.material=lamp.name;
  o.castShadows=false;
  auto bright=[](const SurfelSet& set) {
    const auto& pixels=set.reflections->data;
    return std::any_of(pixels.begin()+ReflectionField::header,pixels.end(),[](const auto& v){return v.x>=3.9f;});
  };
  auto both=level.Open();
  REQUIRE(bright(*both));
  o.castShadows=true;
  auto shadow=level.Open();
  CHECK(shadow->probeCacheState==State::Loaded);
  CHECK(shadow->reflectionCacheState==State::Loaded);
  o.visibleInReflectionProbes=false;
  auto gi=level.Open();
  CHECK(gi->probeCacheState==State::Loaded);
  CHECK(gi->reflectionCacheState==State::Saved);
  CHECK_FALSE(bright(*gi));
  o.affectsGI=false;
  auto neither=level.Open();
  CHECK(neither->probeCacheState==State::Saved);
  CHECK_FALSE(bright(*neither));
  o.visibleInReflectionProbes=true;
  auto mirror=level.Open();
  CHECK(mirror->probeCacheState==State::Loaded);
  CHECK(mirror->reflectionCacheState==State::Saved);
  CHECK(bright(*mirror));
  CHECK(level.Open()->reflectionCacheState==State::Loaded);
}

TEST_CASE("Static probe cache reloads both fields and separates reflection edits from GI") {
  ProbeLevel level;
  const auto first=level.Open();
  REQUIRE(first->probeCacheState==State::Saved);
  REQUIRE(first->reflectionCacheState==State::Saved);
  const auto loaded=level.Open();
  CHECK(loaded->probeCacheState==State::Loaded);
  CHECK(loaded->reflectionCacheState==State::Loaded);
  CHECK(loaded->preview->texels==first->preview->texels);
  CHECK(loaded->reflections->data==first->reflections->data);

  level.input.reflectionGIIntensity=0.f;
  const auto gain=level.Open();
  CHECK(gain->probeCacheState==State::Loaded);
  CHECK(gain->reflectionCacheState==State::Saved);
  CHECK(gain->preview->texels==first->preview->texels);
  CHECK(gain->reflections->data!=first->reflections->data);
  level.input.captures.front().transform.position.x=.5f;
  const auto moved=level.Open(gain.get());
  CHECK(moved->preview==gain->preview);
  CHECK(moved->reflectionCacheState==State::Saved);
  CHECK(moved->reflections->data[0].x==.5f);
  CHECK(level.Open()->reflectionCacheState==State::Loaded);

  level.input.forceCaptures=true;
  const auto refresh=level.Open(moved.get());
  CHECK(refresh->preview==gain->preview);
  CHECK(refresh->reflectionCacheState==State::Saved);
  level.input.forceCaptures=false;
  const auto rebuild=level.Open(nullptr,true);
  CHECK(rebuild->probeCacheState==State::Saved);
  CHECK(rebuild->reflectionCacheState==State::Saved);

  level.input.captures.front().enabled=false;
  const auto disabled=level.Open(rebuild.get());
  CHECK(disabled->preview==rebuild->preview);
  CHECK_FALSE(disabled->reflections);
  CHECK(disabled->reflectionCacheState==State::Memory);
}

TEST_CASE("Static probe cache invalidates both fields on lighting, bake settings and geometry edits") {
  ProbeLevel level;
  REQUIRE(level.Open()->probeCacheState==State::Saved);
  auto changed=[&] {
    const auto next=level.Open();
    CHECK(next->probeCacheState==State::Saved);
    CHECK(next->reflectionCacheState==State::Saved);
    return next;
  };
  level.input.sunlight.x+=.25f;
  changed();
  level.input.probeBounces=2;
  changed();
  level.scene.objects.front().transform.position.y-=.5f;
  changed();
  level.Add({40,40,40},{4,4,4});
  const auto compact=changed();
  REQUIRE(compact->preview->probeGrid.x>0);
  const auto loaded=level.Open();
  CHECK(loaded->probeCacheState==State::Loaded);
  CHECK(loaded->reflectionCacheState==State::Loaded);
  CHECK(loaded->preview->probeGrid==compact->preview->probeGrid);
  CHECK(loaded->preview->texels==compact->preview->texels);
  CHECK(loaded->preview->texels.size()<=4u*1024*1024);
}

TEST_CASE("Static probe cache still publishes usable GI if saving fails") {
  ProbeLevel level;
  // Occupy both file names with directories. This also fails under an
  // elevated test account, without changing permissions on a real file.
  REQUIRE(fs::create_directory(level.path));
  REQUIRE(fs::create_directory(level.cubes));
  const auto field=level.Open();
  CHECK(field->probeCacheState==State::WriteFailed);
  CHECK(field->reflectionCacheState==State::WriteFailed);
  CHECK(field->preview->occupiedCells>0);
}

TEST_CASE("Static probe cache repairs corrupt files and a cancelled rebuild preserves valid data") {
  ProbeLevel level;
  const auto first=level.Open();
  std::atomic<bool> stop{true};
  WorldLighting world(level.scene,{});
  CHECK_FALSE(world.SolveStaticLighting(level.input,nullptr,&stop,nullptr,level.path,true));
  const auto preserved=level.Open();
  CHECK(preserved->probeCacheState==State::Loaded);
  CHECK(preserved->reflectionCacheState==State::Loaded);

  fs::resize_file(level.cubes,8);
  const auto repaired=level.Open();
  CHECK(repaired->probeCacheState==State::Loaded);
  CHECK(repaired->reflectionCacheState==State::Saved);
  CHECK(repaired->reflections->data==first->reflections->data);
  {
    std::fstream file(level.path,std::ios::binary|std::ios::in|std::ios::out);
    file.seekg(-1,std::ios::end);
    const int byte=file.get();
    REQUIRE(byte!=std::char_traits<char>::eof());
    file.seekp(-1,std::ios::end);
    file.put(char(byte^1));
    REQUIRE(file.good());
  }
  const auto recovered=level.Open();
  CHECK(recovered->probeCacheState==State::Saved);
  CHECK(recovered->preview->texels==first->preview->texels);
  CHECK(level.Open()->probeCacheState==State::Loaded);
}

TEST_CASE("Static probe cache manual mode restores only matching data without tracing or overwriting") {
  ProbeLevel level;
  auto restore=[&]() {
    return WorldLighting(level.scene,{}).SolveStaticLighting(level.input,nullptr,nullptr,nullptr,level.path,false,true);
  };
  CHECK_FALSE(restore());
  CHECK_FALSE(fs::exists(level.path));
  CHECK_FALSE(fs::exists(level.cubes));
  const auto initial=level.Open();
  const auto loaded=restore();
  REQUIRE(loaded);
  REQUIRE(loaded->reflections);
  CHECK(loaded->probeCacheState==State::Loaded);
  CHECK(loaded->reflectionCacheState==State::Loaded);
  level.input.reflectionGIIntensity=.4f;
  const auto diffuse=restore();
  REQUIRE(diffuse);
  CHECK_FALSE(diffuse->reflections);
  CHECK(diffuse->preview->texels==initial->preview->texels);
  level.input.reflectionGIIntensity=1;
  level.input.probeFireflyClamp=4;
  CHECK_FALSE(restore());
  level.input.probeFireflyClamp=0;
  level.scene.objects.front().transform.position.y+=1;
  CHECK_FALSE(restore());
  level.scene.objects.front().transform.position.y=-1.1f;
  const auto prior=restore();
  REQUIRE(prior);
  CHECK(prior->reflectionCacheState==State::Loaded);
  CHECK(prior->probeCacheKey==initial->probeCacheKey);
}

TEST_CASE("Static probe cache pauses automatic jobs without suppressing manual requests") {
  ProbeBakeSchedule jobs;
  CHECK(jobs.AllowSky(false));
  CHECK(jobs.AllowField(false,false));
  // Pausing a live level stops active jobs and never starts a restore
  // because of subsequent geometry or lighting changes.
  CHECK(jobs.Update(true,false,true));
  CHECK_FALSE(jobs.Update(true,false,true));
  CHECK_FALSE(jobs.AllowSky(false));
  CHECK_FALSE(jobs.AllowField(false,false));
  CHECK(jobs.AllowSky(true));
  CHECK(jobs.AllowField(true,false));
  CHECK(jobs.AllowField(false,true));
  CHECK_FALSE(jobs.AllowSky(false));

  // Reopening a paused level attempts the sky and GI once each. Neither
  // a miss nor further edits can schedule a second attempt.
  jobs.Update(true,true,true);
  CHECK(jobs.AllowSky(false));
  CHECK_FALSE(jobs.AllowField(false,false));
  jobs.BeginSky();
  CHECK_FALSE(jobs.AllowSky(false));
  CHECK(jobs.AllowField(false,false));
  jobs.FinishRestore();
  jobs.Update(true,false,true);
  CHECK_FALSE(jobs.AllowField(false,false));
  CHECK_FALSE(jobs.AllowSky(false));

  ProbeUpdates captures;
  captures.Begin();
  CHECK_FALSE(captures.Publish(false)); // diffuse loaded without matching cubes
  CHECK(captures.Pending());
  CHECK_FALSE(jobs.AllowField(false,captures.force));
  captures.RequestAll();
  CHECK(jobs.AllowField(false,captures.force));
  captures.Begin();
  CHECK(captures.Publish());
  CHECK_FALSE(jobs.AllowField(false,captures.force));
  jobs.Update(false,false,true);
  CHECK(jobs.AllowSky(false));
  CHECK(jobs.AllowField(false,false));
}
