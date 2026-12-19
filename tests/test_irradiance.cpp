#include <doctest/doctest.h>
#include <carver/Irradiance.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

using namespace cave::carver;
namespace {
using Vec = glm::dvec3;
constexpr double pi = std::numbers::pi;

Vec Sphere(int i, int count)
{
  const double y = (i + 0.5)*2/count - 1;
  const double r = std::sqrt(1-y*y), phi = i*2.399963229728653;
  return {r*std::cos(phi), y, r*std::sin(phi)};
}
}  // namespace

TEST_CASE("Constant incident radiance integrates to pi times RGB for all normals")
{
  SH3 sh{};
  const Vec rgb(0.4,1,0.15);
  // Six axis samples integrate all degree-two polynomials exactly.
  for (int k = 0; k < 3; ++k) {
    Vec axis(0);
    axis[k] = 1;
    for (double side : {-1.,1.}) sh.Project(side*axis, rgb, 4*pi/6);
  }
  const auto zh = ZH3::Fit(sh);
  CHECK(zh.Axis() == Vec(0,1,0));
  for (int i = 0; i < 32; ++i) {
    const auto n = Sphere(i,32);
    CHECK(glm::length(sh.Evaluate(n)-pi*rgb) < 1e-10);
    CHECK(glm::length(zh.Evaluate(n)-pi*rgb) < 1e-10);
  }
  CHECK(ZH3::Fit(SH3{}).Evaluate({1,0,0}) == Vec(0));
}

TEST_CASE("A single emitter has an exact zonal quadratic band")
{
  const auto axis = glm::normalize(Vec(1,-3,2));
  SH3 sh{};
  sh.Project(axis, {4,2,1}, 0.25);
  const auto zh = ZH3::Fit(sh);
  CHECK(glm::length(zh.Axis()-axis) < 1e-12);
  for (int i = 0; i < 128; ++i) {
    const auto n = Sphere(i,128);
    const double mu = glm::dot(axis,n);
    const double exactBand = 0.25 + 0.5*mu + 0.3125*(1.5*mu*mu-0.5);
    CHECK(sh.Evaluate(n).r == doctest::Approx(exactBand));
    CHECK(glm::length(zh.Evaluate(n)-sh.Evaluate(n)) < 1e-10);
  }
}

TEST_CASE("Colored openings compare against direct cosine integration across the sphere")
{
  const Vec dirs[] = {{1,0,0},{-1,0,0},{0,1,0},{0,0,1}};
  const Vec flux[] = {{1,0,0},{0,1,0},{0,0,1},{0.2,0.1,0.3}};
  SH3 sh{};
  for (int k = 0; k < 4; ++k) sh.Project(dirs[k], flux[k], 1);
  const auto zh = ZH3::Fit(sh);
  double reference = 0, full = 0, zonal = 0, linear = 0;
  auto squared = [](Vec v) { return glm::dot(v,v); };
  auto low = zh;
  low.quadratic = Vec(0);
  for (int i = 0; i < 4096; ++i) {
    const auto n = Sphere(i,4096);
    Vec exact(0);
    for (int k = 0; k < 4; ++k) exact += flux[k] * std::max(0., glm::dot(n,dirs[k]));
    reference += squared(exact);
    full += squared(sh.Evaluate(n)-exact);
    zonal += squared(zh.Evaluate(n)-exact);
    linear += squared(low.Evaluate(n)-exact);
  }
  std::printf("Colored openings relative RMS: SH3 %.5f ZH3 %.5f linear %.5f\n",
              std::sqrt(full/reference),std::sqrt(zonal/reference),std::sqrt(linear/reference));
  CHECK(std::sqrt(full/reference) < 0.10);
  CHECK(full < zonal);
  CHECK(zonal < linear);
}

TEST_CASE("Equal opposing lobes use the documented fallback without NaNs")
{
  SH3 sh{};
  sh.Project({1,0,0},Vec(1),1);
  sh.Project({-1,0,0},Vec(1),1);
  auto zh = ZH3::Fit(sh);
  CHECK(zh.Axis() == Vec(0,1,0));
  CHECK(std::isfinite(zh.Evaluate({1,0,0}).r));
  CHECK(glm::length(zh.Evaluate({1,0,0}) - sh.Evaluate({1,0,0})) > 0.1);
}
