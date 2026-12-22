#pragma once
#include <engine/reflect/Reflect.h>
#include <string>
#include <vector>

namespace manifold { class Manifold; }

namespace cave {

enum class ProfileKind { Primitive, Extrude, Wedge, Roof, Sweep, Revolve };
BOOST_DESCRIBE_ENUM(ProfileKind, Primitive, Extrude, Wedge, Roof, Sweep, Revolve)

// Outline and path samples live in the unit box. Insets and wall thickness
// stay in metres after an edit to the object's dimensions.
struct BrushProfile {
  static constexpr size_t maxPoints = 32, maxPath = 24;
  ProfileKind kind = ProfileKind::Primitive;
  std::vector<glm::vec2> points, path;
  float inset = 0, wall = 0;
  bool shell = false;
  float sweepWidth = .2f;
  int segments = 32;
  float degrees = 360;
  bool clip = false, mirrored = false;
  float clipAngle = 0, clipHeight = .25f;
  bool operator==(const BrushProfile&) const = default;
  void MirrorX() { if (kind != ProfileKind::Primitive) mirrored = !mirrored; }
  static BrushProfile Preset(ProfileKind kind);
};
BOOST_DESCRIBE_STRUCT(BrushProfile, (), (kind, points, path, inset, wall, shell, sweepWidth, segments, degrees, clip, mirrored, clipAngle, clipHeight))

bool BuildProfile(const BrushProfile& profile, glm::vec3 dimensions, std::string& error,
                  manifold::Manifold* output = nullptr);
} // namespace cave
