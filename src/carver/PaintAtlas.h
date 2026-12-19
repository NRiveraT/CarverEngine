#pragma once
#include "PaintField.h"

namespace cave::carver {
// A page covers one square metre in an owner-local surface chart. The caller
// projects chart samples back to a particular sheet of cave geometry. Gutters
// evaluate adjacent texels using the same integer lattice on both sides.
class PaintAtlas {
public:
  static constexpr int side=16, pitch=side+2;
  static constexpr size_t maxPages=256, maxPlanes=2048;
  struct Key {
    uint32_t owner,sheet;
    int x,y;
    auto operator<=>(const Key&) const = default;
  };
  struct Point { glm::vec3 position,normal; };
  struct Plane {
    std::string id;
    std::array<uint8_t,pitch*pitch> bytes{};
  };
  struct Page {
    std::vector<Plane> layers;
    uint64_t touched=0;
    PaintField::Weights Sample(float u,float v) const {
      PaintField::Weights out;
      float x=std::clamp(u,0.f,1.f)*side+.5f,y=std::clamp(v,0.f,1.f)*side+.5f;
      int i=int(y)*pitch+int(x);
      for (auto& plane:layers) {
        auto& a=plane.bytes;
        auto row=[&](int k){return glm::mix(float(a[k]),float(a[k+1]),x-int(x));};
        float w=glm::mix(row(i),row(i+pitch),y-int(y))/255.f;
        if(w>0) out[plane.id]=w;
      }
      return out;
    }
  };
  const Page* Find(Key key) {
    auto i=pages_.find(key);
    if (i==pages_.end()) return nullptr;
    i->second.touched=++clock_;
    return &i->second;
  }
  size_t Size() const {return pages_.size();}
  size_t PlaneCount() const {return planes_;}
  void Invalidate(Key key) {
    auto i=pages_.find(key);
    if(i==pages_.end()) return;
    planes_-=i->second.layers.size();
    pages_.erase(i);
  }
  template<class Project>
  bool Raster(Key key,const PaintField& field,const std::string& base,Project project) {
    Page page;
    std::map<std::string,size_t> palette;
    for(int j=0;j<pitch;j++) for(int i=0;i<pitch;i++) {
      auto p=project(float(key.x)+(i-.5f)/side,float(key.y)+(j-.5f)/side);
      auto weights=field.Sample(p.position,p.normal,base);
      float cumulative=0;
      int used=0;
      for(auto& [id,w]:weights) {
        if (!(w>0)) continue;
        cumulative+=w;
        int end=std::clamp(int(cumulative*255+.5f),used,255);
        if(end==used) continue;
        auto [it,added]=palette.try_emplace(id,page.layers.size());
        if(added) {
          if(page.layers.size()==maxPlanes) return false;
          page.layers.push_back(Plane{id});
        }
        page.layers[it->second].bytes[j*pitch+i]=uint8_t(end-used);
        used=end;
      }
    }
    Invalidate(key);
    while (pages_.size()>=maxPages || planes_+page.layers.size()>maxPlanes) {
      auto victim=std::min_element(pages_.begin(),pages_.end(),
        [](auto& a,auto& b){return a.second.touched<b.second.touched;});
      Invalidate(victim->first);
    }
    page.touched=++clock_;
    planes_+=page.layers.size();
    pages_.emplace(key,std::move(page));
    return true;
  }
private:
  uint64_t clock_=0;
  size_t planes_=0;
  std::map<Key,Page> pages_;
};
} // namespace cave::carver
