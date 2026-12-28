#include <carver/SurfaceBrush.h>
#include <doctest/doctest.h>

using namespace cave::carver;

namespace {
using DabResult=SculptField::Result;
SculptField MakeLayer(float pitch=.25f)
{
  SculptLayer layer;
  layer.spacing=pitch;
  return SculptField(layer);
}

// Use a fresh lookup for every dab, just as the editor samples the draft.
template<class Source>
DabResult Dab(SculptField& field,const SurfaceBrush& b,Source source)
{
  return SculptDab(field,b,SculptLayer::limit,[&](glm::vec3 p){return source(p)+field.Sample(p);});
}
float Ground(glm::vec3 p) { return -p.y; }
float Ridge(glm::vec3 p) { return -std::abs(p.x)-p.y; }
}

TEST_CASE("3D smoothing relaxes a ridge repeatedly within a single draft")
{
  auto field=MakeLayer();
  SurfaceBrush b;
  b.tool=10;
  b.strength=.8f;
  REQUIRE(Dab(field,b,Ridge)==DabResult::Changed);
  const float first=field.Sample({0,0,0});
  CHECK(first<-.08f);
  REQUIRE(Dab(field,b,Ridge)==DabResult::Changed);
  CHECK(field.Sample({0,0,0})<first);
  CHECK(field.Sample({2,0,0})==0);
}

TEST_CASE("Surface Smooth keeps slopes and honors direction, passes and preservation")
{
  auto field=MakeLayer();
  SurfaceBrush b;
  b.tool=10;
  b.strength=1;
  b.normal=glm::normalize(glm::vec3(-.5f,1,.25f));
  CHECK(Dab(field,b,[](glm::vec3 p){return .5f*p.x-p.y-.25f*p.z;})==DabResult::NoChange);
  CHECK(field.Empty());
  b.normal={0,1,0};
  auto offset=[&](int mode,int passes,float preserve,bool valley) {
    auto layer=MakeLayer();
    b.mode=mode;
    b.iterations=passes;
    b.preserve=preserve;
    Dab(layer,b,[=](glm::vec3 p){return (valley?1.f:-1.f)*std::abs(p.x)-p.y;});
    return layer.Sample({0,0,0});
  };
  const float relaxed=offset(1,6,0,false);
  CHECK(relaxed<offset(1,1,0,false));
  CHECK(relaxed<offset(1,6,1,false));
  CHECK(offset(2,6,0,false)==0);
  CHECK(offset(1,6,0,true)==0);
  CHECK(offset(2,6,0,true)==doctest::Approx(-relaxed));
}

TEST_CASE("Raise and Lower move the ground up and down, and a wall out and in")
{
  const auto wall=[](glm::vec3 p){return -p.x;};
  SurfaceBrush b;
  for (const int tool:{0,1}) {
    b.tool=tool;
    b.normal={0,1,0};
    b.axis=RaiseAxis(b.normal,b.normal);
    CHECK(b.axis==glm::vec3(0,1,0));
    auto ground=MakeLayer();
    REQUIRE(Dab(ground,b,Ground)==DabResult::Changed);
    CHECK((ground.Sample({0,0,0})>0)==(tool==0));
    b.normal={1,0,0};
    b.axis={0,1,0};
    auto still=MakeLayer();
    CHECK(Dab(still,b,wall)==DabResult::NoChange);
    b.axis=RaiseAxis(b.normal,b.normal);
    auto field=MakeLayer();
    REQUIRE(Dab(field,b,wall)==DabResult::Changed);
    CHECK((field.Sample({0,0,0})>0)==(tool==0));
  }
  // The stroke stays what it was when it began, also where the ground turns into a wall.
  CHECK(RaiseAxis({0,1,0},{1,0,0})==glm::vec3(0,1,0));
  CHECK(RaiseAxis({1,0,0},{0,1,0})==glm::vec3(0,1,0));
}

TEST_CASE("Surface brushes stay on the picked sheet of a thin wall")
{
  SurfaceBrush b;
  b.normal={1,0,0};
  b.tool=2;
  const auto slab=[](glm::vec3 p){return std::min(-p.x,p.x+.375f);};
  auto field=MakeLayer();
  REQUIRE(Dab(field,b,slab)==DabResult::Changed);
  CHECK(field.Sample({0,0,0})>0);
  CHECK(field.Sample({-.375f,0,0})==0);
  CHECK(field.Sample({-.5f,0,0})==0);

  auto vertical=MakeLayer();
  b.tool=0; // world up runs parallel to this wall
  CHECK(Dab(vertical,b,slab)==DabResult::NoChange);
  b.axis={1,0,0}; // same gesture in an object frame rotated onto X
  REQUIRE(Dab(vertical,b,slab)==DabResult::Changed);
  CHECK(vertical.Data().blocks==field.Data().blocks);
}

TEST_CASE("The picked sheet does not move a second front-facing sheet across a gap")
{
  auto field=MakeLayer();
  SurfaceBrush b;
  b.tool=2;
  b.radius=1.5f;
  auto shelves=[](glm::vec3 p){return std::max(std::min(-p.y,p.y+.375f),-.875f-p.y);};
  REQUIRE(Dab(field,b,shelves)==DabResult::Changed);
  CHECK(field.Sample({0,0,0})>0);
  CHECK(field.Sample({0,-.875f,0})==0);
}

TEST_CASE("Smoothing rejects a missing diagonal sample without publishing a partial edit")
{
  auto field=MakeLayer();
  SurfaceBrush b;
  b.tool=10;
  b.normal=glm::normalize(glm::vec3(-.5f,1,.25f));
  auto missing=[](glm::vec3 p){return p.x==.25f && p.y==.25f ? 1.e9f : Ridge(p);};
  CHECK(Dab(field,b,missing)==DabResult::NoChange);
  CHECK(field.Empty());
}

TEST_CASE("Surface shaping moves the existing zero set, with bounded work and atomic rejection")
{
  SurfaceBrush b;
  for (int tool:{0,1,2,3,6,7,8}) {
    auto field=MakeLayer();
    b.tool=tool;
    b.plane=.15f;
    REQUIRE(Dab(field,b,Ground)==DabResult::Changed);
    CHECK(field.Sample({0,0,0})*(tool==1 || tool==3?-1.f:1.f)>0);
    CHECK(field.Sample({1.5f,0,0})==0);
  }

  auto fine=MakeLayer(.005f);
  b.tool=0;
  b.radius=32.f;
  int samples=0;
  CHECK(SculptDab(fine,b,0,[&](glm::vec3 p){++samples;return Ground(p);})==DabResult::Full);
  CHECK(samples<=15*15*15);
  CHECK(fine.Empty());
  REQUIRE(Dab(fine,b,Ground)==DabResult::Changed);
  CHECK(fine.Data().blocks.front().level>0);
  CHECK(fine.Sample({0,0,0})>0);
}

TEST_CASE("Noise is deterministic in the chosen sculpt frame")
{
  SurfaceBrush b;
  b.tool=9;
  b.center={-.62f,0,.5f};
  auto a=MakeLayer(), same=MakeLayer(), different=MakeLayer();
  REQUIRE(Dab(a,b,Ground)==DabResult::Changed);
  REQUIRE(Dab(same,b,Ground)==DabResult::Changed);
  CHECK(a.Data().blocks==same.Data().blocks);
  ++b.seed;
  REQUIRE(Dab(different,b,Ground)==DabResult::Changed);
  CHECK(a.Data().blocks!=different.Data().blocks);
}
