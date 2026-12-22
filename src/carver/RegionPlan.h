#pragma once
#include <carver/RegionCook.h>
#include <algorithm>
#include <cstdint>
#include <vector>

namespace cave::carver {

// A permanent coarse shell plus a bounded set of detailed resident regions.
// Selection is deterministic, independent of the completion order of I/O.
struct RegionPlan {
  static constexpr size_t maxDetail=192;
  static constexpr size_t maxBatch=4;
  static constexpr size_t batchBytes=4*1024*1024;
  struct Slot {
    float distance=0;
    bool resident=false, failed=false, wanted=false;
  };
  struct Request { size_t index; float priority; };
  std::vector<Slot> slots;
  std::vector<Request> order;
  size_t baseline=0, desired=0;
  float radius=0;

  void Init(const RegionCook& file) {
    baseline=desired=0;
    order.clear();
    slots.assign(file.Entries().size(),Slot{});
    order.reserve(slots.size());
    for (auto& entry:file.Base()) baseline+=entry.Charge();
    radius=std::clamp(2.f*kChunkCells*file.Spacing(),16.f,96.f);
  }

  void Select(const RegionCook& file,glm::vec3 eye,glm::vec3 feet) {
    order.clear();
    const float margin=radius*.30f;
    for (size_t i=0;i<slots.size();++i) {
      auto& s=slots[i];
      const auto& e=file.Entries()[i];
      s.wanted=false;
      if (s.failed || file.Base()[i].offset==e.offset) continue;
      const auto box=ChunkBounds(e.key,file.Spacing()).Inflated(2*file.Spacing()+.125f);
      const float foot=box.Distance(feet);
      s.distance=std::min(foot,box.Distance(eye));
      if (s.distance>radius+(s.resident?margin:0.f)) continue;
      const float priority=foot<=3.f ? foot-1000.f : s.distance-(s.resident?margin:0.f);
      order.push_back({i,priority});
    }
    std::sort(order.begin(),order.end(),[](const auto& a,const auto& b){
      return a.priority==b.priority?a.index<b.index:a.priority<b.priority;
    });
    desired=baseline;
    size_t count=0;
    for (auto r:order) {
      if (count==maxDetail) break;
      const auto bytes=file.Entries()[r.index].Charge();
      if (bytes>batchBytes || bytes>kTerrainBytes-desired) continue;
      slots[r.index].wanted=true;
      desired+=bytes;
      ++count;
    }
  }

  // Resident charge includes both representations. Never assume an
  // eviction is free until it has actually been processed.
  std::vector<size_t> Next(const RegionCook& file,size_t resident,bool spawnOnly=false) const {
    std::vector<size_t> requests;
    size_t bytes=0;
    for (const auto& r:order) {
      if (spawnOnly && r.priority>=-900.f) break;
      const auto& s=slots[r.index];
      if (!s.wanted || s.resident || s.failed) continue;
      const size_t cost=file.Entries()[r.index].Charge();
      if (cost>batchBytes-bytes || resident>kTerrainBytes || bytes+cost>kTerrainBytes-resident) break;
      bytes+=cost;
      requests.push_back(r.index);
      if (requests.size()==maxBatch) break;
    }
    return requests;
  }
};
} // namespace cave::carver
