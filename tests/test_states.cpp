// States of a body: arrows, signals, layers, marks, moves started by hand, mixing by one and by two values.
#include <doctest/doctest.h>

#include <engine/scene/AnimBoard.h>
#include <engine/scene/States.h>

#include <algorithm>

using namespace cave;

namespace {
// Hips, a chest and an arm. Every clip turns all bones, by its own angle.
Skeleton Body()
{
  Skeleton rig;
  const auto node=[&](const char* name,int parent) {
    Skeleton::Node n;
    n.name=name;
    n.parent=parent;
    rig.nodes.push_back(n);
    rig.joints.push_back({uint32_t(rig.nodes.size()-1)});
  };
  node("pelvis",-1);
  node("spine_01",0);
  node("upperarm_r",1);
  node("thigh_r",0);
  const auto clip=[&](const char* name,float seconds,float from,float to) {
    Skeleton::Clip c;
    c.name=name;
    c.duration=seconds;
    for (uint32_t i=0;i<4;++i) {
      Skeleton::Track t;
      t.node=i;
      t.path=Skeleton::Track::Translation;
      t.times={0,seconds};
      t.values={{from,0,0,0},{to,0,0,0}};
      c.tracks.push_back(t);
    }
    rig.clips.push_back(c);
  };
  clip("idle",2,0,0);
  clip("walk",1,1,1);
  clip("run",.5f,2,2);
  clip("wave",1,5,5);
  clip("breathe",1,3,4);
  clip("door",2,0,10);
  return rig;
}
BodyState State(const char* name,const char* clip,bool loop=true)
{
  BodyState s;
  s.name=name;
  if (*clip) s.moves.push_back({clip});
  s.loop=loop;
  return s;
}
struct Trial {
  Skeleton rig=Body();
  StateSet set;
  StateRun run;
  JointPose pose;
  std::vector<FiredMark> marks;
  std::vector<int> finished;

  void Step(float dt=.1f)
  {
    StateRun::Step s;
    s.dt=dt;
    run.Advance(rig,&set,pose,s);
    marks.insert(marks.end(),run.marks.begin(),run.marks.end());
    finished.insert(finished.end(),run.finished.begin(),run.finished.end());
  }
  void Steps(float seconds) { for (int i=0,n=int(seconds*10+.5f);i<n;++i) Step(); }
  std::string Now(int layer=0) const { return set.layers[layer].states[run.layers[layer].state].name; }
  // How far a bone is moved, without what is above it.
  float At(int node) const
  {
    std::vector<Skeleton::Bone> bones;
    rig.Sample(pose,0,bones);
    return bones[node].v[0].x;
  }
};
Trial Two()
{
  Trial t;
  BodyLayer body;
  body.states={State("a","idle"),State("b","walk",false),State("c","run")};
  t.set.layers.push_back(body);
  return t;
}
}

TEST_CASE("Arrows of states: any, all, one is enough, order, finished, time and signals")
{
  auto t=Two();
  t.set.values={{"tired","number",0,0,1},{"open","switch"},{"go","signal"}};
  auto& arrows=t.set.layers[0].arrows;
  SUBCASE("all conditions, or one") {
    arrows={{"a","b",{{"tired","above",.5f},{"open","yes"}}}};
    t.Step();
    CHECK(t.Now()=="a");
    t.run.Set("tired",1);
    t.Step();
    CHECK(t.Now()=="a");
    t.run.Set("open",1);
    t.Step();
    CHECK(t.Now()=="b");
    t.run.restart=true;
    t.run.Set("open",0);
    arrows[0].any=true;
    t.Step();
    t.Step();
    CHECK(t.Now()=="b");
  }
  SUBCASE("the upper arrow wins") {
    arrows={{"a","c",{{"open","yes"}}},{"a","b",{{"open","yes"}}}};
    t.run.Set("open",1);
    t.Step();
    CHECK(t.Now()=="c");
  }
  SUBCASE("a signal works from any state, once") {
    arrows={{"any","b",{{"go","sent"}}},{"b","a",{{"finished","atmost",0}}}};
    t.Step();
    t.run.Send("go");
    t.Step();
    CHECK(t.Now()=="b");
    t.Steps(.5f);
    CHECK(t.Now()=="b");
    t.Steps(.8f);
    CHECK(t.Now()=="a");
    t.Steps(1);
    CHECK(t.Now()=="a");
  }
  SUBCASE("time in the state") {
    arrows={{"a","c",{{"time","atleast",.45f}}}};
    t.Steps(.4f);
    CHECK(t.Now()=="a");
    t.Steps(.3f);
    CHECK(t.Now()=="c");
  }
}

TEST_CASE("A mark of a state arrives exactly once in each round")
{
  auto t=Two();
  t.set.layers[0].states[0]=State("a","walk");
  t.set.layers[0].states[0].marks={{"start",0},{"half",.5f},{"late",.95f}};
  for (int i=0;i<300;++i) t.Step(1.f/60); // five rounds of one second
  const auto count=[&](const char* name) {return std::count_if(t.marks.begin(),t.marks.end(),[&](auto& m){return m.name==name;});};
  CHECK(count("half")==5);
  CHECK(count("late")==5);
  CHECK(count("start")>=5);
  CHECK(count("start")<=6);
  // A long picture does not lose one.
  t.marks.clear();
  t.Step(1);
  CHECK(count("half")==1);
}

TEST_CASE("Layers move only their part of the body, by their weight or on top")
{
  auto t=Two();
  t.set.values={{"wave","signal"},{"breath","number",0,0,1}};
  t.set.layers[0].states[0]=State("a","walk");
  BodyLayer arm;
  arm.name="Arm";
  arm.mask="right arm";
  arm.states={State("nothing",""),State("wave","wave")};
  arm.arrows={{"any","wave",{{"wave","sent"}}}};
  t.set.layers.push_back(arm);
  SUBCASE("a part of the body") {
    t.Steps(.5f);
    CHECK(t.At(2)==doctest::Approx(1));
    t.run.Send("wave");
    t.Steps(1);
    CHECK(t.Now()=="a");
    CHECK(t.Now(1)=="wave");
    CHECK(t.At(2)==doctest::Approx(5));
    CHECK(t.At(3)==doctest::Approx(1));
    CHECK(t.At(0)==doctest::Approx(1));
  }
  SUBCASE("on top, by a value") {
    auto& top=t.set.layers[1];
    top.mask="whole body";
    top.add=true;
    top.weightBy="breath";
    top.states={State("breathe","breathe",false)};
    top.arrows.clear();
    t.run.Set("breath",1);
    t.Steps(3);
    CHECK(t.At(2)==doctest::Approx(2).epsilon(.02)); // 1 of the walk, 4-3 on top
    t.run.Set("breath",0);
    t.Steps(3);
    CHECK(t.At(2)==doctest::Approx(1).epsilon(.02));
  }
}

TEST_CASE("Moves started by hand end once, and a move can be held at a moment")
{
  auto t=Two();
  t.Step();
  const int ticket=t.run.Play("wave","right arm",.1f);
  t.Steps(.5f);
  CHECK(t.At(2)==doctest::Approx(5));
  CHECK(t.At(3)==doctest::Approx(0));
  CHECK(t.finished.empty());
  t.Steps(2);
  CHECK(t.finished==std::vector<int>{ticket});
  CHECK(t.At(2)==doctest::Approx(0));
  t.run.Hold("door","",.25f);
  t.Steps(.5f);
  CHECK(t.At(1)==doctest::Approx(2.5f));
  t.run.Hold("door","",1);
  t.Steps(.5f);
  CHECK(t.At(1)==doctest::Approx(10));
}

TEST_CASE("Moves mix between neighbours, and by two values in a triangle")
{
  const auto one=MixWeights({{0,0},{1.5f,0},{3,0}},false,.75f,0);
  CHECK(one[0]==doctest::Approx(.5f));
  CHECK(one[1]==doctest::Approx(.5f));
  CHECK(one[2]==0);
  CHECK(MixWeights({{0,0},{1.5f,0}},false,9,0)[1]==doctest::Approx(1));
  const std::vector<MixPoint> star{{0,0},{0,1},{0,-1},{-1,0},{1,0}};
  for (float x=-1.5f;x<=1.5f;x+=.25f) for (float y=-1.5f;y<=1.5f;y+=.25f) {
    float sum=0;
    for (float w:MixWeights(star,true,x,y)) {CHECK(w>=0);sum+=w;}
    CHECK(sum==doctest::Approx(1));
  }
  const auto corner=MixWeights(star,true,1,0);
  CHECK(corner[4]==doctest::Approx(1));
  const auto between=MixWeights(star,true,.5f,.5f);
  CHECK(between[1]==doctest::Approx(.5f));
  CHECK(between[4]==doctest::Approx(.5f));
}

TEST_CASE("Ready sets have no mistakes and come back from their file as they were")
{
  for (const auto& r:ReadySets()) {
    const auto set=MakeReady(r.file);
    INFO(r.file);
    for (const auto& p:Problems(set,nullptr)) {INFO(p);CHECK(false);}
    CHECK(set.layers.size()>=2);
    const auto file=SaveStates(set);
    CHECK(SaveStates(LoadStates(json::parse(file.dump())))==file);
  }
}
