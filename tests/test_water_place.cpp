#include <doctest/doctest.h>
#include <engine/physics/Physics.h>
#include <engine/scene/MeshData.h>
#include <engine/scene/Water.h>
#include <engine/scene/WaterPlace.h>

#include <cmath>
#include <functional>
#include <vector>

using namespace cave;

namespace {
// A made-up level: ground of a height at every place, solid below, and boxes on or in it.
struct Land {
  struct Box {
    glm::vec3 lo,hi;
  };
  std::function<float(float x,float z)> height;
  std::vector<Box> boxes;
  mutable int asked=0;

  bool In(const Box& b,glm::vec3 at) const {return at.x>b.lo.x && at.x<b.hi.x && at.z>b.lo.z && at.z<b.hi.z;}
  WaterGround Ground() const {
    WaterGround ground;
    ground.below=[this](glm::vec3 from,float reach) {
      ++asked;
      std::optional<WaterGround::Surface> best;
      const auto take=[&](float y,bool inside) {
        if (y<from.y && y>=from.y-reach && (!best || y>best->height)) best=WaterGround::Surface{y,inside};
      };
      take(height(from.x,from.z),false);
      for (const Box& b:boxes) if (In(b,from)) {
        if (from.y>b.hi.y) take(b.hi.y,false);
        else if (from.y>b.lo.y) take(b.lo.y,true);
      }
      return best;
    };
    ground.solid=[this](glm::vec3 at) {
      if (at.y<height(at.x,at.z)) return true;
      for (const Box& b:boxes) if (In(b,at) && at.y>b.lo.y && at.y<b.hi.y) return true;
      return false;
    };
    return ground;
  }
  // Walls of a room around the middle, from under the floor up, with a lid. `door`: metres of gap in the wall at +x.
  void Room(glm::vec2 inner,float tall,float door=0) {
    const float x=.5f*inner.x,z=.5f*inner.y,w=1;
    boxes.push_back({{-x-w,-1,-z-w},{x+w,tall,-z}});
    boxes.push_back({{-x-w,-1,z},{x+w,tall,z+w}});
    boxes.push_back({{-x-w,-1,-z},{-x,tall,z}});
    boxes.push_back({{x,-1,-z},{x+w,tall,-.5f*door}});
    boxes.push_back({{x,-1,.5f*door},{x+w,tall,z}});
    if (door>0) boxes.push_back({{x,2.2f,-.5f*door},{x+w,tall,.5f*door}});
    boxes.push_back({{-x-w,tall,-z-w},{x+w,tall+1,z+w}});
  }
};
bool Within(float value,float lo,float hi) {return value>=lo && value<=hi;}

// A block of a level as its collision has it.
StaticMesh Block(glm::vec3 middle,glm::vec3 size)
{
  Transform transform;
  transform.position=middle;
  transform.scale=size;
  const glm::mat4 world=ToMatrix(transform);
  const MeshData box=MakePrimitive(PrimitiveShape::Box);
  StaticMesh mesh;
  for (const Vertex& v:box.vertices) mesh.positions.push_back(glm::vec3(world*glm::vec4(v.position,1)));
  mesh.indices=box.indices;
  return mesh;
}

// A basin of 10 by 8 m on flat ground, wider than the closest look of the search: walls half a metre thick and 1.2 m
// high around x 1 to 11 and z -12 to -4. The places: its middle, a quarter of a metre from it, by a wall, in a corner.
const glm::vec2 basinPlaces[]={{6,-8},{6.25f,-8.25f},{1.9f,-7.3f},{9.87f,-10.4f}};
void CheckBasin(const WaterSpot& basin)
{
  CHECK(basin.hollow);
  CHECK(basin.middle.y==doctest::Approx(1.1f).epsilon(.005));
  CHECK(Within(basin.size.x,10,10.6f));
  CHECK(Within(basin.size.y,8,8.6f));
  CHECK(std::abs(basin.middle.x-6)<.3f);
  CHECK(std::abs(basin.middle.z+8)<.3f);
}
}  // namespace

TEST_CASE("Water put on open ground is a shallow pond around the place")
{
  Land land;
  land.height=[](float,float) {return 2.f;};
  const WaterSpot flat=FindWaterSpot({3,2,5},land.Ground());
  CHECK(!flat.hollow);
  CHECK(flat.middle==glm::vec3(3,2.3f,5));
  CHECK(flat.size==glm::vec2(8));
  // Flat ground is crossed in a line: it must not cost what a search of every square costs.
  CHECK(land.asked<6000);

  // On a slope it ends where the ground comes up through it.
  land.height=[](float x,float) {return .2f*x;};
  const WaterSpot slope=FindWaterSpot({0,0,0},land.Ground());
  CHECK(!slope.hollow);
  CHECK(slope.middle.y==doctest::Approx(.3f));
  CHECK(Within(slope.size.x,5,6.5f));
  CHECK(slope.size.y==8);
  CHECK(slope.middle.x<-.5f);

  // Where the ground ends the pond ends: beyond the edge of a level it would hang in the air.
  land.height=[](float x,float) {return x<2 ? 0.f : -100.f;};
  const WaterSpot edge=FindWaterSpot({0,0,0},land.Ground());
  CHECK(!edge.hollow);
  CHECK(edge.middle.x+.5f*edge.size.x==doctest::Approx(2));
  CHECK(edge.size.y==8);
  // Put down in the air, on a workplane far above all ground, it is the pond as asked for.
  WaterSpotRules wide;
  wide.pond=12;
  const WaterSpot air=FindWaterSpot({3,60,5},land.Ground(),wide);
  CHECK(!air.hollow);
  CHECK(air.middle.x==3);
  CHECK(air.middle.y==doctest::Approx(60.3f));
  CHECK(air.middle.z==5);
  CHECK(air.size==glm::vec2(12));
}

TEST_CASE("Water put into a hollow fills it to just below its rim")
{
  // A bowl 12 m across on a hill top: its rim is 1.5 m above its bottom and the ground falls away outside.
  Land land;
  land.height=[](float x,float z) {
    const float r=std::hypot(x,z);
    return r<6 ? 1.5f*r*r/36 : 1.5f-.5f*(r-6);
  };
  const WaterSpot bowl=FindWaterSpot({0,0,0},land.Ground());
  CHECK(bowl.hollow);
  CHECK(Within(bowl.middle.y,1.2f,1.4f));
  CHECK(Within(bowl.size.x,11,13.5f));
  CHECK(Within(bowl.size.y,11,13.5f));
  CHECK(std::hypot(bowl.middle.x,bowl.middle.z)<.6f);
  // From its slope the same water.
  const WaterSpot fromSlope=FindWaterSpot({3,land.height(3,1),1},land.Ground());
  CHECK(fromSlope.hollow);
  // Further squares have wider cells and take the lowest of their points: rather too low than over the rim.
  CHECK(Within(fromSlope.middle.y,1.f,1.4f));
  CHECK(std::hypot(fromSlope.middle.x,fromSlope.middle.z)<.8f);

  // A basin sunk into a flat floor, wider than the first squares that look at it.
  land.height=[](float x,float z) {return std::abs(x)<9 && std::abs(z)<7 ? -1.5f : 0.f;};
  const WaterSpot pool=FindWaterSpot({2,-1.5f,1},land.Ground());
  CHECK(pool.hollow);
  CHECK(pool.middle.y==doctest::Approx(-.1f));
  CHECK(Within(pool.size.x,18,20.5f));
  CHECK(Within(pool.size.y,14,16.5f));
  CHECK(std::abs(pool.middle.x)<.6f);
  CHECK(std::abs(pool.middle.z)<.6f);
}

TEST_CASE("A hollow inside a wider one is filled alone, and a pit too deep is not filled")
{
  // A bowl 1 m deep in the floor of a valley whose walls begin 100 m away.
  Land land;
  land.height=[](float x,float z) {
    const float r=std::hypot(x,z);
    return r<5 ? -1+r*r/25 : r<100 ? 0.f : .1f*(r-100);
  };
  const WaterSpot bowl=FindWaterSpot({0,-1,0},land.Ground());
  CHECK(bowl.hollow);
  CHECK(Within(bowl.middle.y,-.25f,-.05f));
  CHECK(Within(bowl.size.x,9,11.5f));

  land.height=[](float x,float z) {return std::hypot(x,z)<3 ? -15.f : 0.f;};
  const WaterSpot pit=FindWaterSpot({0,-15,0},land.Ground());
  CHECK(!pit.hollow);
  CHECK(pit.middle.y==doctest::Approx(-14.7f));
  CHECK(pit.size.x<7);
}

TEST_CASE("Rooms get water on their floor and basins in them are filled to the brim")
{
  Land land;
  land.height=[](float,float) {return 0.f;};
  land.Room({6,5},3);
  const WaterSpot room=FindWaterSpot({.1f,0,.07f},land.Ground());
  CHECK(!room.hollow);
  CHECK(room.middle.y==doctest::Approx(.3f));
  CHECK(Within(room.size.x,6,6.5f));
  CHECK(Within(room.size.y,5,5.5f));

  // A door lower than the ceiling lets the water out to the pond's width.
  Land open;
  open.height=land.height;
  open.Room({6,5},3,1);
  const WaterSpot door=FindWaterSpot({.1f,0,.07f},open.Ground());
  CHECK(!door.hollow);
  CHECK(door.middle.x+.5f*door.size.x==doctest::Approx(4.1f));
  CHECK(Within(door.size.y,5,5.5f));

  Land sunk;
  sunk.height=[](float x,float z) {return std::abs(x)<2 && std::abs(z)<1.5f ? -1.2f : 0.f;};
  sunk.Room({10,8},3);
  const WaterSpot basin=FindWaterSpot({.1f,-1.2f,.07f},sunk.Ground());
  CHECK(basin.hollow);
  CHECK(basin.middle.y==doctest::Approx(-.1f));
  CHECK(Within(basin.size.x,4,4.5f));
  CHECK(Within(basin.size.y,3,3.5f));
}

TEST_CASE("Walls of blocks hold water, a bridge does not, and a gully the far points miss carries it away")
{
  // A tub: four walls half a metre thick and one high, sunk into flat ground.
  Land tub;
  tub.height=[](float,float) {return 0.f;};
  tub.boxes={{{-2.5f,-1,-2.5f},{2.5f,1,-2}},{{-2.5f,-1,2},{2.5f,1,2.5f}},{{-2.5f,-1,-2},{-2,1,2}},{{2,-1,-2},{2.5f,1,2}}};
  const WaterSpot tubbed=FindWaterSpot({.1f,0,.07f},tub.Ground());
  CHECK(tubbed.hollow);
  CHECK(tubbed.middle.y==doctest::Approx(.9f));
  CHECK(Within(tubbed.size.x,4,4.6f));
  CHECK(Within(tubbed.size.y,4,4.6f));

  // A gully 4 m wide that runs down along +x between banks.
  Land gully;
  gully.height=[](float x,float z) {return std::abs(z)<2 ? std::min(0.f,-2-.04f*x) : 0.f;};
  CHECK(!FindWaterSpot({0,-2,0},gully.Ground()).hollow);
  // A bridge from bank to bank over it.
  gully.boxes={{{5,0,-3},{7,.4f,3}}};
  CHECK(!FindWaterSpot({0,-2,0},gully.Ground()).hollow);
  // A dam down to its bed.
  gully.boxes={{{5,-6,-3},{12,0,3}}};
  const WaterSpot dammed=FindWaterSpot({0,-2,0},gully.Ground());
  CHECK(dammed.hollow);
  CHECK(dammed.middle.y==doctest::Approx(-.1f));
  CHECK(dammed.middle.x+.5f*dammed.size.x<=12);
  CHECK(dammed.middle.x-.5f*dammed.size.x<-45);

  // A level trench 3 m wide and 400 m long that ends in the open: only the close squares see it.
  Land trench;
  trench.height=[](float x,float z) {return std::abs(z)>200 ? -30.f : std::abs(x)<1.5f ? -2.f : 0.f;};
  CHECK(!FindWaterSpot({0,-2,0},trench.Ground()).hollow);
}

TEST_CASE("A rim thicker than the points are apart holds water wherever the hollow is pointed at")
{
  // The walls reach into one another at the corners: the made-up ground has nothing where two of its boxes only touch.
  Land land;
  land.height=[](float,float) {return 0.f;};
  land.boxes={{{.5f,0,-12.5f},{11.5f,1.2f,-12}},{{.5f,0,-4},{11.5f,1.2f,-3.5f}},{{.5f,0,-12.5f},{1,1.2f,-3.5f}},{{11,0,-12.5f},{11.5f,1.2f,-3.5f}}};
  for (const glm::vec2 at:basinPlaces) {
    CAPTURE(at.x);
    CAPTURE(at.y);
    CheckBasin(FindWaterSpot({at.x,0,at.y},land.Ground()));
  }

  // A pond on open ground ends at a wall of that thickness: it does not lie through it.
  Land fence;
  fence.height=land.height;
  fence.boxes={{{.5f,0,-50},{1,1.2f,50}}};
  WaterSpotRules wide;
  wide.pond=14;
  const WaterSpot pond=FindWaterSpot({-2,0,0},fence.Ground(),wide);
  CHECK(!pond.hollow);
  CHECK(pond.middle.y==doctest::Approx(.3f));
  CHECK(pond.middle.x-.5f*pond.size.x==doctest::Approx(-9));
  CHECK(pond.middle.x+.5f*pond.size.x==doctest::Approx(.75f));
  CHECK(pond.size.y==14);
}

TEST_CASE("The ground the water search reads is what collides in a level")
{
  // The level of the scripted runs: a floor whose top is at 0, from x -16 to 16 and z -16 to 6, and the basin on it.
  Physics level;
  REQUIRE(level.Init());
  level.SetStaticMeshes({Block({0,-.5f,-5},{32,1,22}),Block({6,.6f,-12.25f},{11,1.2f,.5f}),Block({6,.6f,-3.75f},{11,1.2f,.5f}),
                         Block({.75f,.6f,-8},{.5f,1.2f,8}),Block({11.25f,.6f,-8},{.5f,1.2f,8})});
  WaterGround ground=CollidingGround(level);

  // What it says at single places: the control for the searches below.
  const auto floor=ground.below({-5,3,0},10);
  REQUIRE(floor);
  CHECK(std::abs(floor->height)<.001f);
  CHECK(!floor->inside);
  const auto wall=ground.below({.75f,3,-8},10);
  REQUIRE(wall);
  CHECK(wall->height==doctest::Approx(1.2f));
  CHECK(!wall->inside);
  // From within the floor its underside, met from the back.
  const auto under=ground.below({-5,-.5f,0},10);
  REQUIRE(under);
  CHECK(under->height==doctest::Approx(-1));
  CHECK(under->inside);
  CHECK(!ground.below({-5,3,0},2));
  CHECK(!ground.below({-30,3,0},100));
  CHECK(ground.solid({-5,-.5f,0}));
  CHECK(ground.solid({.75f,.6f,-8}));
  CHECK(!ground.solid({-5,.5f,0}));
  CHECK(!ground.solid({-5,-3,0}));

  int asked=0;
  const auto below=ground.below;
  ground.below=[&asked,below](glm::vec3 from,float reach) {
    ++asked;
    return below(from,reach);
  };
  for (const glm::vec2 at:basinPlaces) {
    CAPTURE(at.x);
    CAPTURE(at.y);
    CheckBasin(FindWaterSpot({at.x,0,at.y},ground));
  }
  // It must not cost what reading every point of every square costs.
  CHECK(asked<4*6000);

  // On the open floor a pond: it ends where the floor ends and is as wide as asked for where the floor goes on.
  WaterSpotRules wide;
  wide.pond=16;
  const WaterSpot pond=FindWaterSpot({-14.1f,0,-8.1f},ground,wide);
  CHECK(!pond.hollow);
  CHECK(pond.middle.y==doctest::Approx(.3f));
  CHECK(Within(pond.middle.x-.5f*pond.size.x,-16.25f,-16));
  CHECK(pond.middle.x+.5f*pond.size.x==doctest::Approx(-6.1f));
  CHECK(Within(pond.middle.z-.5f*pond.size.y,-16.25f,-16));
  CHECK(pond.middle.z+.5f*pond.size.y==doctest::Approx(-.1f));
}

TEST_CASE("The shore of water that is already there is found along its own axes")
{
  // A basin 20 by 8 m, turned by 30 degrees, 2 m deep in flat ground.
  WaterBody body;
  body.turnDeg=30;
  body.size={20,8};
  body.position={4,-.5f,-3};
  Land land;
  land.height=[&](float x,float z) {return body.Covers({x,z}) ? -2.f : 0.f;};
  // Asked from a place away from its middle.
  const glm::vec3 from=body.position+6.f*body.Axis(0)-2.f*body.Axis(1);
  const auto shore=FindShore(from,30,land.Ground());
  REQUIRE(shore);
  CHECK(shore->hollow);
  CHECK(shore->middle.y==-.5f);
  CHECK(glm::distance(shore->middle,body.position)<1.5f);
  CHECK(Within(shore->size.x,20,23));
  CHECK(Within(shore->size.y,8,11));
  // However deep its bed lies.
  land.height=[&](float x,float z) {return body.Covers({x,z}) ? -40.f : 0.f;};
  const auto deep=FindShore(from,30,land.Ground());
  REQUIRE(deep);
  CHECK(deep->hollow);
  CHECK(Within(deep->size.x,20,23));
  land.height=[&](float x,float z) {return body.Covers({x,z}) ? -2.f : 0.f;};
  // Over ground that is higher there is no shore to find, and over flat ground that is lower none that closes.
  CHECK(!FindShore({40,-.5f,40},0,land.Ground()));
  const auto flood=FindShore({40,.5f,40},0,land.Ground());
  REQUIRE(flood);
  CHECK(!flood->hollow);
}

TEST_CASE("A body of water knows its corners and levels give every body a number of its own")
{
  WaterBody body;
  body.position={10,2,-4};
  body.turnDeg=40;
  body.size={6,3};
  for (const glm::vec3& corner:body.Corners()) {
    CHECK(corner.y==2);
    CHECK(body.Covers(glm::vec2(corner.x,corner.z)*.999f+.001f*glm::vec2(10,-4)));
    CHECK(!body.Covers(glm::vec2(corner.x,corner.z)*1.01f-.01f*glm::vec2(10,-4)));
  }
  CHECK(body.Covers(glm::vec2(10,-4)+2.9f*glm::vec2(body.Axis(0).x,body.Axis(0).z)));
  CHECK(!body.Covers(glm::vec2(10,-4)+2.9f*glm::vec2(body.Axis(1).x,body.Axis(1).z)));

  LevelWater water;
  water.bodies.resize(5);
  water.bodies[1].id=7;
  water.bodies[3].id=7;
  water.bodies[4].id=2;
  water.Settle();
  CHECK(water.bodies[1].id==7);
  CHECK(water.bodies[4].id==2);
  for (size_t i=0;i<water.bodies.size();++i) {
    CHECK(water.bodies[i].id!=0);
    for (size_t j=0;j<i;++j) CHECK(water.bodies[i].id!=water.bodies[j].id);
    CHECK(water.Find(water.bodies[i].id)==&water.bodies[i]);
  }
}
