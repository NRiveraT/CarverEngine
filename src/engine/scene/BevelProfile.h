#pragma once
#include <engine/scene/Bevel.h>

namespace cave {

// Inward distances from the two original faces. Pin the endpoints so
// the arc and the untouched faces meet exactly even at large scales.
inline glm::vec2 BevelArc(int i, int n)
{
  if (i == 0) return {1,0};
  if (i == n) return {0,1};
  const float t = 1.57079632679f * float(i) / n;
  return {1.f - std::sin(t), 1.f - std::cos(t)};
}

// Normal and offset of one chord in positive inward-distance coordinates.
inline glm::vec3 BevelChord(int i, int n)
{
  const auto a = BevelArc(i,n), b = BevelArc(i+1,n);
  const auto normal = glm::normalize(glm::vec2(b.y-a.y,a.x-b.x));
  return {normal,glm::dot(a,normal)};
}

// Circular fillet at an arbitrary turn angle. The rational quadratic
// has tangent endpoints a,b and control point at the original junction.
// Return weights on the two vectors from that junction to the endpoints.
inline glm::vec2 TurnWeights(int i, int n, float cosine)
{
  const float t = float(i)/n, s = 1.f-t;
  const float k = std::sqrt(glm::clamp(.5f * (1.f-cosine),0.f,1.f));
  return glm::vec2(s*s,t*t) / (s*s + 2.f*s*t*k + t*t);
}

// One common set of supporting planes for Manifold and Carver. A box
// corner is a triangular patch. Across each of its three sides the
// samples reduce to the same quarter circle as an isolated edge.
inline void AppendBevelPlanes(std::vector<glm::vec4>& out, int feature, glm::vec3 half, float width, int count)
{
  const int n = BevelSegments(count);
  const bool cylinder = feature >= 20;
  if (n == 1) {
    out.push_back(cylinder ? glm::vec4(1.f, feature == 20 ? -1.f : 1.f, 0.f, width-half.x-half.y)*.70710678f
                           : BevelPlane(feature,half,width));
    return;
  }
  const auto sides = cylinder ? glm::vec3(1.f,feature == 20 ? -1.f : 1.f,0.f) : BoxFeature(feature);
  auto emit = [&](glm::vec3 inward,float offset) {
    out.emplace_back(sides*inward, width*offset - glm::dot(inward,half));
  };
  if (feature < 12 || cylinder) {
    const int x = sides.x == 0 ? 1 : 0, y = sides.z == 0 ? 1 : 2;
    for (int i=0;i<n;++i) {
      const auto chord = BevelChord(i,n);
      glm::vec3 normal(0);
      normal[x] = chord.x;
      normal[y] = chord.y;
      emit(normal,chord.z);
    }
    return;
  }

  // The separable convex coordinate samples have increasing finite
  // differences. Each little triangle is a supporting plane of the cap.
  std::array<float,kMaxBevelSegments+1> d{};
  for (int i=0;i<=n;++i) d[i] = BevelArc(i,n).y;
  auto point = [&](int i,int j) { return glm::vec3(d[i],d[j],d[n-i-j]); };
  auto facet = [&](glm::vec3 a,glm::vec3 b,glm::vec3 c) {
    const auto normal = glm::normalize(glm::abs(glm::cross(b-a,c-a)));
    emit(normal,glm::dot(normal,a));
  };
  for (int i=0;i<n;++i) for (int j=0;i+j<n;++j) {
    const auto b = point(i+1,j), c = point(i,j+1);
    facet(point(i,j),b,c);
    if (i+j+2<=n) facet(point(i+1,j+1),b,c);
  }
}
} // namespace cave
