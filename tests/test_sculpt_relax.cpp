#include <doctest/doctest.h>
#include <carver/SculptKernel.h>
#include <carver/Sdf.h>

#include <stdexcept>

using namespace cave::carver;

TEST_CASE("Sculpt Smooth respects slope, strength, iterations and adjustment direction")
{
  struct Ground {
    float bend;
    float Eval(glm::vec3 p) const {return bend*(p.x*p.x+p.z*p.z)+.05f*p.z-p.y;}
  };
  auto offset=[](float c,int passes,int mode,float preserve,float strength) {
    Primitive stamp;
    if (!MakeSmoothPatch(Ground{c},{},glm::mat3(1.f),1.f,strength,.2f,passes,preserve,mode,stamp))
      return 0.f;
    return glm::unpackSnorm2x16(stamp.relax[relax::count/2]).y;
  };
  CHECK(offset(0,5,0,0,1)==0.f);
  const float fill=offset(.2f,4,0,0,1);
  CHECK(fill>offset(.2f,1,0,0,1));
  CHECK(offset(.2f,4,0,.5f,1)<fill);
  CHECK(offset(.2f,4,0,0,.5f)==doctest::Approx(.5f*fill).epsilon(.003));
  CHECK(offset(.2f,4,1,0,1)==0.f);
  CHECK(offset(-.2f,4,2,0,1)==0.f);
  CHECK(offset(.2f,4,2,0,1)==fill);
  CHECK(offset(-.2f,4,1,0,1)==-fill);
}

TEST_CASE("Sculpt Smooth does not bridge a missing sample or accept a back face")
{
  struct Gap {
    float Eval(glm::vec3 p) const {return p.x>.1f?-1.f:.15f*(p.x*p.x+p.z*p.z)-p.y;}
  };
  Primitive stamp;
  CHECK_FALSE(MakeSmoothPatch(Gap{},{},glm::mat3(1.f),1.f,1,.5f,4,0,0,stamp));
  CHECK_FALSE(MakeSmoothPatch(Gap{},{},glm::mat3(-1.f),1.f,1,.5f,4,0,0,stamp));
  CHECK(stamp.relax.empty());
}

TEST_CASE("Smooth warps the original field, survives save and can be muted")
{
  auto level=NewWorld();
  auto& ball=level.shapes.emplace_back();
  const auto id=ball.id=level.NewId();
  ball.mode=ShapeMode::Fill;
  ball.floorCut=false;
  ball.blend=0;
  ball.primitives.emplace_back().size=glm::vec3(2.f);
  const CaveSdf base(level);
  auto& stroke=level.shapes.emplace_back();
  stroke.id=level.NewId();
  stroke.name="Smooth";
  stroke.pos={0,2,0};
  stroke.mode=ShapeMode::Fill;
  stroke.floorCut=false;
  stroke.blend=0;
  Primitive stamp;
  REQUIRE(MakeSmoothPatch(base,stroke.pos,glm::mat3(1.f),1.f,1.f,.25f,5,0.f,1,stamp));
  stroke.primitives.push_back(stamp);
  REQUIRE(stroke.IsSmooth());
  CHECK_FALSE(stroke.OrderedBrush());
  const CaveSdf smoothed(level);
  const float moved=smoothed.Eval(stroke.pos);
  CHECK(moved<-.01f);
  CHECK(smoothed.ElementAt(stroke.pos)==id);
  CHECK(smoothed.Eval({2,0,0})==base.Eval({2,0,0}));
  const auto restored=cave::json(level).get<Layout>();
  CHECK(CaveSdf(restored).Eval(stroke.pos)==moved);
  stroke.primitives.assign(10,stamp);
  CHECK(CaveSdf(level).Eval(stroke.pos)==doctest::Approx(moved));
  stroke.layer.strength=.5f;
  CHECK(CaveSdf(level).Eval(stroke.pos)==doctest::Approx(.5f*moved));
  stroke.layer.enabled=false;
  CHECK(CaveSdf(level).Eval(stroke.pos)==base.Eval(stroke.pos));
  stroke.layer.enabled=true;
  stroke.primitives.back().relax.pop_back();
  CHECK_THROWS_AS(CaveSdf{level},std::invalid_argument);
}

TEST_CASE("Grouped sculpt samples evaluate like the original ordered fold")
{
  std::vector<Primitive> stamps(43);
  for (int i=0;i<int(stamps.size());++i) {
    stamps[i].pos={i*.3f,std::sin(i*.3f),0};
    stamps[i].size=glm::vec3(.4f+.15f*(i%3));
    stamps[i].smooth=.13f*(i%4);
  }
  stamps[17].op=CombineOp::Subtract;
  stamps[38].stretch.x=1.5f;
  const auto groups=CompilePrimitives(stamps);
  REQUIRE(groups.front().groupReach>0);
  auto reference=groups;
  for (auto& stamp:reference) stamp.groupReach=0;
  for (int x=-10;x<=160;++x) for (int y=-16;y<=16;++y) {
    const glm::vec3 p(x*.1f,y*.1f,.1f);
    CHECK(EvalPrimitives(groups,p)==EvalPrimitives(reference,p));
  }
}
