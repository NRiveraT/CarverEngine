#pragma once
// What lights a level from outside: sun and sky, of either kind (SkyModel). The one place that turns the
// settings into light. The renderer, every bake and the reflections ask here.
#include <glm/glm.hpp>
#include <array>
#include <memory>
#include <vector>

namespace cave {
struct RenderSettings;

// shaders/air.hlsli as C++
namespace air {
using float2=glm::vec2;
using float3=glm::vec3;
using float4=glm::vec4;
using glm::abs;
using glm::acos;
using glm::clamp;
using glm::cos;
using glm::exp;
using glm::max;
using glm::min;
using glm::normalize;
using glm::sqrt;
#include "../../../shaders/air.hlsli"
}

// The tables that change with the air alone, not with the sun or the camera.
struct AirTables {
  air::AirShape shape{};
  std::vector<glm::vec4> through; // AirThroughWide x AirThroughHigh
  std::vector<glm::vec4> many;    // AirManySide squared
  // Light that arrives at a height from a sun of strength one above the atmosphere.
  glm::vec3 Sun(float height,float muSun) const;
  // Radiance of the sky, without the sun's disc.
  glm::vec3 Sky(float height,glm::vec3 direction,glm::vec3 toSun,int steps) const;
};
std::shared_ptr<const AirTables> MakeAir(const air::AirShape&);

// The sky around a place in every direction, for bakes. Below the horizon it shows the land.
struct SkyDome {
  static constexpr int side=32;
  std::array<glm::vec3,side*side> light{};  // octahedral, AirFold
  std::array<glm::vec3,9> harmonics{};      // light on a surface (Ramamoorthi and Hanrahan 2001)
  glm::vec3 At(const glm::vec3& direction) const;
  // Light on a white surface with this normal, in the engine's units: 1 under a sky of radiance 1.
  glm::vec3 On(const glm::vec3& normal) const;
  uint64_t key=0;                           // for the names of baked files
};

// The engine's units: a white surface facing light of strength 1 shines with 1.
struct Daylight {
  glm::vec3 toSun{0,1,0};
  glm::vec3 sun{0};                       // colour times strength at the ground
  glm::vec3 top{0},horizon{0},ground{0};  // two colours of the sky and the light from below, times "ambient"
  float ambient=1;                        // already in the three above
  std::shared_ptr<const SkyDome> dome;    // none for the gradient
  std::shared_ptr<const AirTables> air;
  glm::vec3 space{0};                     // strength of the sun above the atmosphere, a colour in the units of air.hlsli
  float exposure=1;                       // what a camera would add to keep this daylight as bright as noon
  glm::vec3 veil{1};                      // light on the level's own fog, of that of the day its colour was picked for

  // Radiance of the sky in a direction.
  glm::vec3 Sky(const glm::vec3& direction) const;
};
Daylight LevelDaylight(const RenderSettings&);

// Haze of the setting (0 to 1) per km, and how far one sees through it. Koschmieder 1924.
float HazeDensity(float haze);
float SightKm(float haze);

// The look of new levels: real sky, haze, and a camera's exposure and tone curve.
void NaturalSky(RenderSettings&);
}
