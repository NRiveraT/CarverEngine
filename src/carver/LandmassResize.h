#pragma once

#include <carver/Terrain.h>

namespace cave::carver {

// The authored outline in its local frame. Skirt, relief, bevels, other
// shapes and the world-aligned mesh bounds do not define these dimensions.
struct LandmassFootprint {
  glm::vec3 center{0}; // on the reference plane
  glm::vec3 size{0};   // X span, depth below the origin, Z span in metres
};
LandmassFootprint MeasureLandmass(const Shape& shape);

// Signed X/Z indicate the moving sides. Zero keeps that axis centered.
// +Y raises the reference plane and keeps the base fixed. The depth field
// and -Y keep the reference plane fixed. Returns a reason on failure,
// leaving the original shape completely intact.
const char* ResizeLandmass(Shape& shape, glm::vec3 size, glm::ivec3 moving = glm::ivec3(0));

} // namespace cave::carver
