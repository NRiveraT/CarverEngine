#include "Scene.h"
#include <algorithm>
#include <manifold/manifold.h>

namespace cave {
namespace {
using manifold::Manifold;

glm::vec3 BrushSize(const Object& object)
{
  auto size = glm::abs(object.transform.scale);
  if (object.shape == PrimitiveShape::Plane) size.y *= kPlaneThickness;
  return glm::max(size, glm::vec3(kMinBrushSize));
}

Manifold Solid(PrimitiveShape shape, glm::vec3 size, glm::vec3 angles, glm::vec3 center)
{

  static const auto box = Manifold::Cube({1, 1, 1}, true);
  static const auto sphere = Manifold::Sphere(.5, 32);
  static const auto cylinder = Manifold::Cylinder(1, .5, .5, 32, true).Rotate(-90);
  const auto& unit = shape == PrimitiveShape::Sphere ? sphere :
                     shape == PrimitiveShape::Cylinder ? cylinder : box;
  const auto axes = RotationMatrix(angles);
  auto column = [](glm::vec3 v) { return manifold::vec3(v.x, v.y, v.z); };
  return unit.Transform({column(axes[0] * size.x), column(axes[1] * size.y),
                         column(axes[2] * size.z), column(center)}).AsOriginal();
}

bool SameGeometry(const Object& a, const Object& b)
{
  if (a.id != b.id || a.brushType != b.brushType) return false;
  if (a.brushType == BrushType::Standalone) return true;
  return a.shape == b.shape && a.transform.position == b.transform.position &&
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
  struct Bounds { glm::vec3 center, radius; };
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
      const auto gap = glm::abs(t.position - boxes[j].center);
      if (glm::all(glm::lessThanEqual(gap, radius + boxes[j].radius)))
        parent[root(j)] = i;
    }
    boxes.push_back({t.position, radius});
  }
  std::map<size_t, std::vector<Object>> groups;
  size_t i = 0;
  for (const auto& o : objects)
    if (o.brushType != BrushType::Standalone) groups[root(i++)].push_back(o);
  return groups;
}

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
    auto operand = Solid(object.shape, BrushSize(object), tr.rotationDeg, tr.position);
    owners.emplace(operand.OriginalID(), object.id);
    if (object.brushType != operation) flush();
    operation = object.brushType;
    batch.push_back(std::move(operand));
  }
  flush();
  if (world.Status() == Manifold::Error::NoError && !world.IsEmpty())
    SplitSurfaces(world.GetMeshGL(), owners, island.meshes);
  // Bucket triangle indices once. Material assignments never rebuild Manifold.
  for (const auto& object : island.inputs) {
    auto it=island.meshes.find(object.id);
    if (it==island.meshes.end()) continue;
    auto& mesh=it->second;
    const auto local=glm::transpose(RotationMatrix(object.transform.rotationDeg));
    auto bucket=[&](size_t index) {
      auto n=local*mesh.vertices[mesh.indices[index]].normal;
      auto a=glm::abs(n);
      int axis=a.y>=a.x && a.y>=a.z ? 1 : a.x>=a.z ? 0 : 2;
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

std::shared_ptr<const WorldGeometry> Scene::Geometry() const
{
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
      BuildIsland(*next);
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
