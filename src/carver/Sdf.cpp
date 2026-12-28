#include "Sdf.h"

#include <carver/Exterior.h>
#include <carver/PrimitiveResize.h>
#include <carver/PassageGeometry.h>
#include <carver/Spline.h>
#include <carver/SculptKernel.h>
#include <land/LandMath.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace cave::carver {
namespace {

// Polynomial smooth minimum (Inigo Quilez, "smooth minimum"); k = blend radius.
float SmoothMin(float a, float b, float k)
{
  k = Rounding::Of(k);
  if (k <= 0.0f) return std::min(a, b);
  const float h = std::max(k - std::abs(a - b), 0.0f) / k;
  return std::min(a, b) - h * h * k * 0.25f;
}

float SmoothMax(float a, float b, float k) { return -SmoothMin(-a, -b, k); }

uint64_t Fnv64(const void* data, size_t n, uint64_t h = 1469598103934665603ull)
{
  const auto* b = static_cast<const unsigned char*>(data);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

// Approximate signed distance to an axis-aligned ellipse (Inigo Quilez).
// Exact when the radii are equal.
float SdEllipseApprox(const glm::vec2& p, const glm::vec2& r)
{
  const float k0 = glm::length(p / r);
  if (k0 < 1e-6f) return -std::min(r.x, r.y);
  const float k1 = glm::length(p / (r * r));
  return k0 * (k0 - 1.0f) / k1;
}

}  // namespace

float SdPolygon(const std::vector<glm::vec2>& v, const glm::vec2& p)
{
  const size_t n = v.size();
  float d = glm::dot(p - v[0], p - v[0]);
  float s = 1.0f;
  for (size_t i = 0, j = n - 1; i < n; j = i, ++i) {
    const glm::vec2 e = v[j] - v[i];
    const glm::vec2 w = p - v[i];
    const glm::vec2 b = w - e * glm::clamp(glm::dot(w, e) / glm::dot(e, e), 0.0f, 1.0f);
    d = std::min(d, glm::dot(b, b));
    const bool c0 = p.y >= v[i].y, c1 = p.y < v[j].y, c2 = e.x * w.y > e.y * w.x;
    if ((c0 && c1 && c2) || (!c0 && !c1 && !c2)) s = -s;
  }
  return s * std::sqrt(d);
}

std::vector<glm::vec2> SampleClosedCurve(const std::vector<glm::vec2>& pts, int samplesPerSpan)
{
  std::vector<glm::vec2> out;
  const size_t n = pts.size();
  for (size_t i = 0; i < n; ++i) {
    const glm::vec2& p0 = pts[(i + n - 1) % n];
    const glm::vec2& p1 = pts[i];
    const glm::vec2& p2 = pts[(i + 1) % n];
    const glm::vec2& p3 = pts[(i + 2) % n];
    for (int s = 0; s < samplesPerSpan; ++s) out.push_back(CatmullRom(p0, p1, p2, p3, static_cast<float>(s) / samplesPerSpan));
  }
  return out;
}

// ---------------------------------------------------------------------------
// Distance grid
// ---------------------------------------------------------------------------
bool DistanceGrid2D::Contains(const glm::vec2& p) const
{
  const glm::vec2 g = (p - origin) / cell;
  return g.x >= 0.0f && g.y >= 0.0f && g.x <= static_cast<float>(nx - 1) && g.y <= static_cast<float>(ny - 1);
}

float DistanceGrid2D::Sample(const glm::vec2& p) const
{
  const glm::vec2 g = (p - origin) / cell;
  const int i = std::min(static_cast<int>(g.x), nx - 2), j = std::min(static_cast<int>(g.y), ny - 2);
  const float fx = g.x - static_cast<float>(i), fy = g.y - static_cast<float>(j);
  const float* row0 = &values[static_cast<size_t>(j) * nx + i];
  const float* row1 = row0 + nx;
  return glm::mix(glm::mix(row0[0], row0[1], fx), glm::mix(row1[0], row1[1], fx), fy);
}

float DistanceGrid2D::SampleS(const glm::vec2& p) const
{
  const glm::vec2 g = (p - origin) / cell;
  const int i = std::min(static_cast<int>(g.x), nx - 2), j = std::min(static_cast<int>(g.y), ny - 2);
  const float fx = g.x - static_cast<float>(i), fy = g.y - static_cast<float>(j);
  const size_t k = static_cast<size_t>(j) * nx + i;
  auto bilinear = [&](const std::vector<float>& v) {
    return glm::mix(glm::mix(v[k], v[k + 1], fx), glm::mix(v[k + nx], v[k + nx + 1], fx), fy);
  };
  const float a = std::atan2(bilinear(sinS), bilinear(cosS)) / 6.28318530718f;
  return a - std::floor(a);
}

// ---------------------------------------------------------------------------
// Outline helpers
// ---------------------------------------------------------------------------
float FootprintInradius(const std::vector<glm::vec2>& o)
{
  if (o.size() < 3) return 0.0f;
  glm::vec2 lo = o[0], hi = o[0];
  for (const glm::vec2& q : o) {
    lo = glm::min(lo, q);
    hi = glm::max(hi, q);
  }
  constexpr int kCoarse = 16;
  glm::vec2 step = (hi - lo) / static_cast<float>(kCoarse);
  glm::vec2 best = 0.5f * (lo + hi);
  float depth = -SdPolygon(o, best);
  for (int j = 0; j <= kCoarse; ++j)
    for (int i = 0; i <= kCoarse; ++i) {
      const glm::vec2 q = lo + step * glm::vec2(i, j);
      const float d = -SdPolygon(o, q);
      if (d > depth) depth = d, best = q;
    }
  for (int pass = 0; pass < 2; ++pass) {
    const glm::vec2 centre = best;
    step *= 0.5f;
    for (int j = -2; j <= 2; ++j)
      for (int i = -2; i <= 2; ++i) {
        const glm::vec2 q = centre + step * 0.5f * glm::vec2(i, j);
        const float d = -SdPolygon(o, q);
        if (d > depth) depth = d, best = q;
      }
  }
  return depth;
}

float OutlineLength(const std::vector<glm::vec2>& o)
{
  float L = 0.0f;
  for (size_t i = 0; i < o.size(); ++i) L += glm::distance(o[i], o[(i + 1) % o.size()]);
  return L;
}

float OutlineParam(const std::vector<glm::vec2>& o, const glm::vec2& p)
{
  float along = 0.0f, best = 1e30f, bestAlong = 0.0f;
  for (size_t i = 0; i < o.size(); ++i) {
    const glm::vec2 a = o[i], b = o[(i + 1) % o.size()];
    const glm::vec2 e = b - a;
    const float len = glm::length(e);
    const float t = len > 1e-6f ? glm::clamp(glm::dot(p - a, e) / (len * len), 0.0f, 1.0f) : 0.0f;
    const float d = glm::distance(p, a + e * t);
    if (d < best) {
      best = d;
      bestAlong = along + t * len;
    }
    along += len;
  }
  return along > 0.0f ? bestAlong / along : 0.0f;
}

void OutlineAt(const std::vector<glm::vec2>& o, float s, glm::vec2& point, glm::vec2& outward)
{
  const float L = OutlineLength(o);
  float target = (s - std::floor(s)) * L, along = 0.0f;
  // Winding decides which side is outward.
  float area = 0.0f;
  for (size_t i = 0; i < o.size(); ++i) {
    const glm::vec2 a = o[i], b = o[(i + 1) % o.size()];
    area += a.x * b.y - b.x * a.y;
  }
  for (size_t i = 0; i < o.size(); ++i) {
    const glm::vec2 a = o[i], b = o[(i + 1) % o.size()];
    const float len = glm::distance(a, b);
    if (along + len >= target || i + 1 == o.size()) {
      const float t = len > 1e-6f ? glm::clamp((target - along) / len, 0.0f, 1.0f) : 0.0f;
      point = a + (b - a) * t;
      const glm::vec2 tangent = len > 1e-6f ? (b - a) / len : glm::vec2(1, 0);
      outward = area > 0.0f ? glm::vec2(tangent.y, -tangent.x) : glm::vec2(-tangent.y, tangent.x);
      return;
    }
    along += len;
  }
}

std::vector<glm::vec2> ChamberOutline(const Chamber& c)
{
  if (c.footprint.size() >= 3) return SampleClosedCurve(c.footprint, 8);
  std::vector<glm::vec2> o;
  for (int i = 0; i < 128; ++i) {
    const float a = 6.28318530718f * i / 128.0f;
    o.push_back(glm::vec2(std::cos(a), std::sin(a)) * c.radius);
  }
  return o;
}

namespace {

uint64_t HashFloats(const float* data, size_t count, uint64_t h = 1469598103934665603ull)
{
  const auto* bytes = reinterpret_cast<const unsigned char*>(data);
  for (size_t i = 0; i < count * sizeof(float); ++i) h = (h ^ bytes[i]) * 1099511628211ull;
  return h;
}

std::shared_ptr<const DistanceGrid2D> BuildGrid(const std::vector<glm::vec2>& outline, float cell, float margin)
{
  auto grid = std::make_shared<DistanceGrid2D>();
  glm::vec2 lo = outline[0], hi = outline[0];
  for (const glm::vec2& q : outline) {
    lo = glm::min(lo, q);
    hi = glm::max(hi, q);
  }
  grid->origin = lo - glm::vec2(margin);
  grid->cell = cell;
  grid->nx = static_cast<int>(std::ceil((hi.x - lo.x + 2 * margin) / cell)) + 2;
  grid->ny = static_cast<int>(std::ceil((hi.y - lo.y + 2 * margin) / cell)) + 2;
  const size_t count = static_cast<size_t>(grid->nx) * grid->ny;
  grid->values.resize(count);
  grid->cosS.resize(count);
  grid->sinS.resize(count);
  grid->perimeter = OutlineLength(outline);
  for (int j = 0; j < grid->ny; ++j)
    for (int i = 0; i < grid->nx; ++i) {
      const glm::vec2 q = grid->origin + glm::vec2(i, j) * cell;
      const float d = SdPolygon(outline, q);
      const size_t k = static_cast<size_t>(j) * grid->nx + i;
      grid->values[k] = d;
      const float a = 6.28318530718f * OutlineParam(outline, q);
      grid->cosS[k] = std::cos(a);
      grid->sinS[k] = std::sin(a);
      grid->maxDepth = std::max(grid->maxDepth, -d);
    }
  return grid;
}

}  // namespace

glm::vec3 ExteriorPatchCenter(const glm::vec3& exit)
{
  constexpr float kSnap = 4.0f;
  return glm::round(exit / kSnap) * kSnap + glm::vec3(0.0f);  // + 0: no -0, which hashes differently
}

// ---------------------------------------------------------------------------
// Compile
// ---------------------------------------------------------------------------
CaveSdf::CaveSdf(const Layout& layout, SdfCache* cache) : params_(layout.params)
{
  const float inflate = params_.blend + params_.noiseAmp + 2.0f * params_.voxelSize;
  if (layout.SculptBlockCount()>SculptLayer::limit)
    throw std::invalid_argument("Surface edits exceed the level memory budget.");
  sculpt_.Add(0,{},layout.sculpt);
  auto attachSculpt=[&](uint32_t id,const ShapeFrame& frame,const SculptLayer& layer) {
    if (!id && !layer.blocks.empty()) throw std::invalid_argument("Object sculpt requires a nonzero ID.");
    sculpt_.Add(id,frame,layer);
  };
  // A finite, authored landmass replaces the implicit roof of buried caves.
  // Capsule paths and explicit fills remain in the original shape pipeline.
  const bool authored = std::any_of(layout.shapes.begin(), layout.shapes.end(), [](const Shape& s) { return s.IsTerrain(); });
  if (authored) {
    std::string key = std::to_string(params_.seed);
    size_t count = 0, points = 0;
    for (const Shape& s : layout.shapes)
      if (s.IsTerrain()) {
        points += s.pathPoints.size();
        if (++count > TerrainField::maxForms || points > TerrainField::maxTotalPoints ||
            s.terrain.overrides.size() > TerrainField::maxPoints || s.terrain.material.size() > 192 || !s.primitives.empty() ||
            s.name.size() > 1024)
          throw std::invalid_argument("Terrain exceeds the editor's control point or form limits.");
        // Sculpt samples have their own dirty boxes. Keep the procedural
        // mountain and drainage cache stable through the entire gesture.
        const auto& relief=s.terrain.relief;
        key += TerrainSource(s,relief.enabled && !relief.land.empty()?LandStore::For(relief)->id:0).dump();
      }
    land_ = cache && cache->land && cache->landKey == key ? cache->land : std::make_shared<TerrainField>(layout);
    if (cache) {
      cache->landKey = std::move(key);
      cache->land = land_;
    }
    hybrid_ = HasLandmass();
    for (const auto& form : land_->Forms()) {
      if (const auto* source=layout.FindShape(form.id)) attachSculpt(form.id,form.frame,source->sculpt);
      // Graded and tapered fields are implicit surfaces, not unit-distance
      // fields. Never approximate bricks intersecting their padded domains.
      elements_.push_back(
          {form.id, form.bounds, form.bounds.Inflated(inflate + std::max(2.f,form.join)), std::numeric_limits<float>::infinity(), form.key});
    }
  } else if (cache) {
    cache->land.reset();
    cache->landKey.clear();
  }
  std::unordered_map<uint64_t, std::shared_ptr<const DistanceGrid2D>> usedGrids;
  std::unordered_map<size_t, std::shared_ptr<const ProfileField>> usedFields;
  std::unordered_map<size_t, std::shared_ptr<const PassageSectionField>> usedSections;

  // A rounding that is wider than the general blend reaches farther than `inflate`.
  const auto wide = [&](float edges) { return inflate + std::max(edges - params_.blend, 0.f); };
  const auto blocksOf = [&](const auto& room) { return RockBlocks(room.set, land::Hash(int(room.id), params_.seed, 0x52u)); };
  const auto place=[&](auto& c, const auto& item) {
    c.placing={item.order,false,item.cut.scope==CutScope::OneRock,item.cut.inherit};
    if (!item.cut.inherit && !item.cut.material.empty()) linings_[item.id]=item.cut.material;
  };
  for (const Chamber& ch : layout.chambers) {
    if (!ch.cut.Rock()) continue;
    const float inflate = wide(ch.edges);
    CompiledChamber c;
    c.edges = ch.edges;
    c.blocks = blocksOf(ch);
    place(c,ch);
    c.shell = ch.shell;
    hybrid_ |= c.shell.Exposed();
    c.pos = ch.pos;
    c.up = glm::normalize(ch.up);
    ChamberBasis(c.up, ch.yawDeg, c.x, c.z);
    c.id = ch.id;
    c.height = std::max(ch.height, 0.5f);
    c.domeStart = EffectiveDomeStart(layout, ch);
    float bulge = 0.0f;  // walls can stand outside the footprint
    for (const WallPath& wp : ch.wallPaths)
      for (const glm::vec2& q : wp.profile) bulge = std::max(bulge, -q.y);
    const float broken = c.blocks.Depth();  // its rock may stand back this far

    glm::vec2 lo, hi;
    if (ch.footprint.size() >= 3) {
      c.outline = SampleClosedCurve(ch.footprint, 8);
      lo = hi = c.outline[0];
      for (const glm::vec2& q : c.outline) {
        lo = glm::min(lo, q);
        hi = glm::max(hi, q);
      }
      // Distance grid, cached by footprint + resolution.
      const float cell = std::max(0.5f * params_.voxelSize, 0.05f);
      const float margin = inflate + 2.0f * cell + bulge + broken;
      const float key[2] = {cell, margin};
      const uint64_t hash = HashFloats(key, 2, HashFloats(&ch.footprint[0].x, ch.footprint.size() * 2));
      if (cache) {
        auto it = cache->grids.find(hash);
        if (it != cache->grids.end()) c.grid = it->second;
      }
      if (!c.grid) c.grid = BuildGrid(c.outline, cell, margin);
      usedGrids[hash] = c.grid;
      c.profileWidth = std::max(c.grid->maxDepth, 0.25f);  // inradius, to half a voxel
      c.perimeter = c.grid->perimeter;
    } else {
      c.circleRadius = std::max(ch.radius, 0.25f);
      c.profileWidth = c.circleRadius;
      c.perimeter = 6.28318530718f * c.circleRadius;
      lo = glm::vec2(-c.circleRadius);
      hi = glm::vec2(c.circleRadius);
    }
    c.profiles.Build(ch, c.domeStart, c.profileWidth, c.perimeter);
    lo -= glm::vec2(c.profiles.MaxBulge());
    hi += glm::vec2(c.profiles.MaxBulge());
    const float top = c.profiles.MaxHeight();
    if (c.profiles.HasWallPaths()) {
      // Distance to the blended profile, cached by everything it depends on.
      const float cell = params_.voxelSize, margin = inflate + 2.0f * cell + broken;
      constexpr int kBins = 32;
      const std::string key = json(ch.wallPaths).dump() + "|" + std::to_string(c.domeStart) + "|" + std::to_string(c.profileWidth) +
                              "|" + std::to_string(c.perimeter) + "|" + std::to_string(c.height) + "|" + std::to_string(cell) + "|" +
                              std::to_string(margin);
      const size_t hash = std::hash<std::string>{}(key);
      if (cache) {
        auto it = cache->profileFields.find(hash);
        if (it != cache->profileFields.end()) c.field = it->second;
      }
      if (!c.field) {
        auto field = std::make_shared<ProfileField>();
        field->Build(c.profiles, c.profileWidth, c.profiles.MaxBulge(), top, margin, cell, kBins);
        c.field = field;
      }
      usedFields[hash] = c.field;
    }
    const float extraMargin = c.field ? c.field->Spread() : 0.0f;

    SdfElement e;
    e.id = ch.id;
    for (int i = 0; i < 8; ++i) {
      const glm::vec2 f((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y);
      const float h = (i & 4) ? top : 0.0f;
      e.bounds.Expand(c.pos + c.x * f.x + c.z * f.y + c.up * h);
    }
    e.bounds = e.bounds.Inflated(broken);
    e.inflated = e.bounds.Inflated(inflate);
    c.outerTop = top + broken;
    c.bulge = c.profiles.MaxBulge() + broken;
    e.inflated = e.inflated.Inflated(c.shell.Reach());
    e.cullMargin = extraMargin;
    c.element = elements_.size();
    elements_.push_back(e);
    attachSculpt(ch.id,{c.pos,glm::mat3(c.x,c.up,c.z)},ch.sculpt);
    chambers_.push_back(std::move(c));
  }

  const float spacing = std::max(0.25f, params_.voxelSize);
  for (const Passage& ps : layout.passages) {
    if (!ps.cut.Rock()) continue;
    // The full path (generated ends from the attaches + control points), sampled with frames.
    const std::vector<CenterlineSample> line = SampleCenterline(PassagePath(layout, ps), spacing);
    if (line.size() < 2) continue;
    const float inflate = wide(ps.edges);
    CompiledPassage c;
    c.edges = ps.edges;
    c.blocks = blocksOf(ps);
    const float broken = c.blocks.Depth();
    place(c,ps);
    c.shell = ps.shell;
    hybrid_ |= c.shell.Exposed();
    for (const CenterlineSample& l : line) c.samples.push_back({l.p, l.t, l.n, l.b, l.halfWidth, l.height, l.dist});
    auto& S = c.samples;

    // Wall paths: precomputed sections where they act (cached by everything they depend on).
    PassageWallOffsets offsets;
    offsets.Build(ps);
    if (!offsets.Empty()) {
      const float cell = params_.voxelSize, margin = inflate + 2.0f * cell + broken;
      const std::string key = json(ps.wallPaths).dump() + json(PassagePath(layout, ps)).dump() + "|" + std::to_string(cell) + "|" +
                              std::to_string(margin);
      const size_t hash = std::hash<std::string>{}(key);
      if (cache) {
        auto it = cache->sectionFields.find(hash);
        if (it != cache->sectionFields.end()) c.sections = it->second;
      }
      if (!c.sections) {
        auto field = std::make_shared<PassageSectionField>();
        field->Build(offsets, [&](float d) {
          const CenterlineSample cs = CenterlineAt(line, d);
          return glm::vec2(cs.halfWidth, cs.height);
        }, cell, margin);
        c.sections = field;
      }
      usedSections[hash] = c.sections;
    }
    SdfElement e;
    e.id = ps.id;
    for (PathSample& smp : S) {
      e.bounds.Expand(smp.p - glm::vec3(std::max(smp.halfWidth, smp.height)));
      e.bounds.Expand(smp.p + glm::vec3(std::max(smp.halfWidth, smp.height)));
    }
    if (c.sections) {
      e.bounds = e.bounds.Inflated(offsets.MaxBulge());  // walls can stand outside the plain section
      e.cullMargin = c.sections->Spread();
    }
    e.bounds = e.bounds.Inflated(broken);
    e.inflated = e.bounds.Inflated(inflate);

    c.bulge = offsets.MaxBulge() + broken;
    e.inflated = e.inflated.Inflated(c.shell.Reach());
    // Bucket the segments. A segment goes in every cell within `reach` of it;
    // points farther than that from every segment can't be affected.
    float maxRadius = 0.0f;
    for (const PathSample& smp : S) maxRadius = std::max(maxRadius, std::max(smp.halfWidth, smp.height));
    c.reach = maxRadius + c.shell.Reach() + inflate + 0.5f + 2 * broken + (c.sections ? offsets.MaxBulge() : 0.0f);  // bulges reach further out
    c.farBound = c.reach - maxRadius - broken;
    c.gridCell = 2.0f;
    c.gridOrigin = e.inflated.min;
    c.gridSize = glm::max(glm::ivec3(glm::ceil((e.inflated.max - e.inflated.min) / c.gridCell)), glm::ivec3(1));
    const size_t cells = static_cast<size_t>(c.gridSize.x) * c.gridSize.y * c.gridSize.z;
    std::vector<std::vector<uint32_t>> lists(cells);
    for (uint32_t s = 0; s + 1 < S.size(); ++s) {
      const glm::vec3 lo = glm::min(S[s].p, S[s + 1].p) - glm::vec3(c.reach);
      const glm::vec3 hi = glm::max(S[s].p, S[s + 1].p) + glm::vec3(c.reach);
      const glm::ivec3 a = glm::clamp(glm::ivec3(glm::floor((lo - c.gridOrigin) / c.gridCell)), glm::ivec3(0), c.gridSize - 1);
      const glm::ivec3 b = glm::clamp(glm::ivec3(glm::floor((hi - c.gridOrigin) / c.gridCell)), glm::ivec3(0), c.gridSize - 1);
      for (int z = a.z; z <= b.z; ++z)
        for (int y = a.y; y <= b.y; ++y)
          for (int x = a.x; x <= b.x; ++x) lists[(static_cast<size_t>(z) * c.gridSize.y + y) * c.gridSize.x + x].push_back(s);
    }
    c.cellStart.reserve(cells + 1);
    for (const auto& l : lists) {
      c.cellStart.push_back(static_cast<uint32_t>(c.cellSegments.size()));
      c.cellSegments.insert(c.cellSegments.end(), l.begin(), l.end());
    }
    c.cellStart.push_back(static_cast<uint32_t>(c.cellSegments.size()));

    c.element = elements_.size();
    elements_.push_back(e);
    const auto& start=S.front();
    attachSculpt(ps.id,{start.p,glm::mat3(-start.b,start.n,start.t)},ps.sculpt);
    passages_.push_back(std::move(c));
  }
  if (cache) {  // drop what is no longer used
    cache->grids = std::move(usedGrids);
    cache->profileFields = std::move(usedFields);
    cache->sectionFields = std::move(usedSections);
  }

  noise_.SetSeed(params_.seed);
  noise_.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);
  noise_.SetFractalType(FastNoiseLite::FractalType_FBm);
  noise_.SetFractalOctaves(std::max(1, params_.noiseOctaves));
  noise_.SetFrequency(params_.noiseFreq);
  // Shapes. The terrain first, when any shape carves: whether a shape opens
  // to the outside depends on it.
  const auto reaches=[](const Shape& s) { return s.IsTerrain() || s.IsSmooth() || s.mode == ShapeMode::Fill || s.cut.Rock(); };
  std::vector<const Shape*> sources;
  for (const auto& s : layout.shapes) if (reaches(s)) sources.push_back(&s);
  // Cuts of buildings take their place between the shapes of the rock.
  for (const auto& s : layout.fromBuildings) sources.push_back(&s);
  if (!layout.fromBuildings.empty())
    std::stable_sort(sources.begin(), sources.end(), [](const Shape* a, const Shape* b) { return Turn(a->order) < Turn(b->order); });
  const bool anyCarve = std::any_of(sources.begin(), sources.end(), [](const Shape* source) {
    const Shape& s = *source;
    return s.Active() && !s.IsTerrain() && !s.IsSmooth() && s.mode == ShapeMode::Carve && (!s.primitives.empty() || !s.pathPoints.empty());
  });
  emptyWorld_=layout.background==Background::Empty;
  if (emptyWorld_) hybrid_=true;
  if (layout.background==Background::Rock) hybrid_=false;
  const bool shapesOnly = layout.chambers.empty() && layout.passages.empty() && !HasLandmass();
  if (!emptyWorld_ && !shapesOnly && !HasLandmass() && (anyCarve || hybrid_)) {
    auto baseKey=[](const auto& sources) {
      std::string result;
      for (auto base:sources) {
        base.sculpt={};
        result+=json(base).dump();
      }
      return result;
    };
    const std::string key = baseKey(layout.chambers) + baseKey(layout.passages) + json(layout.exterior).dump() +
                            std::to_string(params_.seed);
    if (cache && cache->terrain && cache->terrainKey == key) {
      terrain_ = cache->terrain;
    } else {
      auto t = std::make_shared<TerrainGrid>();
      t->Build(layout);
      terrain_ = t;
      if (cache) {
        cache->terrain = t;
        cache->terrainKey = key;
      }
    }
    if (terrain_->Empty()) terrain_.reset();
    exteriorRadius_ = std::max(layout.exterior.meshRadius, 1.0f);
  } else if (cache) {
    cache->terrain.reset();
    cache->terrainKey.clear();
  }
  // Ignore empty, invalid and unattached placeholders when deciding which
  // background the first operation edits. Preserve carve-first cave layouts.
  orderedShapes_ = layout.orderedShapes;
  const bool inferBase = shapesOnly && layout.background == Background::Legacy;
  standalone_ = inferBase && orderedShapes_ && layout.standaloneBase;
  bool chooseBackground = inferBase && !orderedShapes_;
  auto classifyOpening = [&](CompiledShape& c) {
    // An exterior patch can grow elements_, so don't keep a reference into it.
    const auto e = elements_[c.element];
    // Does it come out above the ground? Its inside, sampled on a grid of
    // at most ~32k points (0.5 m apart for anything up to 16 m across).
    if (c.mode == ShapeMode::Carve && (hybrid_ || terrain_)) {
      const glm::vec3 ext = e.bounds.max - e.bounds.min;
      const float step = std::max(0.5f, std::cbrt(ext.x * ext.y * ext.z / 32768.0f));
      const glm::ivec3 n = glm::max(glm::ivec3(glm::ceil(ext / step)), glm::ivec3(1));
      const glm::vec3 first = 0.5f * (e.bounds.min + e.bounds.max) - 0.5f * step * glm::vec3(n - 1);  // centred on the bounds
      glm::vec3 sum(0.0f);
      int count = 0;
      bool touchesRock = !hybrid_;
      for (int k = 0; k < n.z; ++k)
        for (int i = 0; i < n.x; ++i) {
          const float x = first.x + step * i, z = first.z + step * k;
          const float ground = terrain_ ? terrain_->Height(x, z) : -1e9f;
          if (!hybrid_ && e.bounds.max.y <= ground) continue;
          for (int j = 0; j < n.y; ++j) {
            const float y = first.y + step * j;
            if (!hybrid_ && y <= ground) continue;
            const glm::vec3 q(x, y, z);
            if (EvalShape(c.frame, c.prims, c.floorCut, q)+Reads()(c.id,q) < 0.0f) {
              if (hybrid_ && !ExteriorAir(q)) {
                touchesRock = true;
                continue;
              }
              sum += q;
              ++count;
            }
          }
        }
      if (count > 0 && touchesRock) {
        c.opens = true;
        const glm::vec3 centroid = sum / static_cast<float>(count);
        c.exit = hybrid_ ? centroid : glm::vec3(centroid.x, terrain_->Height(centroid.x, centroid.z), centroid.z);
        c.patchCenter = ExteriorPatchCenter(c.exit);
        SdfElement a;
        a.id = c.id | kExteriorIdBit;
        a.bounds = {c.patchCenter - glm::vec3(exteriorRadius_), c.patchCenter + glm::vec3(exteriorRadius_)};
        if (hybrid_ && !terrain_) a.bounds = e.bounds;
        a.inflated = a.bounds.Inflated(inflate);
        // Not the terrain: CaveMesher rebuilds just where the ground changed
        // (TerrainGrid::Diff); the field at a point depends only on the ground there.
        const float scale = terrain_ ? terrain_->AirScale() : 1.f;
        a.key = Fnv64(&c.patchCenter, sizeof(c.patchCenter), Fnv64(&scale, sizeof(scale), Fnv64(&exteriorRadius_, sizeof(float))));
        c.airElement = elements_.size();
        elements_.push_back(a);
      }
    }
  };
  for (const Shape* item : sources) {
    const Shape& shape = *item;
    if (shape.IsTerrain()) {
      if (chooseBackground && shape.terrain.kind == TerrainKind::SurfacePath && shape.terrain.solidPath) {
        standalone_ = true;
        chooseBackground = false;
      }
      continue;
    }
    if (shape.IsSmooth()) {
      CompileSmooth(layout,shape);
      continue;
    }
    if (std::any_of(shape.primitives.begin(),shape.primitives.end(),[](const Primitive& p) {return !p.relax.empty();}))
      throw std::invalid_argument("Smooth samples require a separate layer.");
    if (!shape.Active() && !chooseBackground) continue;
    // Retain the authored handles at full size. Apply strength to a temporary
    // copy at compile time, so dragging the slider never compounds edits.
    const float strength = shape.LayerStrength();
    Shape scaled;
    if (strength > 0 && strength < 1) {
      scaled = shape;
      scaled.sculpt={}; // strength changes the base operand, never the authoring grid
      if (scaled.pathPoints.empty()) ResizeCompound(scaled, strength);
      else {
        scaled.pathRadius *= strength;
        for (auto& item : scaled.terrain.overrides)
          if (item.enabled) {
            item.profile.width *= strength;
            item.height *= strength;
          }
      }
      scaled.blend *= strength;
    }
    const Shape& source = strength > 0 && strength < 1 ? scaled : shape;
    const auto path = PathSegments(source);
    const auto& primitives = source.pathPoints.empty() ? source.primitives : path;
    if (primitives.empty()) continue;
    CompiledShape c;
    if (!ShapeFrameOf(layout, shape, c.frame)) continue;
    c.id = shape.id;
    place(c,shape);
    if (shape.mode == ShapeMode::Fill) c.placing.limited = false;
    c.mode = shape.mode;
    c.floorCut = shape.mode == ShapeMode::Carve && shape.floorCut;
    c.joinsRoom = orderedShapes_ ? shape.JoinsRoom() : c.floorCut;
    c.blend = std::max(source.blend, 0.0f);
    c.exact = shape.exact;
    c.prims = CompilePrimitives(primitives);
    c.floor = FloorOf(c.prims);
    if (c.prims.size() == 1 && c.mode == ShapeMode::Fill)
      c.top = c.prims.front().top.Transformed(c.frame);

    SdfElement e;
    e.id = shape.id;
    e.bounds = ShapeBounds(c.frame, primitives);
    if (!e.bounds.Valid()) continue;  // only subtract / intersect: nothing
    if ((shape.id & kOtherSide) && !Meets(e.bounds)) continue;
    if (chooseBackground) {
      standalone_ = c.mode == ShapeMode::Fill;
      chooseBackground = false;
    }
    if (!shape.Active()) continue;  // preserve the inferred legacy background
    e.inflated = e.bounds.Inflated(std::max(c.blend, params_.blend) + params_.noiseAmp + 2.0f * params_.voxelSize);
    e.key = ShapeKey(shape, c.frame);
    if (standalone_ || orderedShapes_) {
      // Only earlier brushes whose padded influence intersects this one
      // can affect it. A new brush across the level does not renumber us.
      for (const auto& earlier : shapes_)
        if (e.inflated.Overlaps(elements_[earlier.element].inflated))
          e.key = Fnv64(&earlier.id, sizeof(earlier.id), e.key) | 1ull;
    }
    c.element = elements_.size();
    elements_.push_back(e);

    attachSculpt(c.id,c.frame,shape.sculpt);
    shapes_.push_back(std::move(c));
    if (!orderedShapes_) classifyOpening(shapes_.back());
  }
  ArrangeOrder(layout);
  if (orderedShapes_)
    for (auto& shape : shapes_) if (!shape.placing.limited) classifyOpening(shape);

  sculpt_.Finish(params_.voxelSize);
  const auto finer=[&](float frequency) { return frequency*params_.voxelSize>.2f; };
  // Mountain relief, and noise finer than five grid cells, have more detail than the grid can show.
  const bool all=params_.mesher==MesherKind::DualContouring;
  const bool noisy=params_.noiseAmp>0 && finer(params_.noiseFreq*float(1<<std::clamp(params_.noiseOctaves-1,0,8)));
  other_={all,noisy};
  const auto own=[&](uint32_t id,bool exact,bool rough) { edges_[id]={exact || all,rough}; };
  if (land_) for (const auto& form : land_->Forms()) {
    const auto& cfg=form.settings;
    own(form.id,form.edge>=0,cfg.kind==TerrainKind::Landmass && (cfg.relief.enabled || (cfg.noise>0 && finer(cfg.frequency))));
  }
  const auto room=[&](uint32_t id,const auto& c) {
    own(id,c.edges>=0 || c.blocks.Depth()>0,noisy);
    ownFillets_|=c.edges>=0;
  };
  for (const auto& c : chambers_) room(c.id,c);
  for (const auto& c : passages_) room(elements_[c.element].id,c);
  for (const auto& c : shapes_) {
    own(c.id,c.exact,noisy && !hybrid_);
    ownFillets_|=c.joinsRoom && c.exact;
  }
  const auto same=[](const RockEdge& a,const RockEdge& b) { return a.exact==b.exact && a.rough==b.rough; };
  const auto one=edges_.empty() || terrain_ ? other_ : edges_.begin()->second;
  for (const auto& [id,edge] : edges_) oneEdge_=oneEdge_ && same(edge,one);
  if (oneEdge_) other_=one;
  // Flood from actual exterior cuts and exposed shells through overlapping
  // carve bounds. Overestimation only sends more chunks to the shadow map.
  // The exterior patch meshing radius is not a passage into the cave.
  std::vector<bool> reached(elements_.size());
  auto seed = [&](size_t index) {
    if (reached[index]) return;
    reached[index] = true;
    sunRegions_.push_back(elements_[index].inflated);
  };
  for (const auto& c : chambers_) if (c.shell.Exposed()) seed(c.element);
  if (HasLandmass() || ((standalone_ || emptyWorld_) && land_))
    for (size_t i = 0; i < land_->Forms().size(); ++i) seed(i);
  for (const auto& c : passages_) if (c.shell.Exposed()) seed(c.element);
  for (const auto& c : shapes_)
    if (c.opens || ((standalone_ || emptyWorld_) && c.mode == ShapeMode::Fill)) seed(c.element);
  // A sculpt can open a passage to daylight. Keep the conservative
  // shadow path for connected rock, leaving other cave systems sealed.
  if (HasSculpt() && !hybrid_ && !standalone_)
    sunRegions_.push_back(sculpt_.Bounds().Inflated(2.f*params_.voxelSize));
  for (size_t i = 0; i < sunRegions_.size(); ++i) {
    for (size_t j = 0; j < elements_.size(); ++j) {
      const auto& e = elements_[j];
      if (!reached[j] && !(e.id & kExteriorIdBit) && sunRegions_[i].Overlaps(e.inflated)) seed(j);
    }
  }
  BuildSunCover(layout.exterior.rockThickness);
  // Terrain generated around a mouth must itself stay lit.
  for (const auto& e : elements_) if (e.id & kExteriorIdBit) sunRegions_.push_back(e.inflated);
}

// Buried terrain is continuous except at cuts. Keep finite shells and
// thin cover on the conventional shadow path, where daylight can enter
// from the sides. The broad-phase flood above remains the sealed case.
void CaveSdf::BuildSunCover(float thickness)
{
  const float margin=params_.noiseAmp+2.f*params_.voxelSize+.25f*params_.blend;
  if (hybrid_ || !terrain_ || terrain_->Empty() || thickness<=margin) return;
  Aabb domain;
  for (const auto& e:elements_) if (!(e.id & kExteriorIdBit)) domain.Expand(e.inflated);
  if (!domain.Valid()) return;
  const glm::vec3 size=domain.max-domain.min;
  const float step=std::max(1.f,std::max(size.x,size.z)/SunCover::side);
  if (!(step<=32.f)) return; // bound terrain queries on oversized levels
  int count=0;
  for (const auto& c:shapes_) {
    if (c.mode!=ShapeMode::Carve) continue;
    const auto& e=elements_[c.element];
    const auto mid=(e.inflated.min+e.inflated.max)*.5f;
    const auto span=e.inflated.max-e.inflated.min;
    const float radius=.5f*std::max(span.x,span.z);
    if (!(radius<=128.f)) return;
    auto range=terrain_->HeightRange({mid.x,mid.z},radius+.01f);
    // Include even sub-grid cuts missed by the sampled opening classifier.
    if (!c.opens && e.inflated.max.y<range.x-margin) continue;
    if (count==SunCover::capacity) return; // never silently discard an opening
    auto box=e.inflated.Inflated(params_.voxelSize);
    box.min.y=std::max(box.min.y,range.x-margin);
    box.max.y=std::min(box.max.y,range.y+margin);
    if (box.min.y>box.max.y) box=e.inflated;
    cover_.openings[2*count]=glm::vec4(box.min,0);
    cover_.openings[2*count+1]=glm::vec4(box.max,0);
    ++count;
  }
  if (HasSculpt()) {
    if (count==SunCover::capacity) return;
    const auto box=sculpt_.Bounds().Inflated(margin);
    cover_.openings[2*count]=glm::vec4(box.min,0);
    cover_.openings[2*count+1]=glm::vec4(box.max,0);
    ++count;
  }
  if (!count) return;
  cover_.grid={domain.min.x,domain.min.z,1.f/step,float(count)};
  for (int z=0;z<SunCover::side;++z) for (int x=0;x<SunCover::side;++x) {
    const glm::vec2 center=glm::vec2(domain.min.x,domain.min.z)+step*glm::vec2(x+.5f,z+.5f);
    int index=z*SunCover::side+x;
    cover_.ground[index/4][index%4]=terrain_->HeightRange(center,step*.5f+.01f).x-margin;
  }
}

bool CaveSdf::SealedAir(glm::vec3 p) const
{
  // Only suppress exterior fog lighting when the camera is in carved air
  // outside every possible exterior-connected region. AABB alone includes rock.
  return SealedRock({p,p}) && !ExteriorAir(p) && Eval(p)<0 && ElementAt(p,false)!=0;
}

bool CaveSdf::SealedRock(const Aabb& bounds) const
{
  if (HasLandmass() || standalone_ || emptyWorld_) return false; // finite solids can receive daylight from any side
  return std::none_of(sunRegions_.begin(),sunRegions_.end(),
                      [&](const Aabb& region) { return region.Overlaps(bounds); });
}

void CaveSdf::CompileSmooth(const Layout& layout,const Shape& shape)
{
  if (!shape.Active()) return;
  if (!shape.pathPoints.empty() || shape.primitives.size()>Layout::maxPrimitives-smoothDabs_)
    throw std::invalid_argument("Smooth stroke exceeds the sculpt budget.");
  SmoothStroke stroke;
  if (!ShapeFrameOf(layout,shape,stroke.frame)) return;
  stroke.id=shape.id;
  stroke.strength=shape.LayerStrength();
  stroke.samples.reserve(shape.primitives.size()*relax::words);
  stroke.dabs.reserve(shape.primitives.size());
  SdfElement e;
  e.id=shape.id;
  e.key=ShapeKey(shape,stroke.frame);
  for (const auto& stamp:shape.primitives) {
    if (stamp.kind!=PrimitiveKind::Sphere || stamp.relax.size()!=relax::words ||
        stamp.op!=CombineOp::Union || stamp.relax.back()>65535)
      throw std::invalid_argument("Invalid smooth stroke sample.");
    for (int i=0;i<relax::count;++i) {
      if (stamp.relax[i]==relax::invalid) continue;
      const auto sample=glm::unpackSnorm2x16(stamp.relax[i]);
      if (std::abs(sample.x)>relax::bracket+.0001f || std::abs(sample.y)>relax::maxShift+.0001f)
        throw std::invalid_argument("Smooth sample outside the brush range.");
    }
    auto& dab=stroke.dabs.emplace_back();
    const auto extent=PrimitiveExtent(stamp);
    const auto axes=stroke.frame.rot*RotationFromEulerDeg(stamp.rotationDeg);
    dab.center=stroke.frame.ToWorld(stamp.pos);
    if (!glm::all(glm::lessThan(glm::abs(dab.center),glm::vec3(1e6f))) ||
        !glm::all(glm::greaterThanEqual(extent,glm::vec3(.049f))) ||
        !glm::all(glm::lessThanEqual(extent,glm::vec3(501.f))) ||
        !std::isfinite(glm::determinant(axes)))
      throw std::invalid_argument("Invalid smooth stroke transform.");
    dab.toLocal=glm::transpose(glm::mat3(axes[0]/extent.x,axes[1]/extent.y,axes[2]/extent.z));
    dab.axis=axes[1]*extent.y;
    stroke.reach=std::max(stroke.reach,extent.y*relax::maxShift*stroke.strength);
    stroke.samples.insert(stroke.samples.end(),stamp.relax.begin(),stamp.relax.end());
    // Group nearby dabs so a long stroke does not query every sample per voxel.
    if ((stroke.dabs.size()-1)%SmoothStroke::group==0) stroke.boxes.emplace_back();
    auto& box=stroke.boxes.back();
    const auto half=glm::abs(axes[0])*extent.x+glm::abs(axes[1])*extent.y+glm::abs(axes[2])*extent.z;
    box.Expand(dab.center-half);
    box.Expand(dab.center+half);
    e.bounds.Expand(box);
  }
  // Offsetting the field can invalidate a distance bound within the patch.
  // Leave center-based brick rejection enabled everywhere else.
  e.inflated=e.bounds.Inflated(2.f*params_.voxelSize);
  e.cullMargin=std::numeric_limits<float>::infinity();
  // Two strokes commute only when their domains are disjoint.
  for (const auto& prior:smooth_) if (e.inflated.Overlaps(elements_[prior.element].inflated))
    e.key=Fnv64(&prior.id,sizeof(prior.id),e.key);
  e.key|=1ull;
  stroke.element=elements_.size();
  elements_.push_back(e);
  smoothDabs_+=stroke.dabs.size();
  smooth_.push_back(std::move(stroke));
}

void CaveSdf::ExpandSmoothDirty(std::vector<Aabb>& dirty) const
{
  // An edit can reach a displaced sample just outside its original bounds.
  // Propagate conservatively in evaluation order, without dirtying the
  // entire stroke for small local edits.
  for (const auto& stroke:smooth_) {
    const auto& box=elements_[stroke.element].inflated;
    for (auto& b:dirty) if (box.Overlaps(b)) {
      const auto moved=b.Inflated(stroke.reach);
      b.Expand(Aabb{glm::max(box.min,moved.min),glm::min(box.max,moved.max)});
    }
  }
}

glm::vec3 CaveSdf::SmoothPoint(glm::vec3 p) const
{
  // Evaluate the inverse displacement on the final composed surface. This
  // preserves the source field's scale, material ownership and both signs.
  // Dabs in one stroke average overlapping coverage. Separate strokes stack.
  auto contains=[](const Aabb& b,glm::vec3 q) {
    return glm::all(glm::greaterThanEqual(q,b.min)) && glm::all(glm::lessThanEqual(q,b.max));
  };
  for (auto it=smooth_.rbegin();it!=smooth_.rend();++it) {
    const auto& stroke=*it;
    if (!contains(elements_[stroke.element].bounds,p)) continue;
    glm::vec3 move(0);
    float weight=0;
    for (size_t g=0;g<stroke.boxes.size();++g) {
      if (!contains(stroke.boxes[g],p)) continue;
      const size_t first=g*SmoothStroke::group;
      const size_t last=std::min(stroke.dabs.size(),first+SmoothStroke::group);
      for (auto j=first;j<last;++j) {
        const auto& dab=stroke.dabs[j];
        const glm::vec3 local=dab.toLocal*(p-dab.center);
        const auto data=std::span<const uint32_t,relax::words>(stroke.samples.data()+j*relax::words,relax::words);
        const auto coeff=relax::Sample(data,local);
        move+=dab.axis*(coeff.x*coeff.y);
        weight+=coeff.y;
      }
    }
    p-=move*(stroke.strength/std::max(1.f,weight));
  }
  return p;
}

float CaveSdf::ExtraCullMargin(const Aabb& region) const
{
  if (SculptOverlaps(region)) return std::numeric_limits<float>::infinity();
  float m = 0.0f;
  for (const SdfElement& e : elements_)
    if (e.cullMargin > 0.0f && e.inflated.Overlaps(region)) m = std::max(m, e.cullMargin);
  return m;
}

std::vector<CaveSdf::PassageSite> CaveSdf::PassageSites() const
{
  // Reserve one interval per route first. If the world exceeds the budget,
  // keep the greatest length and break ties by persistent ID, never edit order.
  struct Route { const CompiledPassage* path; float length; unsigned id, count; };
  std::array<Route,PassageSite::limit> routes{};
  unsigned count=0;
  for(const auto& path:passages_) {
    if(path.samples.size()<2) continue;
    const float length=path.samples.back().dist-2*kInside;
    if(!(length>0) || !std::isfinite(length)) continue;
    const Route r{&path,length,elements_[path.element].id,1};
    auto end=routes.begin()+count;
    auto it=std::lower_bound(routes.begin(),end,r,[](const Route& a,const Route& b) {
      return a.length==b.length ? a.id<b.id : a.length>b.length;
    });
    if(it==routes.end()) continue;
    if(count<routes.size()) ++count;
    std::move_backward(it,routes.begin()+count-1,routes.begin()+count);
    *it=r;
  }
  if(!count) return {};
  // Split the largest remaining arc until sites are no farther apart
  // than a typical passage width, subject to the fixed site budget.
  unsigned total=count;
  for(;total<PassageSite::limit;++total) {
    auto best=routes.begin();
    for(auto it=best+1;it!=routes.begin()+count;++it)
      if(it->length/it->count>best->length/best->count) best=it;
    if(best->length/best->count<=3.f) break;
    ++best->count;
  }
  std::vector<PassageSite> out;
  out.reserve(total);
  for(unsigned i=0;i<count;++i) {
    const auto& route=routes[i];
    const auto& line=route.path->samples;
    const float stride=route.length/route.count;
    for(unsigned j=0;j<route.count;++j) {
      const float dist=kInside+(float(j)+.5f)*stride;
      const auto it=std::lower_bound(line.begin()+1,line.end(),dist,
          [](const PathSample& x,float d){return x.dist<d;});
      if(it==line.end()) continue;
      const auto& a=*(it-1);
      const float f=(dist-a.dist)/std::max(1e-6f,it->dist-a.dist);
      const auto up=glm::mix(a.n,it->n,f), tangent=glm::mix(a.t,it->t,f);
      if(up.y<.45f || tangent.x*tangent.x+tangent.z*tangent.z<1e-6f) continue;
      const auto floor=glm::mix(a.p,it->p,f);
      const auto p=floor+glm::normalize(up)*std::min(1.4f,.45f*glm::mix(a.height,it->height,f));
      out.push_back({p,glm::degrees(std::atan2(tangent.x,tangent.z)),stride,i+1});
    }
  }
  return out;
}

bool CaveSdf::FindChamber(uint32_t id, ChamberInfo& info) const
{
  for (const CompiledChamber& c : chambers_)
    if (c.id == id) {
      info.inradius = c.profileWidth;
      info.domeStart = c.domeStart;
      info.perimeter = c.perimeter;
      return true;
    }
  return false;
}

bool CaveSdf::FindShape(uint32_t id, ShapeInfo& info) const
{
  for (const auto& stroke:smooth_) if (stroke.id==id) {
    info={};
    info.frame=stroke.frame;
    return true;
  }
  if (land_)
    if (const auto* f = land_->Find(id)) {
      info = {};
      info.frame = f->frame;
      return true;
    }
  for (const CompiledShape& c : shapes_)
    if (c.id == id) {
      info.frame = c.frame;
      info.opens = c.opens;
      info.exit = c.exit;
      info.patchCenter = c.patchCenter;
      return true;
    }
  return false;
}

bool CaveSdf::SculptFrame(uint32_t id,ShapeFrame& frame) const
{
  if (!id) {frame={};return true;}
  for (const auto& c:chambers_) if (c.id==id) {
    frame={c.pos,glm::mat3(c.x,c.up,c.z)};
    return true;
  }
  for (const auto& c:passages_) if (elements_[c.element].id==id) {
    const auto& start=c.samples.front();
    frame={start.p,glm::mat3(-start.b,start.n,start.t)};
    return true;
  }
  for (const auto& c:shapes_) if (c.id==id) {frame=c.frame;return true;}
  if (land_) if (const auto* form=land_->Find(id)) {frame=form->frame;return true;}
  return false;
}

// A stored offset is in units of the operand's signed field. For a unit
// distance field a plane with current normal n changes those units by
// |A^T n|. Evaluate only inside nonzero, non-uniformly stretched detail.
// Use the *unmodified* operand so a later stroke cannot change this metric.
float CaveSdf::SculptGain(uint32_t id,const ShapeFrame& frame,glm::vec3 p,const glm::mat3& a,float delta) const
{
  const auto t=glm::transpose(a);
  const float scale=glm::length(a[0]);
  const auto metric=t*a;
  const float tol=scale*scale*1.e-5f;
  if (std::abs(metric[1][1]-metric[0][0])<=tol && std::abs(metric[2][2]-metric[0][0])<=tol &&
      std::abs(metric[0][1])+std::abs(metric[0][2])+std::abs(metric[1][2])<=tol) return scale;

  auto along=[&](glm::vec3 n) {
    const float len=glm::length(n);
    return len>1.e-6f ? glm::length(t*n)/len : scale;
  };
  auto derivative=[&](auto eval) {
    const float step=std::clamp(.01f*params_.voxelSize,.001f,.01f);
    glm::vec3 g;
    for (int i=0;i<3;++i) {
      const auto d=frame.rot[i]*step;
      g[i]=(eval(p+d)-eval(p-d))/(2.f*step);
    }
    return g;
  };
  // Rock and path grading both return vertical metres, including
  // the scaled skirt. No gradient taps are needed on a mountain.
  if (land_ && land_->Find(id)) return along(glm::transpose(frame.rot)*glm::vec3(0,1,0));
  for (const auto& shape:shapes_) if (shape.id==id) {
    const auto local=frame.ToLocal(p);
    if (shape.floorCut && -local.y>=EvalPrimitives(shape.prims,local)) return along({0,1,0});
    if (shape.prims.size()==1) {
      const auto& c=shape.prims.front();
      if (c.kind!=PrimitiveKind::Box || (!c.rounding && c.cuts.empty())) {
        const auto axes=t*glm::transpose(c.toPrim);
        const glm::vec3 stretch(glm::length(axes[0]),glm::length(axes[1]),glm::length(axes[2]));
        return PrimitiveSculptGain(c,c.toPrim*(local-c.pos),stretch,shape.mode==ShapeMode::Fill?delta:-delta);
      }
    }
    return along(derivative([&](glm::vec3 q){return EvalShape(shape.frame,shape.prims,shape.floorCut,q);}));
  }
  auto room=[&](const auto& c,auto evaluate) {
    return along(derivative([&](glm::vec3 q) {
      float h=1e9f;
      const float w=(this->*evaluate)(c,q,h,nullptr);
      return SmoothMax(w,-h,params_.floorFillet);
    }));
  };
  for (const auto& c:chambers_) if (c.id==id) return room(c,&CaveSdf::EvalChamber);
  for (const auto& c:passages_) if (elements_[c.element].id==id) return room(c,&CaveSdf::EvalPassage);
  return scale;
}

bool SculptRead::IsLate(size_t form) const { return !sdf->lateForms_.empty() && sdf->lateForms_[form]; }

float SculptRead::Trimmed(uint32_t& id,float rock,glm::vec3 p) const
{
  const auto solid=id;
  for (const auto& [target,step] : sdf->limited_) {
    if (target!=solid) continue;
    const auto& e=sdf->elements_[step.element];
    const float away=e.inflated.Distance(p), delta=(*this)(e.id,p);
    if (away>0 && delta==0) { rock=std::min(rock,e.bounds.Distance(p)); continue; }
    float open=1e9f, h=1e9f, blend=0;
    if (step.kind==CaveSdf::Step::Brush) {
      const auto& c=sdf->shapes_[step.index];
      open=EvalShape(c.frame,c.prims,c.floorCut,p)+delta;
      blend=c.blend;
    } else {
      const float w=step.kind==CaveSdf::Step::Chamber ? sdf->EvalChamber(sdf->chambers_[step.index],p,h) : sdf->EvalPassage(sdf->passages_[step.index],p,h);
      open=SmoothMax(w,-h,sdf->params_.floorFillet)+delta;
    }
    if (open<=rock && !(through && sdf->Inherits(e.id))) id=e.id;
    rock=SmoothMin(rock,open,blend);
  }
  return rock;
}

float SculptRead::operator()(uint32_t id,glm::vec3 p) const
{
  if (!id) return 0; // legacy objects without an ID never own world edits
  auto read=[&](const ShapeFrame& frame,const SculptField& field) {
    return field.Sample(frame.ToLocal(p),[&](const glm::mat3& a,float delta) {
      return sdf?sdf->SculptGain(id,frame,p,a,delta):glm::length(a[1]);
    });
  };
  if (draft && id==draft->id) return read(draft->frame,draft->field);
  if (!stack || stack->Empty() || glm::any(glm::lessThan(p,stack->bounds_.min)) ||
      glm::any(glm::greaterThan(p,stack->bounds_.max))) return 0;
  const auto* e=stack->Find(id);
  return e?read(e->frame,e->field):0.f;
}

float CaveSdf::SculptValue(glm::vec3 local,const SculptDraft& draft) const
{
  if (!draft.id) return EvalDraft(local,&draft);
  const auto p=draft.frame.ToWorld(local);
  const float delta=SculptRead{&sculpt_,&draft,this}(draft.id,p);
  if (land_) if (const auto* form=land_->Find(draft.id)) {
    if (form->settings.kind==TerrainKind::Landmass) return form->Rock(p)+delta;
    if (form->settings.solidPath) return form->Tread(p)+delta;
    // A grade has no independent surface outside its supporting terrain.
    return EvalDraft(p,&draft);
  }
  for (const auto& c:shapes_) if (c.id==draft.id) {
    const float d=EvalShape(c.frame,c.prims,c.floorCut,p);
    return (c.mode==ShapeMode::Fill?-d:d)+delta;
  }
  auto room=[&](const auto& c,auto evaluate) {
    float h=1e9f;
    const float w=(this->*evaluate)(c,p,h,nullptr);
    float d=SmoothMax(w,-h,params_.floorFillet);
    if (c.shell.Exposed()) {
      float outer=1e9f;
      (this->*evaluate)(c,p,h,&outer);
      if (c.shell.variation>0) outer-=c.shell.variation*(.5f+.5f*noise_.GetNoise(p.x,p.y,p.z));
      d=std::min(d,-outer);
    }
    return d+delta;
  };
  for (const auto& c:chambers_) if (c.id==draft.id) return room(c,&CaveSdf::EvalChamber);
  for (const auto& c:passages_) if (elements_[c.element].id==draft.id) return room(c,&CaveSdf::EvalPassage);
  return -1e9f;
}

Aabb CaveSdf::Bounds() const
{
  Aabb b;
  for (const SdfElement& e : elements_) b.Expand(e.inflated);
  if (HasSculpt()) b.Expand(sculpt_.Bounds());
  return b;
}

// ---------------------------------------------------------------------------
// Evaluate
// ---------------------------------------------------------------------------
float CaveSdf::EvalChamber(const CompiledChamber& c, const glm::vec3& p, float& hFloor, float* envelope) const
{
  const float wall = ChamberWall(c, p, hFloor, envelope);
  if (envelope || c.blocks.Depth() <= 0) return wall;
  const glm::mat3 axes(c.x, c.up, c.z);
  return c.blocks.Break(wall, (p - c.pos) * axes, c.edges, [&](const glm::vec3& q) { float h; return ChamberWall(c, c.pos + axes * q, h); });
}

float CaveSdf::EvalPassage(const CompiledPassage& c, const glm::vec3& p, float& hFloor, float* envelope) const
{
  const float wall = PassageWall(c, p, hFloor, envelope);
  if (envelope || c.blocks.Depth() <= 0) return wall;
  const glm::vec3 start = c.samples.front().p;
  return c.blocks.Break(wall, p - start, c.edges, [&](const glm::vec3& q) { float h; return PassageWall(c, start + q, h); });
}

float CaveSdf::ChamberWall(const CompiledChamber& c, const glm::vec3& p, float& hFloor, float* envelope) const
{
  const glm::vec3 q = p - c.pos;
  const float h = glm::dot(q, c.up);
  const glm::vec2 planar(glm::dot(q, c.x), glm::dot(q, c.z));
  float e;
  if (c.circleRadius > 0.0f) e = glm::length(planar) - c.circleRadius;
  else if (c.grid && c.grid->Contains(planar)) e = c.grid->Sample(planar);
  else e = SdPolygon(c.outline, planar);

  if (envelope) {
    const float side = e - c.bulge - c.shell.wall;
    const float vertical = std::max(-h - c.shell.floor, h - c.outerTop - c.shell.ceiling);
    *envelope = SmoothMax(side, vertical, c.shell.blend);
    return *envelope;
  }
  hFloor = h;
  if (c.profiles.HasWallPaths()) {
    // Wall paths: the wall is the curve e = -P(s, h); first-order distance to it.
    float s;
    if (c.circleRadius > 0.0f) {
      s = std::atan2(planar.y, planar.x) / 6.28318530718f;
      s -= std::floor(s);
    } else if (c.grid && c.grid->Contains(planar)) {
      s = c.grid->SampleS(planar);
    } else {
      s = OutlineParam(c.outline, planar);
    }
    // Signed distance to the blended profile in (e, h), divided by how fast
    // it changes along the outline: a sideways metre at depth -e crosses
    // W / (W + e) metres of outline (more, deeper in the room).
    const float D = c.field->Sample(s, e, h);
    constexpr float kStep = 0.25f;
    const float sStep = kStep / c.perimeter;
    const float W = c.profileWidth;
    const float sideways = std::min(W / std::max(W + e, 0.05f * W), 20.0f);
    const float lateral = (c.field->Sample(s + sStep, e, h) - c.field->Sample(s - sStep, e, h)) / (2.0f * kStep) * sideways;
    const float F = D / std::sqrt(1.0f + lateral * lateral);
    return F;  // the floor is cut after the union (see Eval)
  }

  // Profile in (e, h): a vertical wall {e < 0, h < domeStart}, united with a
  // quarter ellipse centred at (-W, domeStart) with radii (W, height - domeStart).
  const float ds = c.domeStart;
  const glm::vec2 qc(e, h - ds);
  const float column = glm::length(glm::max(qc, glm::vec2(0.0f))) + std::min(std::max(qc.x, qc.y), 0.0f);
  const float W = c.profileWidth;
  const float dome = SdEllipseApprox(glm::vec2(e + W, h - ds), glm::vec2(W, std::max(c.height - ds, 0.1f)));
  // Floor rule: open space only above the floor plane; the crease is rounded.
  return std::min(column, dome);  // the floor is cut after the union (see Eval)
}

float CaveSdf::PassageWall(const CompiledPassage& c, const glm::vec3& p, float& hFloor, float* envelope) const
{
  const auto& S = c.samples;
  const glm::ivec3 g = glm::clamp(glm::ivec3(glm::floor((p - c.gridOrigin) / c.gridCell)), glm::ivec3(0), c.gridSize - 1);
  const size_t cellIndex = (static_cast<size_t>(g.z) * c.gridSize.y + g.y) * c.gridSize.x + g.x;
  const uint32_t first = c.cellStart[cellIndex], last = c.cellStart[cellIndex + 1];
  hFloor = 1e9f;
  if (first == last) return c.farBound;  // nothing within reach: a safe lower bound
  size_t best = 0;
  float bestA = 0.0f, bestD2 = 1e30f;
  for (uint32_t k = first; k < last; ++k) {
    const size_t i = c.cellSegments[k];
    const glm::vec3 seg = S[i + 1].p - S[i].p;
    const float len2 = glm::dot(seg, seg);
    const float a = len2 > 1e-12f ? glm::clamp(glm::dot(p - S[i].p, seg) / len2, 0.0f, 1.0f) : 0.0f;
    const glm::vec3 diff = p - (S[i].p + seg * a);
    const float d2 = glm::dot(diff, diff);
    if (d2 < bestD2) {
      bestD2 = d2;
      best = i;
      bestA = a;
    }
  }
  // Beyond reach the true nearest segment may not be in this cell's list; the
  // field there is at least farBound, which is the safe value to return.
  if (bestD2 > c.reach * c.reach) return c.farBound;
  const PathSample& s0 = S[best];
  const PathSample& s1 = S[best + 1];
  const glm::vec3 centre = glm::mix(s0.p, s1.p, bestA);
  const glm::vec3 t = glm::normalize(glm::mix(s0.t, s1.t, bestA));
  const glm::vec3 n = glm::normalize(glm::mix(s0.n, s1.n, bestA));
  const glm::vec3 b = glm::cross(t, n);
  const glm::vec3 q = p - centre;
  const float side = glm::dot(q, b), up = glm::dot(q, n);
  const float halfWidth = glm::mix(s0.halfWidth, s1.halfWidth, bestA);
  const float height = glm::mix(s0.height, s1.height, bestA);

  float d;
  if (envelope) {
    const float sideWall = std::abs(side) - halfWidth - c.bulge - c.shell.wall;
    const float cap = std::abs(glm::dot(q, t)) - c.shell.wall;
    const float vertical = std::max(-up - c.shell.floor, up - height - c.bulge - c.shell.ceiling);
    *envelope = SmoothMax(std::max(sideWall, cap), vertical, c.shell.blend);
    return *envelope;
  }
  float sectioned;
  const float dist = glm::mix(s0.dist, s1.dist, bestA);
  if (c.sections && c.sections->Sample(dist, side, up, sectioned)) {
    // Divided by how fast the section changes along the passage (first order),
    // as for chamber wall paths.
    constexpr float kStep = 0.25f;
    float ahead = sectioned, behind = sectioned;
    c.sections->Sample(dist + kStep, side, up, ahead);
    c.sections->Sample(dist - kStep, side, up, behind);
    const float along = (ahead - behind) / (2.0f * kStep);
    d = sectioned / std::sqrt(1.0f + along * along);
  } else {
    d = SdEllipseApprox(glm::vec2(side, up), glm::vec2(halfWidth, height));
  }
  // Flat end caps: only past the first or last sample does q have a component along t.
  const bool atStart = best == 0 && bestA <= 0.0f, atEnd = best + 2 == S.size() && bestA >= 1.0f;
  if (atStart || atEnd) {
    const float along = std::abs(glm::dot(q, t));
    const glm::vec2 w(d, along);
    d = glm::length(glm::max(w, glm::vec2(0.0f))) + std::min(std::max(w.x, w.y), 0.0f);
  }
  hFloor = up;
  return d;  // the floor (in the passage's own frame, `up`) is cut after the union (see Eval)
}

// Positive inside the rock envelope. Carving the interior never enlarges it.
float CaveSdf::ShellAir(const glm::vec3& p, uint32_t* owner, bool includeFills, SculptRead edits) const
{
  const Near* near = Near::At(p);
  float rock = HasLandmass() ? land_->Land(p,owner,edits) : terrain_ ? terrain_->Air(p) : -1e9f;
  auto add = [&](const auto& c, auto evaluate) {
    if (!c.shell.Exposed() || (c.placing.late && !edits.uncut)) return;
    const float delta=edits(elements_[c.element].id,p);
    const float distance = elements_[c.element].inflated.Distance(p);
    if (distance > 0 && delta==0) {
      rock = std::max(rock, -distance - params_.voxelSize - params_.noiseAmp);
      return;
    }
    float h = 0, outer = 1e9f;
    (this->*evaluate)(c, p, h, &outer);
    if (c.shell.variation > 0)
      outer -= c.shell.variation * (.5f + .5f * noise_.GetNoise(p.x, p.y, p.z));
    outer-=delta;
    uint32_t id=elements_[c.element].id;
    outer=-edits.Trim(id,-outer,p);
    if (owner && -outer>rock) *owner=id;
    rock = SmoothMax(rock, -outer, c.shell.blend);
  };
  if (near) {
    near->Check(rock <= -near->room, &Near::room);
    rock = std::max(rock, -near->room);
  }
  for (const auto& c : Chambers(near)) add(c, &CaveSdf::EvalChamber);
  for (const auto& c : Passages(near)) add(c, &CaveSdf::EvalPassage);
  if (HasLandmass()) rock=land_->Grade(p,rock,owner,edits);
  if (!includeFills) return rock;
  FillFold unused;
  if (orderedShapes_) return ApplyBrushes(p, rock, false, owner, edits, unused);
  if (emptyWorld_) {
    // Build a finite envelope before cutting rooms. Adding a chamber must
    // never synthesize an infinite ground plane or swallow a distant fill.
    FillFold support;
    for (const auto& c:Shapes(near)) {
      if (c.mode!=ShapeMode::Fill || (c.placing.late && !edits.uncut)) continue;
      const auto& element=elements_[c.element];
      const float delta=edits(c.id,p);
      if (element.inflated.Distance(p)>0 && delta==0) {
        rock=std::max(rock,-element.bounds.Distance(p));
        continue;
      }
      uint32_t id=element.id;
      const float field=edits.Trim(id,-EvalPrimitives(c.prims,c.frame.ToLocal(p))+delta,p);
      if (owner && field>rock) *owner=id;
      rock=support.Add(rock,field,c.blend,delta!=0?TopPlane{}:c.top,p);
    }
  }
  return rock;
}

// Start in open air. A finite path supplies a base just like terrain, then
// authored fills and cuts apply in order. Exterior tests need the uncut rock.
float CaveSdf::StandaloneField(const glm::vec3& p, bool includeCuts, uint32_t* owner, SculptRead edits, FillFold& support) const
{
  const float base = land_ && land_->HasSolidPaths() ? land_->SolidPaths(p, owner, edits) : -1e9f;
  return ApplyBrushes(p, base, includeCuts, owner, edits, support);
}

// Positive is rock. Compose free operations once, in Outliner order. The
// optional owner follows the dominant operand for surface picking/materials.
float CaveSdf::ApplyBrushes(const glm::vec3& p, float rock, bool includeCuts, uint32_t* owner, SculptRead edits, FillFold& support) const
{
  bool haveRock = !standalone_ || (land_ && land_->HasSolidPaths());
  const Near* near = Near::At(p);
  float nearestFill = near ? near->shape : 1e9f, nearestCut = nearestFill;
  for (const auto& c : Shapes(near)) {
    if ((orderedShapes_ && c.joinsRoom) || c.placing.limited || (c.placing.late && !edits.uncut)) continue;
    const bool fill = c.mode == ShapeMode::Fill;
    if (!fill && (!includeCuts || !haveRock)) continue;
    const auto& e = elements_[c.element];
    const float delta=edits(c.id,p);
    if (e.inflated.Distance(p) > 0 && delta==0) {
      // Bound far ray steps and brick skips without blending a proxy box
      // into the surface. Use the actual bounds so the padding cannot hit.
      float& nearest = fill ? nearestFill : nearestCut;
      nearest = std::min(nearest, e.bounds.Distance(p));
      continue;
    }
    if (haveRock && delta==0 && Idle(c, p, rock)) continue;
    float shape = EvalShape(c.frame, c.prims, c.floorCut, p)+(fill?-delta:delta);
    if (fill) {
      uint32_t id = c.id;
      shape = -edits.Trim(id, -shape, p);
      if (owner && (!haveRock || -shape >= rock)) *owner = id;
      const auto top=delta!=0?TopPlane{}:c.top;
      if (!haveRock) support.top = top;
      rock = haveRock ? support.Add(rock, -shape, c.blend, top, p) : -shape;
      haveRock = true;
    } else {
      if (owner && shape <= rock && !(edits.through && c.placing.inherit)) *owner = c.id;
      support.Cut(rock, shape, c.blend);
      rock = SmoothMin(rock, shape, c.blend);
    }
  }
  rock = glm::clamp(rock, -nearestFill, nearestCut);
  if (near) near->Check(std::abs(rock) >= near->shape, &Near::shape);
  return rock;
}

bool CaveSdf::ExteriorAir(const glm::vec3& sample) const
{
  const auto p=smooth_.empty()?sample:SmoothPoint(sample);
  auto edits=Reads();
  edits.uncut=true;
  const float delta=edits.World(sample);
  FillFold unused;
  if (standalone_) return StandaloneField(p,false,nullptr,edits,unused)+delta < 0;
  if (land_ && land_->HasSolidPaths() && land_->SolidPaths(p,nullptr,edits)+delta >= 0) return false;
  return hybrid_ ? ShellAir(p,nullptr,true,edits)+delta < 0 : terrain_ && terrain_->Air(p)+delta < 0;
}

Near CaveSdf::NearBox(const Aabb& box, float reach, const Near* within) const
{
  Near near;
  near.box = box;
  near.land = within ? within->land : reach;
  near.room = within ? within->room : reach;
  near.shape = within ? within->shape : reach;
  if (land_) land_->Pick(near, reach, within, sculpt_);
  // Rooms, and shapes that join them, count from their padded box, all others from their own.
  const auto matters = [&](size_t element, uint32_t id, bool room) {
    const SdfElement& e = elements_[element];
    const float away = box.Distance(room ? e.inflated : e.bounds);
    if (away <= reach || box.Overlaps(e.inflated) || sculpt_.Has(id)) return true;
    float& nearest = room ? near.room : near.shape;
    nearest = std::min(nearest, away);
    if (room) near.shape = std::min(near.shape, away);
    return false;
  };
  for (const auto& c : Chambers(within)) if (matters(c.element, c.id, true)) near.chambers.push_back(uint32_t(&c - chambers_.data()));
  for (const auto& c : Passages(within)) if (matters(c.element, elements_[c.element].id, true)) near.passages.push_back(uint32_t(&c - passages_.data()));
  for (const auto& step : Picked(late_, within ? &within->late : nullptr)) {
    const float away = box.Distance(elements_[step.element].inflated);
    if (away <= reach || sculpt_.Has(elements_[step.element].id)) near.late.push_back(uint32_t(&step - late_.data()));
    else near.shape = std::min(near.shape, away);
  }
  for (const auto& c : Shapes(within))
    if ((c.airElement && matters(c.airElement, 0, true)) || matters(c.element, c.id, c.joinsRoom || !orderedShapes_)) near.shapes.push_back(uint32_t(&c - shapes_.data()));
  return near;
}

void CaveSdf::Divide(Near& near, float side, float reach) const
{
  near.blocks = std::make_unique<Near::Blocks>(this, side, reach, glm::max(glm::ivec3(glm::ceil((near.box.max - near.box.min) / side)), glm::ivec3(1)));
}

const Near* Near::Block(const glm::vec3& p) const
{
  const auto at = glm::min(glm::ivec3((p - box.min) / blocks->side), blocks->count - 1);
  auto& block = blocks->list[(size_t(at.z) * blocks->count.y + at.y) * blocks->count.x + at.x];
  if (const Near* made = block.load(std::memory_order_acquire)) return made;
  const auto lo = box.min + glm::vec3(at) * blocks->side;
  auto fresh = std::make_unique<const Near>(blocks->sdf->NearBox({lo, lo + glm::vec3(blocks->side)}, blocks->reach, this));
  const Near* first = nullptr;
  if (block.compare_exchange_strong(first, fresh.get(), std::memory_order_acq_rel)) return fresh.release();
  return first; // another thread was quicker, with the same list
}

float CaveSdf::Eval(const glm::vec3& p) const
{
  return EvalDraft(p,nullptr);
}

float CaveSdf::EvalDraft(glm::vec3 p,const SculptDraft* draft,uint32_t* owner,bool through) const
{
  if (owner) *owner=0;
  const auto edits=Reads(draft,through);
  return Near::Sure([&] { return Evaluate(p,owner,edits); })+edits.World(p);
}

bool CaveSdf::Join(Rooms& r, float w, float h, float blend, float edges) const
{
  constexpr float kNoFloor = 1e9f;
  const float cove = edges >= 0 ? edges : params_.floorFillet, own = edges >= 0 ? edges : params_.blend;
  if (h < kNoFloor) w = std::max(w, -(h + cove + 0.1f));
  const bool nearest = !r.any || w < r.wall;
  if (!r.any) {
    r = {w, h, true, cove, own};
    return nearest;
  }
  blend = Rounding::Of(blend >= 0 ? blend : edges >= 0 ? edges : r.joint);
  const float hb = blend > 0.0f ? std::max(blend - std::abs(r.wall - w), 0.0f) / blend : 0.0f;
  const float t = 0.5f * hb * hb;  // weight of the larger of the two (Inigo Quilez, smooth minimum with mix factor)
  const auto mix = [&](float mine, float& all) { all = w < r.wall ? glm::mix(mine, all, t) : glm::mix(all, mine, t); };
  if (h < kNoFloor && r.floor < kNoFloor) {
    mix(h, r.floor);
    if (ownFillets_) {
      mix(cove, r.fillet);
      mix(own, r.joint);
    }
  }
  else if (w < r.wall && h < kNoFloor) r.floor = h, r.fillet = cove, r.joint = own;
  r.wall = std::min(r.wall, w) - hb * hb * blend * 0.25f;
  return nearest;
}

float CaveSdf::Evaluate(const glm::vec3& sample, uint32_t* owner, SculptRead edits) const
{
  const glm::vec3 p=smooth_.empty()?sample:SmoothPoint(sample);
  Fold fold;
  const float rock=Passes(p,owner,edits,fold);
  return late_.empty() ? rock : Later(p,rock,fold,owner,edits);
}

float CaveSdf::Passes(const glm::vec3& p, uint32_t* owner, SculptRead edits, Fold& fold) const
{
  if (standalone_) return StandaloneField(p, true, owner, edits, fold.support);
  const float k = params_.blend;
  const float inflate = params_.blend + params_.noiseAmp + 2.0f * params_.voxelSize;
  constexpr float kNoFloor = 1e9f;

  // Each element gives its shape without the floor cut (w) and the height above
  // its own floor (h). Shapes are joined with a smooth union; the floor heights
  // are carried along with the same blend weights, and the floor is cut once at
  // the end. Cutting each element's floor before the union instead put a groove
  // k/4 deep (12.5 cm) along every junction: where two floors are the same
  // plane both fields are equal, which is exactly where smooth-min dips most.
  float& W = fold.rooms.wall;
  float& H = fold.rooms.floor;
  bool& any = fold.rooms.any;
  // Each shape is also cut a little below its own floor (deeper than the
  // fillet, so the floor plane itself is untouched): otherwise a raised
  // passage's lower half carves a groove down the chamber wall under its
  // ledge, where the blended floor drops towards the chamber's.
  // `edges`: the element's own Edges, or negative.
  auto unite = [&](float w, float h, float kj, uint32_t id, float edges) {
    if (Join(fold.rooms, w, h, kj, edges) && owner) *owner = id;
  };

  // An element whose inflated box doesn't contain p can't affect the field;
  // its distance is at least (distance to the box + inflation), which keeps
  // the result a safe lower bound for brick culling.
  const Near* near = Near::At(p);
  float bound = near ? near->room : 1e9f, h = 0.0f;
  for (const CompiledChamber& c : Chambers(near)) {
    if (c.placing.late || c.placing.limited) continue;
    const float delta=edits(elements_[c.element].id,p);
    const float da = elements_[c.element].inflated.Distance(p);
    if (da > 0.0f && delta==0) {
      bound = std::min(bound, da + inflate);
      continue;
    }
    const float w = EvalChamber(c, p, h);
    unite(w+delta, h-delta, -1, elements_[c.element].id, c.edges);
  }
  for (const CompiledPassage& c : Passages(near)) {
    if (c.placing.late || c.placing.limited) continue;
    const float delta=edits(elements_[c.element].id,p);
    const float da = elements_[c.element].inflated.Distance(p);
    if (da > 0.0f && delta==0) {
      bound = std::min(bound, da + inflate);
      continue;
    }
    h = kNoFloor;
    const float w = EvalPassage(c, p, h);
    unite(w+delta, h-delta, -1, elements_[c.element].id, c.edges);
  }
  // Carve shapes with a floor: in the union, their floor at their own y = 0.
  auto outside = [&](const CompiledShape& c) {
    if (c.placing.late || c.placing.limited) return true;
    const SdfElement& e = elements_[c.element];
    const float da = e.inflated.Distance(p);
    if (da>0 && edits(c.id,p)!=0) return false;
    if (da > 0.0f && c.mode == ShapeMode::Carve) bound = std::min(bound, da + (e.inflated.max.x - e.bounds.max.x));
    return da > 0.0f;
  };
  for (const CompiledShape& c : Shapes(near)) {
    if (!c.joinsRoom || outside(c)) continue;
    const glm::vec3 local = c.frame.ToLocal(p);
    const float delta=edits(c.id,p);
    unite(EvalPrimitives(c.prims, local)+delta, local.y-delta, c.blend, c.id, c.exact ? c.blend : kEdgesUnset);
  }
  float d = any ? SmoothMax(W, -H, fold.rooms.fillet) : 1e9f;  // the floor rule, once, with its cove
  // The other carve shapes after the floor cut: they may open through a floor.
  if (!orderedShapes_) for (const CompiledShape& c : Shapes(near)) {
    if (hybrid_ || c.mode != ShapeMode::Carve || c.floorCut || outside(c)) continue;
    d = SmoothMin(d, EvalPrimitives(c.prims, c.frame.ToLocal(p))+edits(c.id,p), c.blend);
  }

  // Then the air above the terrain, within reach of each opening.
  for (const CompiledShape& c : Shapes(near)) {
    if (hybrid_ || c.airElement == 0) continue;
    const float da = elements_[c.airElement].inflated.Distance(p);
    if (da > 0.0f) bound = std::min(bound, da + inflate);
    else d = SmoothMin(d, std::max(terrain_->Air(p), glm::distance(p, c.patchCenter) - exteriorRadius_), k);
  }
  d = std::min(d, bound);
  // Buried layouts retain their original ordering. In exposed worlds, apply
  // the shell after interior noise so terrain and the outside query agree.
  if (!hybrid_) {
    if (near) near->Check(d >= near->room, &Near::room);
    if (land_ && land_->HasSolidPaths()) {
      uint32_t path = 0;
      const float tread = land_->SolidPaths(p, owner ? &path : nullptr, edits);
      if (owner && tread > d) *owner = path;
      d = std::max(d, tread);
    }
    FillFold& support = fold.support;
    if (orderedShapes_) d = ApplyBrushes(p, d, true, owner, edits, support);
    else for (const CompiledShape& c : Shapes(near)) {
      if (c.mode != ShapeMode::Fill || outside(c)) continue;
      const float delta=edits(c.id,p);
      if (delta==0 && Idle(c, p, d)) continue;
      uint32_t id=c.id;
      d = support.Add(d, edits.Trim(id,-EvalPrimitives(c.prims, c.frame.ToLocal(p))+delta,p), c.blend, delta!=0?TopPlane{}:c.top, p);
    }
  }
  const float hFloor = H;

  // Noise only near the surface (it can't flip the sign further away).
  const float amp = params_.noiseAmp;
  if (amp > 0.0f && std::abs(d) < amp + params_.voxelSize) {
    const float onFloor = 1.0f - glm::smoothstep(0.0f, 1.5f, hFloor);
    const float scale = glm::mix(1.0f, params_.floorNoise, onFloor);
    d += amp * scale * noise_.GetNoise(p.x, p.y, p.z);
  }
  if (hybrid_ && orderedShapes_) {
    // Build finite solids first. Rooms always hollow the result, except for
    // solid treads which may bridge the void and can themselves be drilled.
    uint32_t surface = 0;
    float rock = ShellAir(p, owner ? &surface : nullptr, false, edits);
    if (land_ && land_->HasSolidPaths()) {
      uint32_t path = 0;
      const float tread = land_->SolidPaths(p, owner ? &path : nullptr, edits);
      if (owner && tread > rock) surface = path;
      if (owner && tread > d) *owner = path;
      rock = std::max(rock, tread);
      d = std::max(d, tread);
    }
    // Inside a room it does not matter how thick the rock behind the wall is.
    const bool sure = !Near::doubt;
    rock = ApplyBrushes(p, rock, true, owner ? &surface : nullptr, edits, fold.support);
    if (near) {
      if (sure && rock > 0) Near::doubt = false;
      near->Check(std::min(d, rock) >= near->room, &Near::room);
      near->Check(std::min(d, rock) >= near->shape, &Near::shape);
    }
    if (owner && (rock <= d || (edits.through && Inherits(*owner)))) *owner = surface;
    if (d < rock) fold.support.top = {};
    return std::min(d, rock);
  }
  if (hybrid_) {
    d = std::min(d, ShellAir(p,nullptr,true,edits));
    if (near) near->Check(d >= near->room, &Near::room);
    // Solid trails can bridge an existing chamber. Grade only modifies
    // the outer shell, but a tread must also add rock in the interior.
    if (land_ && land_->HasSolidPaths()) d = std::max(d, land_->SolidPaths(p,nullptr,edits));
    // A later through-cut can also drill through a previously placed fill.
    FillFold& support = fold.support;
    for (const auto& c : Shapes(near)) {
      if (c.floorCut || (emptyWorld_ && c.mode==ShapeMode::Fill) || outside(c)) continue;
      const float delta=edits(c.id,p);
      if (delta==0 && Idle(c, p, d)) continue;
      float shape = EvalPrimitives(c.prims, c.frame.ToLocal(p))+(c.mode==ShapeMode::Fill?-delta:delta);
      uint32_t id = c.id;
      if (c.mode == ShapeMode::Fill) shape = -edits.Trim(id, -shape, p);
      if (c.mode == ShapeMode::Fill) d = support.Add(d, -shape, c.blend, delta!=0?TopPlane{}:c.top, p);
      else {
        support.Cut(d, shape, c.blend);
        d = SmoothMin(d, shape, c.blend);
      }
    }
    if (HasLandmass() || (land_ && land_->HasSolidPaths())) d = std::min(d, bound);
    if (near) near->Check(d >= near->room, &Near::room);
  }
  return d;
}

// ---------------------------------------------------------------------------
// One order for rock and buildings (engine/scene/Cut.h)
// ---------------------------------------------------------------------------
bool CaveSdf::Meets(const Aabb& box) const
{
  if (!emptyWorld_ && !standalone_ && !HasLandmass()) return true;  // rock everywhere
  if (land_) for (const auto& f : land_->Forms()) if (f.bounds.Overlaps(box)) return true;
  for (const auto& c : chambers_) if (c.shell.Exposed() && elements_[c.element].inflated.Overlaps(box)) return true;
  for (const auto& c : passages_) if (c.shell.Exposed() && elements_[c.element].inflated.Overlaps(box)) return true;
  return std::any_of(shapes_.begin(), shapes_.end(), [&](const auto& c) { return c.mode == ShapeMode::Fill && elements_[c.element].bounds.Overlaps(box); });
}

bool CaveSdf::Inherits(uint32_t id) const
{
  for (const auto& c : shapes_) if (c.id == id) return c.mode == ShapeMode::Carve && c.placing.inherit;
  for (const auto& c : chambers_) if (c.id == id) return c.placing.inherit;
  for (const auto& c : passages_) if (elements_[c.element].id == id) return c.placing.inherit;
  return false;
}

void CaveSdf::ArrangeOrder(const Layout& layout)
{
  struct Item {
    Step step;
    Placing* placing;  // null for lands and treads
    uint32_t order;
    bool solid, cuts;
    int pass;          // when the passes apply it
    bool late = false;
  };
  std::vector<Item> items;
  const auto rule = [&](const auto& item, uint64_t h) {
    const auto& cut = item.cut;
    h = Fnv64(&cut.scope, sizeof(cut.scope), h);
    h = Fnv64(&cut.target, sizeof(cut.target), h);
    h = Fnv64(&cut.inherit, sizeof(cut.inherit), h);
    return Fnv64(cut.material.data(), cut.material.size(), h) | 1ull;
  };
  constexpr uint64_t start = 1469598103934665603ull;
  const bool roomsLast = hybrid_ && orderedShapes_;
  const int room = roomsLast ? 1 << 20 : hybrid_ ? 2 : 0;
  if (land_) for (size_t i = 0; i < land_->Forms().size(); ++i) {
    const auto& form = land_->Forms()[i];
    const bool land = form.settings.kind == TerrainKind::Landmass;
    if (!land && !form.settings.solidPath) continue;  // a road only shapes its land, it is part of it
    const auto* source = layout.FindShape(form.id);
    items.push_back({{land ? Step::Land : Step::Tread, uint32_t(i), i}, nullptr, source ? source->order : 0, true, false,
                     land ? 0 : roomsLast ? 1 : 3});
  }
  const auto addRoom = [&](auto& c, uint32_t index, Step::Kind kind, const auto* source) {
    auto& e = elements_[c.element];
    if (source) e.turn = rule(*source, start);
    if (c.placing.limited) limited_.push_back({source ? source->cut.target : 0, {kind, index, c.element}});
    else items.push_back({{kind, index, c.element}, &c.placing, c.placing.order, c.shell.Exposed(), true, room});
  };
  for (size_t i = 0; i < chambers_.size(); ++i) addRoom(chambers_[i], uint32_t(i), Step::Chamber, layout.FindChamber(chambers_[i].id));
  for (size_t i = 0; i < passages_.size(); ++i) addRoom(passages_[i], uint32_t(i), Step::Passage, layout.FindPassage(elements_[passages_[i].element].id));
  for (size_t i = 0; i < shapes_.size(); ++i) {
    auto& c = shapes_[i];
    const Shape* source = layout.FindShape(c.id);
    if (!source) for (const auto& s : layout.fromBuildings) if (s.id == c.id) source = &s;
    const bool fill = c.mode == ShapeMode::Fill;
    auto& e = elements_[c.element];
    if (!fill && source) e.turn = rule(*source, start);
    const Step step{Step::Brush, uint32_t(i), c.element};
    if (c.placing.limited) { limited_.push_back({source ? source->cut.target : 0, step}); continue; }
    int pass = 4 + int(i);
    if (orderedShapes_ ? c.joinsRoom : !hybrid_ && !fill) pass = room;
    else if (!orderedShapes_ && !hybrid_) pass = 4;                       // fills come last there
    else if (!orderedShapes_ && emptyWorld_ && fill) pass = 1;
    items.push_back({step, &c.placing, c.placing.order, fill, !fill, pass});
  }
  // Nothing to compare when everything has the same place: files from before the one order.
  if (std::all_of(items.begin(), items.end(), [&](const Item& i) { return i.order == items.front().order; })) return;
  std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return Turn(a.order) < Turn(b.order); });
  if (land_) lateForms_.assign(land_->Forms().size(), false);
  for (size_t i = 0; i < items.size(); ++i) {
    auto& x = items[i];
    auto& e = elements_[x.step.element];
    const bool xRoom = x.step.kind >= Step::Chamber;
    for (size_t j = 0; j < i; ++j) {
      const auto& y = items[j];
      if (y.order == x.order || !((x.solid && y.cuts) || (x.cuts && y.solid))) continue;
      if (xRoom && y.step.kind >= Step::Chamber) continue;  // rooms and their walls are one cave
      const auto& other = elements_[y.step.element];
      if (!e.inflated.Overlaps(other.inflated)) continue;
      // The passes let a tread stand in a room, whichever came first.
      const bool tread = roomsLast && x.step.kind >= Step::Chamber && y.step.kind == Step::Tread;
      if (y.late || y.pass > x.pass || tread) x.late = true;
      e.turn = Fnv64(&other.id, sizeof(other.id), e.turn ? e.turn : start) | 1ull;
    }
    if (!x.late) continue;
    e.turn = Fnv64("late", 4, e.turn ? e.turn : start) | 1ull;
    if (x.placing) x.placing->late = true;
    else lateForms_[x.step.index] = true;
    late_.push_back(x.step);
  }
}

float CaveSdf::Later(const glm::vec3& p, float rock, Fold& fold, uint32_t* owner, SculptRead edits) const
{
  const Near* near = Near::At(p);
  float nearestFill = near ? near->shape : 1e9f, nearestCut = nearestFill;
  auto& support = fold.support;
  const auto cut = [&](float open, float blend, uint32_t id, bool inherit) {
    if (owner && open <= rock && !(edits.through && inherit)) *owner = id;
    support.Cut(rock, open, blend);
    rock = SmoothMin(rock, open, blend);
  };
  for (const Step& step : Picked(late_, near ? &near->late : nullptr)) {
    const auto& e = elements_[step.element];
    const float delta = edits(e.id, p);
    uint32_t id = e.id;
    if (step.kind == Step::Land || step.kind == Step::Tread) {
      const auto& form = land_->Forms()[step.index];
      const float away = form.bounds.Distance(p);
      if (away > std::max(2.f, form.join) && delta == 0) {
        nearestFill = std::min(nearestFill, away);
        continue;
      }
      float value = 0, soft = 0;
      if (step.kind == Step::Land) {
        // Its roads shape it before it joins the rest. A fillet never reaches above its top.
        float top = 0;
        value = form.Rock(p, &top) + delta;
        uint32_t road = 0;
        value = land_->Grade(p, value, &road, edits);
        if (road) id = road;
        soft = std::clamp(top - p.y, 0.f, form.join);
      } else value = form.Tread(p) + delta;
      value = edits.Trim(id, value, p);
      if (owner && value > rock) *owner = id;
      if (value > rock - soft) support.top = {};
      rock = SmoothMax(rock, value, soft);
      continue;
    }
    const bool room = step.kind != Step::Brush;
    if (const float away = e.inflated.Distance(p); away > 0 && delta == 0) {
      const bool fill = !room && shapes_[step.index].mode == ShapeMode::Fill;
      if (room || !fill) nearestCut = std::min(nearestCut, e.bounds.Distance(p));
      if (room) nearestFill = std::min(nearestFill, away);
      if (fill) nearestFill = std::min(nearestFill, e.bounds.Distance(p));
      continue;
    }
    if (!room) {
      const auto& c = shapes_[step.index];
      if (delta == 0 && Idle(c, p, rock)) continue;
      float field = EvalShape(c.frame, c.prims, c.floorCut, p);
      if (c.mode == ShapeMode::Fill) {
        field = edits.Trim(id, delta - field, p);
        if (owner && field >= rock) *owner = id;
        rock = support.Add(rock, field, c.blend, delta != 0 ? TopPlane{} : c.top, p);
      } else cut(field + delta, c.blend, c.id, c.placing.inherit);
      continue;
    }
    // A room joins the rooms before it with one common floor, so its cut is the union of them all, but only around
    // itself: what was placed into the others since then stays.
    const auto open = [&](const auto& c, auto evaluate) {
      float h = 1e9f;
      const float w = (this->*evaluate)(c, p, h, nullptr) + delta;
      Join(fold.rooms, w, h < 1e9f ? h - delta : h, -1, c.edges);
      const float all = SmoothMax(fold.rooms.wall, -fold.rooms.floor, fold.rooms.fillet);
      if (c.shell.Exposed()) {
        float outer = 1e9f;
        (this->*evaluate)(c, p, h, &outer);
        if (c.shell.variation > 0) outer -= c.shell.variation * (.5f + .5f * noise_.GetNoise(p.x, p.y, p.z));
        const float shell = edits.Trim(id, std::min(delta - outer, all), p);
        if (owner && shell > rock) *owner = id;
        if (shell > rock - c.shell.blend) support.top = {};
        rock = SmoothMax(rock, shell, c.shell.blend);
      }
      cut(std::max(all, w - std::max(params_.blend, c.edges)), 0, e.id, c.placing.inherit);
    };
    if (step.kind == Step::Chamber) open(chambers_[step.index], &CaveSdf::EvalChamber);
    else open(passages_[step.index], &CaveSdf::EvalPassage);
  }
  rock = glm::clamp(rock, -nearestFill, nearestCut);
  if (near) near->Check(std::abs(rock) >= near->shape, &Near::shape);
  return rock;
}

bool CaveSdf::Raycast(const glm::vec3& ro, const glm::vec3& rd, float maxT, float& tHit, const SculptDraft* draft) const
{
  // Sphere tracing: |Eval| is a lower bound on the distance to the surface
  // (approximately; steps are scaled down a little for the first-order parts).
  constexpr float kEps = 0.01f, kMinStep = 0.02f, kSafety = 0.8f;
  float t = 0.0f;
  bool inOpen = EvalDraft(ro,draft) < 0.0f;
  const auto advance = [&](float step) {
    const glm::vec3 q = ro + rd * t;
    const float fine=.125f*params_.voxelSize;
    step=sculpt_.Step(q,step,fine);
    if (draft && !draft->field.Empty())
      step=std::min(step,std::max(fine,draft->field.Bounds().Distance(draft->frame.ToLocal(q))));
    for (const auto& stroke:smooth_) {
      const float distance=elements_[stroke.element].bounds.Distance(q);
      step=std::min(step,std::max(.35f*params_.voxelSize,distance));
    }
    if (!land_) return step;
    for (const auto& f : land_->Forms()) {
      float distance = f.bounds.Distance(q);
      if (f.settings.solidPath && distance < step) {
        // A long, curved trail may enclose a lot of empty space in its box.
        distance = step;
        for (const auto& group : f.groups) distance = std::min(distance, group.Distance(q));
      }
      step = std::min(step, std::max(.5f * params_.voxelSize, distance));
    }
    return step;
  };
  const int limit = (HasSculpt() || draft || !smooth_.empty() || (land_ && !land_->Forms().empty())) ? 16384 : 1024;
  for (int i = 0; i < limit && t < maxT; ++i) {
    const float d = EvalDraft(ro + rd * t,draft);
    if (!inOpen) {
      if (d < 0.0f)
        inOpen = true; // entered the cave from the rock
      else {
        t += advance(std::max(d * kSafety, kMinStep));
        continue;
      }
    }
    if (d > -kEps) {
      tHit = t;
      return true;
    }
    t += advance(std::max(-d * kSafety, kMinStep * 0.5f));
  }
  return false;
}

bool CaveSdf::OnExteriorCutoff(const glm::vec3& sample, float tolerance) const
{
  if (hybrid_ || !terrain_) return false;
  const auto p=smooth_.empty()?sample:SmoothPoint(sample);
  for (const CompiledShape& c : shapes_)
    if (c.airElement && std::abs(glm::distance(p, c.patchCenter) - exteriorRadius_) < tolerance && terrain_->Air(p) < -0.5f * tolerance)
      return true;
  return false;
}

uint32_t CaveSdf::ElementAt(const glm::vec3& sample, bool fills, const SculptDraft* draft, bool through) const
{
  if (Near::current && Near::current->blocks && !Near::whole) return Near::Sure([&] { return Element(sample,fills,draft,through); });
  return Element(sample,fills,draft,through);
}

uint32_t CaveSdf::Element(const glm::vec3& sample, bool fills, const SculptDraft* draft, bool through) const
{
  const auto edits=Reads(draft,through);
  uint32_t id = 0;
  if (orderedShapes_ && fills) {
    EvalDraft(sample,draft,&id,through);
    return id;
  }
  if (fills && !late_.empty()) {
    // Old levels find their owners below, without the fold. What was placed since then follows on top of them.
    const auto p=smooth_.empty()?sample:SmoothPoint(sample);
    Fold fold;
    const float rock=Passes(p,nullptr,edits,fold);
    id=OldOwner(p,true,edits);
    Later(p,rock,fold,&id,edits);
    return id;
  }
  return OldOwner(smooth_.empty()?sample:SmoothPoint(sample),fills,edits);
}

uint32_t CaveSdf::OldOwner(const glm::vec3& p, bool fills, SculptRead edits) const
{
  float best = 1e30f, h = 0.0f;
  uint32_t id = 0;
  const Near* near = Near::At(p);
  for (const CompiledChamber& c : Chambers(near)) {
    if (c.placing.late || c.placing.limited) continue;
    const float delta=edits(c.id,p);
    if (delta==0 && elements_[c.element].inflated.Distance(p) > 0.0f) continue;
    const float w = EvalChamber(c, p, h)+delta;
    if (w < best) best = w, id = c.id;
  }
  for (const CompiledPassage& c : Passages(near)) {
    if (c.placing.late || c.placing.limited) continue;
    const float delta=edits(elements_[c.element].id,p);
    if (delta==0 && elements_[c.element].inflated.Distance(p) > 0.0f) continue;
    const float w = EvalPassage(c, p, h)+delta;
    if (w < best) best = w, id = elements_[c.element].id;
  }
  // Fills: their surface is the cave's surface where they are.
  float fillBest = 0.5f;
  uint32_t fillId = 0;
  for (const CompiledShape& c : Shapes(near)) {
    if (c.placing.late || c.placing.limited) continue;
    const float delta=edits(c.id,p);
    if (delta==0 && elements_[c.element].inflated.Distance(p) > 0.0f) continue;
    const float w = EvalShape(c.frame, c.prims, c.floorCut, p)+(c.mode==ShapeMode::Fill?-delta:delta);
    if (c.mode == ShapeMode::Carve && w < best) best = w, id = c.id;
    if (fills && c.mode == ShapeMode::Fill && std::abs(w) < fillBest) fillBest = std::abs(w), fillId = c.id;
  }
  // A tread inside a chamber is independent of the procedural rock above it.
  // Pick it directly so the editor and the material pass see the same owner.
  if (fills && land_ && land_->HasSolidPaths()) {
    uint32_t path = 0;
    const float tread = land_->SolidPaths(p, &path, edits);
    if (path && std::abs(tread) < fillBest) return path;
  }
  if (fills && HasLandmass() && !fillId) {
    uint32_t owner = 0;
    const float rock = ShellAir(p, &owner, true, edits);
    if (owner && std::abs(rock) <= std::max(.35f, params_.voxelSize * 1.5f) && rock <= best) return owner;
  }
  return fillId ? fillId : id;
}

const TerrainField::Form* CaveSdf::SurfaceForm(glm::vec3 p, const std::string** lining) const
{
  if (!HasMaterials()) return nullptr;
  const auto owner=ElementAt(p,true,nullptr,true);
  if (const auto own=linings_.find(owner); own!=linings_.end()) { *lining=&own->second; return nullptr; }
  if (!land_ || !land_->HasMaterials()) return nullptr;
  const auto* form=land_->Find(owner);
  if (!form) return nullptr;
  if (form->settings.material.empty() && form->settings.kind==TerrainKind::SurfacePath) {
    uint32_t id=0;
    land_->Land(smooth_.empty()?p:SmoothPoint(p),&id,Reads(nullptr,true));
    form=land_->Find(id);
  }
  return form;
}

RockEdge CaveSdf::EdgeAt(const glm::vec3& p) const
{
  if (oneEdge_) return other_;
  const auto it=edges_.find(ElementAt(p));
  return it==edges_.end() ? other_ : it->second;
}

bool CaveSdf::ExactIn(const Aabb& box) const
{
  if (oneEdge_ || other_.exact) return other_.exact;
  for (const auto& e : elements_)
    if (const auto it=edges_.find(e.id); it!=edges_.end() && it->second.exact && e.inflated.Overlaps(box)) return true;
  return false;
}

bool CaveSdf::HasMaterials(const Aabb& box) const
{
  if (land_) for (const auto& f : land_->Forms())
    if ((!f.settings.material.empty() || f.mountain.land) && box.Overlaps(f.bounds)) return true;
  return !linings_.empty() && std::any_of(elements_.begin(),elements_.end(),[&](const auto& e) { return linings_.contains(e.id) && box.Overlaps(e.bounds); });
}

static const std::string kNoMaterial;

const std::string& CaveSdf::TerrainMaterial(glm::vec3 p) const
{
  const std::string* lining=nullptr;
  const auto* form=SurfaceForm(p,&lining);
  return lining ? *lining : form ? form->settings.material : kNoMaterial;
}

void CaveSdf::TerrainMaterials(glm::vec3 p, MaterialShares& out) const
{
  out.clear();
  const std::string* lining=nullptr;
  const auto* form=SurfaceForm(p,&lining);
  if (lining) {
    out.push_back({lining,1.f});
    return;
  }
  if (form && form->mountain.land) { // the maps of a solved mountain choose between rock, grass and loose stone
    // Only its top is covered. The sides of the slab, its underside and the walls of a cut are rock.
    const bool top=p.y>form->Top({p.x,p.z})-std::max(1.f,1.5f*params_.voxelSize) && ElementAt(p)==form->id;
    const auto ground=top?form->mountain.land->Ground(form->Domain({p.x,p.z})-form->mountain.origin):glm::vec2(0);
    out.push_back({&form->settings.material,1-std::min(ground.x+ground.y,1.f)});
    if (ground.x>.004f) out.push_back({&form->settings.relief.turf,ground.x});
    if (ground.y>.004f) out.push_back({&form->settings.relief.scree,ground.y});
    return;
  }
  if (!form || form->settings.kind!=TerrainKind::Landmass || !land_->Joins()) {
    out.push_back({form ? &form->settings.material : &kNoMaterial, 1.f});
    return;
  }
  static thread_local std::vector<TerrainField::Share> shares;
  shares.clear();
  land_->Land(smooth_.empty()?p:SmoothPoint(p),nullptr,Reads(nullptr,true),&shares);
  // A land that was placed after a cut does not flow into the others there.
  if (shares.empty() || std::none_of(shares.begin(),shares.end(),[&](const auto& s) { return s.form==form; })) {
    out.push_back({&form->settings.material,1.f});
    return;
  }
  for (const auto& s : shares) if (s.weight>1e-3f) out.push_back({&s.form->settings.material,s.weight});
}

glm::vec3 CaveSdf::Gradient(const glm::vec3& p, float step) const
{
  const glm::vec3 dx(step, 0, 0), dy(0, step, 0), dz(0, 0, step);
  return glm::vec3(Eval(p + dx) - Eval(p - dx), Eval(p + dy) - Eval(p - dy), Eval(p + dz) - Eval(p - dz)) / (2.0f * step);
}

glm::vec3 CaveSdf::Slope(const glm::vec3& p, float h, float* mean) const
{
  // The corners of a tetrahedron, see https://iquilezles.org/articles/normalsSDF/
  const float a = Eval(p + glm::vec3(h, -h, -h)), b = Eval(p + glm::vec3(-h, -h, h)), c = Eval(p + glm::vec3(-h, h, -h)), d = Eval(p + glm::vec3(h, h, h));
  if (mean) *mean = .25f * (a + b + c + d);
  return glm::vec3(a - b - c + d, -a - b + c + d, -a + b - c + d) / (4 * h);
}

}  // namespace cave::carver
