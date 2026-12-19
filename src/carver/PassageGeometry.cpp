#include "PassageGeometry.h"

#include <carver/Profile.h>
#include <carver/Sdf.h>
#include <carver/Spline.h>

#include <algorithm>
#include <cmath>

namespace cave::carver {

std::vector<CenterlineSample> SampleCenterline(const std::vector<PassagePoint>& pts, float spacing)
{
  std::vector<CenterlineSample> S;
  const size_t n = pts.size();
  if (n < 2) return S;
  auto P = [&](int i) -> glm::vec3 {
    if (i < 0) return 2.0f * pts[0].pos - pts[1].pos;  // extrapolated end points
    if (i >= static_cast<int>(n)) return 2.0f * pts[n - 1].pos - pts[n - 2].pos;
    return pts[i].pos;
  };
  // The floor's height follows a monotone cubic over distance between control
  // points, not the spline: a Catmull-Rom overshoots (it dipped 13.6 cm below
  // the chamber floor to arrive climbing at a level lead-in). Monotone: never
  // above or below its control points, and level wherever two neighbours are.
  std::vector<float> chord(n, 0.0f);
  for (size_t i = 1; i < n; ++i) chord[i] = chord[i - 1] + std::max(glm::distance(pts[i - 1].pos, pts[i].pos), 1e-4f);
  std::vector<glm::vec2> heights(n);
  for (size_t i = 0; i < n; ++i) heights[i] = {chord[i], pts[i].pos.y};
  MonotoneCubic floorHeight;
  floorHeight.Build(heights);
  for (size_t i = 0; i + 1 < n; ++i) {
    const int ii = static_cast<int>(i);
    const int steps = std::max(2, static_cast<int>(std::ceil(glm::length(P(ii + 1) - P(ii)) / spacing)));
    for (int s = 0; s < steps; ++s) {
      if (i > 0 && s == 0) continue;  // shared with the previous span's end
      const float u = static_cast<float>(s) / static_cast<float>(steps - 1);
      CenterlineSample smp{};
      smp.p = CatmullRom(P(ii - 1), P(ii), P(ii + 1), P(ii + 2), u);
      smp.p.y = floorHeight.Eval(glm::mix(chord[i], chord[i + 1], u));
      smp.halfWidth = 0.5f * glm::mix(pts[i].width, pts[i + 1].width, u);
      smp.height = glm::mix(pts[i].height, pts[i + 1].height, u);
      smp.span = ii;
      S.push_back(smp);
    }
  }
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
  for (CenterlineSample& smp : S) {
    const glm::vec3 side = glm::cross(smp.t, worldUp);
    const float w = glm::smoothstep(0.1f, 0.3f, glm::length(side));
    if (w > 0.0f) {
      const glm::vec3 level = glm::normalize(glm::cross(glm::normalize(side), smp.t));  // up, pitched with the path
      glm::vec3 n = glm::mix(smp.n, level, w);
      n -= smp.t * glm::dot(n, smp.t);
      smp.n = glm::normalize(n);
    }
    smp.b = glm::normalize(glm::cross(smp.t, smp.n));
  }
  return S;
}

CenterlineSample CenterlineAt(const std::vector<CenterlineSample>& S, float dist)
{
  if (S.empty()) return {};
  if (dist <= S.front().dist) return S.front();
  if (dist >= S.back().dist) return S.back();
  const auto it = std::lower_bound(S.begin(), S.end(), dist, [](const CenterlineSample& a, float d) { return a.dist < d; });
  const CenterlineSample& b = *it;
  const CenterlineSample& a = *(it - 1);
  const float u = (dist - a.dist) / std::max(b.dist - a.dist, 1e-6f);
  CenterlineSample r = a;
  r.p = glm::mix(a.p, b.p, u);
  r.t = glm::normalize(glm::mix(a.t, b.t, u));
  r.n = glm::normalize(glm::mix(a.n, b.n, u));
  r.b = glm::normalize(glm::cross(r.t, r.n));
  r.halfWidth = glm::mix(a.halfWidth, b.halfWidth, u);
  r.height = glm::mix(a.height, b.height, u);
  r.dist = dist;
  return r;
}

namespace {

// How far in from the footprint outline the chamber's wall stands where a
// passage of this section leaves, from the same profiles the SDF uses (the
// wall is at e = -P(s, h)). Without wall paths the wall below the dome is the
// outline itself. `atFloor`: at the passage floor, on its centre line;
// `lo`/`hi`: least and most over the whole opening (its width along the
// outline, its height up the wall).
void WallOffsets(const Chamber& c, const std::vector<glm::vec2>& outline, float s, float h0, glm::vec2 section, float& atFloor,
                 float& lo, float& hi)
{
  atFloor = lo = hi = 0.0f;
  if (c.wallPaths.empty()) return;
  // Profile width and perimeter as the SDF compiles them: the inradius of
  // the footprint, or the circle's radius.
  float W = std::max(c.radius, 0.25f), perimeter = 6.28318530718f * W;
  if (c.footprint.size() >= 3) {
    perimeter = OutlineLength(outline);
    W = std::max(FootprintInradius(outline), 0.25f);
  }
  ChamberProfiles profiles;
  profiles.Build(c, 0.0f, W, perimeter);  // the dome start only matters without wall paths
  auto offset = [&](float ss, float h) { return glm::clamp(profiles.Offset(ss, h), -profiles.MaxBulge(), 0.95f * W); };
  atFloor = lo = hi = offset(s, h0);
  const float halfSpan = 0.5f * section.x / std::max(perimeter, 1e-3f);
  constexpr int kAcross = 8, kUp = 8;
  for (int i = 0; i <= kAcross; ++i)
    for (int j = 0; j <= kUp; ++j) {
      const float o = offset(s + halfSpan * (2.0f * i / kAcross - 1.0f), h0 + section.y * j / kUp);
      lo = std::min(lo, o);
      hi = std::max(hi, o);
    }
}

}  // namespace

AttachFrame AttachGeometry(const Layout& layout, const Attach& a, const glm::vec3& towards, int depth, glm::vec2 section)
{
  AttachFrame f;
  if (a.kind == AttachKind::Chamber) {
    const Chamber* c = layout.FindChamber(a.id);
    if (!c) return f;
    const std::vector<glm::vec2> outline = ChamberOutline(*c);
    glm::vec2 pt, out2;
    OutlineAt(outline, a.s, pt, out2);
    glm::vec3 x, z;
    ChamberBasis(*c, x, z);
    const glm::vec3 up = glm::normalize(c->up);
    const float h0 = std::max(a.height, 0.0f);
    f.outward = glm::normalize(x * out2.x + z * out2.y);
    // The ends are placed from the wall as it actually stands (wall paths can
    // push it far in or out of the outline), so the passage always runs right
    // through it and the opening is the passage's own section: in by
    // kInside past the innermost part of the wall, out by kLeadIn past the
    // outermost, level in between.
    float atFloor, lo, hi;
    WallOffsets(*c, outline, a.s, h0, section, atFloor, lo, hi);
    const glm::vec3 onOutline = FootprintToWorld(*c, pt) + up * h0;
    f.mouth = onOutline - f.outward * atFloor;
    f.leadIn = onOutline - f.outward * (lo - kLeadIn);
    f.inside = onOutline - f.outward * (hi + kInside);
    f.valid = true;
  } else if (a.kind == AttachKind::Passage) {
    const Passage* host = layout.FindPassage(a.id);
    if (!host || depth > 3) return f;
    const std::vector<CenterlineSample> S = SampleCenterline(PassagePath(layout, *host, depth + 1), 0.25f);
    if (S.size() < 2) return f;
    const CenterlineSample cs = CenterlineAt(S, a.s);
    const glm::vec3 base = cs.p + cs.n * std::max(a.height, 0.0f);
    const float side = glm::dot(cs.b, towards - cs.p) >= 0.0f ? 1.0f : -1.0f;  // leave on the side the branch goes
    f.outward = cs.b * side;
    f.inside = base;  // on the host's centre line
    f.mouth = base + f.outward * cs.halfWidth;
    f.leadIn = f.mouth + f.outward * kLeadIn;
    f.valid = true;
  }
  return f;
}

std::vector<PassagePoint> PassagePath(const Layout& layout, const Passage& p, int depth)
{
  const bool hasFrom = p.fromAttach.kind != AttachKind::None, hasTo = p.toAttach.kind != AttachKind::None;
  if (!hasFrom && !hasTo) return p.points;

  // Where each end heads: the nearest control point, or the other end.
  auto anchor = [&](const Attach& a) {
    const AttachFrame g = AttachGeometry(layout, a, glm::vec3(0.0f), depth);
    return a.kind == AttachKind::Passage ? g.inside : g.mouth;
  };
  const glm::vec3 fromTowards = !p.points.empty() ? p.points.front().pos : anchor(p.toAttach);
  const glm::vec3 toTowards = !p.points.empty() ? p.points.back().pos : anchor(p.fromAttach);
  const float wFrom = p.points.empty() ? p.width : p.points.front().width;
  const float hFrom = p.points.empty() ? p.height : p.points.front().height;
  const float wTo = p.points.empty() ? p.width : p.points.back().width;
  const float hTo = p.points.empty() ? p.height : p.points.back().height;

  std::vector<PassagePoint> out;
  if (hasFrom) {
    const AttachFrame g = AttachGeometry(layout, p.fromAttach, fromTowards, depth, {wFrom, hFrom});
    if (g.valid) {
      out.push_back({g.inside, wFrom, hFrom});
      out.push_back({g.leadIn, wFrom, hFrom});
    }
  }
  out.insert(out.end(), p.points.begin(), p.points.end());
  if (hasTo) {
    const AttachFrame g = AttachGeometry(layout, p.toAttach, toTowards, depth, {wTo, hTo});
    if (g.valid) {
      out.push_back({g.leadIn, wTo, hTo});
      out.push_back({g.inside, wTo, hTo});
    }
  }
  return out.size() >= 2 ? out : p.points;
}

Attach AttachAtPoint(const Layout& layout, AttachKind kind, uint32_t id, const glm::vec3& w)
{
  Attach a;
  a.kind = kind;
  a.id = id;
  if (kind == AttachKind::Chamber) {
    if (const Chamber* c = layout.FindChamber(id)) {
      a.s = OutlineParam(ChamberOutline(*c), WorldToFootprint(*c, w));
      a.height = std::max(glm::dot(w - c->pos, glm::normalize(c->up)), 0.0f);
    }
  } else if (kind == AttachKind::Passage) {
    if (const Passage* host = layout.FindPassage(id)) {
      const std::vector<CenterlineSample> S = SampleCenterline(PassagePath(layout, *host), 0.25f);
      float best = 1e30f;
      for (const CenterlineSample& smp : S) {
        const float d = glm::distance(smp.p, w);
        if (d < best) {
          best = d;
          a.s = smp.dist;
          a.height = std::max(glm::dot(w - smp.p, smp.n), 0.0f);
        }
      }
    }
  }
  return a;
}

float FacingS(const Chamber& c, const glm::vec3& target)
{
  glm::vec2 dir = WorldToFootprint(c, target);
  dir = glm::length(dir) > 1e-4f ? glm::normalize(dir) : glm::vec2(1, 0);
  return OutlineParam(ChamberOutline(c), dir * 1.0e4f);  // nearest outline point to a far point = extreme in that direction
}

void MigrateLayout(Layout& layout)
{
  for (Passage& p : layout.passages) {
    if (p.fromAttach.kind == AttachKind::None && p.points.size() >= 2 && layout.FindChamber(p.from)) {
      p.fromAttach = AttachAtPoint(layout, AttachKind::Chamber, p.from, p.points.front().pos);
      p.points.erase(p.points.begin());
    }
    if (p.toAttach.kind == AttachKind::None && !p.points.empty() && layout.FindChamber(p.to)) {
      p.toAttach = AttachAtPoint(layout, AttachKind::Chamber, p.to, p.points.back().pos);
      p.points.pop_back();
    }
  }
}

}  // namespace cave::carver
