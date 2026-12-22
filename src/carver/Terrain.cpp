#include "Terrain.h"

#include <carver/Sdf.h>
#include <engine/scene/BevelProfile.h>
#include <carver/Spline.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace cave::carver {
namespace {
constexpr size_t groupSize = TerrainField::spanGroupSize;

glm::vec2 XZ(glm::vec3 p) { return {p.x, p.z}; }

void Require(bool ok, const char* message)
{
  if (!ok) throw std::invalid_argument(message);
}

float Side(glm::vec2 a, glm::vec2 b, glm::vec2 p)
{
  const auto d = b - a, v = p - a;
  return d.x * v.y - d.y * v.x;
}

bool CheckBoundary(std::vector<glm::vec2>& poly)
{
  float area = 0;
  const size_t n = poly.size();
  for (size_t i = 0; i < n; ++i) {
    const auto a = poly[i], b = poly[(i + 1) % n], c = poly[(i + 2) % n];
    area += Side(poly[0], a, b);
    Require(std::abs(Side(a, b, c)) > 1e-6f || glm::dot(b - a, c - b) >= 0, "Landmass folds back on itself.");
    for (size_t j = i + 2; j < n; ++j) {
      if (i == 0 && j == n - 1) continue;
      const auto u = poly[j], v = poly[(j + 1) % n];
      if (glm::any(glm::lessThan(glm::max(a, b), glm::min(u, v))) || glm::any(glm::lessThan(glm::max(u, v), glm::min(a, b))))
        continue;
      Require(Side(a, b, u) * Side(a, b, v) > 0 || Side(u, v, a) * Side(u, v, b) > 0,
              "Landmass outline crosses itself. Move the overlapping points apart.");
    }
  }
  Require(std::abs(area) > .01f, "Landmass needs a nonzero footprint.");
  // Winding is only needed by the signed polygon query. Authoring order
  // stays intact, including the outgoing edge associated with each control.
  if (area < 0) std::reverse(poly.begin(), poly.end());
  return area < 0;
}

void Validate(const TrailProfile& profile)
{
  Require(profile.width >= .2f && profile.width <= 64 && profile.left >= 0 && profile.left <= 32 && profile.right >= 0 &&
              profile.right <= 32 && std::abs(profile.bankDeg) <= 45,
          "Invalid surface path width, shoulder or bank.");
}

TrailProfile Mix(TrailProfile a, TrailProfile b, float t)
{
  return {glm::mix(a.width, b.width, t), glm::mix(a.left, b.left, t), glm::mix(a.right, b.right, t),
          glm::mix(a.bankDeg, b.bankDeg, t)};
}

// Expand controls only for geometry. The cap interpolation continues to
// use the authored samples so clipping a corner cannot tilt the whole cap.
void ApplyTerrainBevels(TerrainField::Form& f, bool land, bool closed)
{
  const auto& cfg = f.settings;
  const int n = int(f.points.size());
  auto control = [&](int i) {
    return i < int(cfg.overrides.size()) ? cfg.overrides[i] : TrailOverride{};
  };
  std::vector<glm::vec3> expanded;
  std::vector<TrailOverride> profiles;
  auto add = [&](glm::vec3 p, int i) {
    expanded.push_back(p);
    if (!land) profiles.push_back(control(i));
  };
  bool clockwise = false;
  if (land) {
    for (auto p : f.points) f.outline.push_back(XZ(p));
    clockwise = CheckBoundary(f.outline);
  }
  // Preserve the legacy order of floating point sums for the cap. Resolve
  // all outgoing rim indices before reversing its interpolation samples.
  auto orderCap = [&] {
    if (clockwise) std::reverse(f.points.begin(),f.points.end());
  };
  if (cfg.overrides.empty()) return orderCap();
  std::vector<float> trim(n);
  for (int i = 0; i < n; ++i) {
    if (!closed && (i == 0 || i == n - 1)) continue;
    const auto p = XZ(f.points[i]);
    const auto a = XZ(f.points[(i+n-1)%n]) - p, b = XZ(f.points[(i+1)%n]) - p;
    const float limit = .48f * (std::min(glm::length(a), glm::length(b)) - .011f);
    const float w = BevelWidth(control(i).corner, std::max(0.f,limit));
    if (w > 0 && w * glm::distance(glm::normalize(a),glm::normalize(b)) > .011f) trim[i] = w;
  }
  // Reserve both endpoints for every cut first. Share the remaining
  // control budget in rounds so late bends cannot lose their whole cut.
  std::vector<int> segments(n);
  int spare = int(2 * TerrainField::maxPoints) - n;
  for (int level=1; level<=kMaxBevelSegments && spare; ++level)
    for (int i=0; i<n && spare; ++i)
      if (trim[i] > 0 && BevelSegments(control(i).cornerSegments) >= level) {
        ++segments[i];
        --spare;
      }
  for (int i = 0; i < n; ++i) {
    const auto p = f.points[i], a = f.points[(i+n-1)%n], b = f.points[(i+1)%n];
    const float length = glm::length(XZ(b-p));
    if (trim[i] > 0) {
      const auto first = glm::mix(p,a,trim[i] / glm::length(XZ(a-p)));
      const auto last = glm::mix(p,b,trim[i] / length);
      add(first,i);
      const float cosine = glm::dot(glm::normalize(XZ(a-p)),glm::normalize(XZ(b-p)));
      for (int j=1; j<segments[i]; ++j) {
        const auto w = TurnWeights(j,segments[i],cosine);
        const auto q = p + w.x*(first-p) + w.y*(last-p);
        if (glm::distance(XZ(q),XZ(expanded.back())) > .011f && glm::distance(XZ(q),XZ(last)) > .011f)
          add(q,i);
      }
      add(last,i);
    } else add(p,i);
    if (!land) continue;
    const auto axis = XZ(b-p) / length;
    const float span = length - trim[i] - trim[(i+1)%n];
    const float w = BevelWidth(control(i).rim, std::min(cfg.depth / cfg.domainScale.y * .95f, span * .48f));
    if (w > 0) {
      auto& edge = f.rimCuts.emplace_back(TerrainField::Form::RimCut{XZ(p) + axis * trim[i], axis, span, w, {}});
      const int count = BevelSegments(control(i).rimSegments);
      if (count > 1) for (int j=0;j<count;++j) edge.chords.push_back(BevelChord(j,count));
    }
  }
  orderCap();
  if (expanded.size() == f.points.size()) return;
  Require(expanded.size() <= 2 * TerrainField::maxPoints, "Too many expanded terrain points.");
  if (land) {
    f.outline.clear();
    for (auto p : expanded) f.outline.push_back(XZ(p));
    CheckBoundary(f.outline);
  } else {
    f.points = std::move(expanded);
    f.settings.overrides = std::move(profiles);
  }
}

void BuildSpans(TerrainField::Form& f, bool closed)
{
  const auto& cfg = f.settings;
  const int count = int(f.points.size());
  auto profile = [&](size_t i) {
    return i < cfg.overrides.size() && cfg.overrides[i].enabled ? cfg.overrides[i].profile : cfg.profile;
  };
  for (int i = 0; i < (closed ? count : count - 1); ++i) {
    const auto start = profile(i), end = profile((i + 1) % count);
    auto a = f.points[i];
    auto prev = start;
    const int samples = SplineSteps(cfg,count);
    for (int j = 1; j <= samples; ++j) {
      const float t = float(j) / samples;
      auto b = SplinePosition(f.points,cfg,closed,i,t,f.frame.rot);
      const auto next = Mix(start, end, t);
      Require(glm::distance(XZ(a), XZ(b)) > .0001f, "Surface path contains a vertical or zero-length span.");
      const float halfWidth = .5f * std::max(prev.width, next.width);
      const float radius = halfWidth + std::max({prev.left, prev.right, next.left, next.right});
      const float bank = halfWidth * std::tan(glm::radians(std::max(std::abs(prev.bankDeg), std::abs(next.bankDeg))));
      const float rise = bank + (cfg.solidPath ? 0.f : cfg.reach);
      const glm::vec3 pad(radius, rise, radius);
      Aabb box{glm::min(a, b) - pad, glm::max(a, b) + pad};
      if (cfg.solidPath) box.min.y -= cfg.depth;
      if (f.spans.size() % groupSize == 0) f.groups.emplace_back();
      f.groups.back().Expand(box);
      f.bounds.Expand(box);
      f.spans.push_back({a, b, prev, next, box});
      a = b;
      prev = next;
    }
  }
}
} // namespace

TerrainField::TerrainField(const Layout& layout)
{
  size_t total = 0, reliefSamples = 0;
  for (auto kind : {TerrainKind::Landmass, TerrainKind::SurfacePath}) {
    for (const auto& shape : layout.shapes) {
      if (shape.terrain.kind != kind || !shape.Active()) continue;
      const bool land = kind == TerrainKind::Landmass;
      if (!land && !shape.terrain.solidPath && !lands_) continue; // a saved grade has no support
      const size_t n = shape.pathPoints.size();
      total += n;
      Require(n >= (land || shape.closedPath ? 3u : 2u) && n <= maxPoints && total <= maxTotalPoints && forms_.size() < maxForms,
              "Terrain exceeds form or point limits, or has too few points.");
      Require(shape.id && !(shape.id & kExteriorIdBit) && !Find(shape.id), "Invalid or duplicate terrain ID.");
      Require(shape.terrain.overrides.size() <= maxPoints && shape.terrain.material.size() <= 192, "Oversized terrain profile.");
      Form f{};
      f.id = shape.id;
      Require(shape.attach.kind == AttachKind::None && ShapeFrameOf(layout, shape, f.frame), "Terrain must be a free shape.");
      f.strength = shape.LayerStrength();
      f.settings = shape.terrain;
      if (!land && f.settings.relative && shape.layer.support) {
        const Form* target = Find(shape.layer.support);
        // Muting or removing the named support suspends its dependents.
        // Never snap them to a lower unrelated floor or the world origin.
        if (!target || target->settings.kind != TerrainKind::Landmass) continue;
      }
      const auto& cfg = f.settings;
      Require(cfg.depth >= .25f && cfg.depth <= 256 && std::abs(cfg.skirt) <= 64 && cfg.noise >= 0 && cfg.noise <= 16 &&
                  cfg.frequency >= .001f && cfg.frequency <= 4 && cfg.reach >= .1f && cfg.reach <= 64 && shape.blend >= 0 &&
                  shape.blend <= 16,
              "Terrain depth, taper, noise, rounding or path reach is outside limits.");
      Validate(cfg.profile);
      for (const auto& o : cfg.overrides) {
        Validate(o.profile);
        if (o.bezier) Require(glm::all(glm::lessThanEqual(glm::abs(o.incoming),glm::vec3(512.f))) &&
                              glm::all(glm::lessThanEqual(glm::abs(o.outgoing),glm::vec3(512.f))),
                              "Invalid path tangent.");
      }
      materials_ |= !cfg.material.empty();
      f.noise.SetSeed(layout.params.seed);
      f.noise.SetFrequency(cfg.frequency);
      for (auto v : shape.pathPoints) {
        auto p = f.frame.ToWorld(v);
        Require(glm::all(glm::lessThan(glm::abs(p), glm::vec3(100000.f))), "Non-finite or out-of-world terrain point.");
        if (!land && cfg.relative) p.y += ReferenceHeight({p.x, 0, p.z}, shape.layer.support);
        if (!f.points.empty()) {
          Require(glm::distance(XZ(p), XZ(f.points.back())) > .01f, "Adjacent terrain points must be distinct in plan.");
          if (p.y != f.points.front().y) f.flat = false;
        }
        f.points.push_back(p);
        f.bounds.Expand(p);
      }
      if (land || shape.closedPath)
        Require(glm::distance(XZ(f.points.front()), XZ(f.points.back())) > .01f, "Duplicate closing point.");
      if (land) {
        f.rim = shape.blend;
        const float base = f.frame.origin.y - cfg.depth;
        Require(f.bounds.min.y - cfg.noise*cfg.domainScale.y > base + .01f, "Increase landmass depth below the lowest edge.");
        f.bounds.min.y = base;
        const auto scale=cfg.domainScale;
        Require(glm::all(glm::greaterThanEqual(scale,glm::vec3(.00001f))) &&
                glm::all(glm::lessThanEqual(scale,glm::vec3(1.e5f))),"Invalid terrain scale.");
        auto lo=XZ(f.bounds.min),hi=XZ(f.bounds.max);
        if (cfg.domainLocked) {
          Require(glm::all(glm::lessThanEqual(glm::abs(cfg.domainOrigin),glm::vec2(1.e5f))) &&
                  glm::all(glm::lessThanEqual(glm::abs(cfg.domainRotation),glm::vec3(1.e6f))),
                  "Invalid terrain source frame.");
          const auto source=RotationFromEulerDeg(cfg.domainRotation);
          const auto rot=f.frame.rot;
          const glm::mat2 fromPlan(XZ(rot[0]),XZ(rot[2]));
          Require(std::abs(glm::determinant(fromPlan))>.0001f,"A scaled landmass needs an upright footprint.");
          f.toDomain=glm::mat2(XZ(source[0])/scale.x,XZ(source[2])/scale.z)*glm::inverse(fromPlan);
          f.planOrigin=XZ(f.frame.origin);
          f.sourceOrigin=cfg.domainOrigin;
          lo=hi=f.Domain(XZ(f.points.front()));
          Require(std::abs(glm::determinant(glm::mat2(XZ(source[0]),XZ(source[2]))))>.0001f,
                  "Invalid source footprint.");
          // The cap, edge bevels, skirt and relief all live in the same
          // plan coordinates. Keep Y and the public bounds in world metres.
          for (auto& point:f.points) {
            const auto q=f.Domain(XZ(point));
            point.x=q.x;
            point.z=q.y;
            lo=glm::min(lo,q);
            hi=glm::max(hi,q);
          }
          // A few ulps from undoing a gizmo scale must not turn a 58 m
          // footprint into 117 intervals instead of 116 during erosion.
          for (int i=0;i<2;++i) {
            const float span=hi[i]-lo[i], nearest=.5f*std::round(span*2.f);
            if (nearest>0 && std::abs(span-nearest)<=1.e-5f*span) hi[i]=lo[i]+nearest;
          }
        }
        Require(glm::all(glm::lessThanEqual(glm::max(glm::abs(lo),glm::abs(hi)),glm::vec2(2.e5f))),
                "Terrain source footprint outside limits.");
        ApplyTerrainBevels(f,true,true);
        f.mountain.Build(cfg.relief,lo,hi,reliefSamples);
        f.bounds.max.y += cfg.ReliefHeight();
        const auto rows=glm::transpose(glm::inverse(f.toDomain));
        const auto pad=std::max(0.f,cfg.skirt)*glm::vec3(glm::length(rows[0]),0,glm::length(rows[1]));
        f.bounds.min -= pad;
        f.bounds.max += pad;
        ++lands_;
      } else {
        ApplyTerrainBevels(f,false,shape.closedPath);
        BuildSpans(f, shape.closedPath);
        solids_ |= cfg.solidPath;
      }
      Require(glm::all(glm::lessThanEqual(f.bounds.max - f.bounds.min, glm::vec3(1024))), "Terrain footprint too large.");
      // Track relative order locally. Inserting a layer before a distant
      // valley must not change that valley's geometry key.
      auto baseShape=shape;
      baseShape.sculpt={};
      auto source = json(baseShape);
      source.erase("sculpt");
      source.erase("name");
      source["layer"].erase("visible");
      source["layer"].erase("locked");
      f.key = std::hash<std::string>{}(source.dump() + json(f.points).dump()) | 1ull;
      for (const auto& earlier : forms_)
        if (earlier.settings.kind == kind && f.bounds.Inflated(2.f).Overlaps(earlier.bounds))
          f.key = ((f.key ^ earlier.id) * 1099511628211ull) | 1ull;
      // Grading also depends on support within the whole vertical window.
      // Rebuild a crossing trail if its supporting terrain is moved away.
      if (!land && (!cfg.solidPath || cfg.relative))
        for (size_t j = 0; j < lands_; ++j)
          if (f.bounds.Overlaps(forms_[j].bounds)) f.key = (f.key ^ forms_[j].key) * 1099511628211ull + 1;
      forms_.push_back(std::move(f));
    }
  }
}

const TerrainField::Form* TerrainField::Find(uint32_t id) const
{
  for (auto& form : forms_)
    if (form.id == id) return &form;
  return nullptr;
}

float TerrainField::Form::Top(glm::vec2 q) const
{
  const auto source=Domain(q);
  float h = points.front().y;
  if (!flat) {
    // Inverse-square interpolation keeps the cap inside the authored range.
    float weight = 0, sum = 0;
    for (auto p : points) {
      const auto d = XZ(p) - source;
      const float w = 1.f / std::max(glm::dot(d, d), 1e-7f);
      sum += w * p.y;
      weight += w;
    }
    h = sum / weight;
  }
  if (settings.noise > 0) h += settings.domainScale.y * settings.noise * noise.GetNoise(source.x,source.y);
  if (!mountain.heights.empty()) h+=settings.domainScale.y*mountain.Sample(source);
  return strength == 1.f ? h : glm::mix(bounds.min.y, h, strength);
}

float TerrainField::Form::Rock(glm::vec3 p) const
{
  const float top = Top(XZ(p)), bottom = bounds.min.y;
  const float skirt = settings.skirt * glm::clamp((top - p.y) / std::max(top - bottom, .00001f), 0.f, 1.f);
  // Evaluate in source metres. Returning vertical metres keeps the field
  // compatible with path grading and makes side edits scale with the wall.
  const auto source=Domain(XZ(p));
  const float sy=settings.domainScale.y;
  const float cap = (top - p.y)/sy, wall = skirt - SdPolygon(outline,source);
  const float blend = rim > 0 ? std::max(rim - std::abs(cap - wall), 0.f) / rim : 0;
  float rock = std::min((p.y - bottom)/sy, std::min(cap, wall) - .25f * rim * blend * blend);
  // Distance to the finite edge rather than the nearest polygon index.
  // Taper at either end so adjacent unselected sides keep their profile.
  for (const auto& edge : rimCuts) {
    const auto q = source - edge.start;
    const float t = glm::dot(q, edge.axis);
    const float w = std::min({edge.width, t, edge.length - t});
    if (w <= 0) continue;
    const float side = std::abs(edge.axis.x * q.y - edge.axis.y * q.x);
    float cut = (cap + side + skirt - w) * .70710678f;
    if (!edge.chords.empty()) {
      cut = 1e9f;
      for (auto c : edge.chords)
        cut = std::min(cut,c.x*cap + c.y*(side + skirt) - c.z*w);
    }
    rock = std::min(rock, std::max(cut, rock - w));
  }
  return rock*sy;
}

float TerrainField::ReferenceHeight(glm::vec3 p, uint32_t support) const
{
  if (support) {
    const Form* target = Find(support);
    return target && target->settings.kind == TerrainKind::Landmass ? target->Top(XZ(p)) : p.y;
  }
  float h = -1e9f;
  for (size_t i = 0; i < lands_; ++i)
    if (SdPolygon(forms_[i].outline, forms_[i].Domain(XZ(p))) <= 0) h = std::max(h, forms_[i].Top(XZ(p)));
  return h == -1e9f ? p.y : h;
}

float TerrainField::Land(glm::vec3 p, uint32_t* owner, SculptRead edits) const
{
  float rock = -1e9f;
  for (size_t i = 0; i < lands_; ++i) {
    const auto& form = forms_[i];
    const float dist = form.bounds.Distance(p);
    const float delta = edits(form.id,p);
    const float value = dist > 2.f && delta==0 ? -dist : form.Rock(p)+delta;
    if (value > rock) {
      rock = value;
      if (owner) *owner = form.id;
    }
  }
  return rock;
}

bool CanAddTerrainPoint(const Layout& layout, const Shape& path)
{
  if (path.pathPoints.size() >= TerrainField::maxPoints) return false;
  size_t count = 0;
  for (const auto& s : layout.shapes)
    if (s.IsTerrain()) count += s.pathPoints.size();
  return count < TerrainField::maxTotalPoints;
}

bool SurfacePathDrag::Begin(const Layout& layout, const Shape& s, int index, bool duplicatePoint)
{
  if (index < 0 || index >= int(s.pathPoints.size()) || s.pathPoints.size() > TerrainField::maxPoints ||
      s.terrain.overrides.size() > TerrainField::maxPoints) return false;
  if (duplicatePoint && (s.IsTerrain() ? !CanAddTerrainPoint(layout,s) : s.pathPoints.size() == TerrainField::maxPoints))
    return false;
  duplicate = duplicatePoint;
  shape = s.id;
  source = index;
  copy = -1;
  points = s.pathPoints;
  overrides = s.terrain.overrides;
  return true;
}

int SurfacePathDrag::Restore(Shape& s)
{
  if (!shape || s.id != shape) return -1;
  if (!duplicate || copy >= 0) {
    s.pathPoints = points;
    s.terrain.overrides = overrides;
    copy = -1;
  }
  return source;
}

int SurfacePathDrag::Move(Shape& s, const ShapeFrame& frame, glm::vec3 local)
{
  if (!shape || s.id != shape) return -1;
  const int n = int(points.size());
  const bool closed = s.closedPath || s.terrain.kind == TerrainKind::Landmass;
  const int at = source == 0 && !closed ? 0 : source + 1;
  // TerrainField requires separation in plan, even when the heights differ.
  const auto world = frame.ToWorld(local);
  if (!glm::all(glm::lessThan(glm::abs(world), glm::vec3(100000.f)))) return Restore(s);
  for (int i : {duplicate ? at - 1 : source - 1, duplicate ? at : source + 1}) {
    if (!closed && (i < 0 || i >= n)) continue;
    const auto other = frame.ToWorld(points[(i + n) % n]);
    const float separation = s.IsTerrain() ? glm::distance(XZ(world), XZ(other)) : glm::distance(world, other);
    if (separation <= .01f) return Restore(s);
  }
  if (!duplicate) {
    s.pathPoints[source] = local;
    return source;
  }
  if (copy < 0) {
    auto& profiles = s.terrain.overrides;
    if (!profiles.empty()) {
      profiles.resize(n);
      const auto profile = profiles[source];
      profiles.insert(profiles.begin() + at, profile);
    }
    s.pathPoints.insert(s.pathPoints.begin() + at, local);
    copy = at;
  } else {
    s.pathPoints[copy] = local;
  }
  return copy;
}

Shape SurfacePathAt(glm::vec3 position, const TerrainField* terrain, bool hit, float voxelSize)
{
  auto path = MakeShapePreset(ShapePreset::SurfacePath);
  auto& cfg = path.terrain;
  const float lift = glm::clamp(2.f * voxelSize, .4f, 1.f);
  // A wall, an underside or a primitive is not a landmass top. A grade
  // there would have no effect. Start with a self-supporting tread instead.
  const glm::vec3 up(0, lift, 0);
  const bool supported = hit && terrain && terrain->HasLandmass() &&
                         terrain->Land(position - up) > 0 && terrain->Land(position + up) <= 0;
  cfg.solidPath = !supported;
  cfg.depth = std::max(1.f, 4.f * voxelSize);
  path.pos = position + (hit ? up : glm::vec3(0));
  return path;
}

// Positive inside a closed tread. Project in plan so every point on a
// cross-section shares one height, even on a steep ramp. Clamped endpoints
// give round caps. A separate height window keeps stacked spans independent.
float TerrainField::Form::Tread(glm::vec3 p) const
{
  const float far = bounds.Distance(p);
  if (far > 1.f) return -far;
  float closest = 1e9f, verticalGap = 1.f, rock = -1.f;
  const float depth = settings.depth * strength;
  const bool loop = glm::distance(spans.front().a, spans.back().b) < .001f;
  for (size_t g = 0; g < groups.size(); ++g) {
    if (groups[g].Distance(p) > 1.f) continue;
    const size_t end = std::min(spans.size(), (g + 1) * groupSize);
    for (size_t i = g * groupSize; i < end; ++i) {
      const auto& s = spans[i];
      if (s.bounds.Distance(p) > 1.f) continue;
      const auto line = XZ(s.b - s.a), offset = XZ(p - s.a);
      const float t = glm::clamp(glm::dot(line, offset) / glm::dot(line, line), 0.f, 1.f);
      // An interior span's cap must not protrude through a ramp. Keep a
      // vertex only if neither of its adjoining segments lies closer in plan.
      if (t == 0 && (i > 0 || loop)) {
        const auto& prev = i ? spans[i - 1] : spans.back();
        if (glm::dot(offset, XZ(prev.b - prev.a)) < 0) continue;
      }
      if (t == 1 && (i + 1 < spans.size() || loop)) {
        const auto& next = i + 1 < spans.size() ? spans[i + 1] : spans.front();
        if (glm::dot(XZ(p - s.b), XZ(next.b - next.a)) > 0) continue;
      }
      const auto lateral = offset - line * t;
      const float distance = glm::length(lateral);
      const auto profile = Mix(s.start, s.end, t);
      const float side = glm::dot(glm::normalize(glm::vec2(-line.y, line.x)), lateral);
      const float half = .5f * profile.width;
      const float bank = glm::clamp(side, -half, half) * std::tan(glm::radians(profile.bankDeg));
      const float below = glm::mix(s.a.y, s.b.y, t) + bank - p.y;
      // Pick the deck containing this elevation before comparing lateral
      // distances. Overlapping turns of a spiral must not cut each other.
      const float gap = std::max({-below, below - depth, 0.f});
      if (gap > verticalGap || (gap == verticalGap && distance > closest)) continue;
      const float shoulder = side < 0 ? profile.left : profile.right;
      const float radius = half + shoulder * glm::clamp(below / depth, 0.f, 1.f);
      if (distance > radius + 1.f) continue;
      rock = std::min({below, depth - below, radius - distance});
      verticalGap = gap;
      closest = distance;
    }
  }
  return rock;
}

float TerrainField::SolidPaths(glm::vec3 p, uint32_t* owner, SculptRead edits) const
{
  float rock = -1e9f;
  for (size_t i = lands_; i < forms_.size(); ++i) {
    const auto& path = forms_[i];
    if (!path.settings.solidPath) continue;
    const float value = path.Tread(p)+edits(path.id,p);
    if (value > rock) {
      rock = value;
      if (owner) *owner = path.id;
    }
  }
  return rock;
}

// Grade the closest span of each path once. Separate vertical windows allow
// a switchback or a tunnel to run under the same plan position.
float TerrainField::Grade(glm::vec3 p, float rock, uint32_t* owner, SculptRead edits) const
{
  for (size_t i = lands_; i < forms_.size(); ++i) {
    const auto& path = forms_[i];
    if (path.settings.solidPath) continue;
    if (path.bounds.Distance(p) > 0) continue;
    const auto& cfg = path.settings;
    float closest = 1e9f, target = 0, weight = 0;
    for (size_t g = 0; g < path.groups.size(); ++g) {
      if (path.groups[g].Distance(p) > 0) continue;
      const size_t end = std::min(path.spans.size(), (g + 1) * groupSize);
      for (size_t k = g * groupSize; k < end; ++k) {
        const auto& s = path.spans[k];
        if (s.bounds.Distance(p) > 0) continue;
        const auto line = XZ(s.b - s.a), offset = XZ(p - s.a);
        const float t = glm::clamp(glm::dot(line, offset) / glm::dot(line, line), 0.f, 1.f);
        const auto lateral = offset - line * t;
        const float distance = glm::length(lateral);
        if (distance >= closest) continue;
        const auto profile = Mix(s.start, s.end, t);
        const float side = glm::dot(glm::normalize(glm::vec2(-line.y, line.x)), lateral);
        const float half = .5f * profile.width;
        const float shoulder = side < 0 ? profile.left : profile.right;
        if (distance > half + shoulder) continue;
        const float bank = glm::clamp(side, -half, half) * std::tan(glm::radians(profile.bankDeg));
        const float h = glm::mix(s.a.y, s.b.y, t) + bank - p.y;
        if (std::abs(h) >= cfg.reach) continue;
        closest = distance;
        target = h;
        const float lateralWeight = distance <= half ? 1.f : 1.f - glm::smoothstep(half, half + shoulder, distance);
        weight = lateralWeight * (1.f - glm::smoothstep(.75f * cfg.reach, cfg.reach, std::abs(h)));
      }
    }
    if (weight <= 0) continue;
    // Require a surface in the grade window. Moving a trail clear of
    // the ground must not create a suspended ribbon or a buried air pocket.
    const float elevation = p.y + target;
    const glm::vec3 high(p.x, elevation + cfg.reach, p.z);
    if (Land(high,nullptr,edits) > 0) continue;
    float support = 0;
    for (size_t j = 0; j < lands_; ++j) {
      const auto& f = forms_[j];
      if (p.y < f.bounds.min.y || f.bounds.max.y < elevation - cfg.reach) continue;
      // Thin islands can have their underside inside the reach.
      const float low = std::max(elevation - cfg.reach, f.bounds.min.y + .05f);
      if (low >= elevation) continue;
      const glm::vec3 bottom(p.x,low,p.z);
      support = std::max(support, f.Rock(bottom)+edits(f.id,bottom));
    }
    if (support <= 0) continue;
    if (cfg.grading == Grading::Cut && target > rock) continue;
    if (cfg.grading == Grading::Fill && target < rock) continue;
    weight *= path.strength;
    rock = glm::mix(rock, target+edits(path.id,p), weight);
    if (owner && weight >= .5f) *owner = path.id;
  }
  return rock;
}
} // namespace cave::carver
