#include "MeshData.h"

#include <cstdint>
#define PAR_SHAPES_T uint32_t
#define PAR_SHAPES_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <par_shapes.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace cave {
namespace {

constexpr float kHalfPi = 1.57079632679f;

void Append(MeshData& out, par_shapes_mesh* m, const float* fixedNormal = nullptr)
{
  if (!m->normals && !fixedNormal) par_shapes_compute_normals(m);
  const uint32_t base = static_cast<uint32_t>(out.vertices.size());
  for (int i = 0; i < m->npoints; ++i) {
    Vertex v;
    v.position = {m->points[i * 3 + 0], m->points[i * 3 + 1], m->points[i * 3 + 2]};
    v.normal = fixedNormal ? glm::vec3(fixedNormal[0], fixedNormal[1], fixedNormal[2])
                           : glm::vec3(m->normals[i * 3 + 0], m->normals[i * 3 + 1], m->normals[i * 3 + 2]);
    out.vertices.push_back(v);
  }
  for (int i = 0; i < m->ntriangles * 3; ++i) out.indices.push_back(base + m->triangles[i]);
  par_shapes_free_mesh(m);
}

}  // namespace

MeshData MakePrimitive(PrimitiveShape shape)
{
  MeshData out;
  const float xAxis[3] = {1, 0, 0};
  switch (shape) {
    case PrimitiveShape::Box: {
      par_shapes_mesh* m = par_shapes_create_cube();  // [0,1]^3
      par_shapes_translate(m, -0.5f, -0.5f, -0.5f);
      par_shapes_unweld(m, true);  // separate vertices per face -> flat normals
      par_shapes_compute_normals(m);
      Append(out, m);
      break;
    }
    case PrimitiveShape::Sphere: {
      par_shapes_mesh* m = par_shapes_create_parametric_sphere(32, 16);  // radius 1
      par_shapes_scale(m, 0.5f, 0.5f, 0.5f);
      Append(out, m);
      break;
    }
    case PrimitiveShape::Cylinder: {
      par_shapes_mesh* side = par_shapes_create_cylinder(32, 1);  // radius 1, z in [0,1]
      par_shapes_scale(side, 0.5f, 0.5f, 1.0f);
      par_shapes_translate(side, 0, 0, -0.5f);
      par_shapes_rotate(side, -kHalfPi, xAxis);  // +Z -> +Y
      Append(out, side);
      const float up[3] = {0, 1, 0}, down[3] = {0, -1, 0};
      const float top[3] = {0, 0.5f, 0}, bottom[3] = {0, -0.5f, 0};
      Append(out, par_shapes_create_disk(0.5f, 32, top, up), up);
      Append(out, par_shapes_create_disk(0.5f, 32, bottom, down), down);
      break;
    }
    case PrimitiveShape::Plane: {
      par_shapes_mesh* m = par_shapes_create_plane(1, 1);  // [0,1]^2 in XY, facing +Z
      par_shapes_translate(m, -0.5f, -0.5f, 0);
      par_shapes_rotate(m, -kHalfPi, xAxis);  // facing +Y
      const float up[3] = {0, 1, 0};
      Append(out, m, up);
      break;
    }
  }
  return out;
}

const MeshData& UnitMesh(PrimitiveShape shape)
{
  static const MeshData meshes[] = {MakePrimitive(PrimitiveShape::Box), MakePrimitive(PrimitiveShape::Sphere),
                                    MakePrimitive(PrimitiveShape::Cylinder), MakePrimitive(PrimitiveShape::Plane)};
  return meshes[static_cast<size_t>(shape)];
}

}  // namespace cave
