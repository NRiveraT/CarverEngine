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
//   Dual Contouring  the point where the planes of the crossings meet, see DualContour.h.
//                    It lies on the edges of the rock, and the light is split along them
// Rock whose Edges were set gets the second (CaveSdf::EdgeAt), cell by cell in one mesh.
// Terrain detail and sculpt edits subdivide cells in place. Coarse/fine faces share
// one constrained sample field and are connected by the same dual edge pass.
// Then meshoptimizer: simplify (borders locked, absolute error), vertex cache
// and vertex fetch optimisation. Chunks are processed in parallel (enkiTS).

#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <engine/scene/MeshData.h>
#include <carver/PaintField.h>

#include <glm/glm.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace enki {
class TaskScheduler;
}

namespace cave { struct RockLeaves; }

namespace cave::carver {

// What a level may always hold, and what a cooked region of a game may.
constexpr size_t kTerrainChunks = 4096;
constexpr size_t kTerrainBytes = 96u * 1024u * 1024u;
// What a level may hold on this computer: a thirty-second of its memory, up to 1 GiB, and as many chunks as fit in there.
struct RockLimits {
  size_t bytes, chunks;
  static RockLimits Of(size_t memoryBytes);
  static const RockLimits& Here();
};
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
  std::shared_ptr<RockLeaves> leaves; // its triangles in clusters, made with the chunk on its worker thread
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

// Threads that may help with one chunk, and a flag that gives it up. What comes back after that is not usable.
struct ChunkHelp {
  enki::TaskScheduler* scheduler = nullptr;
  const std::atomic<bool>* stop = nullptr;
  bool Stopped() const { return stop && stop->load(std::memory_order_relaxed); }
};

// Meshes one chunk (exposed for tests).
ChunkMesh BuildChunk(const CaveSdf& sdf, const CarverParams& params, const ChunkKey& key, RegenStats* stats = nullptr,
                     bool keepDebug = false, bool cullBricks = true, bool allowRefinement = true, const PaintField* paint=nullptr,
                     bool buildCollision=true, const ChunkHelp& help={});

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
  // What a layout would cost, usually this one at another voxel size: all chunks are listed, a part of them, spread over
  // the level, is built and thrown away. Takes the place of a build, so Begin has to wait for it.
  struct Forecast {
    float voxelSize=0;
    size_t chunks=0, bytes=0; // with a surface in them, and their meshes
    uint64_t triangles=0;
    double seconds=0;
    std::string error;        // why it cannot be built here, in plain words
  };
  bool BeginForecast(const Layout& layout,const std::vector<PaintStamp>& paint={});
  bool PollForecast(Forecast& output);
  Forecast Built() const;     // the same numbers of the present rock, with the time of its last complete build
  bool PollPreview(Preview& output);
  bool Previewing() const; // or measuring: nothing of it is published
  bool Busy() const { return job_ != nullptr; }
  // Runs on the worker threads for every finished chunk: work that must not hold up a frame.
  std::function<void(ChunkMesh&)> onChunk;
  std::shared_ptr<RockLeaves> TakeLeaves(const ChunkKey& key) {
    const auto it = chunks_.find(key);
    return it == chunks_.end() ? nullptr : std::exchange(it->second.leaves, nullptr);
  }
  bool Poll();
  const RegenStats& LastStats() const { return lastStats_; }
  const std::string& Error() const { return error_; }
  bool OverLimits() const { return overLimits_; } // the reason of Error: it is too much for RockLimits
  // The SDF of the last applied build (for editor queries; read-only).
  const std::vector<Aabb>& DirtyBounds() const { return dirtyBounds_; }
  bool FullBuild() const { return fullBuild_; }
  std::shared_ptr<const CaveSdf> LastSdf() const { return lastSdf_; }

  void Clear();
  // Keep raw meshes, locked vertices and brick boxes (for the debug view).
  // Takes effect from the next build.
  void SetKeepDebug(bool keep);
  // Standalone Play and region cooking also bound legacy chamber-only layouts.
  void RequireTerrainBudget() { boundAll_ = true; }
  bool KeepDebug() const { return keepDebug_; }

  const ChunkMap& Chunks() const { return chunks_; }
  // Transfer a completed build without retaining the editor's worker pool or copying the meshes.
  ChunkMap TakeChunks() && { return std::move(chunks_); }
  const std::vector<PaintStamp>& PublishedPaint() const { return previousPaint_; }
  // Chunks rebuilt or removed by the last applied build (for re-upload).
  const std::vector<ChunkKey>& Changed() const { return changed_; }

private:
  struct ElementState {
    Aabb inflated;
    std::string json;
  };
  struct Job;
  enum class Purpose { Build, Preview, Forecast };
  bool Start(const Layout& layout,Purpose purpose,const std::vector<PaintStamp>& paint);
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
  double fullSeconds_ = 0;
  std::vector<Aabb> dirtyBounds_;
  bool fullBuild_ = true;
  std::shared_ptr<const CaveSdf> lastSdf_;
  bool keepDebug_ = false;
  bool boundAll_ = false, overLimits_ = false;
};

}  // namespace cave::carver
