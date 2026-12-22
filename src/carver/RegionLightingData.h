#pragma once
#include <carver/WorldLighting.h>

namespace cave::carver {

// Stored under the region manifest checksum. The payload describes the
// complete cooked triangle set, never the changing resident subset.
std::vector<uint8_t> BuildRegionLighting(const Scene&,const ChunkMap&);

struct RegionLighting {
  struct Restored {
    std::shared_ptr<const SurfelSet> probes;
    std::shared_ptr<const SkyVolume> sky;
  };

  // No trace or cache writes on a miss. The hash-only snapshot lives for
  // one lookup and cannot be passed back to a baking worker.
  static Restored Restore(const Scene&,const std::vector<ActorDraw>&,
                          const std::vector<uint8_t>& metadata,const CaveSdf*,
                          SurfelLighting,const std::string& scenePath);
private:
  friend std::vector<uint8_t> BuildRegionLighting(const Scene&,const ChunkMap&);
  static std::vector<uint8_t> Build(const Scene&,const ChunkMap&);
};
} // namespace cave::carver
