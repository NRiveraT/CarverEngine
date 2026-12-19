#include <doctest/doctest.h>

#include <carver/Sdf.h>
#include <carver/Shapes.h>
#include <carver/SkyVisibility.h>

#include <cstdio>

using namespace cave;
using namespace cave::carver;

namespace {

// Chamber A (r 8, height 8) with a skylight on top; chamber B far away,
// sealed (no passage to it).
Layout SkylightAndSealed(bool skylight)
{
  Layout l;
  for (int i = 0; i < 2; ++i) {
    Chamber c;
    c.id = l.NewId();
    c.pos = glm::vec3(i * 60.0f, 0.0f, 0.0f);
    l.chambers.push_back(c);
  }
  if (skylight) {
    Shape s = MakeShapePreset(ShapePreset::Skylight);
    s.id = l.NewId();
    s.attach = {AttachKind::Chamber, l.chambers[0].id, 0.0f, 100.0f};
    l.shapes.push_back(s);
  }
  return l;
}

namespace atmosphere_test {
using float3=glm::vec3;
using std::abs;
using std::exp;
using std::sqrt;
using std::log;
using std::min;
using std::max;
using std::clamp;
#include "../shaders/atmosphere.hlsli"
#include "../shaders/sun_cover.hlsli"
}

TEST_CASE("Buried sunlight keeps aperture rays for per-pixel shadowing")
{
  using atmosphere_test::Contained;
  auto layout=SkylightAndSealed(true);
  CaveSdf sdf(layout);
  const auto& cover=sdf.Cover();
  REQUIRE(cover.grid.w>0);
  CaveSdf::ShapeInfo info;
  REQUIRE(sdf.FindShape(layout.shapes[0].id,info));
  REQUIRE(info.opens);
  auto p=info.exit-glm::vec3(0,10,0);
  CHECK_FALSE(Contained(cover,p,{0,1,0},.005f));
  CHECK_FALSE(Contained(cover,info.exit+glm::vec3(0,10,0),{0,1,0},0));
  CHECK_FALSE(Contained(cover,{-10000,0,0},{0,1,0},0));
  CHECK(Contained(cover,{60,0,0},{0,1,0},.005f));
  CHECK_FALSE(Contained(cover,{60,0,0},glm::normalize(info.exit-glm::vec3(60,0,0)),.005f));
  layout.chambers[1].shell.mode=RockMode::Exposed;
  CHECK(CaveSdf(layout).Cover().grid.w==0);
  layout=SkylightAndSealed(true);
  auto cut=layout.shapes.front();
  for (int i=0;i<SunCover::capacity;++i) {
    cut.id=layout.NewId();
    layout.shapes.push_back(cut);
  }
  CHECK(CaveSdf(layout).Cover().grid.w==0);
}

TEST_CASE("Fog samples on either side of a light-space blocker")
{
  using atmosphere_test::FogVisibility;
  CHECK(FogVisibility(.2f,.4f,.001f)==1.f);
  CHECK(FogVisibility(.4001f,.4f,.001f)==1.f);
  CHECK(FogVisibility(.7f,.4f,.001f)==0.f);
  CHECK(FogVisibility(.99f,1.f,0.f)==1.f);
}

TEST_CASE("Fog field coordinates reconstruct every integrated depth slice")
{
  for (float reach:{2.f,45.f,150.f}) {
    for(int k=1;k<=64;++k) {
      float d=atmosphere_test::FogSlice(float(k),reach);
      CHECK(d>atmosphere_test::FogSlice(float(k-1),reach));
      CHECK(atmosphere_test::FogIndex(d,reach)==doctest::Approx(float(k)));
      CHECK(atmosphere_test::FogSliceCoordinate(d,reach)==doctest::Approx((k-.5f)/64));
    }
    CHECK(atmosphere_test::FogSliceCoordinate(reach*4,reach)==doctest::Approx(63.5f/64));
  }
}

TEST_CASE("Fog has neutral eye transmission and normalized directional scattering")
{
  using namespace atmosphere_test;
  CHECK(FogIndex(0,60)==0);
  CHECK(FogPhase(-1,0)==1);
  CHECK(FogPhase(1,.6f)>FogPhase(0,.6f));
  for(float g:{0.f,.3f,.6f,.85f}) {
    double mean=0;
    for(int i=0;i<4096;++i) mean+=FogPhase((i+.5f)/2048.f-1,g)/4096.;
    CHECK(mean==doctest::Approx(1.).epsilon(.001));
  }
}

TEST_CASE("Fog history samples cell centres and integrated transmission reaches the far plane")
{
  using namespace atmosphere_test;
  for (float reach : {2.f,60.f,150.f}) {
    float transmission=1;
    for(int k=0;k<64;++k) {
      float centre=FogSlice(k+.5f,reach);
      CHECK(FogIndex(centre,reach)==doctest::Approx(k+.5f));
      transmission*=std::exp(-.02f*(FogSlice(float(k+1),reach)-FogSlice(float(k),reach)));
    }
    CHECK(transmission==doctest::Approx(std::exp(-.02f*reach)));
  }
}

TEST_CASE("Screen fog rejects depth edges and covers every ray interval")
{
  using namespace atmosphere_test;
  CHECK(FogSameSurface(10.49f,10));
  CHECK_FALSE(FogSameSurface(10.51f,10));
  for(int steps:{4,8,16,64}) {
    float sum=0;
    for(int i=0;i<steps;++i) {
      float a=MarchDistance(2,62,float(i)/steps);
      float b=MarchDistance(2,62,float(i+1)/steps);
      CHECK(b>a);
      sum+=b-a;
    }
    CHECK(sum==doctest::Approx(60.f));
  }
}

TEST_CASE("Height fog integrates extinction along clipped upward and downward rays")
{
  using atmosphere_test::FogThrough;
  CHECK(FogThrough(100,0,80,.02f,0,0,0)==doctest::Approx(std::exp(-2.f)));
  CHECK(FogThrough(15,5,5,.1f,5,.4f,5)==doctest::Approx(std::exp(-1.f)));
  CHECK(FogThrough(1,0,10,1,0,.2f,1)==1);
  CHECK(FogThrough(0,0,0,1,0,1,0)==1);
  CHECK(FogThrough(100,0,100,0,0,1,0)==1);
  float expected=std::exp(-(1.f-std::exp(-1.f)));
  CHECK(FogThrough(10,0,10,.1f,0,.1f,0)==doctest::Approx(expected));
  CHECK(FogThrough(10,10,0,.1f,0,.1f,0)==doctest::Approx(expected));
  CHECK(FogThrough(20,-10,10,.1f,0,.1f,10)==doctest::Approx(expected));
  CHECK(std::isfinite(FogThrough(10000,5000,-5000,.4f,0,10,0)));
}

TEST_CASE("Buried Carver receivers are sealed unless connected to an exterior")
{
  const Aabb first{{-2,0,-2},{2,4,2}}, second{{58,0,-2},{62,4,2}};
  const CaveSdf sealed(SkylightAndSealed(false));
  CHECK(sealed.SealedRock(first));
  CHECK(sealed.SealedRock(second));
  CHECK(sealed.SealedAir({0,1,0}));
  CHECK_FALSE(sealed.SealedAir({0,-20,0}));
  CHECK_FALSE(sealed.SealedAir({200,20,0}));
  const CaveSdf open(SkylightAndSealed(true));
  CHECK_FALSE(open.SealedRock(first));
  CHECK(open.SealedRock(second));
  CHECK_FALSE(open.SealedAir({0,1,0}));
  CHECK(open.SealedAir({60,1,0}));
  auto mixed = SkylightAndSealed(false);
  mixed.chambers.front().shell.mode = RockMode::Exposed;
  const CaveSdf shells(mixed);
  CHECK_FALSE(shells.SealedRock(first));
  CHECK(shells.SealedRock(second));
}

// The texel around p: sky seen, sun guard, bounce (0..1).
glm::vec3 Lookup(const SkyVolume& v, const glm::vec3& p)
{
  const glm::ivec3 c = glm::clamp(glm::ivec3(glm::floor((p - v.origin) / v.cell)), glm::ivec3(0), v.dims - 1);
  const size_t i = (static_cast<size_t>(c.z) * v.dims.y + c.y) * v.dims.x + c.x;
  return glm::vec3(v.texels[i * 4], v.texels[i * 4 + 1], v.texels[i * 4 + 2]) / 255.0f;
}

}  // namespace

TEST_CASE("Sky visibility: light comes in through an opening and nowhere else")
{
  const glm::vec3 sunHigh = glm::normalize(glm::vec3(0.1f, 1.0f, 0.05f));
  SUBCASE("sealed cave: nothing traced, no sky, no sun")
  {
    const Layout l = SkylightAndSealed(false);
    const CaveSdf sdf(l);
    SkyVisibilityStats st;
    const auto v = BakeSkyVisibility(sdf, sunHigh, {}, nullptr, &st);
    REQUIRE(v);
    CHECK(st.openings == 0);
    CHECK(st.traced == 0);
    CHECK(Lookup(*v, glm::vec3(0, 1, 0)) == glm::vec3(0.0f));
  }
  SUBCASE("a skylight lights its chamber; the sealed one stays dark")
  {
    const Layout l = SkylightAndSealed(true);
    const CaveSdf sdf(l);
    SkyVisibilityStats st;
    const auto v = BakeSkyVisibility(sdf, sunHigh, {}, nullptr, &st);
    REQUIRE(v);
    std::printf("sky visibility: %d cells (%d x %d x %d, %.2f m), %d traced, %d openings, %.0f ms\n", st.cells, v->dims.x, v->dims.y,
                v->dims.z, v->cell, st.traced, st.openings, st.ms);
    CHECK(st.openings == 1);
    const glm::vec3 under = Lookup(*v, glm::vec3(0.0f, 1.0f, 0.0f));  // on the floor under the skylight
    const glm::vec3 side = Lookup(*v, glm::vec3(6.0f, 1.0f, 0.0f));   // by the wall
    const glm::vec3 sealed = Lookup(*v, glm::vec3(60.0f, 1.0f, 0.0f));
    std::printf("  under the skylight: sky %.3f sun %.0f bounce %.2f | by the wall: sky %.3f sun %.0f | sealed: sky %.3f sun %.0f\n",
                under.x, under.y, under.z, side.x, side.y, sealed.x, sealed.y);
    CHECK(under.x > 0.0f);
    CHECK(under.y == 1.0f);   // a high sun shines down the shaft
    CHECK(side.x < under.x);  // less sky away from the opening
    CHECK(sealed == glm::vec3(0.0f));
  }
}

TEST_CASE("Local sky visibility matches a fresh bake after moving a distant wall")
{
  auto layout = SkylightAndSealed(true);
  const glm::vec3 sun(.2f, 1, 0);
  SkyUpdate first;
  REQUIRE(BakeSkyVisibility(CaveSdf(layout), sun, {}, nullptr, nullptr, &first));
  layout.chambers.back().height -= 1.0f;
  SkyUpdate edit;
  edit.previous = first.next;
  edit.dirty.push_back({{40,-20,-20}, {80,20,20}});
  SkyVisibilityStats stats;
  const CaveSdf changed(layout);
  const auto incremental = BakeSkyVisibility(changed, sun, {}, nullptr, &stats, &edit);
  const auto reference = BakeSkyVisibility(changed, sun, {});
  REQUIRE(incremental);
  REQUIRE(reference);
  CHECK(stats.reused > 0);
  CHECK(incremental->texels == reference->texels);
}

TEST_CASE("Adaptive fog keeps authored steps for complex media and respects the local ceiling") {
  using atmosphere_test::FogRaySteps;
  CHECK(FogRaySteps(8,64,1,true,false,false)==4);
  CHECK(FogRaySteps(8,64,2,true,false,true)==8);
  CHECK(FogRaySteps(8,64,2,true,true,false)==16);
  CHECK(FogRaySteps(8,12,2,true,true,false)==12);
  CHECK(FogRaySteps(8,64,1,false,false,false)==8);
  CHECK(FogRaySteps(64,64,100,true,true,true)==64);
}

TEST_CASE("Narrow shafts use bounded stratification and reproject at the scattering centroid") {
  using namespace atmosphere_test;
  bool seen[64]{};
  for(int i=0;i<64;++i) {
    int bin=int(ShaftPhase(i)*64);
    REQUIRE(bin>=0);
    REQUIRE(bin<64);
    CHECK_FALSE(seen[bin]);
    seen[bin]=true;
  }
  int remaining=8,taps=0;
  for(int i=0;i<64;++i) {
    int n=ShaftSamples(4,remaining);
    remaining-=n-2;
    taps+=n;
  }
  CHECK(taps==136);
  CHECK(ShaftSamples(.5f,8)==2);
  CHECK(ShaftSamples(2,8)==3);
  CHECK(ShaftAnchor(0,0,30)==0);
  CHECK(ShaftAnchor(8+2*11,3,30)==10);
  CHECK_FALSE(ShaftVisible(8,10));
  CHECK(ShaftVisible(25,10));
  // A half metre opening entirely between the endpoints of a 4 m segment.
  float lit=0;
  int n=ShaftSamples(4,8);
  for(int frame=0;frame<64;++frame) for(int j=0;j<n;++j) {
    float d=4*(j+ShaftPhase(frame))/n;
    if(d>=1.25f && d<1.75f) lit+=1.f/(64*n);
  }
  CHECK(lit==doctest::Approx(.125f));
}

TEST_CASE("Shaft edge coverage preserves partial illumination and rejects outliers") {
  using namespace atmosphere_test;
  CHECK(FogEdgeCoverage(1,0,.2f,.3f)==doctest::Approx(.25f));
  CHECK(FogEdgeCoverage(0,1,.2f,.3f)==doctest::Approx(.75f));
  CHECK(FogEdgeCoverage(1,1,0,1)==1);
  CHECK(FogSpatialWeight(1,1,0)==1);
  CHECK(FogSpatialWeight(1,10,1)<.01f);
  CHECK_FALSE(FogSameSurface(2,20));
}
