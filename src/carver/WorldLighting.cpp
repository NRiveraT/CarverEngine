#include "WorldLighting.h"
#include <glm/gtc/packing.hpp>
#include <engine/core/Files.h>
#include <cmath>
#include <algorithm>
#include <bit>
#include <fstream>
#include <tuple>

namespace cave::carver {
namespace {
// Stable across unordered chunk iteration. Bump the revision for sampling changes.
constexpr uint64_t kRevision = 0x4341525645520009ull;
// Project along the dominant ray axis. Adjacent triangles evaluate a shared
// edge with the same two projected endpoints, even with opposite winding.
bool HitBothSides(glm::dvec3 origin, glm::dvec3 ray, glm::dvec3 a,
                  glm::dvec3 b, glm::dvec3 c, double& hit)
{
  const auto mag = glm::abs(ray);
  int z = mag.x > mag.y ? 0 : 1;
  if (mag.z > mag[z]) z = 2;
  if (ray[z] == 0) return false;
  const int x = (z+1)%3, y = (z+2)%3;
  const double sx = ray[x]/ray[z], sy = ray[y]/ray[z];
  auto project = [&](glm::dvec3 v) {
    v -= origin;
    return glm::dvec3(v[x]-sx*v[z], v[y]-sy*v[z], v[z]);
  };
  a = project(a);
  b = project(b);
  c = project(c);
  const double u = b.x*c.y-b.y*c.x;
  const double v = c.x*a.y-c.y*a.x;
  const double w = a.x*b.y-a.y*b.x;
  if ((u < 0 || v < 0 || w < 0) && (u > 0 || v > 0 || w > 0)) return false;
  const double det = u+v+w;
  if (det == 0) return false;
  hit = (u*a.z+v*b.z+w*c.z)/(det*ray[z]);
  return true;
}

uint64_t Mix(uint64_t hash, uint64_t value)
{
  return (hash ^ value) * 1099511628211ull;
}
uint64_t MixPoint(uint64_t hash, glm::vec3 point)
{
  for (int axis = 0; axis < 3; ++axis) hash = Mix(hash, std::bit_cast<uint32_t>(point[axis]));
  return hash;
}
uint64_t Checksum(uint64_t signature, const SkyVolume& volume)
{
  for (auto b : volume.texels) signature = Mix(signature, b);
  for (const auto& probe : volume.probes) {
    signature = Mix(signature, static_cast<uint8_t>(probe.state));
    signature = Mix(signature, static_cast<uint8_t>(probe.x));
    signature = Mix(signature, static_cast<uint8_t>(probe.y));
    signature = Mix(signature, static_cast<uint8_t>(probe.z));
  }
  return signature;
}
}  // namespace

WorldLighting::WorldLighting(const Scene& scene, const ChunkMap& chunks)
{
  pages_ = scene.materials.Pages();
  const auto rock = scene.materials.Resolve(scene.materials.rock,{.42f,.40f,.37f},Projection::Triplanar,0,glm::mat4(1),*pages_);
  PaintField paint;
  for (const auto& stamp:scene.rockPaint) if (!paint.Add(stamp)) break;
  for (const auto& [key, chunk] : chunks) {
    auto runs=PaintRuns(chunk.mesh,paint);
    if (runs.empty()) Add(chunk.mesh,glm::mat4(1),rock,Surface::Rock,{SurfelSource::Carver,0,key.x,key.y,key.z});
    for (const auto& run:runs) {
      auto mat=run.slot.empty()?rock:scene.materials.Resolve(run.slot,{.42f,.40f,.37f},Projection::Triplanar,0,glm::mat4(1),*pages_);
      Add(chunk.mesh,glm::mat4(1),mat,Surface::Rock,{SurfelSource::Carver,run.first,key.x,key.y,key.z},nullptr,run.first,run.count);
    }
  }
  const auto geometry = scene.Geometry();
  // CSG vertices are already in world space. Cutters contribute only the
  // exposed cut faces returned by Manifold, never their original solids.
  for (const auto& object : scene.objects) {
    const bool standalone = object.brushType == BrushType::Standalone;
    if (standalone && !object.model.empty()) {
      const auto* asset=FindModel(scene,object.model);
      if (!asset || !asset->Geometry()) continue;
      const auto model=ToMatrix(object.transform);
      size_t offset=0;
      int slotIndex=0;
      for (const auto& slot:asset->slots) {
        const auto& name=object.SlotName(slot.key,slot.material);
        auto response=scene.materials.Resolve(name,object.albedo.rgb,Projection::Authored,0,model,*pages_);
        Add(*asset->Geometry(),model,response,Surface::Solid,{SurfelSource::Standalone,object.id,slotIndex++},
            nullptr,offset,slot.count);
        offset+=slot.count;
      }
      continue;
    }
    auto material = scene.materials.Resolve(object.material,object.albedo.rgb,
      standalone ? Projection::Primitive : Projection::Dominant,int(object.shape),
      standalone ? ToMatrix(object.transform) : glm::mat4(1),*pages_);
    if (standalone)
      Add(UnitMesh(object.shape), ToMatrix(object.transform), material,
          object.shape == PrimitiveShape::Plane ? Surface::Sheet : Surface::Solid,
          {SurfelSource::Standalone, object.id});
    else if (auto it = geometry->surfaces.find(object.id); it != geometry->surfaces.end()) {
      std::array<MaterialInstance,6> faces;
      const bool custom=object.faceMaterials.Any();
      if (custom) for (int f=0;f<6;++f) {
        const auto& slot=object.faceMaterials.At(f);
        faces[f]=slot.empty() ? material : scene.materials.Resolve(slot,object.albedo.rgb,
            Projection::Dominant,int(object.shape),glm::mat4(1),*pages_);
      }
      Add(*it->second,glm::mat4(1),material,Surface::Solid,{SurfelSource::CSG,object.id},custom ? &faces : nullptr);
    }
  }
}
void WorldLighting::Add(const MeshData& mesh, const glm::mat4& transform, const MaterialInstance& material, Surface surface, SurfelOwner owner,
                        const std::array<MaterialInstance,6>* faces,size_t offset,size_t count)
{
  const size_t first = triangles_.size();
  double area = 0;
  Aabb box;
  uint64_t hash = Mix(kRevision,static_cast<uint64_t>(surface));
  const auto index=uint32_t(materials_.size());
  for (int f=0;f<(faces ? 6 : 1);++f) {
    const auto& resolved=faces ? (*faces)[f] : material;
    for (auto byte : std::bit_cast<std::array<unsigned char,sizeof(resolved.params)>>(resolved.params))
      hash = Mix(hash,byte);
    for (int i=0;i<4;++i) {
      const int layer=resolved.params.layers[i];
      if (layer>=0) hash=Mix(hash,pages_->hashes[layer]);
      hash=MixPoint(hash,glm::vec3(resolved.inverseModel[i]));
    }
    materials_.push_back(resolved);
    if (faces) hash=Mix(hash,mesh.faceCounts[f]);
  }
  int face=0;
  size_t endFace=mesh.faceCounts[0];
  const glm::mat3 linear(transform);
  const auto normals = glm::determinant(linear) != 0.f
      ? glm::transpose(glm::inverse(linear)) : glm::mat3(1);
  auto point = [&](size_t i) {
    return glm::vec3(transform * glm::vec4(mesh.vertices[mesh.indices[i]].position, 1));
  };
  const auto end=count ? offset+count : mesh.indices.size();
  for (size_t i = offset; i + 2 < end; i += 3) {
    Triangle t{point(i), point(i + 1), point(i + 2)};
    // Identical faces must produce the same edge rounding and cache key
    // under reversed winding. Preserve the air side via the vertex normals.
    auto before = [](glm::vec3 a, glm::vec3 b) {
      return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
    };
    if (before(t.b, t.a)) std::swap(t.a, t.b);
    if (before(t.c, t.b)) std::swap(t.b, t.c);
    if (before(t.b, t.a)) std::swap(t.a, t.b);
    const auto normal = glm::cross(t.b - t.a, t.c - t.a);
    if (!(glm::dot(normal, normal) > 1e-18f)) continue;
    // Sorting for deterministic intersections destroys winding. Recover the
    // outward side from the same transformed normals used by the mesh pass.
    // Manifold already reverses the normals of exposed subtraction faces.
    t.surface = surface;
    const auto outward = normals * (mesh.vertices[mesh.indices[i]].normal +
                                   mesh.vertices[mesh.indices[i+1]].normal +
                                   mesh.vertices[mesh.indices[i+2]].normal);
    t.airNormal = glm::normalize(normal);
    if (glm::dot(outward, t.airNormal) < 0) t.airNormal = -t.airNormal;
    hash = MixPoint(hash, t.airNormal);
    area += 0.5 * glm::length(glm::dvec3(normal));
    while (faces && face<5 && i>=endFace) endFace+=mesh.faceCounts[++face];
    t.material = index+face;
    if (count) {
      std::array<glm::vec2,3> uv{};
      for (int k=0;k<3;++k) {
        const auto v=point(i+k);
        auto value=glm::unpackHalf2x16(mesh.vertices[mesh.indices[i+k]].texcoord);
        uv[v==t.a ? 0 : v==t.b ? 1 : 2]=value;
        hash=Mix(hash,mesh.vertices[mesh.indices[i+k]].texcoord);
      }
      triangleUV_.push_back(uv);
      t.uvIndex=uint32_t(triangleUV_.size());
    }
    triangles_.push_back(t);
    for (auto v : {t.a, t.b, t.c}) {
      box.Expand(v);
      hash = MixPoint(hash, v);
    }
  }
  if (box.Valid()) {
    sources_[owner] = {hash, first, triangles_.size(), area};
    parts_[hash] = box;
    bounds_.Expand(box);
  }
}

// Balanced, contiguous BVH. The left child immediately follows its parent.
SurfaceSample WorldLighting::SampleMaterial(const Triangle& t,glm::vec3 point,glm::vec3 normal) const
{
  glm::vec2 uv(0);
  if (t.uvIndex) {
    const auto& coords=triangleUV_[t.uvIndex-1];
    const auto u=t.b-t.a, v=t.c-t.a, d=point-t.a, cross=glm::cross(u,v);
    const float inv=1.f/glm::dot(cross,cross);
    const float b=glm::dot(glm::cross(d,v),cross)*inv;
    const float c=glm::dot(glm::cross(u,d),cross)*inv;
    uv=coords[0]*(1-b-c)+coords[1]*b+coords[2]*c;
  }
  return materials_[t.material].Evaluate(*pages_,point,normal,uv);
}

size_t WorldLighting::Build(size_t first, size_t end)
{
  Node node;
  for (size_t i = first; i < end; ++i) {
    const auto& t = triangles_[i];
    node.box.Expand(t.a);
    node.box.Expand(t.b);
    node.box.Expand(t.c);
  }
  const size_t index = nodes_.size();
  nodes_.push_back(node);
  if (end - first <= 6) {
    nodes_[index].first = first;
    nodes_[index].count = end - first;
    return index;
  }
  const auto size = node.box.max - node.box.min;
  int axis = size.x > size.y ? 0 : 1;
  if (size.z > size[axis]) axis = 2;
  auto center = [axis](const Triangle& t) { return t.a[axis] + t.b[axis] + t.c[axis]; };
  const auto mid = first + (end - first) / 2;
  std::nth_element(triangles_.begin() + first, triangles_.begin() + mid, triangles_.begin() + end,
                   [&](const Triangle& a, const Triangle& b) { return center(a) < center(b); });
  Build(first, mid);
  const auto right = Build(mid, end);
  nodes_[index].right = right;
  return index;
}

// Only classify a narrow band behind the wall. Buried surfaces have no
// outer shell, and extending them indefinitely would swallow nearby levels.
bool WorldLighting::InRock(glm::vec3 point, float radius) const
{
  bool inside = false;
  float best = radius * radius;
  if (!nodes_.empty()) NearestRock(0, point, best, inside);
  return inside;
}

void WorldLighting::NearestRock(size_t index, glm::vec3 p, float& best, bool& inside) const
{
  const auto& node = nodes_[index];
  const auto delta = p - glm::clamp(p, node.box.min, node.box.max);
  if (glm::dot(delta, delta) > best) return;
  if (!node.count) {
    NearestRock(index + 1, p, best, inside);
    NearestRock(node.right, p, best, inside);
    return;
  }
  for (size_t i = node.first; i < node.first + node.count; ++i) {
    const auto& t = triangles_[i];
    if (t.surface != Surface::Rock) continue;
    const auto n = glm::cross(t.b - t.a, t.c - t.a);
    const float side = glm::dot(p - t.a, t.airNormal);
    if (side * side > best) continue;
    // The projection is either on the face or nearest to one of its edges.
    float distance2 = side * side;
    if (glm::dot(glm::cross(t.b-t.a, p-t.a), n) < 0 ||
        glm::dot(glm::cross(t.c-t.b, p-t.b), n) < 0 ||
        glm::dot(glm::cross(t.a-t.c, p-t.c), n) < 0) {
      auto edge = [p](glm::vec3 a, glm::vec3 b) {
        const auto ab = b - a;
        const auto d = p - a - ab * glm::clamp(glm::dot(p-a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
        return glm::dot(d, d);
      };
      distance2 = std::min({edge(t.a,t.b), edge(t.b,t.c), edge(t.c,t.a)});
    }
    if (distance2 < best) {
      best = distance2;
      inside = side <= 0; // Positive points toward air.
    } else if (distance2 == best && side <= 0) inside = true;
  }
}

bool WorldLighting::Near(size_t index, const Aabb& box) const
{
  const auto& node = nodes_[index];
  if (!node.box.Overlaps(box)) return false;
  return node.count || Near(index + 1, box) || Near(node.right, box);
}

bool WorldLighting::NearSurface(const Aabb& box) const
{
  return !nodes_.empty() && Near(0, box);
}

bool WorldLighting::Trace(size_t index, glm::vec3 p, glm::vec3 d, glm::vec3 inv, float& distance, glm::vec3* normal, glm::vec3* color, bool* insideSolid, uint32_t* batch, const uint8_t* exclude) const
{
  const auto& node = nodes_[index];
  float enter = 0, exit = distance;
  for (int axis = 0; axis < 3; ++axis) {
    const float lo = node.box.min[axis] - p[axis], hi = node.box.max[axis] - p[axis];
    if (d[axis] == 0) {
      if (lo > 0 || hi < 0) return false;
      continue;
    }
    enter = std::max(enter, (d[axis] > 0 ? lo : hi) * inv[axis]);
    exit = std::min(exit, (d[axis] > 0 ? hi : lo) * inv[axis]);
    // Leave room for float slab rounding on a shared edge. The triangle
    // test still enforces the exact ray segment and aperture.
    if (exit < enter - 1e-6f*std::max(1.f,enter)) return false;
  }
  if (!node.count) {
    const bool left = Trace(index + 1, p, d, inv, distance, normal, color, insideSolid, batch, exclude);
    if (left && !normal) return true;  // Visibility only needs any hit.
    return Trace(node.right, p, d, inv, distance, normal, color, insideSolid, batch, exclude) || left;
  }
  bool found = false;
  for (size_t i = node.first; i < node.first + node.count; ++i) {
    const auto& t = triangles_[i];
    if (exclude && exclude[t.batch]) continue;
    double hit;
    if (HitBothSides(p,d,t.a,t.b,t.c,hit) && hit > 0.0001f && hit < distance) {
      if (materials_[t.material].params.variation.w>=1 &&
          !SampleMaterial(t,p+d*float(hit),t.airNormal).covered) continue;
      distance = static_cast<float>(hit);
      if (!normal) return true;
      found = true;
      if (batch) *batch = t.batch;
      // Both sides stop a ray. Only an open sheet reflects on both sides.
      const bool front = glm::dot(t.airNormal, d) < 0;
      if (insideSolid) *insideSolid = !front && t.surface == Surface::Solid;
      const bool reflects = front || t.surface == Surface::Sheet;
      *normal = reflects ? (front ? t.airNormal : -t.airNormal) : glm::vec3(0);
      if (color) *color = reflects ? SampleMaterial(t,p+d*distance,*normal).diffuse : glm::vec3(0);
    }
  }
  return found;
}

float WorldLighting::PreviewSpacing(float requested) const
{
  double area=0;
  for (auto& [owner,part]:sources_)
    area+=part.area*(triangles_[part.first].surface==Surface::Sheet ? 2 : 1);
  if (area<65536.*requested*requested || sources_.size()>4096) return requested;
  return float(std::sqrt(area/8192.));
}

bool WorldLighting::ClosestSurface(glm::vec3 p, glm::vec3 d, float& distance, glm::vec3& normal, glm::vec3& color, bool* insideSolid) const
{
  glm::vec3 inv(0);
  for (int i = 0; i < 3; ++i) if (d[i] != 0) inv[i] = 1.0f / d[i];
  return !nodes_.empty() && Trace(0, p, d, inv, distance, &normal, &color, insideSolid);
}
bool WorldLighting::Occluded(glm::vec3 p, glm::vec3 d, float& distance) const
{
  glm::vec3 inv(0);
  for (int i = 0; i < 3; ++i) if (d[i] != 0) inv[i] = 1.0f / d[i];
  return !nodes_.empty() && Trace(0, p, d, inv, distance);
}

std::shared_ptr<SkyVolume> WorldLighting::Bake(glm::vec3 sun, const SkyVisibilitySettings& settings,
                                               const std::atomic<bool>* cancel, SkyVisibilityStats& stats,
                                               SkyUpdate& update, const std::string& path)
{
  stats = {};
  update.next.reset();
  if (triangles_.empty() || (cancel && cancel->load())) return {};
  auto grid = WorldGrid(bounds_, settings);
  if (!grid) return {};
  const size_t cells = size_t(grid->dims.x) * grid->dims.y * grid->dims.z;
  stats.cells = int(cells);
  stats.triangles = triangles_.size();
  uint64_t signature = MixPoint(MixPoint(kRevision, sun), grid->origin);
  signature = MixPoint(signature, glm::vec3(grid->dims));
  signature = Mix(signature, std::bit_cast<uint32_t>(grid->cell));
  signature = Mix(signature, settings.rays);
  for (const auto& [hash, box] : parts_) signature = Mix(signature, hash);

  // Derive dimensions locally. Never allocate based on a file header.
  if (!path.empty()) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (file && file.tellg() == std::streamoff(16 + (SkyVolume::worldStride + sizeof(ProbeRecord)) * cells)) {
      uint64_t header[2]{};
      file.seekg(0);
      file.read(reinterpret_cast<char*>(header), sizeof(header));
      if (header[0] == signature) {
        grid->texels.resize(SkyVolume::worldStride * cells);
        grid->probes.resize(cells);
        if (file.read(reinterpret_cast<char*>(grid->texels.data()), grid->texels.size()) &&
            file.read(reinterpret_cast<char*>(grid->probes.data()), cells * sizeof(ProbeRecord)) &&
            header[1] == Checksum(signature, *grid)) {
          stats.diskHit = true;
          return grid;
        }
      }
    }
  }
  if (update.previous) {
    const auto& old = update.previous->parts;
    for (const auto& [id, box] : old) if (!parts_.contains(id)) update.dirty.push_back(box);
    for (const auto& [id, box] : parts_) if (!old.contains(id)) update.dirty.push_back(box);
    if (update.dirty.size() > 128) update.previous.reset();
  }
  nodes_.clear();
  Build(0, triangles_.size());
  auto result = BakeWorldSamples(*this, std::move(grid), sun, settings, cancel, stats, update);
  if (!result || (cancel && cancel->load())) return {};
  update.next->parts = parts_;
  if (!path.empty()) {
    const uint64_t header[] = {signature, Checksum(signature, *result)};
    std::string bytes(reinterpret_cast<const char*>(header), sizeof(header));
    bytes.append(reinterpret_cast<const char*>(result->texels.data()), result->texels.size());
    bytes.append(reinterpret_cast<const char*>(result->probes.data()), cells * sizeof(ProbeRecord));
    stats.writeFailed = !WriteFileAtomic(path, bytes);
  }
  return result;
}
}  // namespace cave::carver
