// Life in a level: stairs with weight, ways over the ground, people who do not walk into each other.
#include <doctest/doctest.h>

#include <engine/physics/Physics.h>
#include <engine/scene/MeshData.h>
#include <engine/scene/Types.h>
#include <game/MoveSettings.h>
#include <game/WalkGrid.h>
#include <game/Walking.h>

#include <cmath>
#include <vector>

using namespace cave;

namespace {
StaticMesh Block(glm::vec3 low,glm::vec3 high)
{
  Transform t;
  t.position=(low+high)*.5f;
  t.scale=high-low;
  const auto m=ToMatrix(t);
  const auto data=MakePrimitive(PrimitiveShape::Box);
  StaticMesh s;
  for (const auto& v:data.vertices) s.positions.push_back(glm::vec3(m*glm::vec4(v.position,1)));
  s.indices=data.indices;
  return s;
}
struct World {
  Physics physics;
  std::vector<StaticMesh> all;
  World() { REQUIRE(physics.Init()); }
  void Done() { physics.SetStaticMeshes(all); }
};
PlayerDims Dims()
{
  ActorAsset a;
  auto m=PersonMovement();
  m.capsule.height=1.8f;
  a.components={m};
  return PlayerDimsOf(a);
}
} // namespace

TEST_CASE("A person with weight walks up stairs without stopping")
{
  for (const auto& [rise,going]:{std::pair{.18f,.30f},{.22f,.22f},{.15f,.35f}}) for (float speed:{1.6f,3.7f}) for (float start:{0.f,.13f,.31f,.47f}) {
    CAPTURE(start);
    CAPTURE(rise);
    CAPTURE(speed);
    World w;
    w.all.push_back(Block({-5,-1,-20},{5,0,20}));
    for (int i=0;i<10;++i) w.all.push_back(Block({-1,0,-2-going*(i+1)},{1,rise*(i+1),-2-going*i}));
    w.all.push_back(Block({-1,0,-12},{1,rise*10,-2-going*10}));
    w.Done();
    const auto dims=Dims();
    const auto settings=PersonMovement();
    w.physics.CreateCharacter(dims,{0,0,start});
    WalkBody body;
    const float dt=1.f/60;
    float slowest=1e9f;
    for (int i=0;i<60*8 && w.physics.CharacterFeet().z>-2-going*10-.5f;++i) {
      const bool ground=w.physics.CharacterOnGround();
      const auto wish=body.Weigh({0,0,-speed},settings.walk,ground,true,dt);
      const auto before=w.physics.CharacterFeet();
      w.physics.UpdateCharacter(dt,wish,false,dims,1,false,AirOf(settings));
      const auto delta=w.physics.CharacterFeet()-before;
      body.Settle(delta,ground && w.physics.CharacterOnGround(),dims.stepHeight,dt);
      if (i>60) slowest=std::min(slowest,glm::length(body.walk));
    }
    CHECK(w.physics.CharacterFeet().y==doctest::Approx(rise*10).epsilon(.03));
    CHECK(slowest>speed*.45f);
  }
}

TEST_CASE("Ways lead around walls, up stairs and never over a ledge")
{
  World w;
  w.all.push_back(Block({-10,-1,-10},{10,0,10}));
  w.all.push_back(Block({-4,0,-.2f},{4,3,.2f}));          // a wall in the way
  for (int i=0;i<10;++i) w.all.push_back(Block({6,0,-1-.3f*i-.3f},{8,.18f*(i+1),-1-.3f*i}));
  w.all.push_back(Block({4,0,-8},{9,1.8f,-4}));           // a deck behind the stairs, 1.8 m high
  w.Done();
  WalkGrid grid(w.physics);
  const WalkGrid::Body body;
  const auto find=[&](glm::vec3 from,glm::vec3 to) {
    WalkGrid::Search s;
    grid.Begin(s,from,to,body);
    for (int i=0;i<2000 && s.state==WalkGrid::Search::Busy;++i) grid.Go(s,200);
    return s;
  };
  auto around=find({0,0,3},{0,0,-3});
  REQUIRE(around.state==WalkGrid::Search::Found);
  CHECK(around.whole);
  CHECK(around.way.size()<8);
  float length=0;
  glm::vec3 at(0,0,3);
  bool beside=false;
  for (const auto& p:around.way) {
    for (float t=0;t<=1;t+=.05f) {
      const auto q=glm::mix(at,p,t);
      CHECK_FALSE((std::abs(q.x)<4.2f && std::abs(q.z)<.4f));
      beside|=std::abs(q.x)>4.2f;
    }
    length+=glm::distance(at,p);
    at=p;
  }
  CHECK(beside);
  CHECK(length<13);
  auto up=find({0,0,-3},{6.5f,1.8f,-6});
  REQUIRE(up.state==WalkGrid::Search::Found);
  CHECK(up.whole);
  CHECK(up.way.back().y==doctest::Approx(1.8f).epsilon(.05));
  // Nobody can come up on an island in the air: she goes as near as she can and stays on the ground.
  auto off=find({0,0,3},{0,0,40});
  CHECK_FALSE(off.whole);
  for (const auto& p:off.way) CHECK(p.z<10);
  float y=0;
  CHECK_FALSE(grid.At({0,0,10.3f},body,y));
}

TEST_CASE("People stop at each other and walk through the box of their own actor")
{
  World w;
  w.all.push_back(Block({-10,-1,-10},{10,0,10}));
  w.Done();
  const auto dims=Dims();
  w.physics.CreateCharacter(dims,{0,0,0});
  const int other=w.physics.AddPerson(dims,{0,0,-2},7);
  CHECK(other!=Physics::kPlayer);
  for (int i=0;i<120;++i) {
    w.physics.UpdateCharacter(1.f/60,{0,0,-2},false,dims,1,false,{});
    w.physics.UpdateCharacter(1.f/60,{0,0,0},false,dims,1,false,{},other);
  }
  CHECK(glm::distance(w.physics.CharacterFeet(),w.physics.CharacterFeet(other))>dims.radius*1.8f);
  CHECK(w.physics.CharacterOnGround(other));
  w.physics.RemovePerson(other);
  for (int i=0;i<120;++i) w.physics.UpdateCharacter(1.f/60,{0,0,-2},false,dims,1,false,{});
  CHECK(w.physics.CharacterFeet().z<-4);
}
