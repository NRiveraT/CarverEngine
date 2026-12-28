#include <doctest/doctest.h>
#include <engine/gpu/RenderPreferences.h>
#include <engine/gpu/WaterSpectrum.h>
#include <engine/scene/RenderSettings.h>
#include <cmath>

using namespace cave;

TEST_CASE("Water values survive a save and old levels have no water")
{
  CHECK(json::parse(R"({"exposure":1.5})").get<RenderSettings>().water.bodies.empty());

  RenderSettings level;
  level.water.windDeg=-35;
  WaterBody lake;
  lake.id=4;
  lake.name="Tarn";
  lake.enabled=false;
  lake.position={3,8.35f,-2};
  lake.turnDeg=20;
  lake.size={18,24};
  lake.waveHeight=.05f;
  lake.waveLength=2.5f;
  lake.choppiness=.7f;
  lake.clarity=.8f;
  lake.color.rgb={.1f,.07f,.04f};
  lake.foam=.5f;
  level.water.bodies={WaterBody{},lake};
  const auto again=json::parse(json(level).dump()).get<RenderSettings>().water;
  CHECK(json(again)==json(level.water));
  REQUIRE(again.bodies.size()==2);
  CHECK(again.bodies[0].Endless());
  CHECK(!again.bodies[1].Endless());
  CHECK(again.bodies[1].position==lake.position);
}

TEST_CASE("Water values from a broken level are brought back into range")
{
  WaterBody b;
  b.size={-4,1e9f};
  b.waveHeight=900;
  b.clarity=0;
  b.foam=-1;
  b.color.rgb=glm::vec3(0,2,.5f);
  b.Clamp();
  CHECK(b.Endless());
  CHECK(b.size.y==20000);
  CHECK(b.waveHeight==12);
  CHECK(b.clarity>0);
  CHECK(b.foam==0);
  CHECK(b.color.rgb.x>0);
  CHECK(b.color.rgb.y<1);
}

TEST_CASE("Waves are as high as the level asks, from a pool to a storm")
{
  for (const auto shape:{WaveShape{.012f,0,20,0},WaveShape{.05f,0,60,40},WaveShape{.55f,0,40000,-90},WaveShape{4,0,40000,10},WaveShape{.5f,12,40000,0}}) {
    CAPTURE(shape.height);
    double asked=0;
    for (double v:WaterSpectrum::Variance(shape)) asked+=v;
    CHECK(4*std::sqrt(asked)==doctest::Approx(shape.height).epsilon(.001));

    // The field itself is random, but its energy is that of the spectrum.
    const auto field=WaterSpectrum::Make(shape);
    REQUIRE(field.start.size()==size_t(WaterSpectrum::bands)*WaterSpectrum::side*WaterSpectrum::side);
    double held=0;
    for (const auto& h:field.start) {
      REQUIRE(std::isfinite(h.x+h.y+h.z+h.w));
      held+=glm::dot(h,h);
    }
    CHECK(4*std::sqrt(held)==doctest::Approx(shape.height).epsilon(.35));
    CHECK(field.start==WaterSpectrum::Make(shape).start); // every run shows the same sea
  }
}

TEST_CASE("Water detail is saved, and an old Laptop profile stays light")
{
  const auto water=[](const char* text) {return RenderPreferences::Parse(text).quality.water;};
  RenderPreferences p;
  p.quality.water=RenderQuality::MediumWater;
  CHECK(water(p.Serialize().c_str())==RenderQuality::MediumWater);
  CHECK(water(R"({"version":1,"quality":{"divisor":4,"maxSteps":8}})")==RenderQuality::LowWater);
  CHECK(water(R"({"version":1,"quality":{"divisor":4,"maxSteps":8,"water":2}})")==RenderQuality::HighWater);
  CHECK(water(R"({"version":1,"quality":{"divisor":2}})")==RenderQuality::HighWater);
  CHECK(water(R"({"version":1,"quality":{"divisor":2,"water":77}})")==RenderQuality::HighWater);
}
