#pragma once
#include <engine/scene/Object.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <array>
#include <vector>

namespace cave {

struct Vertex {
  glm::vec3 position;
  glm::vec3 normal;
  uint32_t texcoord = 0; // TEXCOORD_0, two packed half floats
};

// CPU-side triangle mesh, counter-clockwise front faces.
struct MeshData {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::array<uint32_t,6> faceCounts{}; // CSG index ranges in FaceMaterials order
};

// Unit primitives centred on the origin: 1 m box, 1 m diameter sphere,
// 1 m tall / 1 m diameter cylinder (along Y), 1 m plane in XZ facing +Y.
// Generated with par_shapes.

MeshData MakePrimitive(PrimitiveShape shape);
const MeshData& UnitMesh(PrimitiveShape shape);

}  // namespace cave
