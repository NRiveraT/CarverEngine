#pragma once
// How a level is lit and shown: sun and sky, ambient, fog, exposure, shadows. Saved with the level.

#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>
#include <vector>
#include <string>

#include <engine/scene/Types.h>
#include <engine/gpu/Reflections.h>

namespace cave {

struct SunSky {
  float azimuthDeg = 35.0f;
  float elevationDeg = 40.0f;
  Color3 sunColor{{1.0f, 0.92f, 0.8f}};
  float sunIntensity = 1.6f;
  Color3 skyTop{{0.25f, 0.45f, 0.85f}};
  Color3 skyHorizon{{0.75f, 0.82f, 0.9f}};
  Color3 ground{{0.15f, 0.13f, 0.12f}};
};
BOOST_DESCRIBE_STRUCT(SunSky, (), (azimuthDeg, elevationDeg, sunColor, sunIntensity, skyTop, skyHorizon, ground))

// A world-space horizontal cloud layer. Distances are metres, wind is
// the X/Z velocity in metres per second. Defaults preserve older skies.
struct CloudLayer {
  bool enabled=false;
  float base=35.f, thickness=18.f, size=44.f;
  float coverage=.46f, density=.72f, reach=480.f;
  glm::vec2 wind{.5f,.1f};
  int quality=1, seed=11;
};
BOOST_DESCRIBE_STRUCT(CloudLayer, (), (enabled,base,thickness,size,coverage,density,reach,wind,quality,seed))

struct FogZone {
  static constexpr size_t limit=4;
  uint32_t id=0;
  std::string name="Mist";
  Transform transform{{0,0,0},{0,0,0},{10,4,10}};
  Color3 tint{{.42f,.52f,.62f}};
  bool enabled=true, followFloor=true;
  float density=.24f, height=1.f, feather=.15f;
  float noise=.55f, frequency=.5f;
  glm::vec3 wind{.16f,0,.06f};
};
BOOST_DESCRIBE_STRUCT(FogZone, (), (id,name,transform,tint,enabled,followFloor,density,height,feather,noise,frequency,wind))

struct ReflectionProbe {
  static constexpr unsigned limit=ReflectionField::limit;
  uint32_t id=0;
  std::string name="Reflection";
  Transform transform{{0,0,0},{0,0,0},{10,6,10}};
  bool enabled=true;
};
BOOST_DESCRIBE_STRUCT(ReflectionProbe, (), (id,name,transform,enabled))

struct ColorGrade {
  float contrast=1, saturation=1, warmth=0;
  bool bloom=true;
  float threshold=1.f, strength=.07f, radius=1.f;
};
BOOST_DESCRIBE_STRUCT(ColorGrade, (), (contrast,saturation,warmth,bloom,threshold,strength,radius))

enum class LightingMode { Approximate, PathTraced, StaticProbes };
BOOST_DESCRIBE_ENUM(LightingMode, Approximate, PathTraced, StaticProbes)

struct PathBakeSettings {
  int spacingCm=25, samples=64, bounces=4;
  float smoothing=1.f;
  bool operator==(const PathBakeSettings&) const = default;
};
BOOST_DESCRIBE_STRUCT(PathBakeSettings, (), (spacingCm, samples, bounces, smoothing))

struct SpecularAA {
  bool enabled=true;
  float variance=.15f;
  float threshold=.2f;
};
BOOST_DESCRIBE_STRUCT(SpecularAA, (), (enabled,variance,threshold))

struct RenderSettings {
  SpecularAA specularAA;
  ColorGrade grade;
  bool autoReflections=true, screenReflections=false;
  std::vector<ReflectionProbe> reflectionProbes;
  SunSky sun;
  CloudLayer clouds;
  float ambient = 0.3f;      // hemisphere ambient strength
  float exposure = 0.8f;
  bool autoExposure = false;        // follow the scene's brightness, on top of exposure
  float autoExposureRange = 3.f;    // the most it may change, in stops
  bool ambientOcclusion = true;     // darken creases seen on screen, ambient light only
  float occlusionRadius = 1.f;      // metres
  float occlusionStrength = 1.2f;
  Color3 fogColor{{0.05f, 0.06f, 0.07f}};
  float fogDensity = 0.0f;   // per metre, exponential
  float fogBaseHeight = 0.f;
  float fogFalloff = 0.f; // inverse metres, zero keeps legacy uniform fog
  float fogStart = 0.f;
  float fogSkyDistance = 0.f; // zero leaves the sky clear
  bool sunContainment = true;
  bool volumetricFog=false, screenSpaceFog=false;
  bool normalizedFog=false, adaptiveFog=true, nearSunShadows=true, coloredSun=false;
  int fogSteps=8;
  float fogHistoryWeight=.88f;
  float fogSunAnisotropy=.6f, fogLampAnisotropy=.3f;
  float fogReach=45.f, sunShafts=.4f, localShafts=.35f, flashlightShafts=.35f;
  std::vector<FogZone> fogZones;
  float fovDeg = 75.0f;
  // Sun shadow map (one orthographic map fitted to everything drawn).
  bool sunShadows = true;
  bool contactShadows = true;        // march the depth image where the map's offsets leave a gap
  float contactShadowLength = 0.3f;  // metres
  float sunAngularDiameter = 0.53f;  // degrees, zero for fixed contact filtering
  float shadowBias = 0.01f;        // metres along the sun ray
  float shadowNormalBias = 0.5f;   // shadow-map texels along the surface normal (receivers)
  float shadowPush = 1.0f;         // depth-only cave caster offset, in texels
  // Sky light in caves (the sky visibility volume, engine/gpu/SkyVolume.h):
  // Probe visibility affects ambient and reflected light only.
  bool skyOcclusion = true;
  float skyAmbientFloor = 0.0f;  // the least ambient kept where no sky is seen (0..1)
  LightingMode lightingMode = LightingMode::Approximate;
  PathBakeSettings pathBake;
  int probeRays=96, probeBounces=1, probeSpacingCm=0; // 0 cm selects automatic spacing
  bool autoBakeProbes=true;
  float probeFireflyClamp=0.f; // Zero keeps the original, unlimited bounce samples.
  bool StaticProbes() const { return lightingMode==LightingMode::StaticProbes; }
  bool hybridLighting = true; // Approximate mode only. Old probe-only levels keep their setting.
  bool PathTraced() const { return lightingMode==LightingMode::PathTraced; }
  bool UsesSurfaces() const { return PathTraced() || (!StaticProbes() && hybridLighting); }
  int surfaceLayout = 0; // Dense, sparse bricks, projected virtual surface lightmaps, continuous sparse
  float surfelSpacing = 0.20f;
  float bounceSmoothing = 1.f;
  bool adaptiveLighting = false;
  int refinementLevel = 1;  // 0..3 selects 16, 32, 64 or 128 rays
  float indirectIntensity = 1.f;
  float firstBounce = 1.f;
  float secondBounce = 1.f;
  float skyBounce = 0.5f;        // bounce light around sunlit patches, x sun intensity
};
BOOST_DESCRIBE_STRUCT(RenderSettings, (), (sun, clouds, ambient, exposure, autoExposure, autoExposureRange, contactShadows, contactShadowLength, ambientOcclusion, occlusionRadius, occlusionStrength, grade, specularAA, autoReflections, screenReflections, reflectionProbes, fogColor, fogDensity, fogBaseHeight, fogFalloff, fogStart, fogSkyDistance, sunContainment, volumetricFog, screenSpaceFog, normalizedFog, adaptiveFog, nearSunShadows, coloredSun, fogSteps, fogHistoryWeight, fogReach, sunShafts, localShafts, flashlightShafts, fogSunAnisotropy, fogLampAnisotropy, fogZones, fovDeg, sunShadows, sunAngularDiameter, shadowBias,
                                           shadowNormalBias, shadowPush, skyOcclusion, skyAmbientFloor, skyBounce, hybridLighting, indirectIntensity, firstBounce, secondBounce, surfaceLayout, surfelSpacing, bounceSmoothing, refinementLevel, adaptiveLighting, lightingMode, pathBake, probeRays, probeBounces, probeSpacingCm, autoBakeProbes, probeFireflyClamp))

// Per-frame view state for the renderer, set from the viewport's View mode and
// Show menu. Not scene data: never saved.
struct RenderDebug {
  uint32_t playerLights=0;
  // Half-open range in the packed, enabled-light list. Player and tool
  // lights are outside this range and always keep dynamic reflection.
  uint32_t sceneLightBegin = 0, sceneLightEnd = 0;
  bool surfelLighting = false;
  bool probeLighting = false;
  int surfaceDiagnostic = 0;
  bool includeProbeSky = false;
  float indirectGain = 1.f;
  bool grid = true;          // Show > Grid
  int shadowDiagnostic = 0;
  bool rawSunShadow = false, bakedSun = false;
  bool sunVisibility = false;  // View mode > Sun Visibility
  bool skyVisibility = false;  // View mode > Sky Visibility
  bool comparisonFrame = false;  // offscreen GPU comparison, tagged at submission
  bool generalProbeShader = false;  // compare both paths on identical opaque draws
};

}  // namespace cave
