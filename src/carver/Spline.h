#pragma once
#include <glm/glm.hpp>
#include <carver/Layout.h>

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


// Positional interpolation is shared by the SDF, road spans and editor.
// Defaults keep old Catmull-Rom samples, including extrapolated endpoints.
inline TrailOverride SplineControl(const TerrainSettings& settings,int i)
{
  return i>=0 && i<int(settings.overrides.size()) ? settings.overrides[i] : TrailOverride{};
}

inline int SplineSteps(const TerrainSettings& settings, int count)
{
  if (count!=2) return 6;
  for (int i=0;i<2;++i) {
    const auto point=SplineControl(settings,i);
    if (point.bezier || (settings.kind==TerrainKind::None && point.enabled)) return 6;
  }
  return 1;
}

inline glm::vec3 SplinePosition(const std::vector<glm::vec3>& points,const TerrainSettings& cfg,
                                bool closed,int i,float u,const glm::mat3& axes=glm::mat3(1))
{
  const int count=int(points.size());
  if (count<2) return points.empty()?glm::vec3(0):points.front();
  auto point=[&](int j) {
    if (closed) return points[(j+count)%count];
    if (j<0) return 2.f*points.front()-points[1];
    if (j>=count) return 2.f*points.back()-points[count-2];
    return points[j];
  };
  const auto a=SplineControl(cfg,i), b=SplineControl(cfg,(i+1)%count);
  if (!a.bezier && !b.bezier) return CatmullRom(point(i-1),point(i),point(i+1),point(i+2),u);
  const auto start=point(i), end=point(i+1);
  const auto one=start+(a.bezier ? axes*a.outgoing : (end-start)/3.f);
  const auto two=end+(b.bezier ? axes*b.incoming : (start-end)/3.f);
  const float v=1.f-u;
  return (v*v*v)*start + (3.f*v*v*u)*one + (3.f*v*u*u)*two + (u*u*u)*end;
}

struct SplineSample {
  glm::vec3 p{},t{},n{},b{};
  float dist=0, bankDeg=0;
  int span=0;
};

template<class Sample>
void SplineFrames(std::vector<Sample>& S)
{
  if (S.empty()) return;
  S.front().dist=0;
  // Distances, tangents, then rotation-minimising frames by double reflection
  // (Wang et al. 2008), starting with the up vector level across the passage.
  for (size_t k = 1; k < S.size(); ++k) S[k].dist = S[k - 1].dist + glm::distance(S[k - 1].p, S[k].p);
  for (size_t k = 0; k < S.size(); ++k) {
    const glm::vec3 a = S[k > 0 ? k - 1 : 0].p, b = S[std::min(k + 1, S.size() - 1)].p;
    const glm::vec3 d = b - a;
    S[k].t = glm::length(d) > 1e-6f ? glm::normalize(d) : glm::vec3(1, 0, 0);
  }
  glm::vec3 up0 = glm::vec3(0, 1, 0) - S[0].t * glm::dot(glm::vec3(0, 1, 0), S[0].t);
  if (glm::length(up0) < 1e-3f) up0 = glm::vec3(1, 0, 0) - S[0].t * S[0].t.x;
  S[0].n = glm::normalize(up0);
  for (size_t k = 0; k + 1 < S.size(); ++k) {
    const glm::vec3 v1 = S[k + 1].p - S[k].p;
    const float c1 = glm::dot(v1, v1);
    if (c1 < 1e-10f) {
      S[k + 1].n = S[k].n;
      continue;
    }
    const glm::vec3 rL = S[k].n - (2.0f / c1) * glm::dot(v1, S[k].n) * v1;
    const glm::vec3 tL = S[k].t - (2.0f / c1) * glm::dot(v1, S[k].t) * v1;
    const glm::vec3 v2 = S[k + 1].t - tL;
    const float c2 = glm::dot(v2, v2);
    S[k + 1].n = glm::normalize(c2 < 1e-10f ? rL : rL - (2.0f / c2) * glm::dot(v2, rL) * v2);
  }
  // Keep the floor level across the passage: up follows the path's pitch but
  // never rolls. A rotation-minimising frame alone accumulates roll on a path
  // that both turns and climbs (measured: about 10 degrees by the far end,
  // tilting the floor 13 cm into the chamber floor). Only where the path is
  // close to vertical (a shaft), where "level across" means nothing, the
  // rotation-minimising frame is kept.
  const glm::vec3 worldUp(0, 1, 0);
  for (Sample& smp : S) {
    const glm::vec3 side = glm::cross(smp.t, worldUp);
    const float w = glm::smoothstep(0.1f, 0.3f, glm::length(side));
    if (w > 0.0f) {
      const glm::vec3 level = glm::normalize(glm::cross(glm::normalize(side), smp.t));  // up, pitched with the path
      glm::vec3 n = glm::mix(smp.n, level, w);
      n -= smp.t * glm::dot(n, smp.t);
      smp.n = glm::length(n)>1.e-6f ? glm::normalize(n) : level;
    }
    // At a repeated control, the previous normal can be parallel to a
    // new vertical tangent. Restore a finite frame before sampling.
    const auto cross=glm::cross(smp.t,smp.n);
    if (!(glm::length(cross)>1.e-6f)) {
      const auto ref=std::abs(smp.t.x)<.9f?glm::vec3(1,0,0):glm::vec3(0,0,1);
      smp.n=glm::normalize(ref-smp.t*glm::dot(smp.t,ref));
    }
    smp.b = glm::normalize(glm::cross(smp.t, smp.n));
  }

}

inline void BankSpline(std::vector<SplineSample>& line)
{
  SplineFrames(line);
  for (auto& sample:line) {
    if (!sample.bankDeg) continue;
    const auto angle=glm::radians(sample.bankDeg);
    sample.n=sample.n*std::cos(angle)-sample.b*std::sin(angle);
    sample.b=glm::cross(sample.t,sample.n);
  }
}

inline SplineSample SplineAt(const std::vector<SplineSample>& line, float metres)
{
  if (line.empty() || !std::isfinite(metres)) return {};
  if (metres<=0) return line.front();
  if (metres>=line.back().dist) return line.back();
  auto it=std::lower_bound(line.begin(),line.end(),metres,
    [](const auto& sample,float distance) {return sample.dist<distance;});
  const auto& a=*(it-1);
  const auto& b=*it;
  const float u=(metres-a.dist)/std::max(1.e-6f,b.dist-a.dist);
  auto r=a;
  r.p=glm::mix(a.p,b.p,u);
  r.dist=metres;
  r.bankDeg=glm::mix(a.bankDeg,b.bankDeg,u);
  const auto t=glm::mix(a.t,b.t,u);
  if (glm::length(t)>1.e-5f) r.t=glm::normalize(t);
  auto side=glm::cross(r.t,glm::mix(a.n,b.n,u));
  if (glm::length(side)<1.e-5f) side=glm::cross(r.t, std::abs(r.t.y)<.9f?glm::vec3(0,1,0):glm::vec3(1,0,0));
  r.b=glm::normalize(side);
  r.n=glm::cross(r.b,r.t);
  return r;
}

inline glm::vec3 SplineDimensions(const Shape& s,int i)
{
  const auto o=SplineControl(s.terrain,i);
  if (!o.enabled) return glm::vec3(2*std::max(.1f,s.pathRadius),2*std::max(.1f,s.pathRadius),0);
  return {std::clamp(o.profile.width,.2f,100.f), std::clamp(o.height,.2f,100.f),
          std::clamp(o.profile.bankDeg,-180.f,180.f)};
}

}  // namespace cave::carver
