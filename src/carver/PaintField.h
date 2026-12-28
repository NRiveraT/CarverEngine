#pragma once
#include <engine/scene/MeshData.h>
// CPU authoring prototype. One field per Carver owner, in its local metres.
// Stroke indices are binned into sparse metre cells. The mesh and bake can
// query the same ordered coverage even if the triangulation changes.
#include <engine/reflect/Reflect.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace cave::carver {
using cave::to_json;
using cave::from_json;
// Two local weights fit the unused half2 texture coordinates of a Carver
// vertex. The underlying rock, cliff and snow stack occupies the remainder.
struct TerrainPalette {
  bool operator==(const TerrainPalette&) const = default;
  std::array<std::string,2> names;
  bool overflow=false;
  bool Active() const {return !overflow && !names[0].empty();}
  int Index(const std::string& name) {
    for (int i=0;i<2;++i) {
      if (names[i]==name) return i;
      if (names[i].empty()) {names[i]=name; return i;}
    }
    overflow=true;
    return -1;
  }
};
struct PaintStamp {
  bool operator==(const PaintStamp&) const = default;
  glm::vec3 center{},normal{0,1,0};
  float radius=.25f,strength=1;
  std::string materialId;
  bool erase=false;
};
BOOST_DESCRIBE_STRUCT(PaintStamp,(),(center,normal,radius,strength,materialId,erase))

class PaintField {
  using Cell=std::array<int,3>;
  static Cell At(glm::vec3 p) {
    auto v=glm::floor(p);
    return {int(v.x),int(v.y),int(v.z)};
  }
  static bool Valid(glm::vec3 v) {
    return glm::all(glm::lessThan(glm::abs(v),glm::vec3(1e6f)));
  }
  std::map<Cell,std::vector<uint32_t>> bins_;
  std::vector<PaintStamp> stamps_;
  size_t links_=0;
public:
  static constexpr size_t maxStamps=16384,maxLinks=65536;
  const std::vector<PaintStamp>& Stamps() const { return stamps_; }

  bool Add(PaintStamp s) {
    if (!Valid(s.center) || !Valid(s.normal) || glm::dot(s.normal,s.normal)<1e-8f ||
        !(s.radius>=.005f && s.radius<=4.f && s.strength>0 && s.strength<=1) ||
        s.materialId.empty() || s.materialId.size()>192 || stamps_.size()>=maxStamps) return false;
    auto lo=At(s.center-s.radius),hi=At(s.center+s.radius);
    size_t cost=1;
    for (int i=0;i<3;++i) cost*=hi[i]-lo[i]+1;
    if (cost>maxLinks-links_) return false;
    s.normal=glm::normalize(s.normal);
    auto index=uint32_t(stamps_.size());
    stamps_.push_back(std::move(s));
    for (int x=lo[0];x<=hi[0];++x)
      for (int y=lo[1];y<=hi[1];++y)
        for (int z=lo[2];z<=hi[2];++z) bins_[{x,y,z}].push_back(index);
    links_+=cost;
    return true;
  }

  // Ordered source-over composition. Erasing a material reveals its
  // underlying layers. The caller can blend any material channels with
  // these weights. This reference sampler is not a per-pixel hot path.
  using Weights=std::map<std::string,float>;
  Weights Sample(glm::vec3 p,glm::vec3 n,const std::string& base) const {
    Weights weights{{base,1.f}};
    if (!Valid(p) || !Valid(n) || glm::dot(n,n)<1e-8f) return weights;
    auto bin=bins_.find(At(p));
    if (bin==bins_.end()) return weights;
    n=glm::normalize(n);
    Weights retained;
    float free=1;
    for (auto it=bin->second.rbegin();it!=bin->second.rend() && free>0;++it) {
      auto& s=stamps_[*it];
      auto delta=p-s.center;
      float depth=glm::dot(delta,s.normal);
      float d2=(glm::dot(delta,delta)+15*depth*depth)/(s.radius*s.radius);
      if (d2>=1) continue;
      float alpha=s.strength*(1-d2)*(1-d2)*glm::smoothstep(.15f,.65f,glm::dot(n,s.normal));
      if (alpha<=0) continue;
      auto& keep=retained.try_emplace(s.materialId,1.f).first->second;
      if (s.erase) keep*=1-alpha;
      else {
        float amount=free*alpha*keep;
        if (amount>0) weights[s.materialId]+=amount;
        free-=amount;
      }
    }
    weights[base]-=1-free;
    return weights;
  }
};
// A first material preview on existing index buffers. Hard assignment at
// triangle centres keeps raster and CPU shading on exactly the same faces.
struct PaintRun {
  uint32_t first,count;
  std::string slot;
};
inline std::vector<PaintRun> PaintRuns(const MeshData& mesh,const PaintField& field,
                                       const std::vector<PaintRun>& base={},bool* overflow=nullptr)
{
  std::vector<PaintRun> out;
  if (overflow) *overflow=false;
  if (field.Stamps().empty()) return base;
  size_t slot=0;
  for (uint32_t i=0;i+2<mesh.indices.size();i+=3) {
    auto& a=mesh.vertices[mesh.indices[i]];
    auto& b=mesh.vertices[mesh.indices[i+1]];
    auto& c=mesh.vertices[mesh.indices[i+2]];
    while (slot<base.size() && i>=base[slot].first+base[slot].count) ++slot;
    auto weights=field.Sample((a.position+b.position+c.position)/3.f,a.normal+b.normal+c.normal,
                              slot<base.size()?base[slot].slot:"");
    auto best=std::max_element(weights.begin(),weights.end(),[](auto& l,auto& r){return l.second<r.second;});
    if (out.empty() || out.back().slot!=best->first) {
      if (out.size()==128) {
        if (overflow) *overflow=true;
        return base;
      }
      out.push_back({i,0,best->first});
    }
    out.back().count+=3;
  }
  if (out.size()==1 && out.front().slot.empty()) out.clear();
  return out;
}
} // namespace cave::carver
