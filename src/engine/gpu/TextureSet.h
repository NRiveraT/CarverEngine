#pragma once
#include <engine/scene/TextureDetail.h>
#include <SDL3/SDL_gpu.h>
#include <algorithm>
#include <array>
#include <bit>
#include <future>
#include <string>
#include <vector>

namespace cave {
// How the GPU stores the pages of one kind. An sRGB format decodes before it filters.
struct PageFormats {
  SDL_GPUTextureFormat preview;
  SDL_GPUTextureFormat separate; // detail in a texture of its own
  SDL_GPUTextureFormat shared;   // detail in an array with others of its kind
};
// Data, then colour. Index it with IsColorPage.
constexpr PageFormats pageFormats[]={
  {SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM,SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM},
  {SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB,SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB,SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB}};

// Detailed maps as separate textures of their own size, found by the shader
// through one large table. Replaces DetailPool where the backend has a table.
// Until a map arrives, its layer in the preview array is drawn.
struct TextureSet {
  static constexpr uint32_t slots=1024; // the table in vk/VulkanGpu.cpp
  static constexpr unsigned largest=2048, smallest=512, readers=3;
  struct Map {
    SDL_GPUTexture* texture=nullptr;
    size_t bytes=0;
    uint32_t slot=0;
    bool failed=false;
  };
  struct Read {
    std::string name;
    uint64_t content=0;
    bool normal=false;
    size_t bytes=0; // expected
    std::future<TextureDetail> result;
  };
  bool on=false;
  std::array<Map,TextureDemand::count> maps{}; // 2*layer, plus one for a normal map
  std::vector<Read> reads;
  size_t bytes=0;
  unsigned version=0; // changes with every texture shown or dropped
  uint32_t next=0;

  int Slot(int id) const {return maps[size_t(id)].texture ? int(maps[size_t(id)].slot) : -1;}
  unsigned Count() const {return unsigned(std::count_if(maps.begin(),maps.end(),[](auto& m){return m.texture!=nullptr;}));}
  // One size limit for a level, so moving the camera never resizes a map.
  static unsigned SideFor(size_t names,size_t limit) {
    unsigned side=largest;
    while (side>smallest && names*TextureDetail::ChainBytes(side)>limit) side/=2;
    return side;
  }
  // The table entry of a dropped map may still be read by a frame in flight.
  // One map arrives per frame, so going round the table waits long enough.
  uint32_t TakeSlot() {
    for (;;) {
      const auto slot=next;
      next=(next+1)%slots;
      if (std::none_of(maps.begin(),maps.end(),[&](auto& m){return m.texture && m.slot==slot;})) return slot;
    }
  }
  // The least wanted map that may give way to one with this score, or -1.
  int Victim(const TextureDemand& demand,float score) const {
    int worst=-1;
    for (int i=0;i<TextureDemand::count;++i)
      if (maps[size_t(i)].texture && (worst<0 || demand.score[size_t(i)]<demand.score[size_t(worst)])) worst=i;
    return worst>=0 && score>1.15f*demand.score[size_t(worst)] ? worst : -1;
  }
  static int Find(const TexturePages& pages,const std::string& name,uint64_t content) {
    for (size_t i=0;i<pages.names.size();++i) if (pages.names[i]==name && pages.Content(i)==content) return int(i);
    return -1;
  }
  // The most wanted map that is neither here nor on its way and has room.
  int Wanted(const TextureDemand& demand,const TexturePages& pages,size_t size,size_t limit) const {
    int best=-1;
    for (int i=0;i<TextureDemand::count && size_t(i/2)<pages.names.size();++i) {
      const auto& m=maps[size_t(i)];
      const float score=demand.score[size_t(i)];
      if (m.texture || m.failed || !(score>0) || (best>=0 && score<=demand.score[size_t(best)])) continue;
      if (std::any_of(reads.begin(),reads.end(),[&](auto& r){return r.normal==bool(i%2) && r.name==pages.names[size_t(i/2)];})) continue;
      best=i;
    }
    if (best<0) return -1;
    size_t coming=size;
    for (auto& r:reads) coming+=r.bytes;
    return bytes+coming<=limit || Victim(demand,demand.score[size_t(best)])>=0 ? best : -1;
  }
  // Keeps every map whose name and contents are also in the new set.
  template <class F> void Remap(const TexturePages* from,const TexturePages* to,F&& release) {
    std::array<Map,TextureDemand::count> kept{};
    for (int i=0;i<TextureDemand::count;++i) {
      auto& m=maps[size_t(i)];
      if (!m.texture) continue;
      const int at=from && to && size_t(i/2)<from->names.size() ? Find(*to,from->names[size_t(i/2)],from->Content(size_t(i/2))) : -1;
      if (at>=0) kept[size_t(2*at+i%2)]=m;
      else {bytes-=m.bytes; release(m.texture);}
    }
    maps=kept;
    ++version;
  }
};
} // namespace cave
