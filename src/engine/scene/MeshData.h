#pragma once
#include <engine/scene/Object.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <array>
#include <memory>
#include <vector>

namespace cave {

struct Vertex {
  glm::vec3 position;
  glm::vec3 normal;
  uint32_t texcoord = 0; // TEXCOORD_0, two packed half floats
};

struct Skeleton;
// CPU-side triangle mesh, counter-clockwise front faces.
struct MeshData {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::array<uint32_t,6> faceCounts{}; // CSG index ranges in FaceMaterials order
  // CSG faces that a cut made in this solid. Per triangle the cut, 0 for the solid's own faces. Per vertex the true
  // direction of a curved wall, zero where the flat one is right. Both are empty when there is nothing to say.
  std::vector<uint32_t> cutBy;
  std::vector<glm::vec3> shading;
  std::shared_ptr<const Skeleton> skin;
};

// Stage CSG shading normals without modifying the Boolean mesh used by tools and physics.
void CopyBrushVertices(void* destination, const MeshData& mesh, const Object& object);

// Unit primitives centred on the origin: 1 m box, 1 m diameter sphere,
// 1 m tall / 1 m diameter cylinder (along Y), 1 m plane in XZ facing +Y.
// Generated with par_shapes.

MeshData MakePrimitive(PrimitiveShape shape);
const MeshData& UnitMesh(PrimitiveShape shape);

}  // namespace cave
