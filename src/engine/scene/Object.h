#pragma once
// A primitive object placed in a level.

#include <engine/reflect/Reflect.h>
#include <engine/scene/Bevel.h>
#include <engine/scene/BrushProfile.h>
#include <engine/scene/Cut.h>

#include <glm/glm.hpp>

#include <engine/scene/Types.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cave {

enum class PrimitiveShape { Box, Sphere, Cylinder, Plane };
BOOST_DESCRIBE_ENUM(PrimitiveShape, Box, Sphere, Cylinder, Plane)

enum class BrushType { Additive, Subtractive, Standalone };
BOOST_DESCRIBE_ENUM(BrushType, Additive, Subtractive, Standalone)

inline constexpr float kPlaneThickness = 0.02f;
inline constexpr float kMinBrushSize = 0.001f;

// Signed local axes of the finished surface, including inward cut faces.
struct FaceMaterials {
  std::string positiveX,negativeX,positiveY,negativeY,positiveZ,negativeZ;
  std::string& At(int face) {
    std::string* slots[]={&positiveX,&negativeX,&positiveY,&negativeY,&positiveZ,&negativeZ};
    return *slots[face];
  }
  const std::string& At(int face) const {
    const std::string* slots[]={&positiveX,&negativeX,&positiveY,&negativeY,&positiveZ,&negativeZ};
    return *slots[face];
  }
  bool Any() const {
    for(int face=0;face<6;++face) if (!At(face).empty()) return true;
    return false;
  }
};
BOOST_DESCRIBE_STRUCT(FaceMaterials, (), (positiveX,negativeX,positiveY,negativeY,positiveZ,negativeZ))

struct SlotOverride { std::string key,material; };
BOOST_DESCRIBE_STRUCT(SlotOverride,(),(key,material))

struct Object {
  BrushType brushType = BrushType::Additive;
  uint32_t id = 0;
  std::string name = "Object";
  PrimitiveShape shape = PrimitiveShape::Box;
  Transform transform;
  Color3 albedo{{0.6f, 0.6f, 0.6f}};
  bool collides = true;
  std::string material;
  FaceMaterials faceMaterials;
  std::string model, modelId;
  std::vector<SlotOverride> overrides;
  Mobility mobility = Mobility::Static;
  bool castShadows = true;
  JointPose playback;
  bool autoClip = true;
  Bevels bevels;
  CutBevels cutBevels;
  // Zero is the original world stack. Separate scopes never cut one another.
  uint32_t booleanScope = 0;
  BrushProfile profile;
  uint32_t order = 0;  // place in the one order, see Cut.h
  CutRule cut;         // of a Subtractive brush
  bool affectsGI=true, visibleInReflectionProbes=true;

  bool Baked() const { return brushType != BrushType::Standalone || mobility != Mobility::Movable; }
  const std::string& SlotName(const std::string& key,const std::string& fallback) const {
    for (const auto& o:overrides) if (o.key==key && !o.material.empty()) return o.material;
    return material.empty()?fallback:material;
  }
  void AssignSlot(const std::string& key,const std::string& value) {
    for (auto& o:overrides) if (o.key==key) {o.material=value;return;}
    if (overrides.size()<64) overrides.push_back({key,value});
  }
};
BOOST_DESCRIBE_STRUCT(Object, (), (id, name, brushType, shape, transform, albedo, collides, material, faceMaterials, model, modelId, overrides, mobility, castShadows, playback, autoClip, bevels, cutBevels, booleanScope, profile, order, cut, affectsGI, visibleInReflectionProbes))

}  // namespace cave
