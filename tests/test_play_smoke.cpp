#include <doctest/doctest.h>
#include <engine/App.h>
#include <engine/Paths.h>
#include <carver/Layout.h>
#include <filesystem>

using namespace cave;

namespace {
bool Close(glm::vec3 a,glm::vec3 b) {return glm::distance(a,b)<.0002f;}
bool SameOrientation(glm::vec3 a,glm::vec3 b) {
  const auto x=RotationMatrix(a),y=RotationMatrix(b);
  return Close(x[0],y[0]) && Close(x[1],y[1]) && Close(x[2],y[2]);
}
}

// Use the production Play entry, step, submission and exit boundaries. No
// window, App::Init, video subsystem, render pass or graphics device.
TEST_CASE("35F smoke - load and play the platform with its standalone spotlight")
{
  auto app=std::make_unique<App>();
  app->options.offscreen=true;
  std::string error;
  const auto root=std::filesystem::path(__FILE__).parent_path().parent_path();
  auto path=[&](const char* name){return (root/name).string();};
  carver::Layout cave;
  INFO(error);
  REQUIRE(carver::LoadLayout(path("levels/PlatformSmoke.carver.json"),cave,&error));
  REQUIRE(LoadScene(path("levels/PlatformSmoke.scene.json"),app->scene,&error));
  REQUIRE(LoadActor(path("assets/platform_smoke.actor.json"),app->actorAssets.emplace_back(),&error));
  const auto before=json(app->scene).dump();
  REQUIRE(app->physics.Init());
  app->EnterEdit();
  app->playerAsset=MakeDefaultPlayer();
  app->playerAsset.input.bindings.clear(); // no input system required
  const glm::vec3 atStart{-3,1.205f+app->Dims().eyeHeight,-5};
  REQUIRE(app->scene.lights.size()==2);
  const auto& spot=app->scene.lights.back();
  std::vector<Light> baked,lights;
  app->Motion().AppendLights(app->scene.lights,baked,false);
  REQUIRE(baked.size()==1);
  CHECK(baked.front().id==5);
  RenderDebug debug;
  app->CollectLights(lights,debug);
  REQUIRE(lights.size()==2);
  CHECK(lights.front().id==4);
  CHECK(debug.sceneLightBegin==1);
  for (int session=0;session<2;++session) {
    app->camera.position=atStart;
    app->EnterPlay();
    REQUIRE(app->CurrentMode()==Mode::Play);
    REQUIRE(app->actorWorld.Actors().size()==1);
    app->CollectLights(lights,debug);
    REQUIRE(lights.size()==2);
    CHECK(Close(lights.front().position,spot.position));
    CHECK(SameOrientation(lights.front().rotationDeg,spot.rotationDeg));
    for (int frame=1;frame<=60;++frame) {
      app->UpdatePlay(1.f/60);
      app->CollectLights(lights,debug);
      REQUIRE(lights.size()==2);
      const glm::vec3 rotation{0,frame*.5f,0};
      const glm::vec3 centre{-3.f+frame*.05f,1,-5};
      const auto basis=RotationMatrix(rotation);
      CHECK(Close(lights.front().position,centre+basis*glm::vec3(1,3,0)));
      CHECK(SameOrientation(lights.front().rotationDeg,RotationDegFromMatrix(basis*RotationMatrix(spot.rotationDeg))));
      CHECK(lights.front().castShadows);
      CHECK(lights.front().lightsFog);
      CHECK(lights.front().id==4);
      CHECK(lights.back().id==5);
      CHECK(debug.sceneLightBegin==1);
      CHECK(debug.sceneLightEnd==2);
      auto settings=app->scene.render;
      app->Motion().ApplyFog(settings);
      REQUIRE(settings.fogZones.size()==1);
      CHECK(Close(settings.fogZones[0].transform.position,centre+glm::vec3(0,1.6f,0)));
      auto housing=app->Motion().World({LevelKind::Object,3},{});
      CHECK(Close(housing.position,lights.front().position+glm::vec3(0,.2f,0)));
    }
    // The player has no input. Remaining over the moving deck requires
    // ground velocity, even when there is no free rigid body in the scene.
    CHECK(app->physics.CharacterOnGround());
    CHECK(std::abs(app->physics.CharacterFeet().x)<.25f);
    CHECK(std::abs(app->physics.CharacterFeet().y-1.2f)<.065f);
    RayHit hit;
    REQUIRE(app->physics.Raycast({0,3,-5},{0,-1,0},5,hit));
    CHECK(hit.position.y==doctest::Approx(1.2f));
    const auto housing=app->Motion().World({LevelKind::Object,3},{});
    REQUIRE(app->physics.Raycast(housing.position+glm::vec3(0,1,0),{0,-1,0},2,hit));
    CHECK(hit.position.y==doctest::Approx(4.31f));
    CHECK_FALSE(app->physics.Raycast({-2,5,-5},{0,-1,0},2,hit));
    LogicContext trace;
    trace.world=&app->actorWorld;
    auto ray=TraceScene(trace,housing.position+glm::vec3(0,1,0),housing.position,1);
    REQUIRE(ray.hit);
    CHECK(ray.actor==-1);
    CHECK(ray.point.y==doctest::Approx(4.31f));
    CHECK_FALSE(TraceScene(trace,{-2,5,-5},{-2,3,-5},1).hit);
    CHECK(json(app->scene).dump()==before);
    app->EnterEdit();
    CHECK(app->CurrentMode()==Mode::Edit);
    CHECK_FALSE(app->actorWorld.Running());
    CHECK(json(app->scene).dump()==before);
    app->CollectLights(lights,debug);
    CHECK(Close(lights.front().position,spot.position));
  }
  app->physics.Shutdown();
}

namespace {
ActorAsset PropClass(std::string name) {
  ActorAsset a;
  a.name=std::move(name);
  a.kind=ActorKind::Object;
  MeshPart part;
  part.name="Mount";
  part.collisionBox=true;
  part.offset={0,1,0};
  a.components.emplace_back(part);
  return a;
}

LogicContext WorldContext(ActorWorld& world,const Scene& scene) {
  LogicContext c;
  c.world=&world;
  c.scene=&scene;
  c.actors=&world.Actors();
  c.targets=&world.RuntimeTargets();
  c.placements=&scene.actors;
  return c;
}
}

TEST_CASE("35F nested reversed placement keeps world poses, child motion and stable identities")
{
  Scene scene;
  scene.actors={{1,"Child","Prop"},{2,"Mid","Prop"},{3,"Parent","Prop"}};
  auto& child=scene.actors[0].transform;
  child={{1,4,5},{21,-9,11},{2,1,1}};
  scene.actors[1].transform={{2,3,4},{12,22,34},{1,1,1}};
  scene.actors[2].transform={{0,1,2},{23,12,8},{1,3,2}};
  using K=LevelKind;
  scene.organization={{{K::Actor,1},{K::Actor,2}},{{K::Actor,2},{K::Actor,3}},
                      {{K::Light,1},{K::Actor,1}}};
  scene.lights.emplace_back().id=1;
  ActorWorld world;
  auto c=WorldContext(world,scene);
  auto prop=PropClass("Prop");
  world.Begin(scene.actors,{prop},c);
  auto& actors=world.RuntimeTargets();
  REQUIRE(actors.size()==3);
  CHECK(actors[0].holder==-2);
  CHECK(world.ParentSlot(actors[0])==1);
  CHECK(world.RootSlot(0)==2);
  CHECK(Close(actors[0].Pose().position,child.position));
  CHECK(SameOrientation(actors[0].Pose().rotationDeg,child.rotationDeg));
  CHECK(Close(actors[0].Pose().scale,child.scale));
  int count;
  CHECK(world.ChildSlot(2,0,count)==1);
  CHECK(count==1);
  CHECK_FALSE(world.Attach(actors[2],0,-1,c,"Snap"));
  auto target=actors[0].Pose();
  target.position.x+=3;
  target.rotationDeg.z+=15;
  actors[0].SetWorldPose(target);
  actors[2].local.position.y=2;
  world.Step(0,c);
  const auto expected=target.position+RotationMatrix(actors[2].base.rotationDeg)*glm::vec3(0,2,0);
  CHECK(Close(actors[0].Pose().position,expected));
  CHECK(SameOrientation(actors[0].Pose().rotationDeg,target.rotationDeg));
  const auto light=world.Motion().World({K::Light,1},{});
  REQUIRE(world.QueueDestroy(1));
  world.Step(0,c);
  CHECK_FALSE(actors[0].parented);
  CHECK(Close(actors[0].Pose().position,expected));
  REQUIRE(world.QueueSpawn(prop,{{90,1,0}},c)==3);
  world.Step(0,c);
  CHECK_FALSE(actors[3].parented);
  CHECK(world.ParentSlot(actors[0])==-2);
  CHECK(Close(actors[0].Pose().position,expected));
  CHECK(Close(world.Motion().World({K::Light,1},{}).position,light.position));
  // Even a replaced instance at an old index cannot capture a former child.
  REQUIRE(world.Attach(actors[0],2,-1,c,"Keep World"));
  actors[2].instance=800;
  actors[2].base.position.x+=30;
  world.Step(0,c);
  CHECK_FALSE(actors[0].parented);
  CHECK(Close(actors[0].Pose().position,expected));
}

TEST_CASE("35F Logic Board attachment, relative setters and actor queries")
{
  using Op=Operation;
  auto child=PropClass("Child");
  auto parent=PropClass("Root");
  auto& g=child.logic.behaviors.emplace_back();
  auto ops={Op::BeginPlay,Op::FindActor,Op::AttachActor,Op::SetRelative,Op::ParentActor,
            Op::RootActor,Op::ChildCount,Op::ChildActor,Op::GetRelative,Op::Tick};
  for (auto op:ops) g.nodes.emplace_back().op=op;
  g.nodes[1].findName="Rail";
  g.nodes[2].binding="Keep World";
  g.nodes[3].first.pose.position={0,3,0};
  g.wires={{0,2,2},{1,2,0},{2,3,2},{4,6,0},{5,7,0}};
  int i=0;
  for (auto source:{4,5,6,7,8}) {
    auto& var=child.logic.variables.emplace_back();
    var.name="v"+std::to_string(i++);
    var.type=DescribeCard(g.nodes[source]).output;
    auto& save=g.nodes.emplace_back();
    save.op=Op::SetVariable;
    save.type=var.type;save.componentId=var.id;
    int to=int(g.nodes.size())-1;
    g.wires.push_back({source,to,0});g.wires.push_back({9,to,2});
  }
  const auto check=CheckBehavior(g,child);
  INFO(check);
  REQUIRE(check.empty());
  auto saved=json(child).get<ActorAsset>();
  REQUIRE(saved.logic.behaviors[0].nodes[2].op==Op::AttachActor);
  Scene scene;
  scene.actors={{1,"Cab","Child"},{2,"Rail","Root"}};
  scene.actors[1].transform.position={3,4,5};
  ActorWorld world;
  auto c=WorldContext(world,scene);
  world.Begin(scene.actors,{saved,parent},c);
  auto& a=world.RuntimeTargets()[0];
  REQUIRE(a.parented);
  CHECK(a.holder==-2);
  CHECK(Close(a.Pose().position,{3,7,5}));
  world.Step(.01f,c);
  REQUIRE(a.variables.size()==5);
  for (auto& v:a.variables) CHECK(v.valid);
  CHECK(a.variables[0].actorIndex==1);
  CHECK(a.variables[1].actorIndex==1);
  CHECK(a.variables[2].number==1);
  CHECK(a.variables[3].actorIndex==0);
  CHECK(Close(a.variables[4].pose.position,{0,3,0}));
  REQUIRE(world.Attach(a,1,0,c,"Keep Relative"));
  CHECK(Close(a.Pose().position,{3,8,5}));
  REQUIRE(world.Attach(a,1,0,c,"Snap"));
  CHECK(Close(a.Pose().position,{3,5,5}));
  REQUIRE(world.Attach(a,1,0,c,"Offset",{{1,2,3}}));
  CHECK(Close(a.Pose().position,{4,7,8}));
  world.Detach(a);
  CHECK(Close(a.Pose().position,{4,7,8}));
  a.simulating=true;
  CHECK_FALSE(world.Attach(a,1,0,c,"Snap"));
}

TEST_CASE("35F fixed children, bad scale, missing parents and cycle handling")
{
  using K=LevelKind;
  Scene scene;
  scene.actors={{1,"Lift","Prop"},{2,"Broken","Prop"}};
  scene.actors[1].transform.scale.x=0;
  auto& object=scene.objects.emplace_back();
  object.id=3;object.brushType=BrushType::Standalone;
  scene.lights.emplace_back().id=4;
  scene.lights.emplace_back().id=5;
  scene.organization={{{K::Object,3},{K::Actor,1}},{{K::Light,4},{K::Object,3}},
                      {{K::Light,5},{K::Actor,2}},{{K::Actor,1},{K::Actor,22}}};
  LevelMotion m;
  m.Build(scene);
  CHECK(m.nodes.at({K::Object,3}).blocked);
  CHECK_FALSE(m.Moving({K::Light,4}));
  CHECK_FALSE(m.Moving({K::Light,5}));
  CHECK_FALSE(m.nodes.at({K::Actor,1}).parent);
  object.mobility=Mobility::Movable;
  m.Build(scene);
  CHECK(m.Moving({K::Light,4}));
  scene.organization.back().parent={K::Light,4};
  m.Build(scene);
  CHECK_FALSE(m.nodes.at({K::Actor,1}).parent);
  object.brushType=BrushType::Additive;
  m.Build(scene);
  CHECK(m.nodes.at({K::Object,3}).blocked);
}

TEST_CASE("35F simulated parent publishes the final pose and attached collision in the same step")
{
  ActorWorld world;
  Scene scene;
  auto body=PropClass("Body");
  auto& shape=std::get<MeshPart>(body.components.front());
  shape.simulatePhysics=true;
  shape.offset={};
  auto follower=PropClass("Follower");
  scene.actors={{1,"Body","Body"},{2,"Child","Follower"}};
  scene.actors[0].transform.position={0,4,0};
  scene.actors[1].transform.position={3,4,0};
  scene.lights.emplace_back().id=3;
  scene.lights.front().position={3,6,0};
  using K=LevelKind;
  scene.organization={{{K::Actor,2},{K::Actor,1}},{{K::Light,3},{K::Actor,2}}};
  auto c=WorldContext(world,scene);
  world.Begin(scene.actors,{body,follower},c);
  Physics physics;
  REQUIRE(physics.Init());
  for (int i=0;i<20;++i) {
    world.Step(1.f/60,c);
    physics.StepActors(world,1.f/60);
  }
  const float y=world.Actors()[0].Pose().position.y;
  CHECK(y<3.8f);
  CHECK(Close(world.Actors()[1].Pose().position,{3,y,0}));
  CHECK(Close(world.Motion().World({K::Light,3},{}).position,{3,y+2,0}));
  RayHit hit;
  REQUIRE(physics.Raycast({3,8,0},{0,-1,0},7,hit));
  CHECK(hit.position.y==doctest::Approx(y+1.5f));
}
