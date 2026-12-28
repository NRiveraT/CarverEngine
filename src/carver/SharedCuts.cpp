#include "SharedCuts.h"

#include <carver/Layout.h>
#include <carver/PassageGeometry.h>
#include <carver/Sdf.h>
#include <carver/SolidMesh.h>
#include <engine/scene/BrushSolid.h>
#include <engine/scene/Scene.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <numbers>

namespace cave::carver {
namespace {

using manifold::Manifold;

manifold::vec3 V3(glm::vec3 v) { return {v.x, v.y, v.z}; }

template <class F> void EachList(Scene& scene, Layout& layout, F f)
{
  f(layout.chambers);
  f(layout.passages);
  f(layout.shapes);
  f(scene.objects);
}

template <class Item> bool Cuts(const Item& item)
{
  if constexpr (requires { item.brushType; }) return item.brushType == BrushType::Subtractive;
  else if constexpr (requires { item.terrain; }) return !item.IsTerrain() && item.mode == ShapeMode::Carve;
  else return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Rock to buildings

// One cut of the rock side, alone in a layout of its own. Its field is the same the rock is cut with, so both holes have
// the same shape. The solid is exact where the cut is made of plain shapes, follows the centre line of a passage, and
// otherwise comes from the field.
class FieldBody final : public CutBody {
public:
  explicit FieldBody(Layout source) : source_(std::move(source)) {}
  const Layout& Source() const { return source_; }

  Manifold Solid(glm::vec3 min, glm::vec3 max) const override
  {
    const Aabb box{min, max};
    const bool plain = !source_.SculptBlockCount();
    if (plain && !source_.shapes.empty())
      if (auto exact = Primitives(source_.shapes.front(), box)) return *exact;
    if (plain && !source_.passages.empty() && source_.params.noiseAmp <= 0)
      if (auto swept = Tube(source_.passages.front(), box)) return *swept;
    return Surface(box);
  }

  glm::vec3 Normal(glm::vec3 p, glm::vec3 facet) const override
  {
    const auto g = -Field().Gradient(p, .01f);
    const float length = glm::length(g);
    if (!(length > 1e-4f)) return facet;
    const auto n = g / length;
    return glm::dot(n, facet) > .7f ? n : facet;  // at a true edge each side keeps its own direction
  }

  Aabb Bounds() const
  {
    Aabb box;
    for (const auto& s : source_.shapes) {
      ShapeFrame frame;
      ShapeFrameOf(source_, s, frame);
      const auto path = PathSegments(s);
      box = ShapeBounds(frame, s.pathPoints.empty() ? s.primitives : path);
    }
    for (const auto& c : source_.chambers) {
      float up = c.height, out = 0;
      for (const auto& w : c.wallPaths) {
        up = std::max(up, w.height);
        for (const auto& q : w.profile) out = std::max(out, -q.y);
      }
      for (const auto& q : ChamberOutline(c)) {
        const auto w = FootprintToWorld(c, q);
        box.Expand(w);
        box.Expand(w + glm::normalize(c.up) * up);
      }
      box = box.Inflated(out);
    }
    for (const auto& p : source_.passages) {
      float out = 0;
      for (const auto& w : p.wallPaths)
        for (const auto& q : w.profile) out = std::max(out, -q.y);
      for (const auto& s : SampleCenterline(p.points, .5f)) {
        const float r = std::max(s.halfWidth, s.height) + out;
        box.Expand(s.p - r);
        box.Expand(s.p + r);
      }
    }
    const float bulge = source_.SculptBlockCount() ? 2.f : 0.f;
    return box.Valid() ? box.Inflated(source_.params.noiseAmp + bulge) : box;
  }

private:
  const CaveSdf& Field() const
  {
    std::call_once(made_, [&] { field_ = std::make_unique<CaveSdf>(source_); });
    return *field_;
  }

  // Only plain shapes without soft joins. The others have no exact solid.
  std::optional<Manifold> Primitives(const Shape& shape, const Aabb& box) const
  {
    if (shape.LayerStrength() < 1) return {};
    const auto path = PathSegments(shape);
    const auto& list = shape.pathPoints.empty() ? shape.primitives : path;
    for (size_t i = 0; i < list.size(); ++i)
      if ((i && list[i].smooth > 0) || (list[i].rounding > 0 && list[i].kind != PrimitiveKind::Sphere)) return {};
    ShapeFrame frame;
    ShapeFrameOf(source_, shape, frame);
    Manifold solid;
    std::vector<Manifold> batch;
    auto op = CombineOp::Union;
    const auto flush = [&] {
      if (batch.empty()) return;
      if (op == CombineOp::Intersect) for (const auto& b : batch) solid ^= b;
      else {
        const auto all = Manifold::BatchBoolean(batch, manifold::OpType::Add);
        if (op == CombineOp::Subtract) solid -= all;
        else solid += all;
      }
      batch.clear();
    };
    for (const auto& p : list) {
      // The pieces of a path that are far away cannot matter. Others can: an intersection takes away everywhere.
      if (!shape.pathPoints.empty() && !ShapeBounds(frame, {p}).Overlaps(box)) continue;
      if (p.op != op) flush();
      op = p.op;
      batch.push_back(Place(One(p), p, frame));
    }
    flush();
    if (shape.floorCut) solid = solid.TrimByPlane(V3(frame.rot[1]), glm::dot(frame.rot[1], frame.origin));
    return solid;
  }

  static Manifold Place(const Manifold& solid, const Primitive& p, const ShapeFrame& frame)
  {
    const auto axes = frame.rot * RotationFromEulerDeg(p.rotationDeg);
    const auto stretch = PrimitiveStretch(p);
    return solid.Transform({V3(axes[0] * stretch.x), V3(axes[1] * stretch.y), V3(axes[2] * stretch.z), V3(frame.ToWorld(p.pos))});
  }

  static Manifold One(const Primitive& p)
  {
    constexpr int sides = 32;
    const auto s = glm::max(p.size, glm::vec3(.05f));
    const auto turned = [](const manifold::SimplePolygon& section) { return Manifold::Revolve({section}, sides).Rotate(-90); };
    switch (p.kind) {
    case PrimitiveKind::Sphere: return Manifold::Sphere(s.x, sides);
    case PrimitiveKind::Ellipsoid: return Manifold::Sphere(1, sides).Scale(V3(s));
    case PrimitiveKind::Box:
    case PrimitiveKind::Cylinder: {
      Object o;
      o.shape = p.kind == PrimitiveKind::Box ? PrimitiveShape::Box : PrimitiveShape::Cylinder;
      o.transform.scale = 2.f * PrimitiveExtent(p.kind, p.size);
      o.bevels = p.bevels;
      return BrushSolid(o);
    }
    case PrimitiveKind::Capsule: {
      manifold::SimplePolygon section;
      for (int end : {-1, 1})
        for (int i = 0; i <= sides / 4; ++i) {
          const double a = std::numbers::pi * .5 * (end < 0 ? i - sides / 4 : i) / (sides / 4);
          section.push_back({s.x * std::cos(a), end * s.y + s.x * std::sin(a)});
        }
      section.front().x = section.back().x = 0;
      return turned(section);
    }
    case PrimitiveKind::Cone: return Manifold::Cylinder(2 * s.y, std::max(p.size.x, 0.f), std::max(p.size.z, 0.f), sides, true).Rotate(-90);
    case PrimitiveKind::Torus: {
      manifold::SimplePolygon ring;
      for (int i = 0; i < sides; ++i) {
        const double a = 2 * std::numbers::pi * i / sides;
        ring.push_back({s.x + s.y * std::cos(a), s.y * std::sin(a)});
      }
      return turned(ring);
    }
    }
    return {};
  }

  // Cross-sections along the centre line, joined into one tube. Where the passage bends so sharply that two of them
  // cross, or passes close to itself, every piece is made alone and all are joined.
  std::optional<Manifold> Tube(const Passage& passage, const Aabb& box) const
  {
    if (!passage.wallPaths.empty()) return {};
    const auto line = SampleCenterline(passage.points, .5f);
    if (line.size() < 2) return Manifold();
    struct Ring {
      glm::vec3 middle, ahead;
      std::vector<glm::vec3> at;
    };
    constexpr int over = 32, under = 6, count = over + under;
    const auto& field = Field();
    std::array<float, count> reach{};  // of the section before, which is usually the answer already
    const auto section = [&](size_t i) {
      const auto& s = line[i];
      Ring ring{s.p + s.n * (.4f * s.height), s.t, {}};
      // Read just inside the ends: exactly on them the field is zero everywhere.
      const auto inside = s.t * (i == 0 ? .02f : i + 1 == line.size() ? -.02f : 0.f);
      const auto edge = [&](float side) { return std::atan2(-.4f * s.height, side * s.halfWidth); };
      const float right = edge(1), left = edge(-1) + 2 * std::numbers::pi_v<float>;
      for (int k = 0; k < count; ++k) {
        const float a = k <= over ? glm::mix(right, left, float(k) / over)
                                  : glm::mix(left, right + 2 * std::numbers::pi_v<float>, float(k - over) / under);
        const auto dir = s.b * std::cos(a) + s.n * std::sin(a);
        float r = reach[k];
        if (r == 0 || std::abs(field.Eval(ring.middle + inside + dir * r)) >= .0005f) {
          r = 0;
          for (int step = 0; step < 48; ++step) {
            const float d = -field.Eval(ring.middle + inside + dir * r);
            if (d < .0005f) break;
            r += .95f * d;
          }
          reach[k] = r;
        }
        ring.at.push_back(ring.middle + dir * r);
      }
      return ring;
    };
    // Only the stretches near the box, each with one more section on either side.
    std::vector<bool> near(line.size());
    for (size_t i = 0; i < line.size(); ++i) {
      near[i] = box.Distance(line[i].p) < std::max(line[i].halfWidth, line[i].height) + .6f;
    }
    std::vector<Manifold> parts;
    for (size_t i = 0; i < line.size();) {
      if (!near[i]) { ++i; continue; }
      size_t from = i ? i - 1 : 0, to = i;
      while (to < line.size() && near[to]) ++to;
      to = std::min(to, line.size() - 1);
      i = to + 1;
      std::vector<Ring> rings;
      for (size_t k = from; k <= to; ++k) rings.push_back(section(k));
      if (rings.size() < 2) continue;
      bool simple = true;
      for (size_t a = 0; a + 1 < rings.size() && simple; ++a)
        for (int k = 0; k < count && simple; ++k)
          simple = glm::dot(rings[a + 1].at[k] - rings[a].middle, rings[a].ahead) > 0 &&
                   glm::dot(rings[a + 1].middle - rings[a].at[k], rings[a + 1].ahead) > 0;
      for (size_t a = 0; a < rings.size() && simple; ++a)
        for (size_t b = a + 1; b < rings.size() && simple; ++b) {
          const auto& p = line[from + a];
          const auto& q = line[from + b];
          const float wide = 2 * std::max({p.halfWidth, p.height, q.halfWidth, q.height});
          simple = q.dist - p.dist < 1.6f * wide || glm::distance(p.p, q.p) > wide;
        }
      if (simple) parts.push_back(Join(rings, 0, rings.size() - 1));
      else
        for (size_t a = 0; a + 1 < rings.size(); ++a) {
          std::vector<manifold::vec3> points;
          for (const auto* ring : {&rings[a], &rings[a + 1]})
            for (const auto& p : ring->at) points.push_back(V3(p));
          parts.push_back(Manifold::Hull(points));
        }
    }
    return Manifold::BatchBoolean(parts, manifold::OpType::Add);
  }

  template <class Ring> static Manifold Join(const std::vector<Ring>& rings, size_t from, size_t to)
  {
    manifold::MeshGL64 mesh;
    const auto count = uint64_t(rings[from].at.size());
    for (size_t r = from; r <= to; ++r)
      for (const auto& p : rings[r].at) mesh.vertProperties.insert(mesh.vertProperties.end(), {p.x, p.y, p.z});
    for (size_t r : {from, to})
      mesh.vertProperties.insert(mesh.vertProperties.end(), {rings[r].middle.x, rings[r].middle.y, rings[r].middle.z});
    const uint64_t last = to - from, first = (last + 1) * count;
    for (uint64_t k = 0; k < count; ++k) {
      const auto n = (k + 1) % count;
      for (uint64_t r = 0; r < last; ++r) {
        const auto a = r * count + k, b = r * count + n, c = a + count, d = b + count;
        mesh.triVerts.insert(mesh.triVerts.end(), {a, b, d, a, d, c});
      }
      mesh.triVerts.insert(mesh.triVerts.end(), {first, n, k, first + 1, last * count + k, last * count + n});
    }
    Manifold tube(mesh);
    if (tube.Status() == Manifold::Error::NoError && tube.Volume() < 0) {  // the other way round
      for (size_t i = 0; i < mesh.triVerts.size(); i += 3) std::swap(mesh.triVerts[i], mesh.triVerts[i + 1]);
      tube = Manifold(mesh);
    }
    return tube;
  }

  // The zero surface of the field, for everything else. Its points lie on the surface, its triangles are small.
  Manifold Surface(Aabb box) const
  {
    const auto own = Bounds();
    box.min = glm::max(box.min, own.min - .1f);
    box.max = glm::min(box.max, own.max + .1f);
    const auto size = box.max - box.min;
    if (glm::any(glm::lessThanEqual(size, glm::vec3(0)))) return {};
    const auto& field = Field();
    const float edge = std::clamp(std::max({size.x, size.y, size.z}) / 64.f, .1f, .5f);
    return Manifold::LevelSet([&](manifold::vec3 p) { return -double(field.Eval({float(p.x), float(p.y), float(p.z)})); },
                              {V3(box.min), V3(box.max)}, edge, 0, .002);
  }

  Layout source_;
  mutable std::once_flag made_;
  mutable std::unique_ptr<const CaveSdf> field_;
};

// The element alone, at the place it has in the level, without what does not change its shape.
template <class Item> Layout Alone(const Layout& layout, const Item& item, bool& valid)
{
  Layout own;
  own.version = 4;
  own.background = Background::Rock;
  own.orderedShapes = true;
  own.params = layout.params;
  auto copy = item;
  copy.name.clear();
  copy.order = 0;
  copy.cut = {};
  valid = true;
  if constexpr (requires { copy.terrain; }) {
    ShapeFrame frame;
    valid = ShapeFrameOf(layout, item, frame);
    copy.attach = {};
    SetShapeWorldFrame(copy, {}, frame);
    copy.layer = {true, true, false, item.layer.strength, 0};
    own.shapes.push_back(std::move(copy));
  } else if constexpr (requires { copy.footprint; }) {
    copy.domeStart = EffectiveDomeStart(layout, item);
    copy.autoDomeStart = false;
    copy.shell = {};
    own.chambers.push_back(std::move(copy));
  } else {
    copy.points = PassagePath(layout, item);
    valid = copy.points.size() > 1;
    copy.from = copy.to = 0;
    copy.fromAttach = copy.toAttach = {};
    copy.shell = {};
    own.passages.push_back(std::move(copy));
  }
  return own;
}

void ShareRock(Scene& scene, const Layout& layout)
{
  const bool buildings = std::any_of(scene.objects.begin(), scene.objects.end(), [](const Object& o) { return o.brushType == BrushType::Additive; });
  std::vector<RockCut> next;
  static std::atomic<uint64_t> made{0};
  const auto share = [&](const auto& item) {
    if (!item.cut.Buildings()) return;
    bool valid = false;
    auto alone = Alone(layout, item, valid);
    if (!valid) return;
    RockCut cut;
    cut.id = item.id | kOtherSide;
    cut.order = item.order;
    cut.rule = item.cut;
    for (const auto& old : scene.rockCuts) {
      if (old.id != cut.id || !inspect::Same(static_cast<const FieldBody&>(*old.body).Source(), alone)) continue;
      cut.key = old.key;
      cut.min = old.min;
      cut.max = old.max;
      cut.body = old.body;
    }
    if (!cut.body) {
      auto body = std::make_shared<FieldBody>(std::move(alone));
      const auto box = body->Bounds();
      if (!box.Valid()) return;
      cut.key = ++made;
      cut.min = box.min;
      cut.max = box.max;
      cut.body = std::move(body);
    }
    next.push_back(std::move(cut));
  };
  if (buildings) {
    for (const auto& c : layout.chambers) share(c);
    for (const auto& p : layout.passages) share(p);
    for (const auto& s : layout.shapes)
      if (Cuts(s) && s.Active() && !s.IsSmooth() && !(s.primitives.empty() && s.pathPoints.empty())) share(s);
    std::stable_sort(next.begin(), next.end(), [](const RockCut& a, const RockCut& b) { return Turn(a.order) < Turn(b.order); });
  }
  if (next != scene.rockCuts) scene.rockCuts = std::move(next);
}

// ---------------------------------------------------------------------------------------------------------------------
// Buildings to rock

// Extruded, revolved and swept cuts have no simple distance. The mesh of the solid gives it. Made once per profile.
std::shared_ptr<const SolidMesh> ProfileMesh(const BrushProfile& profile, glm::vec3 size)
{
  struct Entry {
    BrushProfile profile;
    glm::vec3 size;
    std::shared_ptr<const SolidMesh> mesh;
  };
  static std::mutex lock;
  static std::vector<Entry> recent;
  std::lock_guard hold(lock);
  for (size_t i = 0; i < recent.size(); ++i)
    if (recent[i].size == size && recent[i].profile == profile) {
      std::rotate(recent.begin() + i, recent.begin() + i + 1, recent.end());
      return recent.back().mesh;
    }
  Manifold solid;
  std::string reason;
  std::shared_ptr<const SolidMesh> mesh;
  if (BuildProfile(profile, size, reason, &solid) && !solid.IsEmpty()) {
    const auto out = solid.GetMeshGL();
    std::vector<glm::vec3> points(out.NumVert());
    for (size_t i = 0; i < points.size(); ++i) points[i] = {out.vertProperties[i * out.numProp], out.vertProperties[i * out.numProp + 1], out.vertProperties[i * out.numProp + 2]};
    // What it is made from, in the words of the scene file: the same for the same cut in every run.
    json made;
    made["profile"] = profile;
    made["size"] = size;
    mesh = std::make_shared<SolidMesh>(points, out.triVerts, made.dump());
  }
  if (recent.size() == 256) recent.erase(recent.begin());
  recent.push_back({profile, size, mesh});
  return mesh;
}

bool AsShape(const Object& o, Shape& shape)
{
  shape.id = o.id | kOtherSide;
  shape.name = o.name;
  shape.order = o.order;
  shape.cut = o.cut;
  shape.cut.material = o.material;
  shape.floorCut = false;
  shape.blend = 0;  // a clean cut leaves a clean edge
  shape.exact = true;
  shape.pos = o.transform.position;
  shape.rotationDeg = o.transform.rotationDeg;
  const auto half = .5f * BrushSize(o);
  Primitive p;
  p.smooth = 0;
  p.bevels = o.bevels;
  p.size = half;
  if (o.profile.kind != ProfileKind::Primitive) {
    p.kind = PrimitiveKind::Box;
    p.bevels = {};
    p.mesh = ProfileMesh(o.profile, 2.f * half);
    if (!p.mesh) return false;
  } else if (o.shape == PrimitiveShape::Sphere) {
    p.kind = half.x == half.y && half.x == half.z ? PrimitiveKind::Sphere : PrimitiveKind::Ellipsoid;
  } else if (o.shape == PrimitiveShape::Cylinder) {
    p.kind = PrimitiveKind::Cylinder;
    const float r = std::min(half.x, half.z);
    p.size = {r, half.y, 0};
    p.stretch = {half.x / r, 1, half.z / r};
  } else p.kind = PrimitiveKind::Box;
  shape.primitives = {p};
  return true;
}

}  // namespace

bool SettleOrder(Scene& scene, Layout& layout)
{
  uint32_t last = 0;
  bool changed = false;
  // A list that was rearranged keeps its numbers and hands them out in its new order.
  EachList(scene, layout, [&](auto& list) {
    std::vector<uint32_t> numbers;
    for (const auto& item : list)
      if (item.order) numbers.push_back(item.order);
    if (!std::is_sorted(numbers.begin(), numbers.end())) {
      std::sort(numbers.begin(), numbers.end());
      size_t next = 0;
      for (auto& item : list)
        if (item.order) item.order = numbers[next++];
      changed = true;
    }
    if (!numbers.empty()) last = std::max(last, numbers.back());
  });
  for (const bool cuts : {false, true})
    EachList(scene, layout, [&](auto& list) {
      for (auto& item : list)
        if (!item.order && Cuts(item) == cuts) {
          item.order = ++last;
          changed = true;
        }
    });
  if (changed) SortByOrder(scene, layout);
  return changed;
}

void SortByOrder(Scene& scene, Layout& layout)
{
  EachList(scene, layout, [](auto& list) {
    const auto before = [](const auto& a, const auto& b) { return Turn(a.order) < Turn(b.order); };
    if (!std::is_sorted(list.begin(), list.end(), before)) std::stable_sort(list.begin(), list.end(), before);
  });
}

void ShareCuts(Scene& scene, Layout& layout)
{
  ShareRock(scene, layout);
  std::vector<Shape> next;
  for (const auto& o : scene.objects) {
    if (o.brushType != BrushType::Subtractive || !o.cut.Rock()) continue;
    Shape shape;
    if (AsShape(o, shape)) next.push_back(std::move(shape));
  }
  layout.fromBuildings = std::move(next);
}

void CutSharing::Update(Scene& scene, Layout& layout, bool dragging)
{
  if (job_.valid() && (!dragging || job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
    const auto done = job_.get();
    scene.rockCuts = std::move(done->rockCuts);
    scene.geometry = std::move(done->geometry);
  }
  auto last = scene.rockCuts;
  ShareCuts(scene, layout);
  if (!dragging || scene.rockCuts == last) return;
  if (!job_.valid()) {
    auto next = std::make_unique<Scene>();
    next->objects = scene.objects;
    next->rockCuts = scene.rockCuts;
    next->geometry = scene.geometry;
    job_ = std::async(std::launch::async, [next = std::move(next)]() mutable {
      next->Geometry();
      return std::move(next);
    });
  }
  scene.rockCuts = std::move(last);
}

bool SameSharedCuts(const Layout& a, const Layout& b)
{
  return std::equal(a.fromBuildings.begin(), a.fromBuildings.end(), b.fromBuildings.begin(), b.fromBuildings.end(), [](const Shape& x, const Shape& y) {
    return x.primitives.front().mesh == y.primitives.front().mesh && inspect::Same(x, y);
  });
}

}  // namespace cave::carver
