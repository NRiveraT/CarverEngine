#pragma once
// Clusters of triangles and their simplified copies, after Karis, Nanite: A Deep Dive (2021).
//
// About 128 neighbouring triangles make a cluster, about 16 neighbouring clusters a group. A
// group is simplified as one piece to half its triangles, with its outline locked, and cut
// into new clusters, which form other groups on the next level. A cluster is drawn when its
// own simplification is too small to see and that of the group above it is not. All
// clusters of a group carry the same numbers, so they decide alike, and a locked outline
// always meets the neighbour it was cut from. Nobody has to talk to a neighbour.
//
// Two ways to build it. BuildClusters makes the whole hierarchy of one mesh with
// clusterlod.h. ClusterForest makes one above many meshes that touch, such as the chunks of
// a rock: its groups lie on a lattice, so an edit only builds the groups above it again.
#include "MeshData.h"
#include <atomic>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>

namespace cave {
// What the GPU reads of a cluster, in mesh space. shaders/clusters.hlsli declares the same.
struct ClusterRow {
  static constexpr float never=1e30f; // an error nobody accepts
  glm::vec4 own{0};   // the sphere from which the own error is seen
  glm::vec4 above{0}; // that of the group which replaces this cluster
  glm::vec3 lo{0};
  uint32_t first=0;   // index range in the mesh
  glm::vec3 hi{0};
  uint32_t count=0;
  float error=0,aboveError=never; // metres
  uint32_t level=0,state=0;
  // The state changes from frame to frame, see ClusterForest::Mark.
  enum : uint32_t {Dead=1,DeadNear=2,AboveDead=4,AboveDeadNear=8,Displaced=16};
  bool operator==(const ClusterRow&) const = default;
};
static_assert(sizeof(ClusterRow)==80);

// The clusters of one uploaded mesh. Never changes once it is shared.
struct ClusterSet {
  // The rows that replace one draw range of the mesh.
  // "most" is how many of them can be drawn at once.
  struct Part {uint32_t first=0,count=0,row=0,rows=0,most=0;};
  uint64_t id=0; // no two sets share one
  std::vector<ClusterRow> rows; // by part
  std::vector<Part> parts;
  const Part* Find(uint32_t first,uint32_t count) const;
};
struct ClusterBuild {
  std::shared_ptr<ClusterSet> set;
  std::vector<uint32_t> indices; // belong behind the mesh's own, which keep their order
};

// The whole hierarchy of one mesh. Points that two ranges share keep their place, and so
// does the edge of an open mesh when others touch it there.
ClusterBuild BuildClusters(const MeshData& mesh,std::span<const uint32_t> counts,bool touched=false,const std::atomic<bool>* stop=nullptr);
// Full detail only, as input of a forest. Ranges follow each other from index 0.
ClusterBuild BuildLeaves(const MeshData& mesh,std::span<const uint32_t> counts);

// The simplified clusters over one cell of the lattice.
struct ClusterCell {
  using Ref=std::pair<uint64_t,uint32_t>; // a set and one of its rows
  struct Group {std::vector<Ref> inputs; glm::vec4 sphere{0}; float error=0;};
  uint64_t id=0,key=0; // the key names everything that went in
  int level=0;
  glm::ivec3 at{0};
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::shared_ptr<const ClusterSet> set; // a part for every look
  std::vector<uint32_t> looks;           // the look of each part
  std::vector<Group> groups;
  std::vector<uint32_t> members; // for every row the group it was cut from
  std::vector<Ref> stuck;        // inputs nothing could be saved on. A later level may do better
};

struct ClusterForest {
  struct Source {
    std::shared_ptr<const ClusterSet> set;
    const std::vector<Vertex>* vertices=nullptr;
    const std::vector<uint32_t>* leaves=nullptr; // ClusterBuild::indices
    uint32_t base=0;                             // where they start in the mesh
    std::vector<uint32_t> looks;                 // one for each part. Only equal looks merge
  };
  // Runs body(0..count-1), maybe on many threads.
  using Parallel=std::function<void(size_t count,const std::function<void(size_t)>& body)>;
  // Cells whose inputs are the same as in "before" are taken over. Null when stopped.
  static std::shared_ptr<const ClusterForest> Build(std::span<const Source> sources,const ClusterForest* before,
                                                    const Parallel& parallel,const std::atomic<bool>* stop=nullptr);

  std::vector<std::shared_ptr<const ClusterCell>> cells; // finest level first
  float pitch=0; // edge of the finest cells
  double milliseconds=0;
  unsigned built=0; // cells that had to be made

  // Every set it knows, sources first, and where its rows start in one long list.
  std::unordered_map<uint64_t,uint32_t> owners;
  static constexpr uint32_t none=UINT32_MAX;
  struct Row {
    glm::vec4 above{0};
    float error=ClusterRow::never;       // of the group that replaces it
    uint32_t maker=none,taker=none;      // the groups below and above
  };
  std::vector<Row> rows;
  struct Group {uint32_t input=0,inputs=0;};
  std::vector<Group> groups; // finest first
  std::vector<uint32_t> inputs;

  // A group may only stand in for clusters that are really there. "present" says for every
  // row whether this frame holds it (1) and whether it needs full detail (2), like rock that
  // is displaced around the eye. Writes the state bits of every row.
  void Mark(std::span<const uint8_t> present,std::vector<uint32_t>& state) const;
  size_t Bytes() const; // what the cells hold on the CPU
};
} // namespace cave
