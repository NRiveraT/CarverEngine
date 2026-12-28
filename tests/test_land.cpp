// The erosion solver, the text file behind a mountain, its stored land and the rock made from it.
#include <doctest/doctest.h>
#include <carver/LandStore.h>
#include <carver/LandWork.h>
#include <carver/Layout.h>
#include <carver/Mountain.h>
#include <carver/Sdf.h>
#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <engine/scene/Scene.h>
#include <land/LandFile.h>
#include <land/LandSolver.h>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

using namespace cave;
using namespace cave::carver;
namespace fs=std::filesystem;

namespace {

// The presets with fewer points, so that a test takes a second and not a quarter of a minute.
land::LandPlan Quick(const char* name,int points=256) {
  for (const auto& p : land::Presets()) if (p.name==std::string(name)) {
    auto plan=land::LandPlan::Read(p.text);
    plan.points=points;
    return plan;
  }
  FAIL("no preset ",name);
  return {};
}

fs::path Temporary(const char* name) {
  const auto folder=fs::temp_directory_path()/"carver-land-tests";
  fs::create_directories(folder);
  return folder/name;
}

const char* const small=R"(# a hill
size 64
points 256
edge 4   # narrow
rain .5

crest 20 30 9  40 30 12
)";

// Points where water would stand: no lower neighbour, away from the border and from the level ground that somebody asked for.
size_t Pits(const land::Land& a,const land::LandPlan& plan) {
  const float edge=std::max(1.5f,1.5f*a.step); // built ground reaches this far beyond its line
  const auto built=[&](glm::vec2 p) {
    for (const auto& l : plan.lines) {
      if (l.kind==land::Line::Flat && glm::distance(p,glm::vec2(l.points[0].x,l.points[0].y))<l.width+edge) return true;
      if (l.kind==land::Line::Road) for (size_t i=0;i+1<l.points.size();++i) {
        const glm::vec2 from{l.points[i].x,l.points[i].y}, way=glm::vec2(l.points[i+1].x,l.points[i+1].y)-from;
        if (glm::distance(p,from+way*glm::clamp(glm::dot(p-from,way)/glm::dot(way,way),0.f,1.f))<l.width/2+edge) return true;
      }
    }
    return false;
  };
  size_t pits=0;
  for (int y=1;y<a.points-1;++y) for (int x=1;x<a.points-1;++x) {
    if (built(glm::vec2(x,y)*a.step)) continue;
    const size_t i=size_t(y)*a.points+x;
    bool lower=false;
    for (int v=-1;v<2;++v) for (int u=-1;u<2;++u) lower|=a.height[i+v*a.points+u]<a.height[i];
    pits+=!lower && a.height[i]>0;
  }
  return pits;
}

} // namespace

TEST_CASE("A mountain interpolates both axes continuously and reaches the last stored height")
{
  land::LandFile f;
  f.points=17;
  f.step=1;
  f.low=5;
  f.unit=.5f;
  for (int z=0;z<f.points;++z) for (int x=0;x<f.points;++x)
    f.height.push_back(uint16_t(4*x+z));  // y = 5 + 2x + z/2
  for (auto* data : {&f.flow,&f.loose,&f.wear,&f.stream,&f.road}) data->resize(f.height.size(),0);
  const LandMap map(std::move(f),1);
  const float before=std::nextafter(8.f,0.f), after=std::nextafter(8.f,9.f);
  CHECK(map.Sample({8,8})==25.f);
  CHECK(std::abs(map.Sample({before,8})-map.Sample({after,8}))<1.e-5f);
  CHECK(std::abs(map.Sample({8,before})-map.Sample({8,after}))<1.e-5f);
  CHECK(map.Sample({7.5f,6.5f})==23.25f);
  CHECK(map.Sample({16,16})==45.f);
  CHECK(map.Sample({30,30})==45.f);
  CHECK(map.Sample({-1,-1})==5.f);
}

TEST_CASE("Every ready-made mountain obeys the rules of a real one")
{
  for (const auto& preset : land::Presets()) {
    INFO(std::string(preset.name));
    const auto plan=Quick(preset.name);
    const auto solved=land::Solve(plan);
    REQUIRE(solved);
    const auto& check=solved->check;
    INFO(check.Report());
    CHECK(check.cut>1000);
    CHECK(check.settled>0);
    CHECK(std::abs(check.cut-check.settled-check.left)<=.01*check.cut); // cut rock lies somewhere or left the land
    CHECK(check.missing<=.01);
    CHECK(check.steepScree<.01f);
    CHECK(check.pits==0);
    CHECK(check.uphill==0);
    CHECK(check.crestMean<.5f);
    CHECK(check.Problems().empty());
    CHECK(Pits(solved->land,plan)==0); // counted here once more, without the code of the solver
    for (const float h : solved->land.height) REQUIRE(std::isfinite(h));
  }
}

TEST_CASE("A drawn crest is met and a flat place stays flat")
{
  const auto plan=Quick("Small mountain",512);
  const auto solved=land::Solve(plan);
  REQUIRE(solved);
  const auto& a=solved->land;
  const auto height=[&](float x,float y) { return a.height[size_t(std::lround(y/a.step))*a.points+size_t(std::lround(x/a.step))]; };
  for (const auto& line : plan.lines) {
    if (line.kind==land::Line::Crest) for (const auto& p : line.points) CHECK(height(p.x,p.y)==doctest::Approx(p.z).epsilon(0).scale(1).epsilon(1.));
    if (line.kind==land::Line::Flat) {
      const auto& p=line.points[0];
      for (float r=0;r<line.width*.8f;r+=1) for (float turn=0;turn<6;turn+=1)
        CHECK(std::abs(height(p.x+r*std::cos(turn),p.y+r*std::sin(turn))-p.z)<.3f);
    }
  }
  // Level at the border, so that it joins the ground around it
  for (int i=0;i<a.points;++i) for (const size_t at : {size_t(i),size_t(i)*a.points,size_t(a.points-1)*a.points+i,size_t(i)*a.points+a.points-1})
    REQUIRE(std::abs(a.height[at])<.05f);
}

TEST_CASE("A mountain has the same bits with every number of threads and without AVX2")
{
  const auto plan=Quick("Small mountain");
  land::SolveOptions options;
  options.threads=1;
  const auto one=land::Solve(plan,options);
  options.threads=7;
  const auto seven=land::Solve(plan,options);
  options.plain=true;
  const auto plain=land::Solve(plan,options);
  REQUIRE(one); REQUIRE(seven); REQUIRE(plain);
  CHECK(one->land.Hash()==seven->land.Hash());
  CHECK(one->land.Hash()==plain->land.Hash());
  auto other=plan;
  other.seed+=1;
  CHECK(land::Solve(other)->land.Hash()!=one->land.Hash());
}

TEST_CASE("A mountain can be stopped, and shows its steps in order")
{
  auto plan=Quick("Small mountain",512);
  land::Progress progress;
  land::SolveOptions options;
  options.progress=&progress;
  std::vector<std::string> steps;
  options.show=[&](const char* step,const land::Land&) { steps.push_back(step); if (steps.size()==3) progress.cancel=true; };
  CHECK_FALSE(land::Solve(plan,options));
  REQUIRE(steps.size()==3);
  CHECK(steps[0]=="Lines");
  CHECK(steps[2]=="Rivers cut in");
}

TEST_CASE("The text file of a mountain keeps comments and says which line is wrong")
{
  auto plan=land::LandPlan::Read(small);
  CHECK(plan.size==64);
  CHECK(plan.edge==4);
  CHECK(plan.crumble==1); // not named, so the usual value
  REQUIRE(plan.lines.size()==1);
  CHECK(plan.Write(small)==small);
  plan.rain=.75f;
  plan.settle=2;
  const auto text=plan.Write(small);
  CHECK(text.find("# a hill")!=text.npos);
  CHECK(text.find("# narrow")!=text.npos);
  CHECK(text.find("rain 0.75")!=text.npos);
  CHECK(land::LandPlan::Read(text)==plan);
  CHECK(land::LandPlan::Read(plan.Write())==plan);
  for (const auto& p : land::Presets()) CHECK(land::LandPlan::Read(p.text).Write(p.text)==p.text);

  const auto wrong=[](const std::string& s) -> std::string { try { land::LandPlan::Read(s); return ""; } catch (const std::invalid_argument& e) { return e.what(); } };
  CHECK(wrong("crest 1 2 3\n").starts_with("Line 1: A crest needs at least two points"));
  CHECK(wrong(std::string(small)+"rian 1\n")=="Line 8: Carver does not know the word \"rian\".");
  CHECK(wrong(std::string(small)+"rain x\n")=="Line 8: \"x\" is not a number.");
  CHECK(wrong(std::string(small)+"rain 9\n").starts_with("Line 8: \"rain\" must lie between"));
  CHECK_FALSE(wrong("size 64\n").empty());

  // Spelling and comments do not make another mountain
  CHECK(land::Key(land::LandPlan::Read(small))==land::Key(land::LandPlan::Read("rain 0.50\nsize 64\npoints 256\nedge 4\ncrest 20 30 9 40 30 12")));
  CHECK(land::Key(land::LandPlan::Read(small))!=land::Key(plan));
}

TEST_CASE("A stored mountain reads back, and a broken file is refused with a sentence")
{
  const auto solved=land::Solve(land::LandPlan::Read(small));
  REQUIRE(solved);
  const land::LandFile file(solved->land,42);
  const auto path=Temporary("round trip.land").string();
  file.Write(path);
  const auto back=land::LandFile::Read(path);
  CHECK(back.key==42);
  CHECK(back.height==file.height);
  CHECK(back.stream==file.stream);
  CHECK(back.road==file.road);
  float worst=0;
  for (size_t i=0;i<back.height.size();++i) worst=std::max(worst,std::abs(back.Height(i)-solved->land.height[i]));
  CHECK(worst<.001f);
  fs::resize_file(path,fs::file_size(path)-100);
  CHECK_THROWS_AS(land::LandFile::Read(path),std::runtime_error);
  CHECK_THROWS_AS(land::LandFile::Read(path+" is not there"),std::runtime_error);
}

TEST_CASE("The rock of a mountain follows its heights, and its sides are bare rock")
{
  const auto plan=land::LandPlan::Read(small);
  const auto solved=land::Solve(plan);
  REQUIRE(solved);
  const land::Preset preset{"Hill","",small};
  Layout layout;
  Scene scene;
  auto hill=MakeMountain(preset,{10,3,-5});
  hill.id=layout.NewId();
  hill.terrain.relief.land="tests/hill of rock.land";
  DressLevel(scene,layout,preset);
  layout.shapes.push_back(hill);
  CHECK(layout.params.voxelSize==MountainVoxel(plan.size));
  CHECK(scene.materials.rock=="Mountain rock");
  const uint64_t key=LandStore::PlanKey(small);
  LandStore::Finish(layout.shapes[0].terrain.relief,std::make_shared<LandMap>(land::LandFile(solved->land,key),key));
  const CaveSdf sdf(layout);
  const auto& a=solved->land;
  for (int y=40;y<220;y+=30) for (int x=40;x<220;x+=30) {
    const glm::vec3 top{10-32+x*a.step,3+a.height[size_t(y)*a.points+x],-5-32+y*a.step};
    CAPTURE(x); CAPTURE(y);
    CHECK(sdf.Eval(top+glm::vec3(0,.35f,0))<0); // air
    CHECK(sdf.Eval(top-glm::vec3(0,.35f,0))>0); // rock
  }
}

TEST_CASE("Undo finds the earlier mountain again, and each mountain has files of its own")
{
  Layout layout;
  const land::Preset preset{"Hill","",small};
  for (int i=0;i<2;++i) { auto s=MakeMountain(preset,{100.f*i,0,0}); s.id=layout.NewId(); layout.shapes.push_back(s); }
  const auto scene=(ProjectRoot()/"levels"/"Two hills that nobody saves.scene.json").string();
  CHECK(LandStore::Name(layout,scene));
  auto& first=layout.shapes[0].terrain.relief;
  CHECK(first.land=="levels/Two hills that nobody saves.land");
  CHECK(layout.shapes[1].terrain.relief.land=="levels/Two hills that nobody saves.2.land");
  CHECK_FALSE(LandStore::Name(layout,scene)); // and they stay

  const auto make=[](const std::string& text) {
    const auto solved=land::Solve(land::LandPlan::Read(text));
    const auto key=LandStore::PlanKey(text);
    return std::make_shared<LandMap>(land::LandFile(solved->land,key),key);
  };
  const auto low=make(first.plan);
  LandStore::Finish(first,low);
  CHECK(LandStore::For(first)==low);
  CHECK_FALSE(LandStore::Finished(layout.shapes[1].terrain.relief)==nullptr); // the same plan is the same land
  auto changed=first;
  changed.plan+="rain 1.5\n";
  CHECK_FALSE(LandStore::Finished(changed));
  CHECK(LandStore::For(changed)==low); // stays as it was until the new one is there
  const auto deep=make(changed.plan);
  LandStore::Finish(changed,deep);
  CHECK(LandStore::For(changed)==deep);
  CHECK(LandStore::For(first)==low); // Undo
}

TEST_CASE("A mountain is made in the background, and a stopped one waits for its next change")
{
  Layout layout;
  auto s=MakeMountain({"Hill","",small},{});
  s.id=layout.NewId();
  s.terrain.relief.plan+="seed 77\n";
  s.terrain.relief.land="tests/in the background.land";
  layout.shapes.push_back(s);
  auto& r=layout.shapes[0].terrain.relief;
  LandWork work;
  const auto until=[&](const std::function<bool()>& there) {
    for (int i=0;i<4000;++i) { work.Update(layout,false); if (there()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    return false;
  };
  CHECK(work.Of(r).state==LandWork::Status::Waiting);
  work.Update(layout,true); // something is being dragged
  CHECK(work.Of(r).state==LandWork::Status::Waiting);
  work.Update(layout,false);
  CHECK(work.Of(r).state==LandWork::Status::Running);
  work.Cancel();
  CHECK(until([&] { return work.Of(r).state==LandWork::Status::Stopped; }));
  CHECK_FALSE(LandStore::Finished(r));
  work.Resume();
  CHECK(until([&] { return work.Of(r).state==LandWork::Status::Done; }));
  CHECK(LandStore::Finished(r));
  REQUIRE(work.Measured(r));
  CHECK(work.Measured(r)->Problems().empty());
  r.plan+="rian 2\n";
  work.Update(layout,false);
  CHECK(work.Of(r).state==LandWork::Status::Broken);
  CHECK(work.Of(r).text.find("rian")!=std::string::npos);
}

TEST_CASE("The three mountain levels hold the land of their text files")
{
  for (const std::string name : {"MountainSmall","MountainAlpine","MountainHills"}) {
    CAPTURE(name);
    const auto base=ProjectRoot()/"levels"/name;
    const auto text=ReadTextFile(base.string()+".land.txt");
    const auto layout=ReadTextFile(base.string()+".carver.json");
    REQUIRE(text); REQUIRE(layout);
    const auto l=json::parse(*layout).get<Layout>();
    REQUIRE(l.shapes.size()>=1);
    CHECK(l.shapes[0].terrain.relief.plan==*text);
    const auto file=land::LandFile::Read(base.string()+".land");
    CHECK(file.key==LandStore::PlanKey(*text));
    CHECK(l.params.voxelSize==MountainVoxel((file.points-1)*file.step));
  }
}
