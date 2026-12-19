#include "Irradiance.h"
#include <cmath>
#include <numbers>

namespace cave::carver {
namespace {
using RGB = glm::dvec3;
std::array<double, 9> Basis(glm::dvec3 d)
{
  const auto x = d.x, y = d.y, z = d.z;
  return {0.28209479177387814,
          0.4886025119029199*x, 0.4886025119029199*y, 0.4886025119029199*z,
          1.0925484305920792*x*y, 1.0925484305920792*y*z,
          0.31539156525252005*(3*z*z-1), 1.0925484305920792*x*z,
          0.5462742152960396*(x*x-y*y)};
}
}  // namespace

void SH3::Project(glm::dvec3 direction, RGB radiance, double solidAngle)
{
  // Convolve radiance with the clamped cosine kernel once, at projection.
  const auto y = Basis(direction);
  for (size_t i = 0; i < c.size(); ++i) {
    const double band = i == 0 ? 1.0 : i < 4 ? 2.0/3.0 : 0.25;
    c[i] += radiance * (solidAngle * y[i] * std::numbers::pi * band);
  }
}

RGB SH3::Evaluate(glm::dvec3 normal) const
{
  const auto y = Basis(normal);
  RGB value(0);
  for (size_t i = 0; i < c.size(); ++i) value += c[i] * y[i];
  return value;
}

glm::dvec3 ZH3::Axis() const
{
  const RGB luma(0.2126, 0.7152, 0.0722);
  const glm::dvec3 gradient(glm::dot(linear[1], luma), glm::dot(linear[2], luma),
                            glm::dot(linear[3], luma));
  // Opposing sources may cancel. Use a reproducible world-up axis.
  return glm::length(gradient) > 1e-10 * glm::length(linear[0])
      ? glm::normalize(gradient) : glm::dvec3(0,1,0);
}

ZH3 ZH3::Fit(const SH3& sh)
{
  ZH3 result{};
  for (size_t i = 0; i < 4; ++i) result.linear[i] = sh.c[i];
  // By the addition theorem, the least squares amplitude of P2 for
  // this fixed axis is the original degree-two band evaluated there.
  const auto y = Basis(result.Axis());
  for (size_t i = 4; i < 9; ++i) result.quadratic += sh.c[i] * y[i];
  return result;
}

RGB ZH3::Evaluate(glm::dvec3 normal) const
{
  const auto y = Basis(normal);
  const double mu = glm::dot(normal, Axis());
  RGB value = quadratic * (1.5 * mu * mu - 0.5);
  for (size_t i = 0; i < 4; ++i) value += linear[i] * y[i];
  return value;
}
}  // namespace cave::carver
