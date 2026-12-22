#include "Scene.h"
#include "BevelProfile.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <unordered_map>
#include <stdexcept>
#include <manifold/manifold.h>

namespace cave {
namespace {
using manifold::Manifold;
constexpr int roundSegments = 32;

glm::vec3 BrushSize(const Object& object)
{
  auto size = glm::abs(object.transform.scale);
  if (object.shape == PrimitiveShape::Plane) size.y *= kPlaneThickness;
  return glm::max(size, glm::vec3(kMinBrushSize));
}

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
  if (a.booleanScope != b.booleanScope) return false;
  return a.profile == b.profile && a.shape == b.shape && a.bevels == b.bevels && a.cutBevels == b.cutBevels && a.transform.position == b.transform.position &&
         a.transform.scale == b.transform.scale && a.transform.rotationDeg == b.transform.rotationDeg;
}

// Manifold retains the source of a cut face, so the cutter can be picked.
void SplitSurfaces(const manifold::MeshGL& mesh, const std::map<uint32_t, uint32_t>& owners,
                   std::map<uint32_t, MeshData>& surfaces)
{
  auto position = [&](size_t corner) {
    const size_t start = size_t(mesh.triVerts[corner]) * mesh.numProp;
    const auto& v = mesh.vertProperties;
    return glm::vec3(v[start], v[start + 1], v[start + 2]);
  };
  for (size_t run = 0; run < mesh.runOriginalID.size(); ++run) {
    auto& surface = surfaces[owners.at(mesh.runOriginalID[run])];
    for (size_t i = mesh.runIndex[run]; i < mesh.runIndex[run + 1]; i += 3) {
      const auto a = position(i), b = position(i + 1), c = position(i + 2);
      const auto cross = glm::cross(b - a, c - a);
      if (glm::dot(cross, cross) == 0) continue;
      const auto normal = glm::normalize(cross);
      for (auto p : {a, b, c}) {
        surface.indices.push_back(static_cast<uint32_t>(surface.vertices.size()));
        surface.vertices.push_back({p, normal});
      }
    }
  }
}
// Separate disconnected solids while preserving hierarchy order within each group.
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
    if (o.brushType == BrushType::Standalone) continue;
    const auto& t = o.transform;
    const auto half = BrushSize(o) * .5f;
    const auto axes = RotationMatrix(t.rotationDeg);
    glm::vec3 radius(.0001f);
    for (int k = 0; k < 3; ++k) radius += glm::abs(glm::vec3(axes[k])) * half[k];
    const size_t i = boxes.size();
    parent.push_back(i);
    for (size_t j = 0; j < i; ++j) {
      if (boxes[j].scope != o.booleanScope) continue;
      const auto gap = glm::abs(t.position - boxes[j].center);
      if (glm::all(glm::lessThanEqual(gap, radius + boxes[j].radius)))
        parent[root(j)] = i;
    }
    boxes.push_back({t.position, radius, o.booleanScope});
  }
  std::map<size_t, std::vector<Object>> groups;
  size_t i = 0;
  for (const auto& o : objects)
    if (o.brushType != BrushType::Standalone) groups[root(i++)].push_back(o);
  return groups;
}

#include "BrushBevel.inl"

void BuildIsland(BrushIsland& island)
{
  Manifold world;
  std::map<uint32_t, uint32_t> owners;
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
  for (const auto& object : island.inputs) {
    if (object.brushType == BrushType::Standalone) continue;
    const auto& tr = object.transform;
    auto operand = Solid(object, BrushSize(object), tr.rotationDeg, tr.position);
    owners.emplace(operand.OriginalID(), object.id);
    if (object.brushType != operation) flush();
    operation = object.brushType;
    batch.push_back(std::move(operand));
  }
  flush();
  if (world.Status() != Manifold::Error::NoError) throw std::runtime_error("Invalid Boolean result.");
  if (!world.IsEmpty()) {
    if (owners.size() > 1) ApplyCutBevels(island, world, owners);
    SplitSurfaces(world.GetMeshGL(), owners, island.meshes);
  }
  // Bucket triangle indices once. Material assignments never rebuild Manifold.
  for (const auto& object : island.inputs) {
    auto it=island.meshes.find(object.id);
    if (it==island.meshes.end()) continue;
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
    std::vector<uint32_t> grouped(mesh.indices.size());
    for (size_t i=0;i<mesh.indices.size();i+=3) {
      auto& start=cursor[bucket(i)];
      std::copy_n(mesh.indices.begin()+i,3,grouped.begin()+start);
      start+=3;
    }
    mesh.indices.swap(grouped);
  }
}
}  // namespace

void CopyBrushVertices(void* destination, const MeshData& mesh, const Object& object)
{
  const bool cylinder = object.shape == PrimitiveShape::Cylinder;
  if ((!cylinder && object.shape != PrimitiveShape::Sphere) ||
      object.bevels != Bevels{} || !object.cutBevels.entries.empty()) {
    if (!mesh.vertices.empty())
      std::memcpy(destination, mesh.vertices.data(), mesh.vertices.size()*sizeof(Vertex));
    return;
  }
  const auto rotation = RotationMatrix(object.transform.rotationDeg);
  const auto local = glm::transpose(rotation);
  const auto size = BrushSize(object);
  const float sign = object.brushType == BrushType::Subtractive ? -1.f : 1.f;
  // Compare the parent facet with the gradient in unit primitive space.
  // Clipped corners can be inside the analytic radius. Caps and newly cut
  // planes keep their own normals, even under highly nonuniform scaling.
  const float limit = std::cos((cylinder ? 1.f : 2.f)*3.14159265f/roundSegments) - .01f;
  auto* out = static_cast<unsigned char*>(destination);
  for (auto v : mesh.vertices) {
    auto q = (local*(v.position-object.transform.position))/size;
    if (cylinder) q.y = 0;
    const auto facet = (local*v.normal)*size*sign;
    if (glm::dot(q,facet) > limit*glm::length(q)*glm::length(facet)) {
      const auto normal = rotation*(q/size)*sign;
      if (glm::dot(normal,v.normal)>0) v.normal = glm::normalize(normal);
    }
    std::memcpy(out, &v, sizeof(v));
    out += sizeof(v);
  }
}

std::shared_ptr<const WorldGeometry> Scene::Geometry() const
{
  geometryError.clear();
  if (geometry && std::equal(objects.begin(), objects.end(), geometry->inputs.begin(),
                             geometry->inputs.end(), SameGeometry)) return geometry;
  auto result = std::make_shared<WorldGeometry>();
  result->inputs = objects;
  for (auto& [group, inputs] : Partition(objects)) {
    const auto key = inputs.front().id;
    auto& island = result->islands[key];
    if (geometry && geometry->islands.contains(key)) {
      const auto& old = geometry->islands.at(key);
      if (std::equal(inputs.begin(), inputs.end(), old->inputs.begin(), old->inputs.end(), SameGeometry))
        island = old;
    }
    if (!island) {
      auto next = std::make_shared<BrushIsland>();
      next->inputs = std::move(inputs);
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
    for (const auto& [id, mesh] : island->meshes)
      result->surfaces.emplace(id, std::shared_ptr<const MeshData>(island, &mesh));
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
