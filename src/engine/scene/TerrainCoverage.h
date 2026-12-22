#pragma once
#include "MeshData.h"
#include <meshoptimizer.h>
#include <span>

namespace cave {
// Terrain alone uses texcoord as a pair of coverage weights. Simplifying a
// coplanar gradient on positions alone would erase it at zero geometric cost.
// Return an empty mask for constant coverage. Only referenced triangles count.
inline std::vector<unsigned char> TerrainCoverageLocks(const MeshData& mesh,std::span<const uint32_t> indices)
{
  std::vector<unsigned char> mask;
  for (size_t i=0;i<indices.size();i+=3) {
    const auto a=indices[i],b=indices[i+1],c=indices[i+2];
    if (mesh.vertices[a].texcoord==mesh.vertices[b].texcoord &&
        mesh.vertices[a].texcoord==mesh.vertices[c].texcoord) continue;
    if (mask.empty()) mask.resize(mesh.vertices.size());
    mask[a]=mask[b]=mask[c]=meshopt_SimplifyVertex_Lock;
  }
  return mask;
}
} // namespace cave
