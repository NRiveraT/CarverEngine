#pragma once
#include "Material.h"
#include <array>
#include <algorithm>
#include <future>

namespace cave {
// Resident small maps are shared by rendering and CPU GI. Detail is optional.
// BC3 mips stop at 4x4 so each upload is a whole number of compression blocks.
struct TextureDetail {
  static constexpr unsigned side=512, levels=8, slots=22;
  static constexpr size_t bytes=349520;
  std::vector<uint8_t> blocks;
  static TextureDetail Read(const std::string& key,bool normal);
};
static_assert(TextureDetail::bytes*TextureDetail::slots+
              TexturePages::limit*TexturePages::side*TexturePages::side*4ull*4/3 < 16*1024*1024);

struct TextureDemand {
  static constexpr int count=TexturePages::limit*2;
  std::array<float,count> score{};
  void Add(int layer,bool normal,float priority) {
    if (layer>=0 && layer<int(TexturePages::limit)) {
      auto& s=score[2*layer+int(normal)];
      s=std::max(s,priority);
    }
  }
};
struct DetailPool {
  std::array<int,TextureDetail::slots> pages;
  std::array<bool,TextureDemand::count> failed{};
  int capacity=TextureDetail::slots;
  DetailPool() {pages.fill(-1);}
  void Limit(int requested) {
    capacity=std::clamp(requested,1,int(pages.size()));
    std::fill(pages.begin()+capacity,pages.end(),-1);
  }
  int Slot(int id) const {
    auto it=std::find(pages.begin(),pages.end(),id);
    return it==pages.end() ? -1 : int(it-pages.begin());
  }
  // Return one replacement, with hysteresis for camera motion.
  std::pair<int,int> Next(const TextureDemand& demand) const {
    int incoming=-1,victim=0;
    float best=0;
    for (int i=0;i<TextureDemand::count;i++)
      if (!failed[i] && demand.score[i]>best && Slot(i)<0) {incoming=i;best=demand.score[i];}
    for (int i=0;i<capacity;i++) {
      if (pages[i]<0) return {incoming,i};
      if (demand.score[pages[i]]<demand.score[pages[victim]]) victim=i;
    }
    return {best>1.15f*demand.score[pages[victim]] ? incoming : -1,victim};
  }
};
} // namespace cave