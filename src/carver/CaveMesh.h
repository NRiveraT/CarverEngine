#pragma once
// Turns the cave SDF into chunked triangle meshes, regenerating only the chunks
// an edit touches.
//
// Grid: samples at integer multiples of the voxel size. A chunk owns 32^3
// cells. It samples one extra layer on its low side so every sign-change edge
// it owns has all four neighbouring cells (the padding convention of
// bonsairobo's fast-surface-nets), which makes neighbouring chunks' borders
// match exactly. Sampling is done in 8^3 bricks: a brick whose centre is
// farther from the surface than its half-diagonal is filled with that value
// instead of being evaluated (narrow band).
//
// Meshing: one pass emits a quad per sign-change edge (open side in front).
// Only the vertex inside each cell differs between methods:
//   Surface Nets     average of the cell's edge crossings
//   Dual Contouring  QEF minimiser of the crossing planes, biased toward the
//                    mass point ((AtA + lambda*I) x = Atb + lambda*m), clamped to the cell
// Terrain detail and sculpt edits subdivide cells in place. Coarse/fine faces share
// one constrained sample field and are connected by the same dual edge pass.
// Then meshoptimizer: simplify (borders locked, absolute error), vertex cache
// and vertex fetch optimisation. Chunks are processed in parallel (enkiTS).

#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <engine/scene/MeshData.h>
#include <carver/PaintField.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace enki {
class TaskScheduler;
}

namespace cave::carver {

constexpr size_t kTerrainChunks = 4096;
constexpr size_t kTerrainBytes = 96u * 1024u * 1024u;
constexpr int kChunkCells = 32;
constexpr int kBrick = 8;

struct ChunkKey {
  int x = 0, y = 0, z = 0;
  bool operator==(const ChunkKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct ChunkKeyHash {
  size_t operator()(const ChunkKey& k) const
  {
    return (static_cast<size_t>(k.x) * 73856093u) ^ (static_cast<size_t>(k.y) * 19349663u) ^ (static_cast<size_t>(k.z) * 83492791u);
  }
};

struct ChunkMesh {
  TerrainPalette palette;
  std::vector<PaintRun> terrainSlots;
  MeshData mesh;  // normals point into open space; front faces face open space
  // Collision shares render positions. Empty means use the validated render
  // topology, including when the independent reduction exceeds its budget.
  std::vector<uint32_t> collisionIndices;
  uint64_t collisionHash = 0;
  const std::vector<uint32_t>& CollisionIndices() const {
    return collisionIndices.empty() ? mesh.indices : collisionIndices;
  }
  uint32_t rawTriangles = 0;
  double buildMs = 0.0;
  uint32_t bricksEvaluated = 0, bricksSkipped = 0;

  // Debug view only (CaveMesher::SetKeepDebug): the mesh before simplification,
  // the border vertices meshoptimizer kept locked, and the evaluated bricks.
  MeshData raw;
  std::vector<glm::vec3> lockedVertices;
  std::vector<Aabb> evaluatedBricks;
};

struct RegenStats {
  double wallMs = 0;       // whole regeneration, as experienced
  double sdfMs = 0;        // CPU time summed over threads
  double extractMs = 0;
  double simplifyMs = 0;
  int chunksRebuilt = 0;
  int chunksTotal = 0;
  uint64_t samplesEvaluated = 0;
  uint64_t refinedCells = 0;   // base and half-size cells subdivided during this update
  bool detailFallback = false; // the complete layout was rebuilt at base spacing
  uint64_t rawTriangles = 0;    // in rebuilt chunks, before simplification
  uint64_t finalTriangles = 0;  // in rebuilt chunks, after
};

using ChunkMap = std::unordered_map<ChunkKey, ChunkMesh, ChunkKeyHash>;
uint64_t CollisionFingerprint(const ChunkMesh&);

// Meshes one chunk (exposed for tests).
ChunkMesh BuildChunk(const CaveSdf& sdf, const CarverParams& params, const ChunkKey& key, RegenStats* stats = nullptr,
                     bool keepDebug = false, bool cullBricks = true, bool allowRefinement = true, const PaintField* paint=nullptr,
                     bool buildCollision=true);

// World-space bounds of a chunk's cells.
Aabb ChunkBounds(const ChunkKey& key, float voxelSize);

class CaveMesher {
public:
  CaveMesher();
  ~CaveMesher();

  // Synchronous: brings the chunks up to date with the layout, rebuilding the
  // chunks under the old and new bounds of every element that changed (all of
  // them if the parameters changed). Returns what it did.
  RegenStats Update(const Layout& layout,const std::vector<PaintStamp>& paint={});

  // Asynchronous, for the editor: Begin starts that work on the worker
  // threads and returns at once (false if a build is still running). Poll
  // applies a finished build and returns true; until then Chunks() keeps the
  // previous result.
  // A preview uses the same workers but never replaces the published field,
  // chunk map, cache, collision, or change list. Empty meshes hide old chunks.
  struct Preview {
    std::vector<ChunkKey> keys;
    std::vector<ChunkMesh> meshes;
    bool full=false;
    std::string error;
  };
  bool Begin(const Layout& layout,bool preview=false,const std::vector<PaintStamp>& paint={});
  bool PollPreview(Preview& output);
  bool Previewing() const;
  bool Busy() const { return job_ != nullptr; }
  bool Poll();
  const RegenStats& LastStats() const { return lastStats_; }
  const std::string& Error() const { return error_; }
  // The SDF of the last applied build (for editor queries; read-only).
  const std::vector<Aabb>& DirtyBounds() const { return dirtyBounds_; }
  bool FullBuild() const { return fullBuild_; }
  std::shared_ptr<const CaveSdf> LastSdf() const { return lastSdf_; }

  void Clear();
  // Keep raw meshes, locked vertices and brick boxes (for the debug view).
  // Takes effect from the next build.
  void SetKeepDebug(bool keep);
  // Offline region cook also bounds legacy chamber-only layouts.
  void RequireTerrainBudget() { boundAll_ = true; }
  bool KeepDebug() const { return keepDebug_; }

  const ChunkMap& Chunks() const { return chunks_; }
  const std::vector<PaintStamp>& PublishedPaint() const { return previousPaint_; }
  // Chunks rebuilt or removed by the last applied build (for re-upload).
  const std::vector<ChunkKey>& Changed() const { return changed_; }

private:
  struct ElementState {
    Aabb inflated;
    std::string json;
  };
  struct Job;
  void Prepare(Job& job);
  void Apply();

  std::unique_ptr<enki::TaskScheduler> scheduler_;
  std::unique_ptr<Job> job_;
  SdfCache cache_;
  ChunkMap chunks_;
  std::vector<ChunkKey> changed_;
  std::unordered_map<uint32_t, ElementState> elements_;
  // Base candidate shell only. An interactive sculpt update can keep
  // this bounded schedule without remeasuring every mountain column.
  std::vector<ChunkKey> sourceCandidates_;
  std::string paramsJson_;
  std::vector<PaintStamp> previousPaint_;
  std::string error_;
  RegenStats lastStats_;
  std::vector<Aabb> dirtyBounds_;
  bool fullBuild_ = true;
  std::shared_ptr<const CaveSdf> lastSdf_;
  bool keepDebug_ = false;
  bool boundAll_ = false;
};

}  // namespace cave::carver
