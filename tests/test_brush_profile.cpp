#include <doctest/doctest.h>
#include <engine/scene/Picking.h>
#include <manifold/manifold.h>
#include <algorithm>

using namespace cave;

TEST_CASE("37B bounded profile presets produce positive solids inside their editable box")
{
  const glm::vec3 size{4,3,2};
  for (auto kind : {ProfileKind::Extrude, ProfileKind::Wedge, ProfileKind::Roof,
                    ProfileKind::Sweep, ProfileKind::Revolve}) {
    CAPTURE(int(kind));
    auto p = BrushProfile::Preset(kind);
    std::string error;
    manifold::Manifold solid;
    REQUIRE_MESSAGE(BuildProfile(p,size,error,&solid), error);
    CHECK(solid.Volume()>0);
    CHECK(solid.NumTri()<=8192);
    CHECK(json(p).get<BrushProfile>() == p);
    if (kind == ProfileKind::Wedge) CHECK(solid.Volume() == doctest::Approx(12));
    if (kind == ProfileKind::Roof) CHECK(solid.Volume() == doctest::Approx(18));
    if (kind == ProfileKind::Extrude) CHECK(solid.Volume() == doctest::Approx(24));
    p.MirrorX();
    manifold::Manifold mirrored;
    REQUIRE_MESSAGE(BuildProfile(p,size,error,&mirrored),error);
    CHECK(mirrored.Volume()==doctest::Approx(solid.Volume()));
  }
}

TEST_CASE("37B hollow, inset, clipping and shell use world-space dimensions")
{
  const glm::vec3 size{4,3,2};
  auto p = BrushProfile::Preset(ProfileKind::Extrude);
  p.inset=.125f;
  p.wall=.25f;
  std::reverse(p.points.begin(),p.points.end());
  std::string error;
  manifold::Manifold solid;
  REQUIRE_MESSAGE(BuildProfile(p,size,error,&solid),error);
  CHECK(solid.Volume()==doctest::Approx((3.75*1.75-3.25*1.25)*3));
  p.shell=true;
  REQUIRE_MESSAGE(BuildProfile(p,size,error,&solid),error);
  CHECK(solid.Volume()==doctest::Approx(3.75*1.75*3-3.25*1.25*2.5));
  p.clip=true;
  p.clipHeight=0;
  p.clipAngle=20;
  REQUIRE_MESSAGE(BuildProfile(p,size,error,&solid),error);
  CHECK(solid.Volume()==doctest::Approx((3.75*1.75*3-3.25*1.25*2.5)*.5));
  p.wall=4;
  CHECK_FALSE(BuildProfile(p,size,error));
  p = BrushProfile::Preset(ProfileKind::Extrude);
  std::swap(p.points[0],p.points[1]);
  CHECK_FALSE(BuildProfile(p,size,error));
  p.points.resize(BrushProfile::maxPoints+1);
  CHECK_FALSE(BuildProfile(p,size,error));
  p = BrushProfile::Preset(ProfileKind::Sweep);
  p.path[1]=p.path[0];
  CHECK_FALSE(BuildProfile(p,size,error));
}

TEST_CASE("37B profile edits invalidate CSG picking, preserve ownership and retain the last good geometry")
{
  Scene scene;
  auto& o = scene.objects.emplace_back();
  o.id=scene.NewId();
  o.transform.scale={4,3,2};
  o.profile=BrushProfile::Preset(ProfileKind::Extrude);
  float t=0;
  uint32_t picked=0;
  REQUIRE(RaycastObjects(scene,{0,4,0},{0,-1,0},t,picked));
  CHECK(picked==o.id);
  o.profile.wall=.25f;
  CHECK_FALSE(RaycastObjects(scene,{0,4,0},{0,-1,0},t,picked));
  REQUIRE(RaycastObjects(scene,{1.9f,4,0},{0,-1,0},t,picked));
  CHECK(picked==o.id);
  auto previous=scene.Geometry();
  o.transform.scale.z=.2f;
  CHECK(scene.Geometry()==previous);
  CHECK_FALSE(scene.geometryError.empty());
  o.transform.scale.z=2.f;
  CHECK(scene.Geometry()==previous);
  CHECK(scene.geometryError.empty());
}
