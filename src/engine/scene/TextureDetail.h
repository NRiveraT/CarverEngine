#pragma once
#include "Material.h"
#include <array>
#include <algorithm>
#include <bitset>
#include <future>
#include <cstring>

namespace cave {
// Resident small maps are shared by rendering and CPU GI. Detail is optional.
// BC3 mips stop at 4x4 so each upload is a whole number of compression blocks.
struct TextureDetail {
  static constexpr unsigned side=512, levels=8, slots=22;
  static constexpr unsigned fineSide=1024, fineSlots=6, linearSlots=4;
  static constexpr size_t bytes=(side*side-4)*4/3;
  static constexpr size_t fineBytes=fineSide*fineSide+bytes;
  // Data maps keep all four channels in BC3. Colour is BC1, half as large: BC3's RGB
  // block is already BC1 in four-colour order, the encoder stores selector zero when both
  // endpoints coincide, and mask coverage uses the preview.
  static constexpr size_t finePoolBytes=fineBytes*linearSlots+fineBytes/2*(fineSlots-linearSlots);
  static_assert(finePoolBytes+bytes<=slots*bytes);
  static void CopyRGB(void* target,const uint8_t* rgba,size_t size) {
    auto* color=static_cast<uint8_t*>(target);
    for(size_t i=0;i<size;i+=16) std::memcpy(color+i/2,rgba+i+8,8);
  }
  static constexpr size_t Bytes(unsigned width) {
    return width==side ? bytes : width==fineSide ? fineBytes : 0;
  }
  // Any power of two from 8 up, mips down to 4x4.
  static constexpr size_t ChainBytes(unsigned width) {return (size_t(width)*width*4-16)/3;}
  // A 1K top mip is four whole-block stripes. The final transfer is the
  // unchanged 512..4 chain. No single staging buffer grows with the tier.
  struct Band {
    unsigned offset,size,mip,y;
    bool final;
  };
  static constexpr Band UploadBand(unsigned width,unsigned part) {
    if (width==side && part==0) return {0,unsigned(bytes),0,0,true};
    if (width!=fineSide || part>4) return {};
    constexpr unsigned stripe=fineSide*fineSide/4;
    if (part==4) return {4*stripe,unsigned(bytes),1,0,true};
    return {part*stripe,stripe,0,part*(fineSide/4),false};
  }

  std::vector<uint8_t> blocks;
  unsigned width=0;
  static bool FineEligible(const MaterialLibrary&,const TexturePages&,int requested);
  static TextureDetail Read(const std::string& key,bool normal);
  static TextureDetail ReadSized(const std::string& key,bool normal,unsigned width);
  // At the picture's own size, rounded down to a power of two and at most limit.
  static TextureDetail ReadNative(const std::string& key,bool normal,unsigned limit);
};
// The original preview and detail ceilings apply independently.
static constexpr size_t previewMipBytes=TexturePages::side*TexturePages::side*4ull*4/3;
static constexpr size_t materialPayload=TextureDetail::bytes*TextureDetail::slots+
                                        previewMipBytes*TexturePages::limit;
static_assert(materialPayload < 16*1024*1024);
static_assert(TextureDetail::finePoolBytes+previewMipBytes*TextureDetail::fineSlots+
              TextureDetail::bytes <= materialPayload);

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
// The streamed maps of a backend without a texture table. A texture array has one format, so
// colour and data have an array each.
struct DetailPool {
  std::array<int,TextureDetail::slots> pages;
  std::array<bool,TextureDemand::count> failed{};
  std::bitset<TexturePages::limit> color; // which of the maps are colour
  int maps=0;
  int capacity=TextureDetail::slots;
  // A changed set of preview maps invalidates both the tier and any
  // partially transferred page. Only finished pages enter the slot table.
  unsigned targetSide=0;
  struct Pending {
    TextureDetail chain;
    int id=-1,slot=-1;
    unsigned part=0;
  } upload;
  DetailPool() {pages.fill(-1);}
  explicit DetailPool(const TexturePages& set) : DetailPool() {
    for (auto& name:set.names) color[size_t(maps++)]=IsColorPage(name);
    Limit(capacity);
  }
  // Slots are dealt out in the ratio of the maps, both kinds in turn. So a lower limit takes
  // from both, and neither has more slots than maps.
  int ColorSlots(int among) const {return maps ? (among*int(color.count())+maps-1)/maps : 0;}
  bool Color(int slot) const {return ColorSlots(slot+1)>ColorSlots(slot);}
  // The slot's place in the array of its kind.
  int Layer(int slot) const {return Color(slot) ? ColorSlots(slot) : slot-ColorSlots(slot);}
  size_t Bytes(int count) const {return TextureDetail::Bytes(targetSide)*size_t(2*count-ColorSlots(count))/2;}
  void Limit(int requested) {
    capacity=std::clamp(requested,1,std::clamp(maps,1,int(pages.size())));
    std::fill(pages.begin()+capacity,pages.end(),-1);
  }
  void FinishBand(bool final) {
    // The previous occupant disappears on the first stripe. Do not
    // expose any part of its replacement until the last mip arrives.
    pages[upload.slot]=final ? upload.id : -1;
    if (final) upload={};
    else ++upload.part;
  }
  int Slot(int id) const {
    auto it=std::find(pages.begin(),pages.end(),id);
    return it==pages.end() ? -1 : int(it-pages.begin());
  }
  // Return one replacement, with hysteresis for camera motion.
  std::pair<int,int> Next(const TextureDemand& demand) const {
    std::pair<int,int> result{-1,0};
    float best=0;
    for (int id=0;id<2*maps;++id) {
      if (failed[id] || demand.score[id]<=best || Slot(id)>=0) continue;
      int slot=-1;
      for (int i=0;i<capacity;++i) {
        if (Color(i)!=color[size_t(id/2)]) continue;
        if (pages[i]<0) {slot=i;break;}
        if (slot<0 || demand.score[pages[i]]<demand.score[pages[slot]]) slot=i;
      }
      if (slot<0 || (pages[slot]>=0 && demand.score[id]<=1.15f*demand.score[pages[slot]])) continue;
      result={id,slot};
      best=demand.score[id];
    }
    return result;
  }
};
} // namespace cave