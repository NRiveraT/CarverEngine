#pragma once
// How much sky and sun reach each point in the world: a coarse 3D grid over the
// cave, sampled by the mesh shader a little off each surface (Unreal's
// distance-field sky occlusion is the same idea, baked on the CPU here).
// Outside the grid everything sees the sky. Made by the cave tools
// (carver/SkyVisibility.h) and handed to the renderer through App::skyVolume.

#include <glm/glm.hpp>

#include <cstdint>
#include <cstring>
#include <cmath>
#include <vector>
#include <memory>

namespace cave {

// CPU-only diagnostics. The nearest reflecting face is one of the gathered
// ray hits, distinct from the averaged normal used for local bounce.
enum class ProbeState : uint8_t { Untraced, Rock, Solid, Air };
struct ProbeRecord {
  ProbeState state = ProbeState::Untraced;
  int8_t x = 0, y = 0, z = 0;
  glm::vec3 Face() const { return glm::vec3(x, y, z) / 127.f; }
};
static_assert(sizeof(ProbeRecord) == 4);

enum class SurfaceLayout : uint32_t { Dense, SparseBricks, VirtualLightmaps, Continuous, BakedTiles, StaticProbes };
// CPU metadata is reconstructed from the verified source mesh, never from
// file offsets. The two RGBA8 bands remain the only GPU allocation.
struct TerrainRange {
  int x=0,y=0,z=0;
  uint32_t first=0,count=0,triangle=0,faces=0;
  bool lod=false;
};
constexpr uint32_t terrainCountWord=104001;
// The old address limit came from the 80%-full detail hash, even though
// terrain is addressed directly. The baker checks the worst-case snapshot
// and working sets against the tile budget at compile time.
constexpr uint32_t legacyTerrainLimit=65536*4/5;
constexpr uint32_t terrainLimit=(12u<<20)/128u;
// Rebuilt from the validated snapshot, never deserialized as a draw address.
struct MeshData;
struct MeshLightRange {
  uint32_t owner=0,first=0,count=0;
  size_t revision=0;
  glm::mat4 model{1};
  bool brush=false;
  std::weak_ptr<const MeshData> brushMesh;
  std::shared_ptr<const MeshData> refined; // Optional, only while this validated bake is active.
  // The engine owns immutable unit meshes for the lifetime of the process.
  const MeshData* unit=nullptr;
  bool Matches(uint32_t id,const glm::mat4& matrix,uint32_t vertices,
               const MeshData* primitive,size_t assetRevision) const {
    return !brush && owner==id && model==matrix && count==vertices &&
           unit==primitive && revision==assetRevision;
  }
};
struct SkyVolume {
  std::vector<MeshLightRange> mappedImports;
  std::vector<TerrainRange> terrain;

  SurfaceLayout layout = SurfaceLayout::Dense;
  uint32_t detailPages = 0;
  bool preciseBounce = false; // Set from the verified bake version, including diagnostic copies.
  bool fineDepthBands = false;  // Fixed surface charts can separate overlapping layers more closely.
  uint32_t pageCount = 0;
  uint32_t allocationRetries = 0, pageCapacity = 0, occupiedCells = 0;
  std::vector<ProbeRecord> probes;
  glm::vec3 origin{0.0f};  // world position of the grid's min corner
  float cell = 1.0f;       // metres per texel
  glm::ivec3 dims{0};
  // Nonzero only for an indexed static grid. dims is always the upload shape.
  glm::ivec3 probeGrid{0};
  // Four RGBA8 slabs stacked in Z. The reference SDF bake uses only slab 0.
  static constexpr int worldStride = 16;
  // 1: sun bounce RGB, weighted plane distance. 2: weighted albedo and weight.
  // 3: weighted encoded normal. 0: occluded sky, direct sun,
  // occluded diffuse sun bounce and air validity, respectively.
  std::vector<uint8_t> texels;
};

// Word 104000 is beyond the page table and page occupancy data.
inline uint32_t TileDetailSlots(const SkyVolume& v) {
  if(v.layout!=SurfaceLayout::BakedTiles || v.texels.size()<104001*4) return 0;
  uint32_t count;
  std::memcpy(&count,v.texels.data()+104000*4,4);
  return count;
}

inline uint32_t TerrainCount(const SkyVolume& v) {
  if(v.layout!=SurfaceLayout::BakedTiles || v.texels.size()<(terrainCountWord+3)*4) return 0;
  uint32_t count;
  std::memcpy(&count,v.texels.data()+4*terrainCountWord,4);
  return count;
}
inline uint32_t TerrainStart(const SkyVolume& v) {
  return 14400u*((v.dims.z-8)/2)-3*TileDetailSlots(v)-TerrainCount(v);
}

// Three signed-axis pairs, two bounce layers. Validate physical dimensions
// before multiplying. Each RGBA8 texture and its staging copy stay below 8 MB.
inline constexpr size_t kSurfaceCells = 160000;
inline bool ValidSurfaceVolume(const SkyVolume& v)
{
  const auto d = v.dims;
  if (!(v.cell > 0) || !std::isfinite(v.cell) ||
      !std::isfinite(v.origin.x) || !std::isfinite(v.origin.y) || !std::isfinite(v.origin.z) ||
      d.x <= 0 || d.y <= 0 || d.z <= 0 || d.x > 1024 || d.y > 1024 || d.z > 1024) return false;
  if (v.layout==SurfaceLayout::StaticProbes) {
    // Each grid point owns a 4x4 tile of directional irradiance and visibility.
    const size_t pixels=size_t(d.x)*d.y*d.z;
    const auto g=v.probeGrid;
    if(g!=glm::ivec3(0)) {
      if(d.x!=256 || d.y!=256 || d.z>16 || glm::any(glm::lessThan(g,glm::ivec3(2))) ||
         glm::any(glm::greaterThan(g,glm::ivec3(1023)))) return false;
      const size_t points=size_t(g.x)*g.y*g.z;
      if(points>262144 || points+24ull*v.occupiedCells>pixels) return false;
    } else if(d.x<8 || d.y<8 || d.z<2 || d.x%4 || d.y%4) return false;
    return
           pixels<=12*kSurfaceCells && pixels<=16*65536 && v.texels.size()==4*pixels &&
           !v.pageCount && !v.detailPages && v.probes.empty() &&
           v.occupiedCells>0 && v.occupiedCells<=pixels/16 && !v.preciseBounce && !v.fineDepthBands &&
           v.terrain.empty() && v.mappedImports.empty();
  }
  if (d.x%3 || d.y%2 || d.z%2) return false;
  if (v.layout != SurfaceLayout::Dense) {
    const bool brick = v.layout == SurfaceLayout::SparseBricks || v.layout == SurfaceLayout::Continuous;
    if (!brick && v.layout != SurfaceLayout::VirtualLightmaps && v.layout != SurfaceLayout::BakedTiles) return false;
    if (d.x != 120 || d.y != 120 || d.z <= 8 || d.z > 128 || !v.pageCount) return false;
    const int layers = (d.z-8)/2;
    if (brick && layers%6) return false;
    const size_t capacity = brick ? (layers/6)*400 : layers*144;
    if(const auto slots=TileDetailSlots(v)) {
      if(slots>65536 || (slots&(slots-1)) || size_t(slots)*3>size_t(layers)*14400 ||
         v.fineDepthBands || (d.z-8)%2) return false;
    }
    if(const auto verts=TerrainCount(v)) {
      if(verts>terrainLimit || (d.z-8)%2 ||
         verts+3*TileDetailSlots(v)>size_t(layers)*14400) return false;
    }
    if (v.pageCount > capacity || v.detailPages > v.pageCount/2 ||
        (v.detailPages && v.layout != SurfaceLayout::Continuous)) return false;
  }
  const size_t pixels = size_t(d.x)*d.y*d.z;
  return pixels <= 12*kSurfaceCells && v.texels.size() == 4*pixels;
}
}  // namespace cave
