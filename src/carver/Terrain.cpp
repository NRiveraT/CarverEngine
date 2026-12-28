#include "Terrain.h"

#include <array>
#include <carver/Sdf.h>
#include <engine/scene/BevelProfile.h>
#include <carver/Spline.h>
#include <land/LandMath.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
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

json TerrainSource(const Shape& shape,uint64_t land)
{
  auto base=shape;
  base.sculpt={};
  auto& relief=base.terrain.relief;
  // A new plan changes nothing until its heights are there. Then the id of the land differs.
  if (land) relief.plan=std::to_string(land);
  auto source=json(base);
  // The fold asks for the order and for what cuts what. The land itself does not change with them.
  for (const char* other : {"order","cut","sculpt","name"}) source.erase(other);
  source["layer"].erase("visible");
  source["layer"].erase("locked");
  source["terrain"].erase("plants");
  return source;
}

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
      const bool broken = land && shape.terrain.set.On();
      if (shape.exact || broken || layout.params.mesher == MesherKind::DualContouring) f.edge = shape.blend;
      if (!land && f.settings.relative && shape.layer.support) {
        const Form* target = Find(shape.layer.support);
        // Muting or removing the named support suspends its dependents.
        // Never snap them to a lower unrelated floor or the world origin.
        if (!target || target->settings.kind != TerrainKind::Landmass) continue;
      }
      const auto& cfg = f.settings;
      Require(cfg.depth >= minDepth && cfg.depth <= maxDepth && std::abs(cfg.skirt) <= 64 && cfg.noise >= 0 && cfg.noise <= 16 &&
                  cfg.frequency >= .001f && cfg.frequency <= 4 && cfg.reach >= .1f && cfg.reach <= 64 && shape.blend >= 0 &&
                  shape.blend <= 16,
              "Terrain depth, taper, noise, rounding or path reach is outside limits.");
      Validate(cfg.profile);
      for (const auto& o : cfg.overrides) {
        Validate(o.profile);
        if (o.bezier) Require(ValidTangent(o.incoming) && ValidTangent(o.outgoing), "Invalid path tangent.");
      }
      materials_ |= !cfg.material.empty() || (cfg.relief.enabled && !cfg.relief.land.empty());
      f.noise.SetSeed(layout.params.seed);
      f.noise.SetFrequency(cfg.frequency);
      for (auto v : shape.pathPoints) {
        auto p = f.frame.ToWorld(v);
        Require(glm::all(glm::lessThan(glm::abs(p), glm::vec3(worldLimit))), "Non-finite or out-of-world terrain point.");
        if (!land && cfg.relative) p.y += ReferenceHeight({p.x, 0, p.z}, shape.layer.support);
        if (!f.points.empty()) {
          Require(glm::distance(XZ(p), XZ(f.points.back())) > minGap, "Adjacent terrain points must be distinct in plan.");
          if (p.y != f.points.front().y) f.flat = false;
        }
        f.points.push_back(p);
        f.bounds.Expand(p);
      }
      if (land || shape.closedPath)
        Require(glm::distance(XZ(f.points.front()), XZ(f.points.back())) > minGap, "Duplicate closing point.");
      if (land) {
        f.rim = shape.blend;
        f.join=cfg.join; joins_|=f.join>0;
        const float base = f.frame.origin.y - cfg.depth;
        Require(f.bounds.min.y - cfg.noise*cfg.domainScale.y > base + minGap, "Increase landmass depth below the lowest edge.");
        f.bounds.min.y = base;
        const auto scale=cfg.domainScale;
        Require(ValidScale(scale),"Invalid terrain scale.");
        auto lo=XZ(f.bounds.min),hi=XZ(f.bounds.max);
        if (cfg.domainLocked) {
          Require(glm::all(glm::lessThanEqual(glm::abs(cfg.domainOrigin),glm::vec2(1.e5f))) &&
                  glm::all(glm::lessThanEqual(glm::abs(cfg.domainRotation),glm::vec3(1.e6f))),
                  "Invalid terrain source frame.");
          const auto source=RotationFromEulerDeg(cfg.domainRotation);
          const auto rot=f.frame.rot;
          const glm::mat2 fromPlan(XZ(rot[0]),XZ(rot[2]));
          Require(std::abs(glm::determinant(fromPlan))>minPlanDeterminant,"A scaled landmass needs an upright footprint.");
          f.toDomain=glm::mat2(XZ(source[0])/scale.x,XZ(source[2])/scale.z)*glm::inverse(fromPlan);
          f.planOrigin=XZ(f.frame.origin);
          f.sourceOrigin=cfg.domainOrigin;
          lo=hi=f.Domain(XZ(f.points.front()));
          Require(std::abs(glm::determinant(glm::mat2(XZ(source[0]),XZ(source[2]))))>minPlanDeterminant,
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
        if (f.edge>=0) f.Nest();
        if (broken) {
          const auto axes=cfg.domainLocked ? RotationFromEulerDeg(cfg.domainRotation) : f.frame.rot;
          f.fromBlocks=glm::mat2(XZ(axes[0]),XZ(axes[2]));
          f.toBlocks=glm::inverse(f.fromBlocks);
          f.blocksAt=cfg.domainLocked ? f.sourceOrigin : XZ(f.frame.origin);
          f.blocks=RockBlocks(cfg.set,land::Hash(int(shape.id),layout.params.seed,0x51u),.5f*f.most);
        }
        f.mountain.Build(cfg.relief,lo,hi,reliefSamples);
        if (f.mountain.land) { // the stored heights know their own top and bottom
          f.bounds.max.y += cfg.domainScale.y*(cfg.noise+std::max(f.mountain.land->highest,0.f));
          f.bounds.min.y += cfg.domainScale.y*std::min(f.mountain.land->lowest,0.f);
        } else f.bounds.max.y += cfg.ReliefHeight();
        const auto rows=glm::transpose(glm::inverse(f.toDomain));
        // Walls that lean out meet farther away than each of them alone.
        for (const auto& t:f.turns) if (t.sign>0) f.mitre=std::max(f.mitre,1/std::sqrt(std::max(1-.5f*std::max(t.soft,t.soft2),.0025f)));
        const auto pad=f.mitre*std::max(0.f,cfg.skirt)*glm::vec3(glm::length(rows[0]),0,glm::length(rows[1]));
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
      const auto source=TerrainSource(shape,f.mountain.land?f.mountain.land->id:0);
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
  if (!mountain.Empty()) h+=settings.domainScale.y*mountain.Sample(source);
  return strength == 1.f ? h : glm::mix(bounds.min.y, h, strength);
}

void TerrainField::Form::Nest()
{
  const int n=int(outline.size());
  const auto at=[&](int i) { return outline[(i%n+n)%n]; };
  float area=0;
  for (int i=0;i<n;++i) area+=at(i).x*at(i+1).y-at(i).y*at(i+1).x;
  side=area>0 ? 1.f : -1.f;
  walls.clear(); turns.clear(); nest.clear();
  for (int i=0;i<n;++i) {
    const auto t=glm::normalize(at(i+1)-at(i));
    const auto out=side*glm::vec2(t.y,-t.x);
    walls.push_back({out,glm::dot(out,at(i))});
  }
  const auto corner=[&](int k) {
    const auto &b=walls[((k-1)%n+n)%n].out, &a=walls[(k%n+n)%n].out;
    const float turn=b.x*a.y-b.y*a.x; // the same sign as the way round at an outer corner
    const float soft=1-glm::dot(a,b);
    return Turn{soft,side*turn>=0 ? 1.f : -1.f,{},0,soft};
  };
  const auto build=[&](auto&& self, int i, int count) -> void {
    if (count==1) { nest.push_back(i%n); return; }
    const auto a=at(i), e=at(i+count)-a;
    float most=-1;
    int k=i+count/2;
    for (int j=i+1;j<i+count;++j) {
      const auto w=at(j)-a;
      const float d=std::abs(e.x*w.y-e.y*w.x);
      if (d>most*1.0001f) { most=d; k=j; }
    }
    self(self,i,k-i);
    self(self,k,i+count-k);
    turns.push_back(corner(k));
    nest.push_back(-int(turns.size()));
  };
  // Two corners of the hull split the closed outline.
  int s=0;
  for (int i=1;i<n;++i) if (at(i).x<at(s).x || (at(i).x==at(s).x && at(i).y<at(s).y)) s=i;
  int f=s;
  for (int i=0;i<n;++i) if (glm::distance(at(i),at(s))>glm::distance(at(f),at(s))) f=i;
  build(build,s,((f-s)%n+n)%n);
  build(build,f,((s-f)%n+n)%n);
  auto root=corner(f);
  const auto e=at(s)-at(f);
  root.axis=e/glm::dot(e,e);
  root.from=glm::dot(root.axis,at(f));
  root.soft2=corner(s).soft;
  turns.push_back(root);
  nest.push_back(-int(turns.size()));
  // The deepest point decides how large a radius fits: there the top must still reach its height.
  bend=0;
  glm::vec2 lo=at(0), hi=at(0), deep=at(0);
  for (const auto& p:outline) { lo=glm::min(lo,p); hi=glm::max(hi,p); }
  float best=-1e9f;
  for (glm::vec2 step=(hi-lo)/24.f; glm::length(step)>1e-3f*glm::length(hi-lo); step*=.25f) {
    const auto middle=best>-1e8f ? deep : .5f*(lo+hi);
    for (int y=-12;y<=12;++y) for (int x=-12;x<=12;++x) {
      const auto p=middle+step*glm::vec2(x,y);
      if (const float d=-Walls(p); d>best) { best=d; deep=p; }
    }
  }
  float large=glm::length(hi-lo);
  most=0;
  for (int i=0;i<24;++i) { bend=.5f*(most+large); (-Walls(deep)>=bend ? most : large)=bend; }
  bend=std::min(std::max(edge,0.f),most);
}

float TerrainField::Form::Walls(glm::vec2 p) const
{
  std::array<float,256> stack;
  int n=0;
  for (const int k:nest) {
    if (k>=0) { stack[n++]=walls[k].at-glm::dot(walls[k].out,p); continue; }
    const auto& t=turns[-1-k];
    const float b=stack[--n], a=stack[n-1];
    float soft=t.soft;
    if (t.soft2!=soft) soft=glm::mix(soft,t.soft2,glm::smoothstep(.3f,.7f,glm::dot(t.axis,p)-t.from));
    stack[n-1]=t.sign*Rounded(t.sign*a,t.sign*b,bend,soft);
  }
  return -stack[0];
}

float TerrainField::Form::Outside(glm::vec2 p) const { return edge>=0 ? Walls(p) : SdPolygon(outline,p); }

float TerrainField::Form::Rock(glm::vec3 p, float* height) const
{
  const float top = Top(XZ(p)), bottom = bounds.min.y;
  if (height) *height=top;
  const float skirt = settings.skirt * glm::clamp((top - p.y) / std::max(top - bottom, .00001f), 0.f, 1.f);
  // Evaluate in source metres. Returning vertical metres keeps the field
  // compatible with path grading and makes side edits scale with the wall.
  const auto source=Domain(XZ(p));
  const float sy=settings.domainScale.y;
  const float cap = (top - p.y)/sy, base = (p.y - bottom)/sy;
  float rock, foot=0, round=0;
  if (edge>=0) {
    // The wall is measured straight away from its surface, however far it leans.
    const float lean=settings.skirt*sy/std::max(top-bottom,.00001f), slope=1/std::sqrt(1+lean*lean), sine=lean*slope;
    round=std::min(bend,.45f*(top-bottom)/sy);
    foot=1+sine;
    float side=(skirt-Outside(source))*slope;
    if (blocks.Depth()>0) {
      const auto q=toBlocks*(source-blocksAt);
      // Elsewhere the wall is that of a flat top. It only has to tell which blocks are there.
      side=blocks.Break(side,{q.x,(p.y-frame.origin.y)/sy,q.y},bend,[&](const glm::vec3& at) {
        const float deep=std::max(frame.origin.y-bottom,.00001f), leans=settings.skirt*sy/deep;
        const float out=Outside(fromBlocks*glm::vec2(at.x,at.z)+blocksAt)-settings.skirt*glm::clamp(-at.y*sy/deep,0.f,1.f);
        return -out/std::sqrt(1+leans*leans);
      });
    }
    rock=Rounded(cap,side,round,1-sine);
  } else rock=std::min(base,Rounded(cap,skirt-Outside(source),rim));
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
  if (edge>=0) rock=Rounded(rock,base,round,foot);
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

thread_local const Near* Near::current = nullptr;
thread_local bool Near::whole = false, Near::doubt = false;
thread_local uint64_t Near::outside = 0;

void TerrainField::Pick(Near& near, float reach, const Near* within, const SculptStack& edits) const
{
  const size_t count = within ? within->lands.size() : lands_;
  for (size_t n = 0; n < count; ++n) {
    const uint32_t i = within ? within->lands[n] : uint32_t(n);
    const float away = near.box.Distance(forms_[i].bounds);
    if (away <= std::max(reach, forms_[i].join) || edits.Has(forms_[i].id)) near.lands.push_back(i);
    else near.land = std::min(near.land, away);
  }
}

float TerrainField::Land(glm::vec3 p, uint32_t* owner, SculptRead edits, std::vector<Share>* shares) const
{
  const Near* near = Near::At(p);
  const size_t count = near ? near->lands.size() : lands_;
  float rock = -1e9f, height = -1e9f;             // the land so far, and its top
  float bound = near ? -near->land : -1e9f;       // no land can be nearer than this
  for (size_t i = 0; i < count; ++i) {
    const size_t index = near ? near->lands[i] : i;
    if (edits.Late(index)) continue;
    const auto& form = forms_[index];
    const float dist = form.bounds.Distance(p);
    const float delta = edits(form.id,p);
    if (dist > std::max(2.f,form.join) && delta==0) { bound = std::max(bound,-dist); continue; }
    float top=-1e9f;
    uint32_t id = form.id;
    const float value = edits.Trim(id,form.Rock(p,&top)+delta,p);
    float soft=0, mix=0;
    if (form.join>0 && top>-1e8f && height>-1e8f) {
      // A fillet is never larger than the step it fills, so level tops stay level.
      const float k=std::min(Rounding::Of(form.join),std::max(std::abs(top-height),std::min(top,height)-p.y));
      const float h=k>0 ? std::max(k-std::abs(value-rock),0.f)/k : 0.f;
      soft=.25f*k*h*h;
      mix=.5f*h*h;
    }
    if (shares) {
      const float mine=value>rock ? 1-mix : mix;
      for (auto& s : *shares) s.weight*=1-mine;
      shares->push_back({&form,mine});
    }
    if (value > rock) {
      rock = value;
      height = top;
      if (owner) *owner = id;
    }
    rock+=soft;
  }
  if (near) near->Check(std::max(rock,bound) <= -near->land, &Near::land);
  return std::max(rock,bound);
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
  const float depth = settings.depth * strength, round = std::min(std::max(edge, 0.f), .45f * depth);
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
      rock = Rounded(Rounded(below, radius - distance, round), depth - below, round);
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
    if (!path.settings.solidPath || edits.Late(i)) continue;
    uint32_t id = path.id;
    const float value = edits.Trim(id,path.Tread(p)+edits(path.id,p),p);
    if (value > rock) {
      rock = value;
      if (owner) *owner = id;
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
    const auto buried = [&] {
      const Near::Elsewhere above; // edits there: the key of the path and the sculpt boxes in CaveMesher::Prepare
      auto all = edits;
      all.uncut = true; // every land carries the road, whatever its place in the order is
      return Land(high,nullptr,all) > 0;
    };
    if (buried()) continue;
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
