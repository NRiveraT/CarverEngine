#include "Scene.h"
#include "BevelProfile.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <unordered_map>
#include <set>
#include <stdexcept>
#include <engine/scene/BrushSolid.h>

namespace cave {
using manifold::Manifold;

glm::vec3 BrushSize(const Object& object)
{
  auto size = glm::abs(object.transform.scale);
  if (object.shape == PrimitiveShape::Plane) size.y *= kPlaneThickness;
  return glm::max(size, glm::vec3(kMinBrushSize));
}

namespace {
constexpr int roundSegments = 32;

// Clip local convex polygons, then build a single Manifold operand. Chaining
// a full boolean per facet is expensive when many corners have six segments.
Manifold RoundedBox(glm::dvec3 half, const std::vector<glm::vec4>& planes)
{
  using Face = std::vector<glm::dvec3>;
  std::vector<Face> faces;
  faces.reserve(planes.size()+6);
  for (int axis=0; axis<3; ++axis) for (double sign : {-1.,1.}) {
    auto& face = faces.emplace_back();
    for (int i : {0,1,3,2}) {
      glm::dvec3 p;
      p[axis] = sign;
      p[(axis+1)%3] = i&1 ? 1 : -1;
      p[(axis+2)%3] = i&2 ? 1 : -1;
      face.push_back(p*half);
    }
  }
  Face clipped;
  for (const auto& plane : planes) {
    const glm::dvec3 n(plane);
    Face cap;
    for (auto& face : faces) {
      if (face.empty()) continue;
      clipped.clear();
      auto a = face.back();
      double da = glm::dot(n,a) + plane.w;
      for (auto b : face) {
        const double db = glm::dot(n,b) + plane.w;
        if ((da > 0) != (db > 0)) {
          const auto hit = glm::mix(a,b,da/(da-db));
          clipped.push_back(hit);
          cap.push_back(hit);
        }
        if (db <= 0) clipped.push_back(b);
        a = b;
        da = db;
      }
      face.swap(clipped);
    }
    if (cap.size() < 3) continue;
    // Two faces contribute each intersection. Keep one copy and connect
    // them around the new face so subsequent planes can clip it as well.
    glm::dvec3 center(0);
    for (auto p : cap) center += p;
    center /= double(cap.size());
    const auto u = glm::normalize(glm::cross(n,std::abs(n.x)<.8 ? glm::dvec3(1,0,0) : glm::dvec3(0,1,0)));
    const auto v = glm::cross(n,u);
    auto angle = [&](glm::dvec3 p){return std::atan2(glm::dot(p-center,v),glm::dot(p-center,u));};
    std::sort(cap.begin(),cap.end(),[&](auto a,auto b){return angle(a)<angle(b);});
    cap.erase(std::unique(cap.begin(),cap.end(),[](auto a,auto b){return glm::distance(a,b)<1e-9;}),cap.end());
    if (cap.size() >= 3) faces.push_back(std::move(cap));
  }
  std::vector<manifold::vec3> vertices;
  for (const auto& face : faces)
    for (const auto& p : face) vertices.emplace_back(p.x,p.y,p.z);
  return Manifold::Hull(vertices);
}

Manifold Solid(const Object& object, glm::vec3 size, glm::vec3 angles, glm::vec3 center)
{
  const auto shape = object.shape;

  static const auto box = Manifold::Cube({1, 1, 1}, true);
  static const auto sphere = Manifold::Sphere(.5, roundSegments);
  static const auto cylinder = Manifold::Cylinder(1, .5, .5, roundSegments, true).Rotate(-90);
  const auto& unit = shape == PrimitiveShape::Sphere ? sphere :
                     shape == PrimitiveShape::Cylinder ? cylinder : box;
  const auto axes = RotationMatrix(angles);
  auto column = [](glm::vec3 v) { return manifold::vec3(v.x, v.y, v.z); };
  if (object.profile.kind != ProfileKind::Primitive) {
    Manifold solid;
    std::string reason;
    if (!BuildProfile(object.profile, size, reason, &solid)) throw std::runtime_error(reason);
    return solid.Transform({column(axes[0]),column(axes[1]),column(axes[2]),column(center)}).AsOriginal();
  }
  if (object.bevels != Bevels{} && (shape == PrimitiveShape::Box || shape == PrimitiveShape::Cylinder)) {
    const auto half = size * .5f;
    auto solid = unit.Scale(column(size));
    if (shape == PrimitiveShape::Box) {
      std::vector<glm::vec4> planes;
      bool rounded = false;
      for (int i = 0; i < 20; ++i) {
        const float width = BevelWidth(object.bevels.width[i], FeatureLimit(i,half));
        if (!width) continue;
        int segments = BevelSegments(object.bevels.segments[i]);
        rounded |= segments > 1;
        AppendBevelPlanes(planes,i,half,width,segments);
      }
      if (rounded) solid = RoundedBox(glm::dvec3(half),planes);
      else for (const auto& plane : planes)
        solid = solid.TrimByPlane(column(-glm::vec3(plane)), plane.w);
    } else {
      const float lower = BevelWidth(object.bevels.width[20], FeatureLimit(20,half));
      const float upper = BevelWidth(object.bevels.width[21], FeatureLimit(21,half));
      // For an ellipse the radial width is measured on the shorter axis.
      const float radius = std::min(half.x,half.z);
      manifold::SimplePolygon section{{0,-half.y},{radius-lower,-half.y}};
      if (lower) {
        const int n = BevelSegments(object.bevels.segments[20]);
        for (int i=1; i<=n; ++i) {
          const auto d = BevelArc(i,n) * lower;
          section.push_back({radius-d.x,-half.y+d.y});
        }
      }
      section.push_back({radius,half.y-upper});
      if (upper) {
        const int n = BevelSegments(object.bevels.segments[21]);
        for (int i=n-1; i>=0; --i) {
          const auto d = BevelArc(i,n) * upper;
          section.push_back({radius-d.x,half.y-d.y});
        }
      }
      section.push_back({0,half.y});
      solid = Manifold::Revolve({section},32).Rotate(-90).Scale({half.x/radius,1.,half.z/radius});
    }
    return solid.Transform({column(axes[0]),column(axes[1]),column(axes[2]),column(center)}).AsOriginal();
  }
  return unit.Transform({column(axes[0] * size.x), column(axes[1] * size.y),
                         column(axes[2] * size.z), column(center)}).AsOriginal();
}

bool SameGeometry(const Object& a, const Object& b)
{
  if (a.id != b.id || a.brushType != b.brushType) return false;
  if (a.brushType == BrushType::Standalone) return true;
  if (a.booleanScope != b.booleanScope || a.order != b.order || !(a.cut == b.cut)) return false;
  return a.profile == b.profile && a.shape == b.shape && a.bevels == b.bevels && a.cutBevels == b.cutBevels && a.transform.position == b.transform.position &&
         a.transform.scale == b.transform.scale && a.transform.rotationDeg == b.transform.rotationDeg;
}

// The curved wall a facet of a cylinder or a sphere stands for. Compare the parent facet with the gradient in unit
// primitive space. Clipped corners can be inside the analytic radius. Caps and newly cut planes keep their own normals,
// even under highly nonuniform scaling.
struct RoundWall {
  bool cylinder, round;
  glm::vec3 center, size;
  glm::mat3 rotation, local;
  float sign, limit;
  explicit RoundWall(const Object& object)
      : cylinder(object.shape == PrimitiveShape::Cylinder),
        round((cylinder || object.shape == PrimitiveShape::Sphere) && object.bevels == Bevels{} && object.cutBevels.entries.empty()),
        center(object.transform.position), size(BrushSize(object)), rotation(RotationMatrix(object.transform.rotationDeg)),
        local(glm::transpose(rotation)), sign(object.brushType == BrushType::Subtractive ? -1.f : 1.f),
        limit(std::cos((cylinder ? 1.f : 2.f)*3.14159265f/roundSegments) - .01f) {}
  glm::vec3 Normal(glm::vec3 p, glm::vec3 flat) const
  {
    auto q = (local*(p-center))/size;
    if (cylinder) q.y = 0;
    const auto facet = (local*flat)*size*sign;
    if (glm::dot(q,facet) > limit*glm::length(q)*glm::length(facet)) {
      const auto normal = rotation*(q/size)*sign;
      if (glm::dot(normal,flat)>0) return glm::normalize(normal);
    }
    return flat;
  }
};

// What is known about the faces of one cut. When its inside looks like what was cut, they belong to a solid and still
// remember their cut.
struct Lining {
  uint32_t cut = 0;
  bool inherit = false;
  std::shared_ptr<const RoundWall> wall;
  const CutBody* body = nullptr;
  bool Curved() const { return body || (wall && wall->round); }
};

// Manifold retains the source of a cut face, so the cutter can be picked. `solid` names the owner of the faces that
// inherit. Without it they are left out, and with it nothing else is taken.
void SplitSurfaces(const manifold::MeshGL& mesh, const std::map<uint32_t, uint32_t>& owners, const std::map<uint32_t, Lining>& linings,
                   uint32_t solid, std::map<uint32_t, MeshData>& surfaces)
{
  auto position = [&](size_t corner) {
    const size_t start = size_t(mesh.triVerts[corner]) * mesh.numProp;
    const auto& v = mesh.vertProperties;
    return glm::vec3(v[start], v[start + 1], v[start + 2]);
  };
  for (size_t run = 0; run < mesh.runOriginalID.size(); ++run) {
    const auto lining = linings.find(mesh.runOriginalID[run]);
    const bool known = lining != linings.end(), curved = known && lining->second.Curved();
    if ((known && lining->second.inherit) != (solid != 0) || mesh.runIndex[run] == mesh.runIndex[run + 1]) continue;
    auto& surface = surfaces[solid ? solid : owners.at(mesh.runOriginalID[run])];
    if (solid) surface.cutBy.resize(surface.indices.size() / 3);
    if (curved) surface.shading.resize(surface.vertices.size());
    for (size_t i = mesh.runIndex[run]; i < mesh.runIndex[run + 1]; i += 3) {
      const auto a = position(i), b = position(i + 1), c = position(i + 2);
      const auto cross = glm::cross(b - a, c - a);
      if (glm::dot(cross, cross) == 0) continue;
      const auto normal = glm::normalize(cross);
      for (auto p : {a, b, c}) {
        surface.indices.push_back(static_cast<uint32_t>(surface.vertices.size()));
        surface.vertices.push_back({p, normal});
        if (curved)
          surface.shading.push_back(lining->second.body ? lining->second.body->Normal(p, normal) : lining->second.wall->Normal(p, normal));
      }
      if (solid) surface.cutBy.push_back(lining->second.cut);
    }
  }
}

// Separate disconnected solids while preserving hierarchy order within each group.
bool InBuildings(const Object& o)
{
  return o.brushType != BrushType::Standalone && (o.brushType == BrushType::Additive || o.cut.Buildings());
}

std::pair<glm::vec3, glm::vec3> BrushBounds(const Object& o)
{
  const auto half = BrushSize(o) * .5f;
  const auto axes = RotationMatrix(o.transform.rotationDeg);
  glm::vec3 radius(.0001f);
  for (int k = 0; k < 3; ++k) radius += glm::abs(glm::vec3(axes[k])) * half[k];
  return {o.transform.position, radius};
}

std::map<size_t, std::vector<Object>> Partition(const std::vector<Object>& objects)
{
  struct Bounds { glm::vec3 center, radius; uint32_t scope; };
  std::vector<Bounds> boxes;
  std::vector<size_t> parent;
  auto root = [&](size_t i) {
    while (parent[i] != i) i = parent[i];
    return i;
  };
  for (const auto& o : objects) {
    if (!InBuildings(o)) continue;
    const auto [center, radius] = BrushBounds(o);
    const size_t i = boxes.size();
    parent.push_back(i);
    for (size_t j = 0; j < i; ++j) {
      if (boxes[j].scope != o.booleanScope) continue;
      const auto gap = glm::abs(center - boxes[j].center);
      if (glm::all(glm::lessThanEqual(gap, radius + boxes[j].radius)))
        parent[root(j)] = i;
    }
    boxes.push_back({center, radius, o.booleanScope});
  }
  std::map<size_t, std::vector<Object>> groups;
  size_t i = 0;
  for (const auto& o : objects)
    if (InBuildings(o)) groups[root(i++)].push_back(o);
  return groups;
}

#include "BrushBevel.inl"

void BuildIsland(BrushIsland& island)
{
  Manifold world;
  std::map<uint32_t, uint32_t> owners;
  std::map<uint32_t, Lining> linings;
  // A - B - C equals A - (B + C). Flush before switching operation.
  std::vector<Manifold> batch;
  BrushType operation = BrushType::Additive;
  auto flush = [&] {
    if (batch.empty()) return;
    const auto combined = Manifold::BatchBoolean(batch, manifold::OpType::Add);
    if (operation == BrushType::Subtractive) world -= combined;
    else world += combined;
    batch.clear();
  };
  auto apply = [&](BrushType type, Manifold operand) {
    if (type != operation) flush();
    operation = type;
    batch.push_back(std::move(operand));
  };
  glm::vec3 lo(1e30f), hi(-1e30f);
  bool inherited = std::any_of(island.rockCuts.begin(), island.rockCuts.end(), [](const RockCut& c) { return c.rule.inherit; });
  for (const auto& object : island.inputs) {
    if (object.brushType != BrushType::Additive) { inherited |= object.cut.inherit; continue; }
    const auto [center, radius] = BrushBounds(object);
    lo = glm::min(lo, center - radius);
    hi = glm::max(hi, center + radius);
  }
  auto brush = [&](const Object& object) {
    auto operand = BrushSolid(object);
    owners.emplace(operand.OriginalID(), object.id);
    if (object.brushType == BrushType::Subtractive && object.cut.inherit)
      linings.emplace(operand.OriginalID(), Lining{object.id, true, std::make_shared<RoundWall>(object)});
    return operand;
  };
  auto rock = [&](const RockCut& cut) {
    auto operand = cut.body->Solid(lo - .25f, hi + .25f).AsOriginal();
    owners.emplace(operand.OriginalID(), cut.id);
    linings.emplace(operand.OriginalID(), Lining{cut.id, cut.rule.inherit, nullptr, cut.body.get()});
    return operand;
  };
  // A cut that is limited to one solid takes its part before the solid joins the others.
  std::map<uint32_t, std::vector<Manifold>> limited;
  for (const auto& object : island.inputs)
    if (object.brushType == BrushType::Subtractive && object.cut.One()) limited[object.cut.target].push_back(brush(object));
  for (const auto& cut : island.rockCuts)
    if (cut.rule.One()) limited[cut.rule.target].push_back(rock(cut));
  struct Part {
    uint32_t id;
    Manifold solid;
    glm::vec3 center, radius;
  };
  std::vector<Part> parts;  // to find out whose inside a cut opened
  // Everything in the one order. The cuts of the rock wait until all that was placed before them is there.
  auto waiting = island.rockCuts.begin();
  auto catchUp = [&](uint32_t turn) {
    for (; waiting != island.rockCuts.end() && Turn(waiting->order) < turn; ++waiting)
      if (!waiting->rule.One()) apply(BrushType::Subtractive, rock(*waiting));
  };
  for (const auto& object : island.inputs) {
    if (object.brushType == BrushType::Subtractive && object.cut.One()) continue;
    catchUp(Turn(object.order));
    auto operand = brush(object);
    if (const auto it = limited.find(object.id); it != limited.end()) operand -= Manifold::BatchBoolean(it->second, manifold::OpType::Add);
    if (inherited && object.brushType == BrushType::Additive) {
      const auto [center, radius] = BrushBounds(object);
      parts.push_back({object.id, operand, center, radius});
    }
    apply(object.brushType, std::move(operand));
  }
  for (; waiting != island.rockCuts.end(); ++waiting)
    if (!waiting->rule.One()) apply(BrushType::Subtractive, rock(*waiting));
  flush();
  if (world.Status() != Manifold::Error::NoError) throw std::runtime_error("Invalid Boolean result.");
  std::vector<Object> others;
  if (!world.IsEmpty()) {
    if (owners.size() > 1) ApplyCutBevels(island, world, owners);
    // The bevels along an inheriting cut look like its other faces.
    for (const auto& [original, id] : owners)
      for (const auto& object : island.inputs)
        if (object.id == id && object.brushType == BrushType::Subtractive && object.cut.inherit) linings.try_emplace(original, Lining{id, true});
    const auto mesh = world.GetMeshGL();
    std::set<uint32_t> working;
    glm::vec3 from(1e30f), to(-1e30f);  // the box of all inherited faces
    for (size_t run = 0; run < mesh.runOriginalID.size(); ++run) {
      if (mesh.runIndex[run] == mesh.runIndex[run + 1]) continue;
      working.insert(owners.at(mesh.runOriginalID[run]));
      if (const auto it = linings.find(mesh.runOriginalID[run]); it == linings.end() || !it->second.inherit) continue;
      for (size_t i = mesh.runIndex[run]; i < mesh.runIndex[run + 1]; ++i) {
        const auto p = mesh.GetVertPos(mesh.triVerts[i]);
        from = glm::min(from, glm::vec3(p.x, p.y, p.z));
        to = glm::max(to, glm::vec3(p.x, p.y, p.z));
      }
    }
    SplitSurfaces(mesh, owners, linings, 0, island.meshes);
    if (from.x <= to.x) {
      // Whose inside is it? Only the solids around the cut can be meant. With several, the last one that was placed there.
      std::erase_if(parts, [&](const Part& p) {
        return glm::any(glm::greaterThan(p.center - p.radius, to + .001f)) || glm::any(glm::lessThan(p.center + p.radius, from - .001f));
      });
      Manifold rest = world;
      for (size_t i = parts.size(); i-- > 1;) {
        auto [inside, outside] = rest.Split(parts[i].solid);
        SplitSurfaces(inside.GetMeshGL(), owners, linings, parts[i].id, island.meshes);
        rest = std::move(outside);
      }
      if (!parts.empty()) SplitSurfaces(rest.GetMeshGL(), owners, linings, parts.front().id, island.meshes);
    }
    island.working.assign(working.begin(), working.end());
  }
  for (const auto& [id, mesh] : island.meshes) {
    if (id & kOtherSide) (others.emplace_back().id = id, others.back().brushType = BrushType::Subtractive);
  }
  for (auto& [id, mesh] : island.meshes) {
    if (!mesh.cutBy.empty()) mesh.cutBy.resize(mesh.indices.size() / 3);
    if (!mesh.shading.empty()) mesh.shading.resize(mesh.vertices.size());
  }
  // Bucket triangle indices once. Material assignments never rebuild Manifold.
  auto sort=[&](const Object& object) {
    auto it=island.meshes.find(object.id);
    if (it==island.meshes.end()) return;
    auto& mesh=it->second;
    const auto local=glm::transpose(RotationMatrix(object.transform.rotationDeg));
    auto bucket=[&](size_t index) {
      auto n=local*mesh.vertices[mesh.indices[index]].normal;
      auto a=glm::abs(n);
      constexpr float tie = .0001f;
      int axis=a.y+tie>=a.x && a.y+tie>=a.z ? 1 : a.x+tie>=a.z ? 0 : 2;
      return 2*axis+int(n[axis]<0);
    };
    for (size_t i=0;i<mesh.indices.size();i+=3) mesh.faceCounts[bucket(i)]+=3;
    std::array<uint32_t,6> cursor{};
    for (int j=1;j<6;++j) cursor[j]=cursor[j-1]+mesh.faceCounts[j-1];
    std::vector<uint32_t> grouped(mesh.indices.size()), cutBy(mesh.cutBy.size());
    for (size_t i=0;i<mesh.indices.size();i+=3) {
      auto& start=cursor[bucket(i)];
      std::copy_n(mesh.indices.begin()+i,3,grouped.begin()+start);
      if (!cutBy.empty()) cutBy[start/3]=mesh.cutBy[i/3];
      start+=3;
    }
    mesh.indices.swap(grouped);
    mesh.cutBy.swap(cutBy);
  };
  for (const auto& object : island.inputs) sort(object);
  for (const auto& object : others) sort(object);
}
}  // namespace

static std::shared_ptr<const MeshData> Joined(const std::vector<std::shared_ptr<const BrushIsland>>& islands, uint32_t id)
{
  auto all = std::make_shared<MeshData>();
  std::vector<uint32_t> start;
  for (const auto& island : islands) {
    const auto& mesh = island->meshes.at(id);
    start.push_back(uint32_t(all->vertices.size()));
    all->vertices.insert(all->vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
    all->shading.insert(all->shading.end(), mesh.shading.begin(), mesh.shading.end());
    all->shading.resize(all->vertices.size());
  }
  std::vector<size_t> read(islands.size());
  for (size_t face = 0; face < all->faceCounts.size(); ++face)
    for (size_t i = 0; i < islands.size(); ++i) {
      const auto& mesh = islands[i]->meshes.at(id);
      for (uint32_t n = 0; n < mesh.faceCounts[face]; ++n) all->indices.push_back(start[i] + mesh.indices[read[i]++]);
      all->faceCounts[face] += mesh.faceCounts[face];
    }
  return all;
}

Manifold BrushSolid(const Object& object)
{
  return Solid(object, BrushSize(object), object.transform.rotationDeg, object.transform.position);
}

void CopyBrushVertices(void* destination, const MeshData& mesh, const Object& object)
{
  const RoundWall wall(object);
  if (!wall.round && mesh.shading.empty()) {
    if (!mesh.vertices.empty())
      std::memcpy(destination, mesh.vertices.data(), mesh.vertices.size()*sizeof(Vertex));
    return;
  }
  auto* out = static_cast<unsigned char*>(destination);
  for (size_t i = 0; i < mesh.vertices.size(); ++i) {
    auto v = mesh.vertices[i];
    if (!mesh.shading.empty() && mesh.shading[i] != glm::vec3(0)) v.normal = mesh.shading[i];
    else if (wall.round) v.normal = wall.Normal(v.position, v.normal);
    std::memcpy(out, &v, sizeof(v));
    out += sizeof(v);
  }
}

std::shared_ptr<const WorldGeometry> Scene::Geometry() const
{
  geometryError.clear();
  if (geometry && std::equal(objects.begin(), objects.end(), geometry->inputs.begin(),
                             geometry->inputs.end(), SameGeometry) && geometry->rockCuts == rockCuts) return geometry;
  auto result = std::make_shared<WorldGeometry>();
  result->inputs = objects;
  result->rockCuts = rockCuts;
  for (auto& [group, inputs] : Partition(objects)) {
    const auto key = inputs.front().id;
    std::vector<RockCut> cuts;
    for (const auto& cut : rockCuts) {
      const bool reaches = std::any_of(inputs.begin(), inputs.end(), [&](const Object& o) {
        if (o.brushType != BrushType::Additive || (cut.rule.One() ? cut.rule.target != o.id : Turn(o.order) > Turn(cut.order))) return false;
        const auto [center, radius] = BrushBounds(o);
        return glm::all(glm::lessThanEqual(center - radius, cut.max)) && glm::all(glm::greaterThanEqual(center + radius, cut.min));
      });
      if (reaches) cuts.push_back(cut);
    }
    auto& island = result->islands[key];
    if (geometry && geometry->islands.contains(key)) {
      const auto& old = geometry->islands.at(key);
      if (std::equal(inputs.begin(), inputs.end(), old->inputs.begin(), old->inputs.end(), SameGeometry) && cuts == old->rockCuts)
        island = old;
    }
    if (!island) {
      auto next = std::make_shared<BrushIsland>();
      next->inputs = std::move(inputs);
      next->rockCuts = std::move(cuts);
      try {
        BuildIsland(*next);
      } catch (const std::exception& failure) {
        geometryError = std::string("Brush build failed. ") + failure.what();
        if (!geometry) geometry = std::make_shared<WorldGeometry>();
        return geometry;
      }
      island = next;
      ++result->rebuilt;
    }
    for (const auto& [id, mesh] : island->meshes) {
      result->surfaces.emplace(id, std::shared_ptr<const MeshData>(island, &mesh));
      if (id & kOtherSide) result->shared[id].from.push_back(island);
    }
  }
  // A cut of the rock can open several buildings. All its faces together are one surface.
  for (auto& [id, own] : result->shared) {
    const auto cut = std::find_if(rockCuts.begin(), rockCuts.end(), [id](const RockCut& c) { return c.id == id; });
    auto& look = result->linings.emplace_back();
    look.id = id;
    look.brushType = BrushType::Subtractive;
    look.material = cut->rule.material;
    if (own.from.size() < 2) continue;
    if (geometry)
      if (const auto old = geometry->shared.find(id); old != geometry->shared.end() && old->second.from == own.from) own.mesh = old->second.mesh;
    if (!own.mesh) own.mesh = Joined(own.from, id);
    result->surfaces.at(id) = own.mesh;
  }
  geometry = result;
  return geometry;
}

void Scene::MoveObject(uint32_t id, uint32_t target, bool after)
{
  auto find = [&](uint32_t key) {
    return std::find_if(objects.begin(), objects.end(), [key](const Object& o) { return o.id == key; });
  };
  auto from = find(id), to = find(target);
  if (from == objects.end() || to == objects.end() || from == to) return;
  if (after) ++to;
  if (from < to) std::rotate(from, from + 1, to);
  else std::rotate(to, from, from + 1);
}
}  // namespace cave
