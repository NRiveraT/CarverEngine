#include "Surface.h"

#include <carver/PassageGeometry.h>
#include <carver/PassageSection.h>
#include <carver/Profile.h>
#include <carver/Sdf.h>

#include <algorithm>
#include <cmath>

namespace cave::carver {

bool SurfaceAt(const Layout& layout, const Attach& a, float aroundDeg, SurfaceSample& out)
{
  glm::vec3& point = out.point;
  glm::vec3& normal = out.normal;
  if (a.kind == AttachKind::Chamber) {
    const Chamber* c = layout.FindChamber(a.id);
    if (!c) return false;
    const std::vector<glm::vec2> outline = ChamberOutline(*c);
    glm::vec2 pt, out2;
    OutlineAt(outline, a.s, pt, out2);
    // The wall at (s, h) stands P(s, h) in from the outline (the same
    // profiles the SDF builds; its normal into the rock is (1, P') in
    // (outward, up)).
    const float W = c->footprint.size() >= 3 ? std::max(FootprintInradius(outline), 0.25f) : std::max(c->radius, 0.25f);
    ChamberProfiles profiles;
    profiles.Build(*c, EffectiveDomeStart(layout, *c), W, OutlineLength(outline));
    const float top = profiles.MaxHeight();
    const float h = glm::clamp(a.height, 0.0f, 0.999f * top);
    auto offset = [&](float hh) { return glm::clamp(profiles.Offset(a.s, glm::clamp(hh, 0.0f, 0.999f * top)), -profiles.MaxBulge(), W); };
    const float o = offset(h);
    constexpr float kStep = 0.05f;
    const float slope = glm::clamp((offset(h + kStep) - offset(h - kStep)) / (2.0f * kStep), -50.0f, 50.0f);
    glm::vec3 x, z;
    ChamberBasis(*c, x, z);
    const glm::vec3 up = glm::normalize(c->up);
    const glm::vec3 outward = glm::normalize(x * out2.x + z * out2.y);
    point = FootprintToWorld(*c, pt - out2 * o) + up * h;
    // At (or asked above) the top of the dome: straight up.
    normal = a.height >= top ? up : glm::normalize(outward + up * slope);
    out.up = up;
    out.outward = outward;
    return true;
  }
  if (a.kind == AttachKind::Passage) {
    const Passage* p = layout.FindPassage(a.id);
    if (!p) return false;
    const std::vector<CenterlineSample> S = SampleCenterline(PassagePath(layout, *p), 0.25f);
    if (S.size() < 2) return false;
    const CenterlineSample cs = CenterlineAt(S, a.s);
    const float theta = glm::radians(glm::clamp(aroundDeg, 0.0f, 180.0f));
    PassageWallOffsets offsets;
    offsets.Build(*p);
    const float A = cs.halfWidth, B = cs.height;
    const glm::vec2 inward = EllipseInwardNormal(A, B, theta);
    const float o = std::min(offsets.Offset(cs.dist, theta), 0.8f * std::min(A, B));
    const glm::vec2 local = EllipsePoint(A, B, theta) + inward * o;
    point = cs.p + cs.b * local.x + cs.n * local.y;
    normal = glm::normalize(-(cs.b * inward.x + cs.n * inward.y));
    out.up = cs.n;
    out.outward = cs.b;
    return true;
  }
  return false;
}

Attach SurfaceAttach(const Layout& layout, AttachKind kind, uint32_t id, const glm::vec3& w, float& aroundDeg)
{
  Attach a;
  a.kind = kind;
  a.id = id;
  if (kind == AttachKind::Chamber) {
    if (const Chamber* c = layout.FindChamber(id)) {
      a.s = OutlineParam(ChamberOutline(*c), WorldToFootprint(*c, w));
      a.height = glm::clamp(glm::dot(w - c->pos, glm::normalize(c->up)), 0.0f, c->height);
    }
  } else if (kind == AttachKind::Passage) {
    if (const Passage* p = layout.FindPassage(id)) {
      const std::vector<CenterlineSample> S = SampleCenterline(PassagePath(layout, *p), 0.25f);
      float best = 1e30f;
      for (const CenterlineSample& smp : S) {
        const float d = glm::distance(smp.p, w);
        if (d < best) {
          best = d;
          a.s = smp.dist;
          const glm::vec3 q = w - smp.p;
          aroundDeg = glm::clamp(glm::degrees(std::atan2(glm::dot(q, smp.n), glm::dot(q, smp.b))), 0.0f, 180.0f);
        }
      }
    }
  }
  return a;
}

}  // namespace cave::carver
