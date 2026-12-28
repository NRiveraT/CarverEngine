#pragma once
// A point or spot light placed in a level.

#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>

#include <engine/scene/Types.h>

#include <cstdint>
#include <string>

namespace cave {

enum class LightType { Point, Spot };
BOOST_DESCRIBE_ENUM(LightType, Point, Spot)

// Shared by level lights and attached lights. Only placement, activation
// and the saved names of the type and transform differ between owners.
struct LightSettings {
  static constexpr float maxSpotAngle=175.f;
  static constexpr float maxEmitterRadius=3.f;
  Color3 color{{1.0f, 0.85f, 0.6f}};
  float intensity = 20.0f;   // luminous intensity, roughly candela
  float range = 12.0f;       // metres; light fades to zero here
  float spotAngleDeg = 35.0f;
  bool castShadows = true;
  bool lightsFog = true;
  float fogScattering = 1.f;
  float emitterRadius = 0.05f;  // metres, for contact-hardening local shadows
  float spotSoftness = 0.3f;  // 0 hard edge .. 1 fully soft
  bool heightFieldShadows = false;  // Fine surface relief, independent of shadow maps.
};

struct Light : LightSettings {
  uint32_t id = 0;
  std::string name = "Light";
  bool enabled = true;
  LightType type = LightType::Point;
  glm::vec3 position{0.0f, 2.0f, 0.0f};
  glm::vec3 rotationDeg{-90.0f, 0.0f, 0.0f};  // spot direction = rotation * -Z
};
BOOST_DESCRIBE_STRUCT(Light, (), (id, name, enabled, type, position, rotationDeg, color, intensity, range, spotAngleDeg, spotSoftness, castShadows, emitterRadius, lightsFog, fogScattering, heightFieldShadows))

}  // namespace cave
