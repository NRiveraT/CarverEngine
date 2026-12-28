// Persons: the person file, moves on another body, feet that stand, changes without a jump, falling and the player of a level.
#include <doctest/doctest.h>

#include <engine/Paths.h>
#include <engine/physics/Physics.h>
#include <engine/scene/AnimBoard.h>
#include <engine/scene/Content.h>
#include <engine/scene/MeshData.h>
#include <engine/scene/Motion.h>
#include <engine/scene/Scene.h>
#include <game/Gameplay.h>
#include <game/Person.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>

using namespace cave;

namespace {
// A person on an endless floor, moved by the test instead of physics.
struct Stage {
  Scene scene;
  ActorAsset actor;
  PlayerLogic logic;
  LogicContext context;
  glm::vec3 feet{0};
  float yaw=0,speed=0,rise=0,dt=1.f/60;
  bool ground=true;

  explicit Stage(const std::string& person)
  {
    std::string error;
    REQUIRE_MESSAGE(MakePerson(person,error),error);
    REQUIRE(LoadActor((ProjectRoot()/"assets"/(person+".actor.json")).string(),actor,&error));
    REQUIRE_MESSAGE(AttachContent(scene,ReadContent(PersonId(person)),error),error);
    context.scene=&scene;
    context.playerFrames=true;
  }
  const MeshPart& Body() const
  {
    for (const auto& c:logic.State().asset.components) if (auto* m=std::get_if<MeshPart>(&c)) return *m;
    throw std::runtime_error("no body");
  }
  const Skeleton& Rig() const { return *FindModel(scene,Body().model)->Geometry()->skin; }
  // Where a bone is now, in the space of the model: the palette takes the resting bone there.
  std::vector<glm::vec3> Joints() const
  {
    const auto& rig=Rig();
    const auto& palette=*Body().pose.solved;
    std::vector<glm::vec3> out;
    for (size_t i=0;i<rig.joints.size();++i) out.push_back(glm::vec3(palette[i]*glm::vec4(glm::vec3(glm::inverse(rig.joints[i].inverseBind)[3]),1)));
    return out;
  }
  void Step()
  {
    logic.Step(actor,dt,context);
    auto& state=logic.MutableState();
    const float a=glm::radians(yaw);
    feet+=glm::vec3(-std::sin(a),0,-std::cos(a))*speed*dt+glm::vec3(0,rise*dt,0);
    Walk(state,feet,ground,dt);
    const auto body=ToMatrix({feet,{0,yaw,0}});
    PoseBodies(state,scene,body,&body,{},dt);
  }
  // Speeds up, brakes and turns like the player does.
  void Go(float wanted,float turned,float seconds)
  {
    for (float t=0;t<seconds;t+=dt) {
      yaw+=std::clamp(turned-yaw,-540*dt,540*dt);
      speed+=std::clamp(wanted-speed,-11*dt,7.5f*dt);
      Step();
    }
  }
};

StaticMesh Block(glm::vec3 center,glm::vec3 size)
{
  Transform t;
  t.position=center;
  t.scale=size;
  const auto m=ToMatrix(t);
  const auto data=MakePrimitive(PrimitiveShape::Box);
  StaticMesh s;
  for (const auto& v:data.vertices) s.positions.push_back(glm::vec3(m*glm::vec4(v.position,1)));
  s.indices=data.indices;
  return s;
}
} // namespace

// One case, because its parts share the imported files of a person.
TEST_CASE("A level with several persons finds them on a computer that never made them")
{
  Scene scene;
  for (const char* who:{"builder","medic"}) {
    ModelAsset m;
    m.assetId=PersonId(who);
    m.name=who;
    m.revision=who==std::string("builder")?"1":"2"; // made by somebody else
    scene.models.push_back(m);
  }
  PreparePersons(scene,{},{});
  for (const auto& m:scene.models) {
    INFO(m.name);
    CHECK(m.Geometry());
    CHECK(!m.slots.empty());
  }
}

TEST_CASE("A person from a text file walks, turns and jumps with feet that stand")
{
  for (const char* person:{"builder","medic"}) {
    CAPTURE(person);
    Stage s(person);
    s.Step();
    const auto& rig=s.Rig();
    // The moves were made for one body and are fitted to every other one.
    const auto gait=[&](const char* clip) {
      const auto* c=rig.FindClip(clip);
      REQUIRE(c);
      return rig.GaitOf(*c);
    };
    CHECK(gait("idle").speed<.05f);
    CHECK(gait("walk").speed>1.1f);
    CHECK(gait("walk").speed<1.7f);
    CHECK(gait("run").speed>2.6f);
    CHECK(gait("run").speed<3.9f);

    for (const float dt:{1.f/60,1.f/30,1.f/20}) {
      CAPTURE(dt);
      s.dt=dt;
      s.speed=0;
      s.Go(0,s.yaw,1);
      s.Go(1.6f,s.yaw,1.5f);
      s.Go(3.7f,s.yaw,1.5f);
      s.Go(3.7f,s.yaw+180,1.5f);
      s.Go(0,s.yaw,1.5f);
      CHECK(s.Body().body->Slide()<.002f);
    }

    // Whatever is played next, no joint jumps: from one picture to the next none goes faster than a running foot.
    s.dt=1.f/60;
    s.Go(3.7f,s.yaw,1);
    auto before=s.Joints();
    float most=0;
    const auto look=[&](int pictures) {
      for (int i=0;i<pictures;++i) {
        s.Step();
        const auto now=s.Joints();
        for (size_t k=0;k<now.size();++k) most=std::max(most,glm::distance(now[k],before[k]));
        before=now;
      }
    };
    look(30);
    CHECK(most<.13f);
    const int changes=s.Body().pose.changes;
    s.ground=false;
    for (int i=0;i<50;++i) {
      s.rise=4.2f-9.81f*i/60;
      look(1);
    }
    s.rise=0;
    s.ground=true;
    look(40);
    CHECK(s.Body().pose.changes>=changes+2);
    CHECK(most<.19f);  // metres per picture, a kick while running gets to .12
  }
}

TEST_CASE("Falling begins with a jump or a real drop and ends on the ground")
{
  ActorState a;
  const float dt=1.f/60;
  Walk(a,{0,0,0},true,dt);
  // Down a kerb of 5 cm: the ground is missing for a moment, that is no fall.
  float y=0;
  for (int i=1;y>-.05f;++i) {
    y=std::max(-.05f,-.5f*9.81f*(i*dt)*(i*dt));
    Walk(a,{0,y,0},y<=-.05f,dt);
    CHECK_FALSE(a.going.Falling());
    CHECK_FALSE(a.going.landed);
  }
  // A jump falls from its first moment on, also at the top where nothing moves.
  const float start=y;
  int landings=0;
  for (int i=1;i<200;++i) {
    const float t=i*dt,h=4.2f*t-.5f*9.81f*t*t;
    Walk(a,{0,start+std::max(0.f,h),0},h<=0,dt);
    CHECK(a.going.Falling()==(h>0));
    landings+=a.going.landed;
  }
  CHECK(landings==1);
}

TEST_CASE("A jump counts a moment after the edge, and the camera arm stops at a wall")
{
  Physics physics;
  physics.Init();
  physics.SetStaticMeshes({Block({0,-.5f,0},{40,1,40}),Block({0,.5f,0},{4,1,4}),Block({0,1.5f,9},{8,3,.2f})});
  PlayerDims dims;
  for (const bool late:{false,true}) {
    physics.CreateCharacter(dims,{0,1.02f,0});
    int air=0;
    for (int i=0;i<240 && air<4;++i) {
      physics.UpdateCharacter(1.f/60,{0,0,-dims.walkSpeed},false,dims);
      air=physics.CharacterOnGround()?0:air+1;
    }
    REQUIRE(air==4);
    const float edge=physics.CharacterFeet().y;
    physics.UpdateCharacter(1.f/60,{0,0,-dims.walkSpeed},true,dims,1,late);
    float top=edge;
    for (int i=0;i<40;++i) {
      physics.UpdateCharacter(1.f/60,{0,0,-dims.walkSpeed},false,dims);
      top=std::max(top,physics.CharacterFeet().y);
    }
    if (late) CHECK(top>edge+.7f*dims.jumpHeight);
    else CHECK(top<edge+.02f);
  }
  // The ball of .18 m touches the wall whose near side is at 8.9 m.
  CHECK(physics.SphereWay({0,1.5f,6},{0,0,1},5,.18f)==doctest::Approx(2.72f).epsilon(.01));
  CHECK(physics.SphereWay({0,1.5f,6},{0,0,-1},2,.18f)==doctest::Approx(2));
  physics.Shutdown();
}

TEST_CASE("A level names its player, and a person file says what is wrong with it")
{
  const auto folder=std::filesystem::temp_directory_path()/"carver_people_test";
  std::filesystem::remove_all(folder);  // files of an earlier version of this test
  std::filesystem::create_directories(folder);
  const auto usual=(folder/"player.actor.json").string(),level=(folder/"a.scene.json").string();
  std::string error;
  auto player=MakeDefaultPlayer();
  REQUIRE(SaveActor(usual,player,&error));
  REQUIRE(SaveActor((folder/"diver.actor.json").string(),player,&error));
  Scene scene;
  CHECK(LevelPlayerPath(usual,scene)==usual);
  scene.playerActor="diver";
  REQUIRE(SaveScene(level,scene,&error));
  Scene back;
  REQUIRE(LoadScene(level,back,&error));
  CHECK(back.playerActor=="diver");
  CHECK(std::filesystem::path(LevelPlayerPath(usual,back)).filename()=="diver.actor.json");
  CHECK(PlayerFiles(usual)==std::vector<std::string>{"diver"});
  // A player that is gone, or a name that leaves the folder: the usual one plays.
  for (const char* name:{"nobody","../diver","a/b"}) {
    back.playerActor=name;
    CHECK(LevelPlayerPath(usual,back)==usual);
  }
  PersonFile person;
  CHECK_FALSE(LoadPerson("nobody",person,error));
  CHECK(error.find("builder")!=std::string::npos);
  CHECK_FALSE(LoadPerson("../builder",person,error));
  CHECK(LoadPerson("builder",person,error));
  CHECK(PersonId("builder")==PersonId("builder"));
  CHECK(PersonId("builder")!=PersonId("medic"));
}

TEST_CASE("A new person gets a free file, and one who is taken away comes back unchanged")
{
  CHECK(FreePersonFile("Builder")=="builder2");
  PersonFile person,back;
  std::string error;
  REQUIRE(LoadPerson("builder",person,error));
  CHECK(PersonOf(PersonId("builder"))=="builder");
  CHECK(PersonOf(std::string("123")).empty());
  person.name="Test Person 7731";
  const auto file=FreePersonFile(person.name);
  CHECK(file.starts_with("test_person_7731"));
  REQUIRE(SavePerson(file,person,error));
  CHECK(FreePersonFile(person.name)!=file);
  REQUIRE(RetirePerson(file,error));
  CHECK_FALSE(LoadPerson(file,back,error));
  CHECK(FreePersonFile(person.name)!=file);  // her place is kept
  REQUIRE(ReturnPerson(file,error));
  REQUIRE(LoadPerson(file,back,error));
  CHECK(json(back)==json(person));
  std::filesystem::remove(ProjectRoot()/"assets"/"people"/(file+".person.json"));
}

TEST_CASE("Something that is off comes back without a jump and never swings over")
{
  Decay d;
  d.x={1,0,0};
  d.v={3,0,0};
  float last=1,speed=3;
  for (int i=0;i<240;++i) {
    d.Step(.05f,1.f/120);
    CHECK(std::abs((d.x.x-last)*120-speed)<4);
    CHECK(d.x.x>=0);
    last=d.x.x;
    speed=d.v.x;
  }
  CHECK(last<1e-4f);
  // The same after one large step as after many small ones.
  Decay a,b;
  a.x=b.x={.3f,-.2f,.1f};
  a.v=b.v={1,2,-1};
  a.Step(.07f,.2f);
  for (int i=0;i<20;++i) b.Step(.07f,.01f);
  CHECK(glm::distance(a.x,b.x)<1e-4f);
}

TEST_CASE("Boards start a move on a layer and hear of its marks and its end once")
{
  Stage stage("builder");
  auto& graph=stage.actor.logic.behaviors.emplace_back();
  const auto node=[&](Operation op,const char* target) {
    auto& n=graph.nodes.emplace_back();
    n.op=op;
    n.target=target;
  };
  node(Operation::BeginPlay,"");
  node(Operation::PlayMove,"punch");
  node(Operation::Print,"started");
  node(Operation::Print,"half");
  node(Operation::Print,"over");
  node(Operation::OnMark,"half");
  node(Operation::Print,"mark");
  graph.nodes[1].binding="upper body";
  graph.nodes[1].value=.1f;
  graph.nodes[1].first.number=1;
  graph.nodes[1].marks={{"half",.5f}};
  graph.wires={{0,1,2},{1,2,2,511,0},{1,3,2,511,2},{1,4,2,511,1},{5,6,2}};
  REQUIRE_MESSAGE(CheckBehavior(graph,stage.actor).empty(),CheckBehavior(graph,stage.actor));
  stage.Go(1.4f,0,4);
  const auto count=[&](const std::string& word) {
    return std::count_if(stage.logic.Log().begin(),stage.logic.Log().end(),[&](const std::string& line){return line.ends_with(": "+word);});
  };
  CHECK(count("started")==1);
  CHECK(count("half")==1);
  CHECK(count("mark")==1);
  CHECK(count("over")==1);
  // Meanwhile the legs walked, and their feet were heard.
  CHECK(stage.Body().run.layers[0].state==0);
}
