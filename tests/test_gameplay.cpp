// Object actors, the logic board and the runtime actor world. CPU only: no
// app, renderer, physics or lighting code.
#include <doctest/doctest.h>

#include <engine/core/Files.h>
#include <engine/scene/Scene.h>
#include <game/ActorAsset.h>
#include <game/Gameplay.h>
#include <game/Fragments.h>
#include <live/History.h>
#include <live/ActorEdits.h>
#include <live/ActorCompare.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace cave;

#include <engine/physics/Physics.h>
#include <engine/scene/AnimBoard.h>

TEST_CASE("Actor handles preserve world distance and compose local rotations under scaled parents")
{
  MeshPart root;
  root.rotationDeg={0,35,0};
  root.scale={2,.5f,3};
  LightComponent child;
  child.parentId=root.componentId;
  child.rotationDeg={25,0,45};
  std::vector<Component> parts{root,child};
  auto world=actor_edits::Frame(parts,1,false);
  auto local=actor_edits::Frame(parts,1,true);
  auto parent=RotationMatrix(root.rotationDeg);
  auto lamp=RotationMatrix(child.rotationDeg);
  auto delta=RotationMatrix({15,0,0});
  CHECK(glm::length(world.parent*world.Offset(0,2)-glm::vec3(2,0,0))<.0001f);
  CHECK(glm::length(local.parent*local.Offset(0,2)-parent*lamp*glm::vec3(2,0,0))<.0001f);
  auto w=parent*RotationMatrix(world.Rotate(child.rotationDeg,0,15));
  auto l=parent*RotationMatrix(local.Rotate(child.rotationDeg,0,15));
  for (int i=0;i<3;++i) {
    CHECK(glm::length(w[i]-(delta*parent*lamp)[i])<.0001f);
    CHECK(glm::length(l[i]-(parent*lamp*delta)[i])<.0001f);
  }
}

TEST_CASE("Deleting a card reindexes surviving wires and round trips through undo and redo")
{
  Behavior graph;
  graph.nodes.resize(4);
  graph.wires={{0,1},{1,2},{2,3,1,5}};
  SnapshotHistory history;
  history.Reset(json(graph));
  actor_edits::DeleteNode(graph,1);
  REQUIRE(graph.wires.size()==1);
  CHECK(graph.wires.front().from==1);
  CHECK(graph.wires.front().to==2);
  CHECK(graph.wires.front().fields==5);
  REQUIRE(history.Commit(json(graph)));
  CHECK(history.Undo().get<Behavior>().nodes.size()==4);
  CHECK(history.Redo()==json(graph));
}

TEST_CASE("Promoted variable rename and reference defaults survive save and Play")
{
  auto actor=MakeObjectActor("Panel");
  BoardVariable position;
  position.name="Variable 1";
  position.type=Port::Vector;
  position.initial.pose.position={1,2,3};
  BoardVariable target;
  target.name="Target";
  target.type=Port::ComponentRef;
  target.owner="MeshPart";
  target.initialComponent=ComponentId(actor.components[0]);
  target.initialActor=2;
  target.initialAsset=actor.name;
  BoardVariable other;
  other.name="Other";
  other.type=Port::ActorRef;
  other.initialActor=2;
  other.initialAsset=actor.name;
  actor.logic.variables={position,target,other};
  for (auto op:{Operation::GetVariable,Operation::SetVariable}) {
    auto& graph=actor.logic.behaviors.emplace_back();
    auto& node=graph.nodes.emplace_back();
    node.op=op;
    node.type=position.type;
    node.componentId=position.id;
    if (op==Operation::SetVariable) {
      graph.nodes.emplace_back().op=Operation::EndPlay;
      graph.wires.push_back({1,0,2});
    }
  }
  CHECK_FALSE(RenameVariable(actor.logic,position.id,"Target"));
  CHECK_FALSE(RenameVariable(actor.logic,position.id," "));
  REQUIRE(RenameVariable(actor.logic,position.id,"Closed position"));
  auto saved=json(actor).get<ActorAsset>();
  for (const auto& graph:saved.logic.behaviors) {
    CHECK(graph.nodes[0].target=="Closed position");
    CHECK(CheckBehavior(graph,saved).empty());
  }
  ActorWorld w;
  w.Begin({{1,"First","Panel"},{2,"Second","Panel"}},{saved});
  const auto& vars=w.Actors()[0].variables;
  REQUIRE(vars.size()==3);
  CHECK(vars[0].pose.position==glm::vec3(1,2,3));
  CHECK(vars[1].valid);
  CHECK(vars[1].actorIndex==1);
  CHECK(vars[1].component==0);
  CHECK(vars[2].valid);
  CHECK(vars[2].actorIndex==1);
  w.Begin({{1,"First","Panel"}},{saved});
  CHECK_FALSE(w.Actors()[0].variables[1].valid);
  CHECK_FALSE(w.Actors()[0].variables[2].valid);
}

TEST_CASE("Variables cache values and component references across behaviors and reset on Play")
{
  auto a=MakeObjectActor("Memory");
  BoardVariable v;
  v.name="Home";
  v.type=Port::Vector;
  v.initial.pose.position={0,9,0};
  BoardVariable ref;
  ref.type=Port::ComponentRef;
  ref.owner="MeshPart";
  ref.name="Panel";
  a.logic.variables={v,ref};
  auto palette=NodePalette(a,true);
  auto variable=[&](Operation op,const BoardVariable& which) {
    for (const auto& n:palette) if (n.op==op && n.componentId==which.id) return n;
    FAIL("Missing variable");
    return BehaviorNode{};
  };
  auto& first=a.logic.behaviors.emplace_back();
  first.nodes.emplace_back().op=Operation::BeginPlay;
  first.nodes.emplace_back().op=Operation::Point;
  first.nodes[1].end.position={2,3,4};
  first.nodes.push_back(variable(Operation::SetVariable,v));
  auto& mesh=first.nodes.emplace_back();
  mesh.op=Operation::Reference;
  mesh.componentId=ComponentId(a.components[0]);
  mesh.binding="MeshPart";
  first.nodes.push_back(variable(Operation::SetVariable,ref));
  first.wires={{0,2,2},{1,2,0,5},{3,4,0},{2,4,2}};
  REQUIRE(CheckBehavior(first,a).empty());
  auto& second=a.logic.behaviors.emplace_back();
  second.nodes.emplace_back().op=Operation::Tick;
  second.nodes.push_back(variable(Operation::GetVariable,v));
  second.nodes.push_back(variable(Operation::GetVariable,ref));
  auto& setter=second.nodes.emplace_back();
  setter.op=Operation::WriteField;
  setter.binding="MeshPart.offset";
  CHECK(NodeTitle(setter)=="Set Component Position");
  BehaviorNode move;
  move.op=Operation::Function;
  move.binding="Set local position";
  CHECK(NodeTitle(move)=="Set Actor local position");
  second.wires={{0,3,2},{1,3,0},{2,3,1}};
  REQUIRE(CheckBehavior(second,a).empty());
  auto copy=json(a).get<ActorAsset>();
  ActorWorld w;
  auto start=[&]{ w.Begin({{1,"A","Memory"},{2,"B","Memory"}},{copy}); };
  start();
  REQUIRE(w.Actors()[0].variables.size()==2);
  CHECK(w.Actors()[0].variables[1].valid);
  w.RuntimeTargets()[1].variables[0].pose.position.x=7;
  w.Step(.01f,{});
  CHECK(std::get<MeshPart>(w.Actors()[0].asset.components[0]).offset==glm::vec3(2,9,4));
  CHECK(std::get<MeshPart>(w.Actors()[1].asset.components[0]).offset==glm::vec3(7,9,4));
  start();
  CHECK(w.Actors()[1].variables[0].pose.position.x==2);
  copy.logic.variables.clear();
  CHECK_FALSE(CheckBehavior(copy.logic.behaviors[1],copy).empty());
}

TEST_CASE("Cache an overlapping actor and read its position on a later tick")
{
  auto a=MakeObjectActor("Sensor");
  std::get<MeshPart>(a.components[0]).triggerBox=true;
  BoardVariable v;
  v.name="Last";
  v.type=Port::ActorRef;
  a.logic.variables.push_back(v);
  auto& g=a.logic.behaviors.emplace_back();
  auto& event=g.nodes.emplace_back();
  event.op=Operation::OverlapBegin;
  event.componentId=ComponentId(a.components[0]);
  BehaviorNode n;
  n.componentId=v.id;
  n.type=v.type;
  n.op=Operation::SetVariable;
  g.nodes.push_back(n);
  n.op=Operation::GetVariable;
  g.nodes.push_back(n);
  g.nodes.emplace_back().op=Operation::ActorPosition;
  g.nodes.emplace_back().op=Operation::Tick;
  g.nodes.emplace_back().op=Operation::Output;
  g.nodes.back().type=Port::Vector;
  g.nodes.back().target="Last position";
  g.wires={{0,1,0},{0,1,2},{2,3,0},{4,5,2},{3,5,0}};
  REQUIRE(CheckBehavior(g,a).empty());
  auto box=MakeObjectActor("Box");
  std::get<MeshPart>(box.components[0]).overlapBox=true;
  ActorWorld w;
  w.Begin({{1,"A","Sensor"},{2,"B","Box"}},{a,box});
  CHECK_FALSE(w.Actors()[0].variables[0].valid);
  w.Step(.01f,{});
  w.RuntimeTargets()[1].base.position.x=5;
  w.Step(.01f,{});
  CHECK(w.Actors()[0].behaviors[0].values[5].pose.position.x==5);
}

TEST_CASE("Plate emits one overlap per actor and filters first/last by class")
{
  auto plate=MakeObjectActor("Plate");
  auto& trigger=std::get<MeshPart>(plate.components.front());
  trigger.triggerBox=true;
  trigger.scale={3,.3f,2};
  trigger.collisionBox=true; // The plate must never trigger itself.
  auto crate=MakeObjectActor("Crate");
  std::get<MeshPart>(crate.components.front()).collisionBox=true;
  MeshPart extra;
  extra.overlapBox=true;
  crate.components.push_back(extra);
  auto door=MakeObjectActor("Door");
  auto& g=door.logic.behaviors.emplace_back();
  for (auto op:{Operation::OverlapBegin,Operation::OverlapEnd}) {
    auto& n=g.nodes.emplace_back();
    n.op=op;
    n.instanceId=2;
    n.targetAsset="Plate";
    n.componentId=trigger.componentId;
  }
  for (int i=0;i<2;++i) {
    auto& filter=g.nodes.emplace_back();
    filter.op=Operation::FilterActor;
    filter.binding="Class";
    filter.targetAsset="Crate";
    filter.occupancyEdge=true;
    g.wires.push_back({i,i+2,0});
    g.wires.push_back({i,i+2,2});
  }
  auto& tween=g.nodes.emplace_back();
  tween.op=Operation::Tween;
  tween.value=.1f;
  g.wires.push_back({2,4,0});
  g.wires.push_back({3,4,1});
  for (int i=0;i<4;++i) {
    auto& m=g.nodes.emplace_back();
    m.op=Operation::Print;
    m.target=std::to_string(i);
    g.wires.push_back({i,5+i,2});
  }
  g.nodes.emplace_back().op=Operation::ActorPosition;
  g.wires.push_back({0,9,0});
  g.nodes.emplace_back().op=Operation::Output;
  g.nodes.back().type=Port::Vector;
  g.nodes.back().target="Contact";
  g.wires.push_back({9,10,0});
  g.wires.push_back({0,10,2});
  REQUIRE(CheckBehavior(g,door).empty());
  ActorWorld world;
  auto begin=[&] {
    world.Begin({{1,"D","Door"},{2,"Switch","Plate"},{3,"A","Crate"},{4,"B","Crate"}},
                {json(door).get<ActorAsset>(),plate,crate});
  };
  begin();
  auto step=[&](float x,float y,bool player) {
    world.RuntimeTargets()[2].base.position={x,.5f,0};
    world.RuntimeTargets()[3].base.position={y,.5f,0};
    LogicContext c;
    c.hasPlayer=player;
    world.Step(.1f,c);
    return world.Actors()[0].behaviors[0].values[4].number;
  };
  auto count=[&](int i) { return std::count(world.Log().begin(),world.Log().end(),"D: "+std::to_string(i)); };
  CHECK(step(6,7,true)==0);
  CHECK(count(0)==1);
  CHECK(step(-1,7,true)==1);
  CHECK(world.Actors()[0].behaviors[0].values[10].pose.position.x==-1);
  CHECK(step(-1,1,true)==1);
  CHECK(step(6,1,false)==1);
  CHECK(step(-1,7,false)==1); // simultaneous replacement
  CHECK(count(0)==4);
  CHECK(count(1)==3);
  CHECK(count(2)==1);
  CHECK(count(3)==0);
  CHECK(step(6,7,false)==0);
  CHECK(count(3)==1);
  for (int j:{2,3}) {
    g.nodes[j].binding="Instance";
    g.nodes[j].instanceId=4;
  }
  begin();
  CHECK(step(0,7,true)==0);
  CHECK(step(0,1,true)==1);
  CHECK(step(0,7,true)==0);
}

TEST_CASE("External trigger drives a reversible hinged door with live Jolt collision")
{
  auto sensor=MakeObjectActor("Plate");
  auto& volume=std::get<MeshPart>(sensor.components[0]);
  volume.triggerBox=true;
  volume.visible=false;
  volume.offset={0,1,0};
  volume.scale={4,2,.4f};
  auto door=MakeObjectActor("Door");
  auto& panel=std::get<MeshPart>(door.components[0]);
  panel.collisionBox=true;
  panel.scale={2,2,.1f};
  panel.offset={1,1,0};
  auto& g=door.logic.behaviors.emplace_back();
  for (auto op:{Operation::OverlapBegin,Operation::OverlapEnd}) {
    auto& event=g.nodes.emplace_back();
    event.op=op;
    event.instanceId=7;
    event.componentId=volume.componentId;
    event.targetAsset=sensor.name;
  }
  g.nodes.emplace_back().op=Operation::Tween;
  g.nodes[2].value=.4f;
  g.nodes.emplace_back().op=Operation::Interpolate;
  g.nodes[3].end.rotationDeg.y=90;
  g.nodes.emplace_back().op=Operation::ApplyPose;
  g.wires={{0,2,0},{1,2,1},{2,3,0},{3,4,0},{2,4,2}};
  for (int signal:{1,3,6}) {
    auto& message=g.nodes.emplace_back();
    message.op=Operation::Print;
    message.target=tweenSignals[signal];
    g.wires.push_back({2,int(g.nodes.size())-1,2,511,signal});
  }
  REQUIRE(CheckBehavior(g,door).empty());
  ActorWorld world;
  ActorInstance placed{7,"Switch","Plate"};
  placed.transform.position={5,0,0};
  placed.transform.rotationDeg.y=90;
  ActorInstance hinge{8,"Hinge","Door"};
  LogicContext c;
  c.hasPlayer=true;
  auto start=[&] {
    auto copy=json(door).get<ActorAsset>();
    world.Begin({hinge,placed},{copy,sensor});
  };
  start();
  Physics physics;
  REQUIRE(physics.Init());
  std::vector<MovingBox> boxes;
  auto step=[&] {
    world.Step(.1f,c);
    world.CollectBoxes(boxes);
    REQUIRE(boxes.size()==1);
    physics.SyncBoxes(boxes);
    return world.Actors()[0].Pose().rotationDeg.y;
  };
  auto blocked=[&] {
    RayHit hit;
    return physics.Raycast({1,1,2},{0,0,-1},4,hit);
  };
  // Cross the doorway with the real CharacterVirtual capsule. The floor
  // remains static while SyncBoxes moves the door independently.
  StaticMesh floor;
  floor.positions={{-5,0,-5},{-5,0,5},{5,0,5},{5,0,-5}};
  floor.indices={0,1,2,0,2,3};
  physics.SetStaticMeshes({floor});
  auto walk=[&] {
    PlayerDims dims;
    physics.CreateCharacter(dims,{1,.01f,1});
    for (int i=0;i<45;++i) physics.UpdateCharacter(1.f/60,{0,0,-3},false,dims);
    return physics.CharacterFeet().z;
  };
  c.playerPosition={6,0,0};
  CHECK(step()==0);
  CHECK(walk()>.3f);
  CHECK(blocked());
  c.playerPosition={5,0,1.8f};
  CHECK(step()==doctest::Approx(22.5f));
  CHECK(step()==doctest::Approx(45));
  c.playerPosition.x=6;
  CHECK(step()==doctest::Approx(22.5f));
  CHECK(step()==doctest::Approx(0));
  REQUIRE(world.Log().size()==3);
  CHECK(world.Log()[1]=="Hinge: Reversed");
  CHECK(world.Log()[2]=="Hinge: Finished");
  c.playerPosition.x=5;
  for (int i=0;i<5;++i) step();
  CHECK_FALSE(blocked());
  CHECK(walk()<-.5f);
  RayHit hit;
  CHECK(physics.Raycast({2,1,boxes[0].world[3].z},{-1,0,0},4,hit));
  c.playerPosition.x=6;
  for (int i=0;i<4;++i) step();
  CHECK(blocked());
  physics.SyncBoxes({});
  CHECK_FALSE(blocked());
  g.nodes[0].op=Operation::Interact;
  g.nodes[1].op=Operation::InteractEnd;
  start();
  c.interactPressed=true;
  CHECK(step()==0);
  c.interactPressed=false;
  c.playerPosition.x=5;
  CHECK(step()==0);
  c.interactPressed=true;
  CHECK(step()==doctest::Approx(22.5f));
  c.interactPressed=false;
  CHECK(step()==doctest::Approx(45));
  c.interactReleased=true;
  CHECK(step()==doctest::Approx(22.5f));
  c.interactReleased=false;
  CHECK(step()==doctest::Approx(0));
  placed.enabled=false;
  start();
  c.interactPressed=true;
  CHECK(step()==0);
}

TEST_CASE("Tween pauses and resumes in place, then stops and resets")
{
  auto a=MakeObjectActor("Controls");
  auto& box=std::get<MeshPart>(a.components.front());
  box.triggerBox=true;
  box.offset.y=1;
  auto& graph=a.logic.behaviors.emplace_back();
  graph.nodes.emplace_back().op=Operation::Tween;
  for (auto op:{Operation::BeginPlay,Operation::OverlapBegin,Operation::OverlapEnd,Operation::Interact}) {
    auto& n=graph.nodes.emplace_back();
    n.op=op;
    n.componentId=box.componentId;
  }
  graph.wires={{1,0,0},{2,0,3},{3,0,5},{4,0,6}};
  for (int signal:{4,5}) {
    auto& n=graph.nodes.emplace_back();
    n.op=Operation::Print;
    n.target=tweenSignals[signal];
    graph.wires.push_back({0,int(graph.nodes.size())-1,2,511,signal});
  }
  REQUIRE(CheckBehavior(graph,a).empty());
  ActorWorld w;
  w.Begin({{1,"Motor","Controls"}},{a});
  LogicContext c;
  c.hasPlayer=true;
  auto advance=[&](float x) {
    c.playerPosition.x=x;
    w.Step(.1f,c);
    return w.Actors()[0].behaviors[0].values[0].number;
  };
  CHECK(advance(2)==doctest::Approx(.1f));
  CHECK(advance(0)==doctest::Approx(.1f));
  CHECK(advance(0)==doctest::Approx(.1f));
  CHECK(advance(2)==doctest::Approx(.2f));
  CHECK(advance(0)==doctest::Approx(.2f));
  c.interactPressed=true;
  CHECK(advance(0)==0);
  CHECK(advance(2)==0);
  REQUIRE(w.Log().size()==3);
  CHECK(w.Log()[0]=="Motor: Paused");
  CHECK(w.Log()[2]=="Motor: Stopped");
}

TEST_CASE("Tween begins without Tick and emits loop and finish once in order")
{
  auto actor=MakeObjectActor("Blink");
  auto& g=actor.logic.behaviors.emplace_back();
  g.nodes.emplace_back().op=Operation::BeginPlay;
  auto& t=g.nodes.emplace_back();
  t.op=Operation::Tween;
  t.value=.05f;
  t.repeats=1;
  t.pingPong=true;
  g.wires.push_back({0,1,0});
  for (int k:{1,2,3}) {
    auto& n=g.nodes.emplace_back();
    n.op=Operation::Print;
    n.target=tweenSignals[k];
    g.wires.push_back({1,int(g.nodes.size())-1,2,511,k});
  }
  ActorWorld world;
  world.Begin({{1,"Test","Blink"}},{actor});
  world.Step(.1f,{});
  world.Step(.1f,{});
  REQUIRE(world.Log().size()==3);
  CHECK(world.Log()[0]=="Test: Started");
  CHECK(world.Log()[1]=="Test: Loop");
  CHECK(world.Log()[2]=="Test: Finished");
  CHECK(world.Actors()[0].behaviors[0].values[1].number==0);
  g.wires.back().signal=99;
  CHECK_FALSE(CheckBehavior(g,actor).empty());
}

namespace {

ActorInstance Place(const ActorAsset& asset, glm::vec3 position, uint32_t id = 1)
{
  ActorInstance placed;
  placed.id = id;
  placed.name = "Placed " + std::to_string(id);
  placed.asset = asset.name;
  placed.transform.position = position;
  return placed;
}

// A box with a linear 2 m / 1 s mover along +X and no rules.
ActorAsset Slider()
{
  ActorAsset a = MakeObjectActor("Slider");
  Mover mover;
  mover.travel = {2, 0, 0};
  mover.seconds = 1.0f;
  mover.smooth = false;
  a.components.push_back(mover);
  return a;
}

LogicRule Rule(LogicEventType event, LogicActionType action)
{
  LogicRule rule;
  rule.event.type = event;
  LogicActionNode node;
  node.type = action;
  rule.actions.push_back(node);
  return rule;
}

void Run(ActorWorld& world, float seconds, const LogicContext& context = {})
{
  const int steps = static_cast<int>(seconds * 60.0f + 0.5f);
  for (int i = 0; i < steps; ++i) world.Step(1.0f / 60.0f, context);
}

}  // namespace

TEST_CASE("Gameplay: an object actor saves its parts and logic parameters and loads them back")
{
  ActorAsset a = MakeMovingTestActor();
  CHECK(a.kind == ActorKind::Object);
  REQUIRE(Find<MeshPart>(a));
  REQUIRE(Find<Mover>(a));
  Find<Mover>(a)->travel = {0, 2.5f, 0};
  LogicRule timer = Rule(LogicEventType::Timer, LogicActionType::Translate);
  timer.name = "Hop";
  timer.event.seconds = 0.75f;
  timer.event.repeat = false;
  timer.actions[0].vector = {0, 1, 0};
  LogicActionNode log;
  log.type = LogicActionType::Log;
  log.text = "hopped";
  timer.actions.push_back(log);
  a.logic.rules.push_back(timer);

  const json j = a;
  CHECK(j["kind"] == "Object");
  CHECK(j["logic"]["rules"][1]["event"]["type"] == "Timer");
  const ActorAsset b = j.get<ActorAsset>();
  CHECK(json(b) == j);
  REQUIRE(b.logic.rules.size() == 2);
  CHECK(b.logic.rules[1].event.seconds == doctest::Approx(0.75f));
  CHECK_FALSE(b.logic.rules[1].event.repeat);
  CHECK(b.logic.rules[1].actions[1].text == "hopped");
  CHECK(Find<Mover>(b)->travel.y == doctest::Approx(2.5f));
}

TEST_CASE("Gameplay: a player file from before object actors still loads as a player with an empty board")
{
  json j = MakeDefaultPlayer();
  j.erase("kind");
  j.erase("logic");
  const ActorAsset a = j.get<ActorAsset>();
  CHECK(a.kind == ActorKind::Player);
  CHECK(a.logic.rules.empty());
  CHECK(Find<CharacterMovement>(a));
}

TEST_CASE("Older canvas assets migrate mask data into separate wires")
{
  auto a = MakeObjectActor("Old");
  auto& graph = a.logic.behaviors.emplace_back();
  graph.nodes.resize(2);
  graph.nodes[0].op = Operation::Number;
  graph.nodes[1].op = Operation::Smooth;
  json saved = a;
  auto& old = saved["logic"]["behaviors"][0];
  old.erase("wires");
  old.erase("implicitTick");
  old["nodes"][1]["source"] = 0;
  old["nodes"][1]["fields"] = 0;
  auto restored = saved.get<ActorAsset>();
  const auto& converted = restored.logic.behaviors[0];
  CHECK(converted.implicitTick);
  REQUIRE(converted.wires.size() == 1);
  CHECK(converted.wires[0].fields == 0);
  CHECK(converted.wires[0].from == 0);
  CHECK(converted.wires[0].to == 1);
}

TEST_CASE("Four lights share reflected operations while persistent bindings survive undo and reordering")
{
  auto a = MakeLightRig();
  auto& rig = a.logic.behaviors.front();
  auto countSetters = [](const auto& cards) {
    return std::count_if(cards.begin(),cards.end(),[](const auto& n) {
      return n.op == Operation::WriteField && n.binding == "PlayerLight.intensity";
    });
  };
  CHECK(countSetters(NodePalette(a,true)) == 1);
  CHECK(countSetters(NodePalette(MakeObjectActor("Empty"),true)) == 0);
  CHECK(countSetters(NodePalette(MakeObjectActor("Empty"),false)) == 1);
  CHECK(countSetters(NodePalette(a,true,Port::ComponentRef,"MeshPart")) == 0);
  CHECK(countSetters(NodePalette(a,true,Port::ComponentRef,"PlayerLight")) == 1);
  CHECK(countSetters(NodePalette(a,true,Port::Switch)) == 0);
  auto ids = std::vector<uint64_t>{};
  for (int i=1;i<=4;++i) ids.push_back(ComponentId(a.components[i]));
  auto check = [&](const ActorAsset& asset) {
    REQUIRE(CheckBehavior(asset.logic.behaviors[0],asset).empty());
    ActorWorld world;
    world.Begin({Place(asset,{})},{asset});
    REQUIRE(world.Actors().size() == 1);
    int found = 0;
    for (const auto& c : world.Actors()[0].asset.components) {
      auto id = std::find(ids.begin(),ids.end(),ComponentId(c));
      if (id == ids.end()) continue;
      ++found;
      CHECK(std::get<LightComponent>(c).intensity == float(1+int(id-ids.begin()))*50);
    }
    CHECK(found == 4);
  };
  check(a);
  SnapshotHistory history;
  history.Reset(json(a));
  auto& lamp = std::get<LightComponent>(a.components[2]);
  lamp.name = "Front left"; // intentionally duplicate a sibling name
  std::swap(a.components[2],a.components[4]);
  REQUIRE(history.Commit(json(a)));
  check(json(a).get<ActorAsset>());
  const auto wires = json(rig.wires);
  a.components.pop_back();
  auto replacement = LightComponent{};
  replacement.name = "Front left";
  a.components.emplace_back(replacement);
  REQUIRE(history.Commit(json(a)));
  CHECK_FALSE(CheckBehavior(rig,a).empty());
  CHECK(json(rig.wires) == wires);
  check(history.Undo().get<ActorAsset>());
  auto removed = history.Redo().get<ActorAsset>();
  CHECK_FALSE(CheckBehavior(removed.logic.behaviors[0],removed).empty());
  check(history.Undo().get<ActorAsset>());
  check(history.Undo().get<ActorAsset>());
}

TEST_CASE("Typed component references route reflected getters to masked setters")
{
  auto a = MakeLightRig();
  auto& g = a.logic.behaviors.front();
  g.wires.clear();
  g.nodes.clear();
  g.nodes.resize(4);
  auto& n = g.nodes;
  n[0].op = Operation::BeginPlay;
  n[1].op = Operation::Reference;
  n[1].binding = "PlayerLight";
  n[1].componentId = ComponentId(a.components[1]);
  n[2].op = Operation::ReadField;
  n[2].binding = "PlayerLight.offset";
  n[3].op = Operation::WriteField;
  n[3].componentId = ComponentId(a.components[4]);
  n[3].binding = "PlayerLight.offset";
  g.wires = {{0,3,2},{1,2,1},{2,3,0,1}};
  REQUIRE(CheckBehavior(g,a).empty());
  ActorWorld w;
  w.Begin({Place(a,{})},{a});
  const auto& light = std::get<LightComponent>(w.Actors().front().asset.components[4]);
  CHECK(light.offset == glm::vec3(-1,.4f,1));
  n[1].componentId = ComponentId(a.components[0]);
  n[1].binding = "MeshPart";
  CHECK_FALSE(CheckBehavior(g,a).empty());
}

TEST_CASE("Nested mesh and light attachments follow their parent and survive reload")
{
  auto a=MakeObjectActor("Carrier");
  auto& root=std::get<MeshPart>(a.components.front());
  root.offset={2,0,0}; root.rotationDeg={0,90,0}; root.scale={1,1,1};
  MeshPart child;
  child.offset={0,0,-1};
  child.model="Fixture";
  a.components.emplace_back(child);
  LightComponent lamp;
  lamp.offset={0,1,0};
  a.components.emplace_back(lamp);
  REQUIRE(SetParent(a.components,1,0));
  REQUIRE(SetParent(a.components,2,1));
  CHECK_FALSE(SetParent(a.components,0,2));
  REQUIRE(ParentId(a.components[1])==ComponentId(a.components[0]));
  auto saved=json(a);
  INFO(saved.dump());
  auto b=saved.get<ActorAsset>();
  REQUIRE(ParentId(b.components[1])==ComponentId(b.components[0]));
  REQUIRE(ParentId(b.components[2])==ComponentId(b.components[1]));
  std::vector<ActorDraw> draws;
  AppendActorDraws(b,glm::mat4(1),1,draws);
  REQUIRE(draws.size()==2);
  CHECK(draws[1].modelAsset=="Fixture");
  ActorInstance placed{1,"Parent",b.name};
  placed.mobility=Mobility::Static;
  auto fixed=b;
  std::vector<ActorDraw> baked;
  AppendBakeDraws({placed},{fixed},baked);
  REQUIRE(baked.size()==2);
  CHECK(baked[1].model==draws[1].model);
  std::get<MeshPart>(fixed.components[0]).mobility=Mobility::Movable;
  AppendBakeDraws({placed},{fixed},baked);
  CHECK(baked.empty());
  std::get<MeshPart>(fixed.components[0]).mobility=Mobility::Stationary;
  std::get<MeshPart>(fixed.components[0]).castShadows=false;
  AppendBakeDraws({placed},{fixed},baked);
  REQUIRE(baked.size()==2);
  CHECK_FALSE(baked[0].castShadows);
  CHECK(baked[0].affectsGI);
  std::get<MeshPart>(fixed.components[0]).affectsGI=false;
  std::get<MeshPart>(fixed.components[0]).visibleInReflectionProbes=false;
  fixed=json(fixed).get<ActorAsset>();
  AppendBakeDraws({placed},{fixed},baked);
  REQUIRE(baked.size()==1);
  CHECK(baked[0].mobility==Mobility::Stationary);
  placed.castShadows=false;
  placed.affectsGI=false;
  AppendBakeDraws({placed},{fixed},baked);
  REQUIRE(baked.size()==1);
  CHECK_FALSE(baked[0].affectsGI);
  CHECK(baked[0].visibleInReflectionProbes);
  placed.visibleInReflectionProbes=false;
  AppendBakeDraws({json(placed).get<ActorInstance>()},{fixed},baked);
  CHECK(baked.empty());
  CHECK(glm::length(glm::vec3(draws[1].model[3])-glm::vec3(1,0,0))<.001f);
  CHECK(glm::length(NestedLight(b.components,2,{}).position-glm::vec3(1,1,0))<.001f);
  CHECK(SetParent(b.components,1,-1));
  CHECK(ParentId(b.components[1])==0);
}

TEST_CASE("Explicit and unique-name references target an external instance and never alias self")
{
  auto source=MakeObjectActor("Controller");
  auto dest=MakeObjectActor("Fixture");
  auto& g=source.logic.behaviors.emplace_back();
  g.nodes.resize(3);
  auto& ref=g.nodes[1];
  ref.op=Operation::Reference;
  ref.binding=ComponentType(dest.components.front());
  ref.componentId=ComponentId(dest.components.front());
  ref.targetAsset=dest.name;
  ref.instanceId=3;
  g.nodes[0].op=Operation::BeginPlay;
  auto& write=g.nodes[2];
  write.op=Operation::WriteField;
  write.binding=ref.binding+".rotationDeg";
  write.first.pose.position={0,42,0};
  g.wires={{0,2,2},{1,2,1}};
  REQUIRE(CheckBehavior(g,source).empty());
  ActorWorld world;
  std::vector<ActorInstance> placed={Place(source,{},1),Place(dest,{},2),Place(dest,{},3)};
  auto check=[&](float expected) {
    world.Begin(placed,{source,dest});
    REQUIRE(world.Actors().size()==3);
    for (int i=0;i<3;++i)
      CHECK(std::get<MeshPart>(world.Actors()[i].asset.components.front()).rotationDeg.y==(i==2 ? expected : 0.f));
  };
  check(42);
  ref.instanceId=0; ref.findName=placed[2].name;
  check(42);
  placed[1].name=placed[2].name;
  check(0);
  ref.findName="Absent";
  check(0);
}

TEST_CASE("Split vector and transform sockets combine float links and saved channels")
{
  auto a = MakeObjectActor("Split");
  auto& g = a.logic.behaviors.emplace_back();
  auto& n = g.nodes;
  n.resize(5);
  n[0].op = Operation::BeginPlay;
  n[1].op = Operation::Number; n[1].value = 6;
  n[2].op = Operation::Function; n[2].binding = "Set world transform";
  n[2].splitInputs = 1;
  n[2].first.pose.position = {2,3,4};
  n[2].first.pose.scale = {1,2,3};
  n[3].op = Operation::Function; n[3].binding = "Set world position";
  n[3].splitInputs = 1;
  n[3].first.pose.position = {1,8,9};
  n[4].op = Operation::Function; n[4].binding = "Multiply";
  n[4].second.number = 2;
  g.wires = {{0,2,2},{2,3,2},{1,4},{4,3,BehaviorNode::child(0,0)},
             {1,2,BehaviorNode::child(0,4)},{1,2,BehaviorNode::child(0,8)}};
  auto saved = json(a).get<ActorAsset>();
  REQUIRE(CheckBehavior(saved.logic.behaviors.front(),saved).empty());
  ActorWorld world;
  world.Begin({Place(saved,{0,0,0})},{saved});
  auto pose = world.Actors().front().Pose();
  CHECK(pose.position == glm::vec3(12,8,9));
  CHECK(pose.rotationDeg.y == doctest::Approx(6));
  CHECK(pose.scale == glm::vec3(1,2,6));
  g.wires[3].fields = 0;
  world.Begin({Place(a,{0,0,0})},{a});
  CHECK(world.Actors().front().Pose().position == glm::vec3(2,8,9));
  g.wires[3].pin = BehaviorNode::child(0,3);
  CHECK_FALSE(CheckBehavior(g,a).empty());
  g.wires[3].pin = BehaviorNode::child(0,0);
  n[3].splitInputs = 0;
  CHECK_FALSE(CheckBehavior(g,a).empty());
}

TEST_CASE("Saved pin defaults survive wire overrides, removal and actor reload")
{
  auto a = MakeObjectActor("Defaults");
  auto& g = a.logic.behaviors.emplace_back();
  auto& n = g.nodes;
  n.resize(6);
  n[0].op = Operation::BeginPlay;
  n[1].op = Operation::Number; n[1].value = 4;
  for (int i=2; i<=5; ++i) n[i].op = Operation::Function;
  n[2].binding = "Multiply"; n[2].second.number = 2;
  n[3].binding = "Make vector"; n[3].third.number = 7;
  n[4].binding = "Make transform";
  n[4].second.pose.position = {0,45,0};
  n[4].third.pose.position = {2,3,4};
  n[5].binding = "Set world transform";
  g.wires = {{1,2},{2,3},{3,4},{4,5}};
  CHECK_FALSE(CheckBehavior(g,a).empty());
  g.wires.push_back({0,5,2});
  auto check = [&](float x) {
    ActorAsset saved = json(a).get<ActorAsset>();
    REQUIRE(CheckBehavior(saved.logic.behaviors.front(),saved).empty());
    ActorWorld world;
    world.Begin({Place(saved,{0,0,0})},{saved});
    const auto pose = world.Actors().front().Pose();
    CHECK(pose.position == glm::vec3(x,0,7));
    CHECK(pose.rotationDeg.y == doctest::Approx(45));
    CHECK(pose.scale == glm::vec3(2,3,4));
  };
  check(8);
  g.wires.push_back({1,2,1});
  check(16);
  g.wires.pop_back();
  check(8);
}

TEST_CASE("Scalar math feeds Make vector with any subset of axes connected")
{
  for (auto [name, expected] : {std::pair{"Add",10.f}, {"Subtract",6.f}, {"Multiply",16.f}, {"Divide",4.f}}) {
    for (int mask=0; mask<8; ++mask) {
      CAPTURE(name); CAPTURE(mask);
      auto a = MakeObjectActor("Math");
      auto& g = a.logic.behaviors.emplace_back();
      auto& n = g.nodes;
      n.resize(6);
      n[0].op = Operation::BeginPlay;
      n[1].op = Operation::Number; n[1].value = 8;
      n[2].op = Operation::Number; n[2].value = 2;
      n[3].op = n[4].op = n[5].op = Operation::Function;
      n[3].binding = name;
      n[4].binding = "Make vector";
      n[5].binding = "Set world position";
      g.wires = {{1,3},{3,4,0},{4,5},{0,5,2}};
      REQUIRE(CheckBehavior(g,a).empty());
      g.wires.erase(g.wires.begin()+1);
      g.wires.push_back({2,3,1});
      if (mask & 1) g.wires.push_back({3,4});
      if (mask & 2) g.wires.push_back({3,4,1});
      if (mask & 4) g.wires.push_back({3,4,3});
      REQUIRE(CheckBehavior(g,a).empty());
      ActorWorld world;
      world.Begin({Place(a,{1,1,1})},{a});
      const auto pos = world.Actors().front().Pose().position;
      for (int axis=0; axis<3; ++axis)
        CHECK(pos[axis] == doctest::Approx((mask & (1<<axis)) ? expected : 0.f));
    }
  }
}

TEST_CASE("Transform assembly, projection, world positioning and object orbit execute on the board")
{
  auto a = MakeObjectActor("Orbit");
  auto& g = a.logic.behaviors.emplace_back();
  auto& n = g.nodes;
  n.resize(11);
  n[0].op = Operation::BeginPlay;
  n[1].op = Operation::Point; n[1].end.position = {5,7,0};
  n[2].op = Operation::Point; n[2].end.position = {0,2,0};
  n[3].op = Operation::Point; n[3].end.position = {0,90,0};
  n[4].op = Operation::Point; n[4].end.position = {2,3,4};
  auto fn = [&](int i,const char* name) { n[i].op = Operation::Function; n[i].binding = name; };
  fn(5,"Project on plane");
  fn(6,"Make transform");
  fn(7,"Set world transform");
  n[8].op = Operation::TargetTransform;
  n[8].binding = "Anchor";
  n[8].instanceId = 2;
  fn(9,"Break position");
  fn(10,"Orbit actor");
  g.wires = {{1,5},{2,5,1},{5,6},{3,6,1},{4,6,3},{6,7},{0,7,2},{8,9},{9,10},{3,10,1},{7,10,2}};
  REQUIRE(CheckBehavior(g,a).empty());
  auto anchor = MakeObjectActor("Anchor");
  auto placed = Place(a,{10,2,1});
  placed.transform.rotationDeg.y = 35;
  ActorWorld world;
  world.Begin({placed,Place(anchor,{4,0,0},2)},{a,anchor});
  const auto pose = world.Actors().front().Pose();
  CHECK(glm::distance(pose.position,glm::vec3(4,0,-1)) < .0001f);
  CHECK(glm::distance(pose.scale,glm::vec3(2,3,4)) < .0001f);
  CHECK(glm::distance(RotationMatrix(pose.rotationDeg)[2],glm::vec3(0,0,-1)) < .0001f);
}

TEST_CASE("Only actors with a light offer Set intensity")
{
  auto a = MakeObjectActor("Empty");
  CHECK_FALSE(CanAddOperation(a,Operation::Intensity));
  CHECK(CanAddOperation(a,Operation::BeginPlay));
  CHECK(CanAddOperation(a,Operation::Tick));
  a.components.emplace_back(LightComponent{});
  CHECK(CanAddOperation(a,Operation::Intensity));
  a.components.pop_back();
  CHECK_FALSE(CanAddOperation(a,Operation::Intensity));
}

TEST_CASE("Lifecycle wires execute in event order and expose typed behavior outputs")
{
  auto a = MakeObjectActor("Relay");
  Behavior source;
  source.name = "Producer";
  source.nodes.resize(9);
  auto& n = source.nodes;
  n[0].op = Operation::BeginPlay;
  n[1].op = Operation::Tick;
  n[2].op = Operation::EndPlay;
  for (int i=0;i<3;++i) {
    n[3+i].op = Operation::Print;
    n[3+i].target = std::to_string(i);
    source.wires.push_back({i,i+3,2});
  }
  n[6].op = Operation::DeltaTime;
  n[7].op = Operation::Output;
  n[7].target = "Elapsed";
  n[8].op = Operation::Print;
  n[8].target = "after";
  source.wires.push_back({6,7});
  source.wires.push_back({1,7,2});
  source.wires.push_back({5,8,2});
  a.logic.behaviors.push_back(source);
  Behavior consumer;
  consumer.nodes.resize(3);
  consumer.nodes[0].op = Operation::Input;
  consumer.nodes[0].target = "Time";
  consumer.nodes[0].binding = "Producer.Elapsed";
  consumer.nodes[1].op = Operation::Output;
  consumer.nodes[1].target = "Read";
  consumer.nodes[2].op = Operation::Tick;
  consumer.wires = {{0,1},{2,1,2}};
  a.logic.behaviors.push_back(consumer);
  ActorWorld world;
  world.Begin({Place(a,{})},{a});
  REQUIRE(world.Log().size() == 1);
  CHECK(world.Log().back() == "Placed 1: 0");
  world.Step(.05f,{});
  REQUIRE(world.Log().size() == 2);
  CHECK(world.Log().back() == "Placed 1: 1");
  REQUIRE(world.Actors().front().behaviors[1].values.size() == 3);
  CHECK(world.Actors().front().behaviors[1].values[1].number == doctest::Approx(.05f));
  world.End();
  REQUIRE(world.Log().size() == 2);
  CHECK(world.Log()[0] == "Placed 1: 2");
  CHECK(world.Log()[1] == "Placed 1: after");
  a.logic.behaviors[1].nodes[0].type = Port::Switch;
  CHECK_FALSE(CheckBehavior(a.logic.behaviors[1],a).empty());
}

TEST_CASE("Vector masks on distance wires ignore height independently")
{
  auto lamp = MakeSecurityLight();
  auto& board = lamp.logic.behaviors.front();
  for (auto& w : board.wires) if (w.to == 2) w.fields = 5;
  ActorWorld world;
  world.Begin({Place(lamp,{0,15,0})},{lamp});
  LogicContext context;
  context.hasPlayer = true;
  world.Step(.1f,context);
  CHECK(std::get<LightComponent>(world.Actors()[0].asset.components[1]).intensity == 180);
  context.playerPosition.x = 5;
  world.Step(.1f,context);
  CHECK(std::get<LightComponent>(world.Actors()[0].asset.components[1]).intensity == 65);
}

TEST_CASE("Security light round trips and pauses independently per instance")
{
  const json saved = MakeSecurityLight();
  ActorAsset a = saved.get<ActorAsset>();
  REQUIRE(json(a) == saved);
  REQUIRE(CheckBehavior(a.logic.behaviors.front(),a).empty());
  ActorWorld world;
  world.Begin({Place(a,{0,0,0}),Place(a,{20,0,0},2)},{a});
  world.Step(.1f,{});
  REQUIRE(world.Actors().size() == 2);
  const auto& first = world.Actors()[0];
  const float x = first.Pose().position.x;
  CHECK(x > 0);
  LogicContext near;
  near.hasPlayer = true;
  world.Step(.1f,near);
  CHECK(first.Pose().position.x == x);
  CHECK(world.Actors()[1].Pose().position.x > 20+x);
  CHECK(std::get<LightComponent>(first.asset.components[1]).intensity == 180);
  CHECK(std::get<LightComponent>(world.Actors()[1].asset.components[1]).intensity == 65);
  world.Step(.1f,{});
  CHECK(first.Pose().position.x > x);
  CHECK(std::get<LightComponent>(first.asset.components[1]).intensity == 65);
}

TEST_CASE("Authored transform wires preserve masked destination fields and validate cycles")
{
  ActorAsset a = MakeObjectActor("Custom");
  Behavior graph;
  graph.nodes.resize(3);
  auto& n = graph.nodes;
  n[0].op = Operation::Number;
  n[1].op = Operation::Interpolate;
  graph.wires = {{0,1},{1,2,0,2}};
  graph.implicitTick = true;
  n[1].end.position = {4,7,8};
  n[1].end.rotationDeg = {3,4,5};
  n[1].end.scale = {2,3,4};
  n[2].op = Operation::ApplyPose;

  a.logic.behaviors.push_back(graph);
  n[1].end.position.y = 99;
  graph.wires[1].fields = 1|4|16|256;
  a.logic.behaviors.push_back(graph);
  ActorWorld world;
  world.Begin({Place(a,{0,2,0})},{a});
  world.Step(.1f,{});
  REQUIRE(world.Actors().size() == 1);
  const auto pose = world.Actors()[0].Pose();
  CHECK(pose.position == glm::vec3(4,9,8));
  CHECK(pose.rotationDeg == glm::vec3(0,4,0));
  CHECK(pose.scale == glm::vec3(1,1,4));
  n[0].op = Operation::Smooth;
  graph.wires.push_back({0,0});
  CHECK_FALSE(CheckBehavior(graph,a).empty());
  graph.wires.back().from = 1;
  CHECK_FALSE(CheckBehavior(graph,a).empty());
  graph.wires.back().from = 1000;
  CHECK_FALSE(CheckBehavior(graph,a).empty());
}

TEST_CASE("Gameplay: a shared light follows a moving object and responds to its board")
{
  ActorAsset a = Slider();
  LightComponent lamp;
  lamp.toggleAction.name.clear();
  lamp.startEnabled = true;
  lamp.name = "Lamp";
  lamp.offset = {0,1,0};
  a.components.push_back(lamp);
  auto rule = Rule(LogicEventType::ActionPressed, LogicActionType::TogglePlayerLight);
  rule.event.action.name = "Interact";
  rule.actions[0].target = "Lamp";
  a.logic.rules.push_back(rule);
  ActorWorld world;
  world.Begin({Place(a, {0,0,0})}, {a});
  world.Step(.1f, {});
  REQUIRE(world.Actors().size() == 1);
  const auto& actor = world.Actors()[0];
  std::vector<Light> lights;
  AppendActorLights(actor.asset, actor.Pose(), &actor.lights, lights);
  REQUIRE(lights.size() == 1);
  CHECK(lights[0].position.x == doctest::Approx(.2f));
  CHECK(lights[0].position.y == doctest::Approx(1));
  LogicContext ctx;
  ctx.pressed = [](const ActorAsset&, const std::string& name) { return name == "Interact"; };
  world.Step(.1f, ctx);
  lights.clear();
  AppendActorLights(actor.asset, actor.Pose(), &actor.lights, lights);
  CHECK(lights.empty());
}

TEST_CASE("Gameplay: logic actions get keys; the test actor pauses with Interact on E")
{
  const ActorAsset a = MakeMovingTestActor();
  const auto used = UsedActions(a);
  REQUIRE(std::find(used.begin(), used.end(), "Interact") != used.end());
  CHECK(std::any_of(a.input.bindings.begin(), a.input.bindings.end(),
                    [](const InputBinding& b) { return b.action == "Interact" && b.key == "E"; }));
  // An action on a rule that is not ActionPressed is not in use.
  ActorAsset b = MakeObjectActor("B");
  LogicRule rule = Rule(LogicEventType::Timer, LogicActionType::ToggleMoving);
  rule.event.action.name = "Interact";
  b.logic.rules.push_back(rule);
  CHECK(UsedActions(b).empty());
}

TEST_CASE("Gameplay: actor file names")
{
  CHECK(ActorFileStem("Moving Test") == "moving_test");
  CHECK(ActorFileStem("Door-2_b") == "door-2_b");
  CHECK(ActorFileStem("../x") == "___x");
  CHECK(ActorFileStem("") == "actor");
  CHECK(ActorFileStem("  ") == "actor");
}

TEST_CASE("Gameplay: mover fraction: there and back, loop, eased ends, no period")
{
  Mover m;
  m.seconds = 2.0f;
  m.smooth = false;
  CHECK(MoverFraction(m, 0.0f) == doctest::Approx(0.0f));
  CHECK(MoverFraction(m, 1.0f) == doctest::Approx(0.5f));
  CHECK(MoverFraction(m, 2.0f) == doctest::Approx(1.0f));
  CHECK(MoverFraction(m, 3.0f) == doctest::Approx(0.5f));
  CHECK(MoverFraction(m, 4.0f) == doctest::Approx(0.0f));
  CHECK(MoverFraction(m, -1.0f) == doctest::Approx(0.5f));  // reversed past the start: the same path
  m.mode = MoverMode::Loop;
  CHECK(MoverFraction(m, 3.0f) == doctest::Approx(0.5f));
  CHECK(MoverFraction(m, 1.9f) > 0.9f);
  m.mode = MoverMode::PingPong;
  m.smooth = true;
  CHECK(MoverFraction(m, 1.0f) == doctest::Approx(0.5f));
  CHECK(MoverFraction(m, 0.2f) < 0.1f);  // slow near the end
  for (float t = 0.0f; t < 9.0f; t += 0.37f) {
    CHECK(MoverFraction(m, t) >= 0.0f);
    CHECK(MoverFraction(m, t) <= 1.0f);
  }
  m.seconds = 0.0f;
  CHECK(MoverFraction(m, 5.0f) == 0.0f);
}

TEST_CASE("Gameplay: actors move in Play, the placed data never changes, and each Play starts from it")
{
  const std::vector<ActorAsset> assets{Slider()};
  const std::vector<ActorInstance> placed{Place(assets[0], {10, 1, 0})};
  const json before = placed[0];

  ActorWorld world;
  CHECK_FALSE(world.Running());
  world.Step(1.0f, {});  // not running: nothing happens
  CHECK(world.Actors().empty());

  world.Begin(placed, assets);
  REQUIRE(world.Running());
  REQUIRE(world.Actors().size() == 1);
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(10.0f));
  Run(world, 0.5f);
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(11.0f).epsilon(0.01));
  Run(world, 1.0f);  // past the far end, on the way back
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(11.0f).epsilon(0.01));
  CHECK(json(placed[0]) == before);

  world.End();  // back to Edit
  CHECK_FALSE(world.Running());
  CHECK(world.Actors().empty());
  std::vector<ActorDraw> draws;
  world.Collect(draws);
  CHECK(draws.empty());

  world.Begin(placed, assets);  // Play again: from the authored state, not where it stopped
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(10.0f));
}

TEST_CASE("Gameplay: travel follows the placed rotation; spin turns the actor")
{
  ActorAsset a = Slider();
  Find<Mover>(a)->spinDegPerSecond = {0, 90, 0};
  ActorInstance placed = Place(a, {0, 0, 0});
  placed.transform.rotationDeg = {0, 90, 0};  // +X now points down -Z
  ActorWorld world;
  world.Begin({placed}, {a});
  Run(world, 1.0f);
  const Transform pose = world.Actors()[0].Pose();
  CHECK(pose.position.x == doctest::Approx(0.0f).epsilon(0.01));
  CHECK(std::abs(pose.position.z) == doctest::Approx(2.0f).epsilon(0.01));
  CHECK(pose.rotationDeg.y == doctest::Approx(180.0f).epsilon(0.01));
}

TEST_CASE("Gameplay: draws come from visible mesh parts at the moved pose")
{
  ActorAsset a = Slider();
  MeshPart second;
  second.shape = PrimitiveShape::Sphere;
  second.offset = {0, 1, 0};
  second.albedo.rgb = {2, -1, 0.5f};  // clamped for drawing
  a.components.push_back(second);
  MeshPart hidden;
  hidden.visible = false;
  a.components.push_back(hidden);

  std::vector<ActorDraw> edit;
  AppendActorDraws(a, glm::mat4(1.0f), 7, edit);
  REQUIRE(edit.size() == 2);
  CHECK(edit[1].shape == PrimitiveShape::Sphere);
  CHECK(edit[1].instance == 7);
  CHECK(edit[1].model[3].y == doctest::Approx(1.0f));
  CHECK(edit[1].albedo.x == doctest::Approx(1.0f));
  CHECK(edit[1].albedo.y == doctest::Approx(0.0f));

  ActorWorld world;
  world.Begin({Place(a, {5, 0, 0}, 3)}, {a});
  Run(world, 1.0f);
  std::vector<ActorDraw> play;
  world.Collect(play);
  REQUIRE(play.size() == 2);
  CHECK(play[0].instance == 3);
  CHECK(play[0].model[3].x == doctest::Approx(7.0f).epsilon(0.01));
  CHECK(play[1].model[3].y == doctest::Approx(1.0f));
}

TEST_CASE("Gameplay: only enabled instances of known object actors are spawned, all of them")
{
  const std::vector<ActorAsset> assets{Slider(), MakeDefaultPlayer()};
  std::vector<ActorInstance> placed{Place(assets[0], {0, 0, 0}, 1), Place(assets[0], {0, 0, 0}, 2), Place(assets[1], {0, 0, 0}, 3)};
  placed[1].enabled = false;
  ActorInstance unknown = Place(assets[0], {0, 0, 0}, 4);
  unknown.asset = "Gone";
  placed.push_back(unknown);
  ActorWorld world;
  world.Begin(placed, assets);
  REQUIRE(world.Actors().size() == 1);
  CHECK(world.Actors()[0].instance == 1);

  std::vector<ActorInstance> many;
  for (uint32_t i = 0; i < 1200; ++i) many.push_back(Place(assets[0], {0, 0, 0}, i + 1));
  world.Begin(many, assets);
  CHECK(world.Actors().size() == 1200);
}

TEST_CASE("Logic: PlayStart fires once; a repeating timer toggles the mover; a one-shot timer fires once")
{
  ActorAsset a = Slider();
  Find<Mover>(a)->startMoving = false;
  a.logic.rules.push_back(Rule(LogicEventType::PlayStart, LogicActionType::Log));
  a.logic.rules[0].actions[0].text = "started";
  LogicRule toggle = Rule(LogicEventType::Timer, LogicActionType::ToggleMoving);
  toggle.event.seconds = 1.0f;
  a.logic.rules.push_back(toggle);
  LogicRule once = Rule(LogicEventType::Timer, LogicActionType::Log);
  once.event.seconds = 0.5f;
  once.event.repeat = false;
  once.actions[0].text = "once";
  a.logic.rules.push_back(once);

  ActorWorld world;
  world.Begin({Place(a, {0, 0, 0})}, {a});
  Run(world, 0.9f);
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(0.0f));  // not moving yet
  Run(world, 0.6f);  // 1.5 s: moving since 1.0 s
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(1.0f).epsilon(0.05));
  Run(world, 1.0f);  // 2.5 s: stopped again at 2.0 s, after 1 s of travel
  const float stopped = world.Actors()[0].Pose().position.x;
  Run(world, 0.3f);
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(stopped));
  REQUIRE(world.Log().size() == 2);
  CHECK(world.Log()[0] == "Placed 1: started");
  CHECK(world.Log()[1] == "Placed 1: once");
}

TEST_CASE("Logic: a key event asks the context with the actor's own input map; disabled rules do nothing")
{
  ActorAsset a = MakeMovingTestActor("Ball");
  LogicRule off = Rule(LogicEventType::ActionPressed, LogicActionType::SetVisible);
  off.enabled = false;
  off.event.action.name = "Interact";
  off.actions[0].flag = false;
  a.logic.rules.push_back(off);

  ActorWorld world;
  world.Begin({Place(a, {0, 0, 0})}, {a});
  std::string asked;
  bool down = false;
  LogicContext context;
  context.pressed = [&](const ActorAsset& actor, const std::string& action) {
    asked = actor.name + "/" + action;
    return down;
  };
  Run(world, 0.5f, context);
  CHECK(asked == "Ball/Interact");
  const float moving = world.Actors()[0].Pose().position.x;
  CHECK(moving > 0.0f);

  down = true;
  world.Step(1.0f / 60.0f, context);  // pressed: the mover stops after this step's rules
  down = false;
  const float paused = world.Actors()[0].Pose().position.x;
  Run(world, 0.5f, context);
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(paused));
  CHECK(world.Actors()[0].visible);  // the disabled rule never ran

  Run(world, 0.2f);  // no key source at all: nothing fires, nothing crashes
  CHECK(world.Actors()[0].Pose().position.x == doctest::Approx(paused));
}

TEST_CASE("Logic: the player entering and leaving the radius fire on the edge only")
{
  ActorAsset a = MakeObjectActor("Sensor");
  LogicRule enter = Rule(LogicEventType::PlayerEnter, LogicActionType::Log);
  enter.event.radius = 2.0f;
  enter.actions[0].text = "in";
  LogicRule leave = Rule(LogicEventType::PlayerLeave, LogicActionType::Log);
  leave.event.radius = 2.0f;
  leave.actions[0].text = "out";
  a.logic.rules = {enter, leave};

  ActorWorld world;
  world.Begin({Place(a, {0, 0, 0})}, {a});
  LogicContext context;
  context.hasPlayer = true;
  context.playerPosition = {5, 0, 0};
  Run(world, 0.2f, context);
  CHECK(world.Log().empty());
  context.playerPosition = {1, 0, 0};
  Run(world, 0.2f, context);
  REQUIRE(world.Log().size() == 1);  // once, not every step inside
  context.playerPosition = {5, 0, 0};
  Run(world, 0.2f, context);
  REQUIRE(world.Log().size() == 2);
  CHECK(world.Log()[1] == "Placed 1: out");
  context.hasPlayer = false;  // no player: never inside
  context.playerPosition = {0, 0, 0};
  Run(world, 0.2f, context);
  CHECK(world.Log().size() == 2);
}

TEST_CASE("Logic: teleport, translate, reverse, speed and visibility change the runtime copy only")
{
  ActorAsset a = Slider();
  LogicRule start = Rule(LogicEventType::PlayStart, LogicActionType::Teleport);
  start.actions[0].vector = {100, 0, 0};
  LogicActionNode node;
  node.type = LogicActionType::Translate;
  node.vector = {0, 3, 0};
  start.actions.push_back(node);
  node.type = LogicActionType::SetSpeed;
  node.number = 0.5f;
  start.actions.push_back(node);
  node.type = LogicActionType::ReverseMover;
  start.actions.push_back(node);
  node.type = LogicActionType::ToggleVisible;
  start.actions.push_back(node);
  a.logic.rules.push_back(start);

  const std::vector<ActorInstance> placed{Place(a, {1, 1, 1})};
  ActorWorld world;
  world.Begin(placed, {a});
  Run(world, 1.0f);
  const ActorState& actor = world.Actors()[0];
  CHECK(actor.base.position.x == doctest::Approx(100.0f));
  CHECK(actor.base.position.y == doctest::Approx(3.0f));
  CHECK_FALSE(actor.visible);
  // Half speed, reversed: time -0.5 s on a 1 s ping-pong, so halfway out.
  CHECK(actor.Pose().position.x == doctest::Approx(101.0f).epsilon(0.01));
  std::vector<ActorDraw> draws;
  world.Collect(draws);
  CHECK(draws.empty());  // invisible
  CHECK(placed[0].transform.position.x == doctest::Approx(1.0f));
}

TEST_CASE("Logic: every rule and action runs, long frames are clamped, the log is capped")
{
  ActorAsset a = MakeObjectActor("Busy");
  LogicRule spam = Rule(LogicEventType::Timer, LogicActionType::Log);
  spam.event.seconds = 0.05f;
  for (size_t i = 0; i < 11; ++i) spam.actions.push_back(spam.actions[0]);
  a.logic.rules.push_back(spam);
  for (size_t i = 0; i < 60; ++i) a.logic.rules.push_back(Rule(LogicEventType::PlayStart, LogicActionType::Translate));
  for (size_t i = 1; i < a.logic.rules.size(); ++i) a.logic.rules[i].actions[0].vector = {1, 0, 0};

  ActorWorld world;
  world.Begin({Place(a, {0, 0, 0})}, {a});
  REQUIRE(world.Actors()[0].rules.size() == 61);
  world.Step(1.0f / 60.0f, {});
  CHECK(world.Actors()[0].base.position.x == doctest::Approx(60.0f));

  world.Step(1000.0f, {});  // a hitch: one clamped step, one timer firing
  CHECK(world.Log().size() == 12);
  Run(world, 5.0f);
  CHECK(world.Log().size() == ActorWorld::kMaxLog);
}

TEST_CASE("Scene: placed actors save with the level, apart from the static objects that are baked")
{
  Scene scene = MakeDefaultScene();
  const size_t objects = scene.objects.size();
  ActorInstance placed = Place(MakeMovingTestActor(), {1, 2, 3}, scene.NewId());
  placed.transform.rotationDeg = {0, 45, 0};
  scene.actors.push_back(placed);
  const json j = scene;
  REQUIRE(j["actors"].size() == 1);
  CHECK(j["actors"][0]["asset"] == "Moving Test");
  CHECK(j["objects"].size() == objects);  // static geometry, collision and lighting see no actor

  Scene loaded;
  j.get_to(loaded);
  REQUIRE(loaded.actors.size() == 1);
  CHECK(loaded.actors[0].id == placed.id);
  CHECK(loaded.actors[0].transform.position.z == doctest::Approx(3.0f));
  CHECK(loaded.actors[0].transform.rotationDeg.y == doctest::Approx(45.0f));
  CHECK(loaded.objects.size() == objects);

  json old = j;  // a level saved before actors existed
  old.erase("actors");
  Scene legacy;
  old.get_to(legacy);
  CHECK(legacy.actors.empty());
  CHECK(legacy.objects.size() == objects);
}

#include <engine/scene/Scene.h>

TEST_CASE("Two copies of one hinged door listen to separate pressure plates")
{
  using namespace cave;
  auto plate=MakeObjectActor("Pressure plate");
  auto& volume=std::get<MeshPart>(plate.components.front());
  volume.triggerBox=true;
  volume.offset={0,1,0};
  volume.scale={2,2,2};
  auto door=MakeObjectActor("Door");
  auto& panel=std::get<MeshPart>(door.components.front());
  panel.collisionBox=true;
  panel.offset={1,1,0};
  auto& g=door.logic.behaviors.emplace_back();
  g.name="Open on plate";
  for (auto op:{Operation::OverlapBegin,Operation::OverlapEnd}) {
    auto& n=g.nodes.emplace_back();
    n.op=op; n.targetAsset=plate.name; n.instanceId=7; n.componentId=volume.componentId;
  }
  g.nodes.emplace_back().op=Operation::Tween;
  g.nodes.back().value=.2f;
  g.nodes.emplace_back().op=Operation::Interpolate;
  g.nodes.back().end.rotationDeg.y=90;
  g.nodes.emplace_back().op=Operation::ApplyPose;
  g.wires={{0,2,0},{1,2,1},{2,3,0},{3,4,0},{2,4,2}};
  auto original=door;
  MigrateActorBindings(door);
  MigrateActorBindings(original);
  CHECK(json(original)==json(door));
  REQUIRE(door.logic.slots.size()==1);
  auto slot=door.logic.slots.front().id;
  CHECK(g.nodes[0].slotId==slot);
  CHECK(g.nodes[1].slotId==slot);
  CHECK(g.nodes[0].instanceId==0);
  REQUIRE(CheckBehavior(g,door).empty());
  Scene scene;
  scene.actors={{1,"West","Door"},{2,"East","Door"},{7,"A",plate.name},{8,"B",plate.name}};
  scene.actors[2].transform.position.x=5;
  scene.actors[3].transform.position.x=15;
  scene.actors[1].transform.position.x=10;
  std::vector<ActorAsset> assets{door,plate};
  CHECK_FALSE(ValidateActors(scene,assets).empty());
  for (unsigned i=0;i<2;++i)
    scene.actors[i].bindings.push_back({slot,7+i,plate.name,volume.componentId});
  Scene saved=json(scene).get<Scene>();
  CHECK(ValidateActors(saved,assets).empty());
  saved.actors[2].name="Renamed";
  std::get<MeshPart>(assets[1].components.front()).name="Renamed trigger";
  ActorWorld world;
  LogicContext c;
  c.hasPlayer=true;
  world.Begin(saved.actors,assets,c);
  REQUIRE(world.Actors().size()==4);
  std::vector<ActorDraw> bake;
  AppendBakeDraws(saved.actors,assets,bake);
  REQUIRE(bake.empty());
  auto step=[&](float x,float west,float east) {
    c.playerPosition={x,0,0};
    world.Step(.1f,c);
    CHECK(world.Actors()[0].Pose().rotationDeg.y==doctest::Approx(west));
    CHECK(world.Actors()[1].Pose().rotationDeg.y==doctest::Approx(east));
    std::vector<MovingBox> boxes;
    world.CollectBoxes(boxes);
    REQUIRE(boxes.size()==2);
    std::vector<ActorDraw> draws;
    world.Collect(draws);
    REQUIRE(draws.size()>=2);
    for (int i=0;i<2;++i) {
      CHECK(draws[i].mobility==Mobility::Movable);
      CHECK(draws[i].model==boxes[i].world);
      CHECK(draws[i].castShadows);
    }
    AppendBakeDraws(saved.actors,assets,bake);
    CHECK(bake.empty());
    CHECK(boxes[0].world[3].x==doctest::Approx(std::cos(glm::radians(west))));
    CHECK(boxes[1].world[3].x==doctest::Approx(10+std::cos(glm::radians(east))));
  };
  step(5,45,0); step(5,90,0);
  step(15,45,45); step(15,0,90);
  step(20,0,45); step(20,0,0);
  CHECK(json(assets[0])==json(door));
  Scene second=json(saved).get<Scene>();
  std::swap(second.actors[0].bindings,second.actors[1].bindings);
  world.Begin(second.actors,assets,c);
  step(5,0,45);
  world.Begin(saved.actors,assets,c);
  step(5,45,0);
  auto replaced=assets;
  std::get<MeshPart>(replaced[1].components.front()).componentId=NewComponentId();
  CHECK_FALSE(ValidateActors(saved,replaced).empty());
  SnapshotHistory history;
  history.Reset(saved);
  auto broken=saved;
  broken.actors.erase(broken.actors.begin()+2);
  auto issues=ValidateActors(broken,assets);
  REQUIRE_FALSE(issues.empty());
  CHECK(issues.front().instance==1);
  CHECK(issues.front().node==0);
  world.Begin(broken.actors,assets,c);
  CHECK_FALSE(world.Log().empty());
  step(15,0,45);
  REQUIRE(history.Commit(broken));
  broken=history.Undo().get<Scene>();
  CHECK(ValidateActors(broken,assets).empty());
  CHECK_FALSE(ValidateActors(history.Redo().get<Scene>(),assets).empty());
  broken.actors[2].enabled=false;
  CHECK_FALSE(ValidateActors(broken,assets).empty());
  broken=saved;
  broken.actors[0].bindings[0].component=NewComponentId();
  CHECK_FALSE(ValidateActors(broken,assets).empty());
  broken=saved;
  broken.actors[0].bindings.clear();
  world.Begin(broken.actors,assets,c);
  step(5,0,0);
  auto& sibling=assets[0].logic.behaviors.emplace_back();
  sibling.name="Open on plate";
  sibling.nodes.emplace_back().op=Operation::Number;
  world.Begin(broken.actors,assets,c);
  REQUIRE(world.Actors().front().behaviors.size()==2);
  CHECK(world.Actors().front().behaviors[0].order.empty());
  CHECK_FALSE(world.Actors().front().behaviors[1].order.empty());
}

TEST_CASE("Invalid behaviors and missing classes produce actionable startup diagnostics")
{
  using namespace cave;
  auto a=MakeObjectActor("Gate");
  auto& g=a.logic.behaviors.emplace_back();
  g.name="Broken wire";
  g.wires.push_back({7,2,0});
  ActorWorld world;
  world.Begin({{1,"Gate","Gate"},{2,"Absent","Missing"}},{a});
  REQUIRE(world.Log().size()>=2);
  CHECK(world.Log()[0].find("Broken wire")!=std::string::npos);
  CHECK(world.Log()[1].find("Missing")!=std::string::npos);
}

TEST_CASE("33A spawn and retire safely at step boundaries")
{
  auto spawner=MakeObjectActor("Spawner");
  auto cup=MakeObjectActor("Cup");
  std::get<MeshPart>(cup.components.front()).collisionBox=true;
  auto& g=spawner.logic.behaviors.emplace_back();
  g.nodes.resize(3);
  g.nodes[0].op=Operation::BeginPlay;
  g.nodes[1].op=Operation::SpawnActor;
  g.nodes[1].targetAsset="Cup";
  g.nodes[1].first.pose.position={2,3,4};
  g.nodes[2].op=Operation::SetVariable;
  auto& ref=spawner.logic.variables.emplace_back();
  ref.name="Cup";ref.type=Port::ActorRef;
  g.nodes[2].type=ref.type;g.nodes[2].componentId=ref.id;
  g.wires={{0,1,2},{1,2,0},{1,2,2}};
  REQUIRE(CheckBehavior(g,spawner).empty());
  auto& check=spawner.logic.behaviors.emplace_back();
  check.nodes.resize(4);
  check.nodes[0].op=Operation::Tick;
  check.nodes[1].op=Operation::GetVariable;
  check.nodes[1].type=Port::ActorRef;check.nodes[1].componentId=ref.id;
  check.nodes[2].op=Operation::ActorValid;
  auto& valid=spawner.logic.variables.emplace_back();
  valid.name="Valid";valid.type=Port::Switch;
  check.nodes[3].op=Operation::SetVariable;
  check.nodes[3].type=Port::Switch;check.nodes[3].componentId=valid.id;
  check.wires={{0,3,2},{1,2,0},{2,3,0}};
  REQUIRE(CheckBehavior(check,spawner).empty());
  ActorWorld world;
  world.Begin({Place(spawner,{})},{spawner,cup});
  REQUIRE(world.Actors().size()==1);
  world.Step(.01f,{});
  REQUIRE(world.Actors().size()==2);
  CHECK(world.Actors()[1].base.position==glm::vec3(2,3,4));
  world.Step(.01f,{});
  CHECK(world.Actors()[0].variables[1].number==1);
  REQUIRE(world.QueueDestroy(1));
  world.Step(.01f,{});
  CHECK_FALSE(world.Actors()[1].alive);
  CHECK_FALSE(world.QueueDestroy(1));
  CHECK(world.QueueSpawn(cup,{}, {})==2);
  world.Step(.01f,{});
  CHECK(world.Actors()[0].variables[1].number==0);
  std::vector<MovingBox> boxes;
  world.CollectBoxes(boxes);
  CHECK(boxes.size()==1);
}

TEST_CASE("33B dispatch events to another actor once per step")
{
  auto sender=MakeObjectActor("Sender");
  auto receiver=MakeObjectActor("Door");
  auto& g=sender.logic.behaviors.emplace_back();
  g.nodes.resize(3);
  g.nodes[0].op=Operation::BeginPlay;
  g.nodes[1].op=Operation::FindActor;g.nodes[1].findName="Right";
  g.nodes[2].op=Operation::Emit;g.nodes[2].target="Open";g.nodes[2].first.number=90;
  g.wires={{0,2,2},{1,2,1}};
  auto& v=receiver.logic.variables.emplace_back();
  v.name="Angle";
  auto& handler=receiver.logic.behaviors.emplace_back();
  handler.nodes.resize(2);
  handler.nodes[0].op=Operation::Listen;handler.nodes[0].target="Open";
  handler.nodes[1].op=Operation::SetVariable;handler.nodes[1].componentId=v.id;
  handler.wires={{0,1,2},{0,1,0}};
  REQUIRE(CheckBehavior(g,sender).empty());
  REQUIRE(CheckBehavior(handler,receiver).empty());
  ActorWorld world;
  world.Begin({{1,"Switch","Sender"},{2,"Left","Door"},{3,"Right","Door"}},{sender,receiver});
  CHECK(world.Actors()[2].variables[0].number==0);
  world.Step(.02f,{});
  CHECK(world.Actors()[1].variables[0].number==0);
  CHECK(world.Actors()[2].variables[0].number==90);
}

TEST_CASE("33C attached and inline fragments isolate variables and return typed results")
{
  ActorAsset fragment;
  fragment.name="Accumulate";fragment.kind=ActorKind::Object;
  auto& v=fragment.logic.variables.emplace_back();v.name="Sum";
  auto& graph=fragment.logic.behaviors.emplace_back();
  graph.nodes.resize(5);
  auto& n=graph.nodes;
  n[0].op=Operation::Entry;n[0].target="Accumulate";
  n[1].op=Operation::GetVariable;n[1].componentId=v.id;
  n[2].op=Operation::Function;n[2].binding="Add";
  n[3].op=Operation::SetVariable;n[3].componentId=v.id;
  n[4].op=Operation::Return;
  graph.wires={{0,2,0},{1,2,1},{2,3,0},{0,3,2},{3,4,2},{3,4,0}};
  auto path=std::filesystem::temp_directory_path()/("CarverFragment"+std::to_string(NewComponentId()));
  FragmentLibrary library(path);
  REQUIRE(library.Save("123",fragment).empty());
  FragmentLibrary loaded(path);
  REQUIRE(loaded.assets.contains("123"));
  auto actor=MakeObjectActor("Cup");
  REQUIRE(AttachFragment(actor,loaded.assets.at("123"),"123","Hold",{},false).empty());
  REQUIRE(AttachFragment(actor,fragment,"123","Throw",{},true).empty());
  CHECK(actor.logic.variables[0].id!=actor.logic.variables[1].id);
  auto& call=actor.logic.behaviors.emplace_back();
  call.nodes.resize(3);
  call.nodes[0].op=Operation::Tick;
  call.nodes[1].op=Operation::Call;call.nodes[1].target="Hold";call.nodes[1].first.number=2;
  call.nodes[2].op=Operation::InlineFragment;call.nodes[2].target="Throw";call.nodes[2].first.number=3;
  call.wires={{0,1,2},{1,2,2}};
  REQUIRE(CheckBehavior(call,actor).empty());
  ActorWorld world;
  world.Begin({Place(actor,{})},{json(actor).get<ActorAsset>()});
  for (int i=1;i<=3;++i) {
    world.Step(.02f,{});
    const auto& values=world.Actors()[0].behaviors[2].values;
    REQUIRE(values.size()==3);
    CHECK(values[1].number==2*i);
    CHECK(values[2].number==3);
  }
  std::filesystem::remove(path/"123.fragment");
  std::filesystem::remove(path);
}

TEST_CASE("33C two doors bind the same slide fragment to different panels")
{
  auto def=MakeObjectActor("Slide");
  auto& g=def.logic.behaviors.emplace_back();
  g.nodes.resize(2);
  auto& listen=g.nodes[0];
  listen.op=Operation::Listen;
  listen.target="Open";
  listen.type=Port::Vector;
  auto& move=g.nodes[1];
  move.op=Operation::WriteField;
  move.binding="MeshPart.offset";
  move.componentId=ComponentId(def.components.front());
  g.wires={{0,1,2},{0,1,0}};
  std::vector<ActorAsset> classes;
  for (int i=0;i<2;++i) {
    auto door=MakeObjectActor(i?"Right":"Left");
    door.components.emplace_back(MeshPart{});
    REQUIRE(AttachFragment(door,def,"123","Slide",{ComponentId(door.components[i])},false).empty());
    auto& caller=door.logic.behaviors.emplace_back();
    caller.nodes.emplace_back().op=Operation::BeginPlay;
    auto& dispatch=caller.nodes.emplace_back();
    dispatch.op=Operation::Emit;
    dispatch.target="Open";
    dispatch.type=Port::Vector;
    dispatch.first.pose.position.x=3+i;
    caller.wires={{0,1,2}};
    classes.push_back(json(door).get<ActorAsset>());
  }
  ActorWorld world;
  world.Begin({{1,"A","Left"},{2,"B","Right"}},classes);
  world.Step(.02f,{});
  REQUIRE(world.Actors().size()==2);
  for (int i=0;i<2;++i) {
    auto& parts=world.Actors()[i].asset.components;
    CHECK(std::get<MeshPart>(parts[i]).offset.x==3+i);
    CHECK(std::get<MeshPart>(parts[1-i]).offset.x==0);
  }
}


TEST_CASE("33D camera position has masked access and persistent parenting")
{
  auto player=MakeDefaultPlayer();
  player.components.emplace_back(MeshPart{});
  auto& p=player.components;
  int mesh=int(p.size())-1;
  std::get<MeshPart>(p[mesh]).offset={2,3,4};
  int camera=0;
  while (camera<mesh && !std::holds_alternative<PlayerCamera>(p[camera])) ++camera;
  REQUIRE(camera<mesh);
  REQUIRE(SetParent(p,camera,mesh));
  CHECK(ParentId(p[camera])==ComponentId(p[mesh]));
  CHECK(json(player).at("components").at(camera).at("parentId").get<uint64_t>()==ComponentId(p[mesh]));
  CHECK_FALSE(SetParent(p,mesh,camera));
  BehaviorNode n;
  n.op=Operation::WriteField;
  n.binding="PlayerCamera.offset";
  auto* field=FieldFor(n);
  REQUIRE(field);
  BoardValue value;
  value.pose.position={1,50,2};
  field->access(p[camera],value,true,5);
  auto copy=json(player).get<ActorAsset>();
  field->access(copy.components[camera],value,false,7);
  CHECK(value.pose.position==glm::vec3(1,1.65f,2));
  CHECK(ParentId(copy.components[camera])==ComponentId(copy.components[mesh]));
  auto pos=glm::vec3(PartTransform(copy.components,camera)[3]);
  CHECK(pos.x==3);
  CHECK(pos.y==doctest::Approx(4.65f));
  CHECK(pos.z==6);
  CHECK(UsesBodyRoot(copy.components,mesh));
  copy.components.emplace_back(PlayerLight{});
  int light=int(copy.components.size())-1;
  REQUIRE(SetParent(copy.components,light,camera));
  CHECK_FALSE(UsesBodyRoot(copy.components,light));
  CHECK(glm::vec3(PartTransform(copy.components,light)[3])==std::get<PlayerLight>(copy.components.back()).offset);
}

TEST_CASE("33D event fields route by name through a fragment with a saved override")
{
  auto def=MakeObjectActor("Place");
  auto& g=def.logic.behaviors.emplace_back();
  g.nodes.resize(3);
  auto& on=g.nodes.front();
  on.op=Operation::Listen;
  on.target="Place";
  on.payloadName="Speed";
  on.eventFields={{"Active",Port::Switch},{"Destination",Port::Vector}};
  auto& set=g.nodes[1];
  set.op=Operation::WriteField;
  set.binding="MeshPart.offset";
  set.componentId=ComponentId(def.components[0]);
  g.nodes[2].op=Operation::Number;
  g.wires={{0,1,2},{0,1,0,511,2}};
  IdentifyNodes(def);
  auto actor=MakeObjectActor("Receiver");
  REQUIRE(AttachFragment(actor,def,"3321","Place",{ComponentId(actor.components[0])},false).empty());
  auto& caller=actor.logic.behaviors.emplace_back();
  caller.nodes.resize(2);
  caller.nodes[0].op=Operation::BeginPlay;
  auto& send=caller.nodes[1];
  send.op=Operation::Emit;
  send.target=on.target;
  send.eventFields={{"Destination",Port::Vector},{"Active",Port::Switch}};
  auto& destination=caller.nodes.emplace_back();
  destination.op=Operation::Input;
  destination.type=Port::Vector;
  destination.target="Goal";
  destination.end.position={2,3,4};
  caller.wires={{0,1,2},{2,1,BehaviorNode::firstExtra}};
  actor.logic.behaviors.front().nodes[2].first.pose.position.x=8;
  auto restored=json(actor).get<ActorAsset>();
  g.nodes[2].first.pose.position={5,9,6};
  g.nodes[2].value=17;
  FragmentLibrary defs(std::filesystem::temp_directory_path()/std::to_string(NewComponentId()));
  defs.assets["3321"]=def;
  REQUIRE(RefreshFragments(restored,defs).empty());
  auto& merged=restored.logic.behaviors.front().nodes[2];
  CHECK(merged.first.pose.position==glm::vec3(8,9,6));
  CHECK(merged.value==17);
  ActorWorld world;
  world.Begin({{1,"Receiver","Receiver"}},{restored});
  world.Step(.01f,{});
  CHECK(std::get<MeshPart>(world.Actors()[0].asset.components[0]).offset==glm::vec3(2,3,4));
  auto before=json(restored);
  defs.assets.at("3321").components.emplace_back(PlayerLight{});
  CHECK_FALSE(RefreshFragments(restored,defs).empty());
  CHECK(json(restored)==before);
}


TEST_CASE("33F2 shipped player, door and cup use board wiring only")
{
  auto assets=ProjectRoot()/"assets";
  ActorAsset player,door,cup;
  FragmentLibrary library(assets/"fragments");
  for (auto& [name,asset]:std::map<std::string,ActorAsset*>{{"player",&player},{"example_door",&door},{"example_cup",&cup}}) {
    std::string issue;
    REQUIRE_MESSAGE(LoadActor((assets/(name+".actor.json")).string(),*asset,&issue),issue);
    REQUIRE(RefreshFragments(*asset,library).empty());
    for (auto& graph:asset->logic.behaviors) {
      auto error=CheckBehavior(graph,*asset);
      REQUIRE_MESSAGE(error.empty(),(name+" "+graph.name+" "+error));
    }
  }
  auto& graphs=player.logic.behaviors;
  std::erase_if(graphs,[](auto& g){return g.name!="Player Interaction";});
  REQUIRE(graphs.size()==1);
  ActorWorld world;
  Physics physics;
  REQUIRE(physics.Init());
  ActorInstance doorAt{1,"Door",door.name},cupAt{2,"Cup",cup.name};
  doorAt.transform.position={-.6f,0,-2.5f};
  cupAt.transform.position={0,1,-2};
  world.Begin({doorAt,cupAt},{door,cup});
  PlayerLogic controller;
  LogicContext c;
  c.hasPlayer=true;
  c.eye={0,1,0};
  c.actors=&world.Actors();
  c.targets=&world.RuntimeTargets();
  c.playerState=&controller.MutableState();
  bool pressed=false;
  c.down=c.pressed=[&](const ActorAsset&,const std::string& name){return pressed && name=="Interact";};
  controller.Begin(player,c);
  auto step=[&](bool key=false){
    pressed=key;
    controller.Step(player,.02f,c);
    world.Step(.02f,c);
    physics.StepActors(world,.02f);
  };
  // Legacy input by itself cannot choose a target.
  c.interactPressed=true;
  world.Step(.02f,c);
  CHECK(world.Actors()[1].holder==-2);
  c.interactPressed=false;
  auto hit=TraceScene(c,c.eye,c.eye+c.forward*3.f);
  CHECK(hit.actor==1);
  CHECK(hit.normal.z==doctest::Approx(1));
  c.terrain=[](glm::vec3 p,glm::vec3 d,float){return QueryHit{true,-1,-1,1,p+d,-d};};
  step(true);step();
  CHECK(world.Actors()[1].holder==-2);
  c.terrain={};
  step(true);step();
  REQUIRE(world.Actors()[1].holder==-1);
  CHECK(world.Actors()[1].Pose().position.z==doctest::Approx(-1.15f));
  CHECK(world.Actors()[0].Pose().rotationDeg.y==0);
  CHECK(controller.State().variables.back().valid);
  std::vector<MovingBox> boxes;
  world.CollectBoxes(boxes);
  CHECK(boxes.size()==1);
  c.forward={1,0,0};
  step();step(true);step();
  CHECK_FALSE(controller.State().variables.back().valid);
  CHECK(world.Actors()[1].holder==-2);
  CHECK(world.Actors()[1].velocity.x>6);
  c.forward={0,0,-1};
  step(true);
  for (int i=0;i<40;++i) step();
  CHECK(world.Actors()[0].Pose().rotationDeg.y==doctest::Approx(90));
  world.CollectBoxes(boxes);
  REQUIRE(boxes.size()==1);
  CHECK(world.Actors()[1].dynamicBody);
  CHECK(boxes[0].world[3].x==doctest::Approx(-.6f));
  c.eye={-2,1,boxes[0].world[3].z};
  c.forward={1,0,0};
  step(true);
  for (int i=0;i<40;++i) step();
  CHECK(world.Actors()[0].Pose().rotationDeg.y==doctest::Approx(0));
  CHECK(RequestUse(c,0,1,"Unknown")==RequestStatus::Rejected);
  c.nativeInteraction=[](ActorState&,const ActorState::Notice& r){
    return r.name=="Unlock"?RequestStatus::Accepted:RequestStatus::Rejected;
  };
  CHECK(RequestUse(c,0,1,"Unlock")==RequestStatus::Accepted);
}

TEST_CASE("33F2 Jolt body mass, world locks, floor contact and simulation changes")
{
  Physics physics;
  REQUIRE(physics.Init());
  ActorAsset prop;
  prop.name="Test prop";
  prop.kind=ActorKind::Object;
  MeshPart box;
  box.scale={1,1,1};
  box.collisionBox=box.simulatePhysics=box.fixedRotation=box.lockX=true;
  box.massKg=2;
  box.linearDamping=0;
  box.friction=1;
  prop.components={box};
  ActorAsset floor=prop;
  floor.name="Floor";
  box.simulatePhysics=false;
  box.scale={20,1,20};
  floor.components={box};
  ActorInstance p{1,"P",prop.name},f{2,"F",floor.name};
  p.transform.position.y=2;
  f.transform.position.y=-.5f;
  ActorWorld world;
  world.Begin({p,f},{prop,floor});
  auto& body=world.RuntimeTargets().at(0);
  body.impulse={8,0,4};
  physics.StepActors(world,1.f/60);
  REQUIRE(body.dynamicBody);
  CHECK(body.velocity.z==doctest::Approx(2));
  for (int i=0;i<120;++i) physics.StepActors(world,1.f/60);
  CHECK(std::abs(body.Pose().position.x)<.001f);
  CHECK(std::abs(body.Pose().position.y-.5f)<.03f);
  CHECK(glm::length(body.Pose().rotationDeg)<.01f);
  body.simulating=false;
  physics.StepActors(world,1.f/60);
  CHECK_FALSE(body.dynamicBody);
  physics.ClearActors();
}

TEST_CASE("Boards of the old kind are read as states and decide the same")
{
  const auto set=LoadStates(json::parse(R"({"name":"Old","output":{"clip":"Idle","blendClip":"Walk"},"run":"Run","locomotion":true,"walkAt":2,"runAt":5,
    "states":[{"name":"Air","clip":"Fall"}],
    "edges":[{"from":0,"to":1,"input":2,"less":false,"threshold":77,"seconds":0},{"from":1,"to":0,"input":2,"less":true,"threshold":-9,"seconds":0}]})"));
  REQUIRE(set.layers.size()==1);
  const auto& body=set.layers[0];
  REQUIRE(body.states.size()==2);
  CHECK(body.states[0].steps);
  REQUIRE(body.states[0].moves.size()==3);
  CHECK(body.states[0].moves[2].x==5);
  Skeleton rig;
  rig.nodes.push_back({"Root"});
  for (const char* name:{"Idle","Walk","Run","Fall"}) {
    Skeleton::Clip clip;
    clip.name=name;
    clip.duration=1;
    rig.clips.push_back(clip);
  }
  StateRun run;
  JointPose pose;
  for (bool falling:{false,true,true,false}) {
    run.Set("speed",3.5f);
    run.Set("falling",falling);
    run.Advance(rig,&set,pose,{.016f,1,1,3.5f});
    CHECK(pose.state==(falling?1:0));
    REQUIRE(pose.mix.size()==1);
    CHECK(pose.mix[0].plays.size()==(falling?1:2));
  }
  CHECK(pose.mix[0].plays[0].clip=="Walk");
  CHECK(pose.mix[0].plays[0].weight==doctest::Approx(.5f));
  CHECK(Problems(set,&rig).empty());
}

TEST_CASE("33F2 arbitrary input actions fire pressed held and released independently")
{
  auto a=MakeDefaultPlayer();
  auto& g=a.logic.behaviors.emplace_back();
  auto& action=g.nodes.emplace_back();
  action.op=Operation::InputAction;
  action.target="Sprint";
  for (int k=0;k<3;++k) {
    auto& v=a.logic.variables.emplace_back();
    v.name="Result"+std::to_string(k);
    auto& set=g.nodes.emplace_back();
    set.op=Operation::SetVariable;set.componentId=v.id;set.first.number=1;
    g.wires.push_back({0,k+1,2,511,k});
  }
  PlayerLogic controller;
  LogicContext c;
  bool held=true,pressed=true;
  c.pressed=[&](auto&,auto& key){return key=="Sprint" && pressed;};
  c.down=[&](auto&,auto& key){return key=="Sprint" && held;};
  controller.Begin(a,c);
  controller.Step(a,.01f,c);
  auto& vars=controller.MutableState().variables;
  REQUIRE(vars.size()==3);
  CHECK(vars[0].number==1);
  CHECK(vars[1].number==1);
  CHECK(vars[2].number==0);
  pressed=false;
  vars[0].number=vars[1].number=0;
  controller.Step(a,.01f,c);
  CHECK(vars[0].number==0);
  CHECK(vars[1].number==1);
  held=false;
  controller.Step(a,.01f,c);
  CHECK(vars[2].number==1);
}

// The editor skips its undo snapshot when SameActor says nothing changed, so
// a saved field it misses would silently lose undo steps. Change every saved
// value in turn and require the compare to see each one.
TEST_CASE("Actor compare notices a change to every saved value")
{
  ActorAsset a=MakeDefaultPlayer();
  a.input.bindings.push_back({});
  a.components.clear();
  for(Component c:{Component(CharacterMovement{}),Component(PlayerCamera{}),Component(PlayerLight{}),Component(MeshPart{}),Component(Mover{})}) {
    std::visit([](auto& v){v.componentId=NewComponentId();},c);
    a.components.push_back(std::move(c));
  }
  LogicRule rule;
  rule.actions.emplace_back();
  Behavior behavior;
  BehaviorNode node;
  node.eventFields.emplace_back();
  behavior.nodes.push_back(node);
  behavior.wires.emplace_back();
  behavior.privateVariables.push_back(7);
  a.logic.rules.push_back(rule);
  a.logic.behaviors.push_back(behavior);
  a.logic.variables.emplace_back();
  a.logic.slots.emplace_back();
  CHECK(SameActor(a,a));

  // Start from what loading produces, so only the edited value differs.
  const json saved=json(json(a).get<ActorAsset>());
  const ActorAsset base=saved.get<ActorAsset>();
  const auto flat=saved.flatten();
  int changed=0;
  for(const auto& [path,value]:flat.items()) {
    std::vector<json> edits;
    if(value.is_boolean()) edits={!value.get<bool>()};
    else if(value.is_number_float()) edits={value.get<double>()+.25};
    else if(value.is_number()) edits={value.get<int64_t>()+1};
    else if(value.is_string()) edits={value.get<std::string>()+"x","Object","Sphere","Loop","Spot","Timer","Log","Tick","Switch","Actor","Movable"};
    for(const auto& edit:edits) {
      auto doc=saved;
      doc[json::json_pointer(path)]=edit;
      ActorAsset next;
      try { next=doc.get<ActorAsset>(); } catch(const std::exception&) { continue; }
      if(json(next)==saved) continue; // rejected or normalized on load
      ++changed;
      CHECK_MESSAGE(!SameActor(base,next),path);
      break;
    }
  }
  CHECK(changed>150);
  auto fewer=base;
  fewer.components.pop_back();
  CHECK_FALSE(SameActor(base,fewer));
  CHECK_FALSE(SameActors({base},{base,base}));
}

// Saving one new block once rewrote every actor file of the project that was in an older format.
TEST_CASE("Save leaves an actor file of an older format alone until its actor is changed")
{
  const auto dir=std::filesystem::temp_directory_path()/("CarverOldActor"+std::to_string(NewComponentId()));
  REQUIRE(std::filesystem::create_directory(dir));  // made new, so it belongs to this test alone
  const struct Gone {
    std::filesystem::path dir;
    ~Gone() {std::error_code ec;std::filesystem::remove_all(dir,ec);}
  } gone{dir};
  const auto path=(dir/"old.actor.json").string();
  json old=MakeDefaultPlayer();
  old.erase("version");
  REQUIRE(WriteFileAtomic(path,old.dump()));
  ActorAsset read;
  std::string issue;
  REQUIRE_MESSAGE(LoadActor(path,read,&issue),issue);
  REQUIRE(read.needsMigration);
  CHECK(NeedOfSave(&read,true,read)==SaveNeed::None);
  auto changed=read;
  changed.name="Another name";
  CHECK(NeedOfSave(&read,true,changed)==SaveNeed::Unsaved);
  CHECK(NeedOfSave(&read,false,read)==SaveNeed::Write);  // a player that was made at start has no file yet
  CHECK(NeedOfSave(nullptr,true,read)==SaveNeed::Unsaved);
}

// One behavior per job is why a board holds several. No count may stop them.
static Behavior Counter(const std::string& name,Operation event,uint64_t variable)
{
  Behavior g;
  g.name=name;
  g.nodes.resize(4);
  g.nodes[0].op=event;g.nodes[0].target=name;
  g.nodes[1].op=Operation::GetVariable;g.nodes[1].componentId=variable;
  g.nodes[2].op=Operation::Function;g.nodes[2].binding="Add";g.nodes[2].second.number=1;
  g.nodes[3].op=Operation::SetVariable;g.nodes[3].componentId=variable;
  g.wires={{1,2,0},{2,3,0},{0,3,2}};
  return g;
}
// One event running a row of calls to the same function.
static Behavior Caller(const std::string& name,Operation event,const std::string& function,int calls)
{
  Behavior g;
  g.name=name;
  g.nodes.resize(size_t(calls)+1);
  g.nodes[0].op=event;g.nodes[0].target=name;
  for (int i=1;i<=calls;++i) {
    g.nodes[i].op=Operation::Call;
    g.nodes[i].target=function;
    g.wires.push_back({0,i,2});
  }
  return g;
}

TEST_CASE("An actor runs every behavior and variable it holds, placed or spawned")
{
  constexpr int count=150;
  auto a=MakeObjectActor("Busy");
  for (int i=0;i<count;++i) {
    auto& v=a.logic.variables.emplace_back();
    v.name="Count "+std::to_string(i);
    a.logic.behaviors.push_back(Counter("Job "+std::to_string(i),Operation::Tick,v.id));
  }
  const auto saved=json(a).get<ActorAsset>();
  REQUIRE(saved.logic.behaviors.size()==count);
  Scene scene;
  scene.actors={Place(saved,{})};
  const auto issues=ValidateActors(scene,{saved});
  CHECK_MESSAGE(issues.empty(),(issues.empty() ? "" : issues.front().Text()));

  ActorWorld world;
  world.Begin(scene.actors,{saved});
  CHECK(world.QueueSpawn(saved,{},{})==1);
  for (int i=0;i<4;++i) world.Step(.02f,{});
  REQUIRE(world.Actors().size()==2);
  // The spawned one is published at the end of the first step.
  for (int which=0;which<2;++which) {
    const auto& values=world.Actors()[which].variables;
    REQUIRE(values.size()==count);
    for (int i=0;i<count;++i) CHECK(values[i].number==4-which);
  }
}

TEST_CASE("An actor takes as many fragments as it is given")
{
  constexpr int count=40;
  ActorAsset def;
  def.name="Ability";def.kind=ActorKind::Object;
  for (int i=0;i<4;++i) def.logic.variables.emplace_back().name="Value "+std::to_string(i);
  def.logic.behaviors.push_back(Counter("Use",Operation::Entry,def.logic.variables[0].id));
  auto actor=MakeObjectActor("Hero");
  for (int i=0;i<count;++i) {
    const auto issue=AttachFragment(actor,def,"77","Ability "+std::to_string(i),{},false);
    REQUIRE_MESSAGE(issue.empty(),i<<": "<<issue);
  }
  CHECK(actor.logic.behaviors.size()==count);
  CHECK(actor.logic.variables.size()==4*count);
}

TEST_CASE("Every behavior can call one shared function in a step")
{
  constexpr int count=200;
  auto a=MakeObjectActor("Shared");
  auto& total=a.logic.variables.emplace_back();
  total.name="Total";
  a.logic.behaviors.push_back(Counter("Count",Operation::Entry,total.id));
  for (int i=0;i<count;++i) a.logic.behaviors.push_back(Caller("Caller "+std::to_string(i),Operation::Tick,"Count",1));
  for (const auto& g:a.logic.behaviors) REQUIRE(CheckBehavior(g,a).empty());
  ActorWorld world;
  world.Begin({Place(a,{})},{a});
  world.Step(.02f,{});
  CHECK(world.Actors()[0].variables[0].number==count);
  CHECK(world.Log().empty());
}

TEST_CASE("Runaway function calls stop, and say so once per step")
{
  // Eight calls each, seven deep: over two million without a stop.
  auto a=MakeObjectActor("Runaway");
  auto& total=a.logic.variables.emplace_back();
  total.name="Total";
  a.logic.behaviors.push_back(Counter("Level 6",Operation::Entry,total.id));
  for (int i=5;i>=0;--i)
    a.logic.behaviors.push_back(Caller("Level "+std::to_string(i),Operation::Entry,"Level "+std::to_string(i+1),8));
  a.logic.behaviors.push_back(Caller("Start",Operation::Tick,"Level 0",8));
  for (const auto& g:a.logic.behaviors) REQUIRE(CheckBehavior(g,a).empty());
  ActorWorld world;
  world.Begin({Place(a,{})},{a});
  for (int step=1;step<=2;++step) {
    world.Step(.02f,{});
    CHECK(world.Actors()[0].variables[0].number>0);
    CHECK(world.Actors()[0].variables[0].number<10000*step);
    REQUIRE(int(world.Log().size())==step);
    CHECK(world.Log().back().find("function calls in one step")!=std::string::npos);
  }
}
