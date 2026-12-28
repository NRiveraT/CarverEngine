#pragma once
// Keeps the hierarchy of clusters above the rock up to date. Chunks bring their own clusters
// from the worker threads of the mesher. What stands in for many chunks in the distance is
// made in the background after an edit. Until it is there, those chunks draw all their
// triangles.
#include <carver/CaveMesh.h>
#include <engine/gpu/Gpu.h>
#include <engine/gpu/Renderer.h>
#include <engine/scene/ClusterTree.h>
#include <deque>
#include <future>
#include <map>

namespace cave {
class App;
// The clusters of one chunk, in the ranges it is drawn in, and what each range is made of.
struct RockLeaves {
  ClusterBuild build;
  std::vector<std::string> slots; // empty: the rock of the level
  RockLeaves(const carver::ChunkMesh& chunk,const carver::PaintField& paint); // on any thread
};
class RockClusters {
public:
  ~RockClusters() {Stop();}
  // After a build: forget all that changed, then take what is new.
  void Forget(const carver::ChunkKey& key);
  void Take(const carver::ChunkKey& key,RockLeaves leaves);
  void Stop(); // the job reads the chunks of the mesher, so it has to end before they change
  void Update(App& app,const carver::CaveMesher& mesher,bool dragging);
  void Draw(App& app,const std::shared_ptr<const carver::CaveSdf>& sdf,bool sealedView,std::vector<DrawItem>& items) const;
  bool Running() const {return job_.valid();}
  bool Working() const {return wanted_ && (stale_ || Running() || next_);}
  void Clear(Gpu& gpu);

private:
  // All that a draw of rock depends on. Only triangles that look alike merge.
  struct Look {
    std::string slot;
    carver::TerrainPalette palette;
    bool sealed=false;
    bool operator==(const Look&) const = default;
  };
  uint32_t Name(const Look& look);
  std::deque<Look> looks_;
  std::unordered_map<carver::ChunkKey,RockLeaves,carver::ChunkKeyHash> chunks_;
  std::vector<ClusterForest::Source> sources_; // of the running job
  std::future<std::shared_ptr<const ClusterForest>> job_;
  std::atomic<bool> stop_{false};
  std::shared_ptr<const ClusterForest> forest_,next_; // on the GPU, and on its way there
  std::map<uint64_t,GpuMesh> cells_; // by the number of the set
  bool stale_=false,wanted_=false;
};
} // namespace cave
