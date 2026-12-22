#include <doctest/doctest.h>
#include <live/ArrangeLevel.h>
#include <cmath>

using namespace cave;
using namespace cave::carver;

namespace {
Shape CurvedPath(ShapePreset preset)
{
  auto s=MakeShapePreset(preset);
  s.pathPoints={{0,0,0},{8,2,-5}};
  s.terrain.overrides.resize(2);
  auto& a=s.terrain.overrides[0];
  auto& b=s.terrain.overrides[1];
  a.bezier=b.bezier=true;
  a.outgoing={1,.5f,-4};
  b.incoming={-5,-1,1};
  // A handle can be authored without overriding its local cross-section.
  b.enabled=true;
  b.profile={4,1,2,15};
  b.height=6;
  return s;
}

glm::vec3 CurvePoint(const Shape& s,float u)
{
  return SplinePosition(s.pathPoints,s.terrain,false,0,u);
}
} // namespace

TEST_CASE("37E nonuniform path scaling carries both Bezier offsets and the underground section")
{
  Scene scene;
  Layout layout;
  auto path=CurvedPath(ShapePreset::Path);
  path.id=layout.NewId();
  layout.shapes.push_back(path);
  LevelSelection selected;
  selected.Pick({LevelKind::Shape,path.id});
  LevelCommands edit{scene,layout};
  const glm::vec3 scale(2,.5f,3);
  edit.TransformSet(selected,{},{},glm::mat3(1.f),scale);
  const auto& scaled=layout.shapes.front();
  REQUIRE(scaled.terrain.overrides.size()==2);
  CHECK_FALSE(scaled.terrain.overrides.front().enabled);
  CHECK(scaled.terrain.overrides.front().outgoing==scale*path.terrain.overrides.front().outgoing);
  CHECK(scaled.terrain.overrides.back().incoming==scale*path.terrain.overrides.back().incoming);
  CHECK(SplineDimensions(scaled,1)==glm::vec3(8,3,15));
  for (float u:{.1f,.5f,.85f})
    CHECK(glm::distance(CurvePoint(scaled,u),scale*CurvePoint(path,u))<1.e-5f);
  const auto saved=json(scaled).get<Shape>();
  CHECK(glm::distance(CurvePoint(saved,.37f),CurvePoint(scaled,.37f))<1.e-5f);
}

TEST_CASE("37E mirrored surface curves reflect around a world pivot without reversing their controls")
{
  const std::vector<ActorAsset> assets;
  const glm::vec3 pivot(-1,5,3);
  for (int axis=0;axis<3;++axis) {
    CAPTURE(axis);
    Scene scene;
    Layout layout;
    auto path=CurvedPath(ShapePreset::SurfacePath);
    path.id=layout.NewId();
    path.pos={4,2,-7};
    path.rotationDeg={7,-32,11};
    path.terrain.profile={5,2,3,-9};
    layout.shapes.push_back(path);
    LevelSelection selected;
    selected.Pick({LevelKind::Shape,path.id});
    ArrangeLevel arrange{{scene,layout},assets};
    REQUIRE(arrange.Mirror(selected,axis,pivot));
    const auto& mirrored=layout.shapes.front();
    ShapeFrame a,b;
    REQUIRE(ShapeFrameOf(layout,path,a));
    REQUIRE(ShapeFrameOf(layout,mirrored,b));
    for (float u:{0.f,.22f,.57f,1.f}) {
      auto expected=a.ToWorld(CurvePoint(path,u));
      expected[axis]=2.f*pivot[axis]-expected[axis];
      CHECK(glm::distance(b.ToWorld(CurvePoint(mirrored,u)),expected)<1.e-4f);
    }
    REQUIRE(mirrored.terrain.overrides.size()==2);
    const auto& end=mirrored.terrain.overrides.back().profile;
    CHECK(end.bankDeg==-15.f);
    CHECK(end.left==(axis==1?1.f:2.f));
    CHECK(end.right==(axis==1?2.f:1.f));
    CHECK(mirrored.terrain.profile.bankDeg==9.f);
    CHECK(mirrored.terrain.profile.left==(axis==1?2.f:3.f));
  }
}

TEST_CASE("37E track copies use cumulative distance and banked orthonormal frames")
{
  const auto curve=CurvedPath(ShapePreset::SurfacePath);
  std::vector<SplineSample> line;
  for (int j=0;j<=12;++j) {
    const float u=float(j)/12.f;
    auto& s=line.emplace_back();
    s.p=CurvePoint(curve,u);
    s.bankDeg=15.f*u;
  }
  BankSpline(line);
  REQUIRE(line.back().dist>glm::distance(line.front().p,line.back().p));
  const auto halfway=SplineAt(line,line.back().dist*.5f);
  // Unevenly spaced controls distinguish distance from curve parameter.
  CHECK(glm::distance(halfway.p,CurvePoint(curve,.5f))>.1f);
  const auto within=SplineAt(line,glm::mix(line[4].dist,line[5].dist,.25f));
  CHECK(glm::distance(within.p,glm::mix(line[4].p,line[5].p,.25f))<1.e-5f);
  CHECK(SplineAt(line,-1.f).p==line.front().p);
  CHECK(SplineAt(line,line.back().dist+1.f).p==line.back().p);

  Scene scene;
  Layout layout;
  const std::vector<ActorAsset> assets;
  const glm::vec3 pivot(10,1,5);
  auto& source=scene.objects.emplace_back();
  source.id=scene.NewId();
  source.brushType=BrushType::Standalone;
  source.transform.position=pivot;
  LevelSelection selected;
  selected.Pick({LevelKind::Object,source.id});
  ArrangeLevel arrange{{scene,layout},assets};
  const glm::vec2 offset(.25f,1.f);
  REQUIRE(arrange.Repeat(selected,5,{},0,pivot,1,line,true,offset));
  REQUIRE(scene.objects.size()==6);
  CHECK(scene.objects.front().transform.position==pivot);
  for (int i=0;i<5;++i) {
    const auto f=SplineAt(line,line.back().dist*(float(i)/4.f));
    const auto& tr=scene.objects[i+1].transform;
    const auto axes=RotationMatrix(tr.rotationDeg);
    CHECK(glm::distance(tr.position,f.p+offset.x*f.b+offset.y*f.n)<1.e-4f);
    CHECK(glm::distance(axes[0],f.b)<1.e-4f);
    CHECK(glm::distance(axes[1],f.n)<1.e-4f);
    CHECK(glm::distance(axes[2],-f.t)<1.e-4f);
    CHECK(std::abs(glm::determinant(glm::mat3(f.b,f.n,-f.t))-1.f)<1.e-5f);
  }
}

TEST_CASE("37E legacy curves retain Catmull-Rom and straight two-point paths")
{
  auto path=MakeShapePreset(ShapePreset::Path);
  path.pathPoints={{-1,0,0},{0,0,0},{0,0,1},{-1,0,1}};
  json legacy=path;
  legacy.erase("terrain");
  const auto restored=legacy.get<Shape>();
  REQUIRE(restored.pathPoints.size()==4);
  CHECK(restored.terrain.overrides.empty());
  CHECK(SplineSteps(restored.terrain,4)==6);
  const auto mid=SplinePosition(restored.pathPoints,restored.terrain,false,1,.5f);
  CHECK(glm::distance(mid,glm::vec3(.125f,0,.5f))<1.e-5f);
  const auto seam=SplinePosition(restored.pathPoints,restored.terrain,true,3,1.f);
  CHECK(glm::distance(seam,restored.pathPoints.front())<1.e-5f);
  path.pathPoints={{0,0,0},{0,4,0}};
  CHECK(SplineSteps(path.terrain,2)==1);
  const auto segments=PathSegments(path);
  REQUIRE(segments.size()==1);
  CHECK(glm::distance(segments.front().pos,glm::vec3(0,2,0))<1.e-5f);
}

TEST_CASE("37E repeated points leading into a vertical span keep finite array frames")
{
  std::vector<SplineSample> line(4);
  line[0].p={0,0,0};
  line[1].p={1,0,0};
  line[2].p=line[1].p;
  line[3].p={1,3,0};
  BankSpline(line);
  for (const auto& frame:line)
    CHECK(std::abs(glm::determinant(glm::mat3(frame.b,frame.n,-frame.t))-1.f)<1.e-5f);
}
