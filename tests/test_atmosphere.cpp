#include <engine/gpu/AutoExposure.h>
#include <engine/scene/Atmosphere.h>
#include <engine/scene/RenderSettings.h>

#include <doctest/doctest.h>

#include <cmath>

using namespace cave;

namespace {
float Bright(const glm::vec3& c) { return glm::dot(c, glm::vec3(.2126f, .7152f, .0722f)); }

RenderSettings RealSky(float elevation, float haze = .25f, float altitude = 0)
{
  RenderSettings r;
  r.sun.model = SkyModel::Atmosphere;
  r.sun.elevationDeg = elevation;
  r.sun.air.haze = haze;
  r.sun.air.altitude = altitude;
  return r;
}
}  // namespace

TEST_CASE("A level from before the atmosphere keeps its sun and sky")
{
  RenderSettings old;
  json::parse(R"({"sun":{"azimuthDeg":12,"elevationDeg":33,"sunColor":{"rgb":[1,0.9,0.7]},"sunIntensity":2.5,"skyTop":{"rgb":[0.2,0.4,0.8]},
    "skyHorizon":{"rgb":[0.7,0.8,0.9]},"ground":{"rgb":[0.1,0.1,0.1]}},"ambient":0.4,"grade":{"contrast":1.1}})").get_to(old);
  CHECK(old.sun.model == SkyModel::Gradient);
  CHECK(old.grade.curve == ToneCurve::Filmic);
  const Daylight day = LevelDaylight(old);
  CHECK(!day.air);
  CHECK(!day.dome);
  CHECK(day.exposure == 1);
  CHECK(day.veil == glm::vec3(1));
  CHECK(day.sun == old.sun.sunColor.rgb * 2.5f);
  CHECK(day.top == old.sun.skyTop.rgb * .4f);
  CHECK(day.horizon == old.sun.skyHorizon.rgb * .4f);
  CHECK(day.ground == old.sun.ground.rgb * .4f);
  CHECK(day.Sky({0, 1, 0}) == day.top);
}

TEST_CASE("The air and the tone curve are saved with the level")
{
  RenderSettings r = RealSky(21, .6f, 2400);
  r.sun.air.hazeHeight = 800;
  r.sun.air.land.rgb = {.7f, .7f, .75f};
  r.grade.curve = ToneCurve::Photo;
  RenderSettings back;
  json(r).get_to(back);
  CHECK(back.sun.model == SkyModel::Atmosphere);
  CHECK(back.sun.air.haze == .6f);
  CHECK(back.sun.air.hazeHeight == 800);
  CHECK(back.sun.air.altitude == 2400);
  CHECK(back.sun.air.land.rgb == r.sun.air.land.rgb);
  CHECK(back.grade.curve == ToneCurve::Photo);
}

TEST_CASE("The sun of the atmosphere is white half way up, red and weak when low, and gone below the horizon")
{
  RenderSettings r = RealSky(45);
  r.sun.sunIntensity = 2;
  const glm::vec3 half = LevelDaylight(r).sun;
  CHECK(half.r == doctest::Approx(2).epsilon(.03));
  CHECK(half.g == doctest::Approx(2).epsilon(.03));
  CHECK(half.b == doctest::Approx(2).epsilon(.03));
  float before = Bright(LevelDaylight(RealSky(90)).sun);
  for (float elevation : {60.f, 30.f, 15.f, 8.f, 4.f, 2.f, 1.f}) {
    const glm::vec3 sun = LevelDaylight(RealSky(elevation)).sun;
    CHECK(Bright(sun) < before);
    // Below the height it is white at, the air has taken more of its blue than of its red.
    if (elevation < 45) {
      CHECK(sun.r > sun.g);
      CHECK(sun.g > sun.b);
    }
    before = Bright(sun);
  }
  const glm::vec3 low = LevelDaylight(RealSky(2)).sun;
  CHECK(low.r > 3 * low.g);
  CHECK(LevelDaylight(RealSky(-2)).sun == glm::vec3(0));
}

TEST_CASE("The sky of the atmosphere is blue above, brighter at the horizon, and lights the shade blue")
{
  const Daylight day = LevelDaylight(RealSky(45));
  REQUIRE(day.dome);
  const glm::vec3 up = day.Sky({0, 1, 0}), away = day.Sky(glm::normalize(glm::vec3(-day.toSun.x, .05f, -day.toSun.z)));
  CHECK(up.b > 2 * up.r);
  CHECK(Bright(away) > Bright(up));
  CHECK(day.top.b > 2 * day.top.r);
  // A clear sky gives a tenth of the sunlight, give or take (measured: 8 to 20 % of the light on the ground).
  CHECK(Bright(day.top) > .04f * Bright(day.sun));
  CHECK(Bright(day.top) < .25f * Bright(day.sun));
  // After sunset the sky is all the light there is, and it is much weaker.
  const Daylight dusk = LevelDaylight(RealSky(-3));
  CHECK(Bright(dusk.top) > 0);
  CHECK(Bright(dusk.top) < .1f * Bright(day.top));
}

TEST_CASE("The light on a surface from the nine harmonics is the light of the whole sky")
{
  const Daylight day = LevelDaylight(RealSky(30));
  for (const glm::vec3 n : {glm::vec3(0, 1, 0), glm::vec3(0, -1, 0), glm::normalize(glm::vec3(1, 1, 0)), glm::vec3(0, 0, 1)}) {
    glm::dvec3 sum(0);
    double weight = 0;
    const int k = 96;
    for (int i = 0; i < k; ++i)
      for (int j = 0; j < 2 * k; ++j) {
        const double y = 1 - 2 * (i + .5) / k, turn = 2 * 3.14159265358979 * (j + .5) / (2 * k), s = std::sqrt(1 - y * y);
        const glm::vec3 v(float(s * std::cos(turn)), float(y), float(s * std::sin(turn)));
        const float c = glm::dot(v, n);
        if (c <= 0) continue;
        sum += glm::dvec3(day.Sky(v)) * double(c);
        weight += c;
      }
    const glm::vec3 whole(sum / weight), fast = day.dome->On(n);
    CHECK(Bright(fast) == doctest::Approx(Bright(whole)).epsilon(.12));
  }
}

TEST_CASE("Haze takes the sight and thin air darkens the sky")
{
  float sight = SightKm(0);
  CHECK(sight > 150);
  for (float haze : {.25f, .5f, .75f, 1.f}) {
    CHECK(SightKm(haze) < sight);
    sight = SightKm(haze);
  }
  CHECK(sight < 5);
  CHECK(Bright(LevelDaylight(RealSky(6, .7f)).sun) < Bright(LevelDaylight(RealSky(6, .1f)).sun));
  CHECK(Bright(LevelDaylight(RealSky(45, .25f, 4500)).Sky({0, 1, 0})) < .8f * Bright(LevelDaylight(RealSky(45)).Sky({0, 1, 0})));
}

TEST_CASE("The camera follows the light of the day and opens further only for a dark picture")
{
  // Noon needs nothing, the evening a part of what it lost: it stays darker than noon.
  CHECK(LevelDaylight(RealSky(45)).exposure == doctest::Approx(1).epsilon(.15));
  const Daylight evening = LevelDaylight(RealSky(3));
  const float lost = Bright(LevelDaylight(RealSky(45)).sun) / Bright(evening.sun);
  CHECK(evening.exposure > 1.5f);
  CHECK(evening.exposure < lost);
  // The level's own fog loses its light with the day, or the camera of the evening would turn it white.
  CHECK(Bright(evening.veil) * evening.exposure < 1);
  CHECK(Bright(LevelDaylight(RealSky(-5)).veil) * LevelDaylight(RealSky(-5)).exposure < .3f);
  // Snow in the sun and dark rock in the shade both leave the camera alone, a cave opens it.
  CHECK(AutoExposure::Open(-2.5f, 0) == 0);
  CHECK(AutoExposure::Open(1.5f, 0) == 0);
  CHECK(AutoExposure::Open(6, 0) == doctest::Approx(4));
  CHECK(AutoExposure::Open(6, 1) == doctest::Approx(3));
}

TEST_CASE("New levels get the atmosphere and the photographic picture, and keep where their sun stands")
{
  RenderSettings r;
  r.sun.azimuthDeg = -38;
  r.sun.elevationDeg = 40;
  NaturalSky(r);
  CHECK(r.sun.model == SkyModel::Atmosphere);
  CHECK(r.grade.curve == ToneCurve::Photo);
  CHECK(r.autoExposure);
  CHECK(r.fogDensity == 0);
  CHECK(r.sun.azimuthDeg == -38);
  CHECK(r.sun.elevationDeg == 40);
  // A white wall in the sun stays below the brightest white a picture has.
  const Daylight day = LevelDaylight(r);
  const float wall = Bright(day.sun) * day.exposure * r.exposure;
  CHECK(wall > .7f);
  CHECK(wall < 1.4f);
}
