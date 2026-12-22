#pragma once
#include <carver/CaveMesh.h>

namespace cave { struct Scene; }
namespace cave::carver {

// Offline Carver output only. One independently readable region per source
// chunk. An empty collision stream means the render topology is also solid.
class RegionCook {
public:
  struct Entry {
    ChunkKey key;
    uint32_t vertices, indices, collision;
    // This word used to store just the slot count (at most 128).
    uint8_t slots, coat0, coat1, overflow;
    uint32_t bytes;
    uint64_t offset, hash, collisionHash;
    bool operator==(const Entry&) const = default;
    size_t Charge() const {
      // Include the resident palette and allow for string allocation rounding.
      return size_t(vertices)*sizeof(Vertex)+4ull*(indices+collision)+slots*(sizeof(PaintRun)+192ull)
        +sizeof(TerrainPalette)+(coat0?coat0+16u:0u)+(coat1?coat1+16u:0u);
    }
  };
  static uint64_t Revision(const Layout&, const std::vector<PaintStamp>&);
  static bool Cook(const std::string& package, const Layout&, const std::vector<PaintStamp>&, std::string& message,
                   const Scene* scene=nullptr, const ChunkMap* published=nullptr);

  // A manifest requires a matching source revision. Read leaves the last
  // good output intact if a payload is missing, damaged or replaced.
  bool Open(const std::string& package, uint64_t revision, std::string& error);
  bool Read(size_t index, ChunkMesh&, std::string& error) const;
  bool ReadBase(size_t index, ChunkMesh&, std::string& error) const;
  const std::vector<Entry>& Base() const { return base_; }
  const std::vector<Entry>& Entries() const { return entries_; }
  const std::vector<uint8_t>& Lighting() const { return lighting_; }
  float Spacing() const { return spacing_; }

private:
  std::string path_;
  uint64_t manifest_ = 0;
  float spacing_ = 0;
  bool ReadFrom(const std::vector<Entry>&,size_t index,ChunkMesh&,std::string&) const;
  std::vector<Entry> entries_,base_;
  std::vector<uint8_t> lighting_;
};

} // namespace cave::carver
