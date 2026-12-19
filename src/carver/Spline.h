#pragma once
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace cave::carver {

// Centripetal Catmull-Rom (alpha = 0.5) between p1 and p2, Barry-Goldman form.
template <class V>
V CatmullRom(const V& p0, const V& p1, const V& p2, const V& p3, float u)
{
  auto knot = [](float t, const V& a, const V& b) { return t + std::sqrt(std::max(glm::length(b - a), 1e-4f)); };
  const float t0 = 0.0f, t1 = knot(t0, p0, p1), t2 = knot(t1, p1, p2), t3 = knot(t2, p2, p3);
  const float t = t1 + (t2 - t1) * u;
  const V a1 = (t1 - t) / (t1 - t0) * p0 + (t - t0) / (t1 - t0) * p1;
  const V a2 = (t2 - t) / (t2 - t1) * p1 + (t - t1) / (t2 - t1) * p2;
  const V a3 = (t3 - t) / (t3 - t2) * p2 + (t - t2) / (t3 - t2) * p3;
  const V b1 = (t2 - t) / (t2 - t0) * a1 + (t - t0) / (t2 - t0) * a2;
  const V b2 = (t3 - t) / (t3 - t1) * a2 + (t - t1) / (t3 - t1) * a3;
  return (t2 - t) / (t2 - t1) * b1 + (t - t1) / (t2 - t1) * b2;
}

}  // namespace cave::carver
