#pragma once
#include <glm/glm.hpp>
#include <array>

namespace cave::carver {

// Real orthonormal SH in world space. Inputs are unit vectors pointing
// toward incoming light. Results are diffuse irradiance, before albedo/pi.
struct SH3 {
  std::array<glm::dvec3, 9> c{};
  void Project(glm::dvec3 direction, glm::dvec3 radiance, double solidAngle);
  glm::dvec3 Evaluate(glm::dvec3 normal) const;
};

// Linear SH plus one RGB quadratic amplitude. The common zonal axis is
// reconstructed from the luminance gradient, so no axis needs storing.
struct ZH3 {
  std::array<glm::dvec3, 4> linear{};
  glm::dvec3 quadratic{};
  static ZH3 Fit(const SH3& sh);
  glm::dvec3 Evaluate(glm::dvec3 normal) const;
  glm::dvec3 Axis() const;
};
}  // namespace cave::carver
