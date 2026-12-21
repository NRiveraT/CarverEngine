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
using float2=glm::vec2;
using float3=glm::vec3;
using std::abs;
using std::exp;
using std::sqrt;
using std::log;
using std::min;
using std::max;
using std::clamp;
#include "../shaders/atmosphere.hlsli"
#include "../shaders/fog_interval.hlsli"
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

TEST_CASE("Spotlight intervals respect the forward cone, range and ray direction") {
  using atmosphere_test::FogConeInterval;
  const glm::vec2 limits(-4,6);
  auto empty=[](glm::vec2 s) {
    CHECK(std::isfinite(s.x));
    CHECK(std::isfinite(s.y));
    CHECK(s.y<=s.x);
  };
  auto interval=[](glm::vec2 s,float a,float b) {
    CHECK(s.x==doctest::Approx(a).epsilon(.0001));
    CHECK(s.y==doctest::Approx(b).epsilon(.0001));
  };
  // Both directions through the apex and along an axis offset by 1 m.
  interval(FogConeInterval(limits,0,0,1,.8f),0,6);
  interval(FogConeInterval(limits,0,0,-1,.8f),-4,0);
  interval(FogConeInterval(limits,1,0,1,.8f),4.f/3,6);
  interval(FogConeInterval(limits,1,0,-1,.8f),-4,-4.f/3);
  // Inside at the eye, behind the lamp, past the chord and tangent.
  interval(FogConeInterval({-.1f,2},1,1,0,.8f),-.1f,.75f);
  empty(FogConeInterval(limits,1,-1,0,.8f));
  empty(FogConeInterval({1,2},1,1,0,.8f));
  empty(FogConeInterval(limits,1,.5f,0,.5f));
  // At the parallel limit the cone equation becomes linear.
  for(float slope:{.49999994f,.5f,.50000006f}) {
    interval(FogConeInterval(limits,1,.25f,slope,.5f),.75f,6);
    interval(FogConeInterval(limits,1,.25f,-slope,.5f),-4,-.75f);
  }
  empty(FogConeInterval(limits,64,1.2e-38f,.5f,.5f));
  empty(FogConeInterval(limits,1,0,.5f,.5f));
  interval(FogConeInterval(limits,0,0,.5f,.5f),0,6);
  for(float angle:{.5f,17.5f,45.f,87.5f}) {
    const float c=std::cos(glm::radians(angle));
    const float width=static_cast<float>(std::sqrt(1.-double(c)*c)/c);
    interval(FogConeInterval({-30,30},1,1,0,c),-width,width);
  }
}

TEST_CASE("Splitting spotlight coverage conserves segment opacity even in thin haze") {
  using atmosphere_test::FogBeamWeight;
  for(float sigma:{0.f,1e-12f,.00001f,.0154f,1.f,20.f}) {
    CHECK(FogBeamWeight(-1,30,sigma,9)==doctest::Approx(1));
    CHECK(FogBeamWeight(7,1,sigma,9)==0);
    CHECK(FogBeamWeight(0,0,sigma,0)==0);
    const float front=FogBeamWeight(0,1.5f,sigma,9);
    const float middle=FogBeamWeight(1.5f,7.5f,sigma,9);
    const float back=FogBeamWeight(7.5f,9,sigma,9);
    CHECK(front+middle+back==doctest::Approx(1).epsilon(.00001));
    CHECK(front>=back);
    const double expected=sigma==0.f ? 1./6 : std::expm1(-1.5*sigma)/std::expm1(-9.*sigma);
    CHECK(front==doctest::Approx(expected).epsilon(.00001));
  }
}

TEST_CASE("Spotlight strata partition every cone overlap without double counting") {
  const glm::vec2 outer(-1,1);
  for(auto inner:{glm::vec2(0),outer,glm::vec2(-.9f,.8f),glm::vec2(-1,.2f),glm::vec2(-.4f,1)}) {
    float end=outer.x;
    for(int i=0;i<4;++i) {
      auto s=atmosphere_test::FogBeamAngles(outer,inner,i);
      CHECK(s.x==end);
      CHECK(s.y>=s.x);
      if(inner==outer || inner==glm::vec2(0)) CHECK(s.y-s.x==.5f);
      end=s.y;
    }
    CHECK(end==outer.y);
  }
}

TEST_CASE("A soft spotlight eight metres ahead stays continuous at laptop fog resolution") {
  using namespace atmosphere_test;
  // A level camera and down-facing light at eye height. The cone is
  // narrower than the final march interval for most of these floor rays.
  const float height=1.65f, offset=8.f, start=2.f, sigma=.01540327f;
  const float outer=std::cos(glm::radians(17.5f)), inner=std::cos(glm::radians(12.25f))+.0001f;
  for(int ray=0;ray<=120;++ray) {
    const float floorX=offset+ray*.1f, end=std::hypot(floorX,height);
    const float slope=height/end, closest=offset*floorX/end;
    const float perp2=offset*slope*offset*slope, chord=std::sqrt(144.f-perp2);
    const float scale=std::sqrt(1.f+perp2);
    auto beam=[&](float x) {
      float d2=perp2+x*x, d=std::sqrt(d2);
      float cone=glm::smoothstep(outer,inner,(closest+x)*slope/d);
      float range=std::max(0.f,1.f-d2*d2/(144.f*144.f));
      return cone*range*range*FogPhase(-x/d,.3f);
    };
    // Independent pointwise reference, with no cone intersections or strata.
    double reference=0;
    const float dt=(end-start)/4096;
    for(int j=0;j<4096;++j) {
      float t=(j+.5f)*dt, x=start+t-closest;
      reference+=std::exp(-sigma*t)*sigma*dt*beam(x)/(1+perp2+x*x);
    }
    REQUIRE(reference>0);
    for(int steps:{4,8,16,64}) {
      float sum=0;
      for(int j=0;j<steps;++j) {
        float lo=std::max(start,MarchDistance(0,end,float(j)/steps));
        float hi=MarchDistance(0,end,float(j+1)/steps);
        if(hi<=lo) continue;
        glm::vec2 limits(std::max(lo-closest,-chord),std::min(hi-closest,chord));
        auto span=FogConeInterval(limits,perp2,closest*slope,slope,outer);
        if(span.y<=span.x) continue;
        auto core=FogConeInterval(span,perp2,closest*slope,slope,inner);
        auto phi=glm::atan(span/scale);
        auto corePhi=core.y>core.x ? glm::atan(core/scale) : glm::vec2(0);
        float opacity=std::exp(-sigma*(lo-start))*FogBeamOpacity(sigma*(hi-lo));
        for(int i=0;i<4;++i) {
          auto angles=FogBeamAngles(phi,corePhi,i);
          auto s=glm::tan(angles)*scale;
          if(s.y<=s.x) continue;
          float x=std::tan(.5f*(angles.x+angles.y))*scale;
          float weight=FogBeamWeight(s.x+closest-lo,s.y+closest-lo,sigma,hi-lo);
          sum+=opacity*weight*beam(x)*(angles.y-angles.x)/(scale*(s.y-s.x));
        }
      }
      CAPTURE(floorX);
      CAPTURE(steps);
      CHECK(sum==doctest::Approx(reference).epsilon(.02));
    }
  }
}

TEST_CASE("Adaptive fog advances one step at a time across long sightlines") {
  using atmosphere_test::FogRaySteps;
  for(int cap:{8,12,32,64}) {
    int prior=4;
    for(int i=0;i<=1600;++i) {
      int n=FogRaySteps(64,cap,.1f*i,true,false,false);
      REQUIRE(n>=prior);
      REQUIRE(n<=prior+1);
      REQUIRE(n<=cap);
      prior=n;
    }
    CHECK(prior==cap);
  }
  CHECK(FogRaySteps(64,64,15.999f,true,false,false)==15);
  CHECK(FogRaySteps(64,64,16.001f,true,false,false)==16);
  CHECK(FogRaySteps(64,64,32.f,true,false,false)==28);
}

TEST_CASE("Clipped height fog follows cumulative extinction on rising and descending rays") {
  using atmosphere_test::FogCumulative;
  for(float slope:{-1500.f,-20.f,-2.f,-.003f,-1e-8f,0.f,1e-8f,.003f,2.f,20.f,1500.f}) {
    CHECK(FogCumulative(-.1f,slope)==0.f);
    CHECK(FogCumulative(1.1f,slope)==1.f);
    float prior=0;
    for(int i=0;i<=64;++i) {
      const float f=float(i)/64;
      const float value=FogCumulative(f,slope);
      REQUIRE(std::isfinite(value));
      REQUIRE(value>=prior);
      REQUIRE(value<=1.f);
      CHECK(value+FogCumulative(1.f-f,-slope)==doctest::Approx(1.).epsilon(.00001));
      if(std::abs(slope)<100) {
        const auto expected=slope==0.f ? f : std::expm1(-double(slope)*f)/std::expm1(-double(slope));
        CHECK(std::abs(value-expected)<.00001);
      }
      prior=value;
    }
    CHECK(prior==1.f);
  }
}
