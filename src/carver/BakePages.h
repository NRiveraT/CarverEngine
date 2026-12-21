#pragma once
#include <carver/Aabb.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

namespace cave::carver {

// The overrides are also used to exercise disk admission and eviction in tests.
// A caller may lower these limits but cannot raise the laptop ceilings.
struct BakeLimits {
  uint64_t resident = 64ull<<20, disk = 512ull<<20;
  bool flatReference = false;
};

struct BakeCounts {
  uint64_t terrain=0, csg=0, models=0, actors=0, masked=0;
  uint64_t unique=0, placed=0, ranges=0, pages=0, references=0;
  uint64_t textures=0, materials=0, metadata=0, acceleration=0, resident=0, disk=0;
  // Reserve the larger of the serialized sky / surface stages, including
  // previous publication, new receivers, transport, filters and packed pages.
  static constexpr uint64_t overlap = 320ull<<20;
  uint64_t Peak() const { return resident+textures+overlap; }
};

// An immutable order array keeps source triangles stable across tree builds.
// Both levels have a hard, balanced depth bound from their admission limits.
class BakeTree {
  struct Node { Aabb box; uint32_t first=0, count=0, right=0; };
  std::vector<Node> nodes;
  std::vector<uint32_t> order;
public:
  static constexpr size_t LocalBytes(size_t n) { return n*(sizeof(uint32_t)+sizeof(Node)); }
  static constexpr size_t Bytes(size_t n) { return n*(sizeof(uint32_t)+2*sizeof(Node)); }
  template<class Bounds> void Build(uint32_t n, Bounds bounds, uint32_t leaf=6) {
    order.resize(n);
    for(uint32_t i=0;i<n;++i) order[i]=i;
    nodes.clear();
    if(!n) return;
    nodes.reserve(leaf==1 ? n*2 : n);
    auto split=[&](auto&& self,uint32_t first,uint32_t end)->uint32_t {
      const auto id=uint32_t(nodes.size());
      Aabb box;
      for(auto i=first;i<end;++i) box.Expand(bounds(order[i]));
      nodes.push_back({box,first,end-first,0});
      if(end-first>leaf) {
        const auto size=box.max-box.min;
        int axis=size.x>size.y?0:1;
        if(size.z>size[axis]) axis=2;
        const auto mid=first+(end-first)/2;
        auto center=[&](uint32_t i){auto b=bounds(i);return b.min[axis]+b.max[axis];};
        std::nth_element(order.begin()+first,order.begin()+mid,order.begin()+end,
            [&](auto a,auto b){return center(a)<center(b);});
        self(self,first,mid);
        const auto right=self(self,mid,end);
        nodes[id].count=0;
        nodes[id].right=right;
      }
      return id;
    };
    split(split,0,n);
  }
  template<class Test,class Visit> bool Walk(Test test,Visit visit,bool flat=false) const {
    if(flat) {
      for(uint32_t i=0;i<order.size();++i) if(visit(i)) return true;
      return false;
    }
    if(nodes.empty()) return false;
    uint32_t pending[32]{}, size=1;
    while(size) {
      const auto index=pending[--size];
      const auto& node=nodes[index];
      if(!test(node.box)) continue;
      if(node.count) {
        for(auto j=node.first;j<node.first+node.count;++j)
          if(visit(order[j])) return true;
      } else {
        pending[size++]=node.right;
        pending[size++]=index+1;
      }
    }
    return false;
  }
};

struct BakeFace {
  glm::vec3 a,b,c,outward;
  std::array<uint32_t,3> uv;
  uint32_t face;
  Aabb Box() const { Aabb bnd; bnd.Expand(a); bnd.Expand(b); bnd.Expand(c); return bnd; }
};
struct BakePage {
  std::vector<BakeFace> faces;
  BakeTree tree;
  void Build() { tree.Build(uint32_t(faces.size()),[&](auto i){return faces[i].Box();}); }
};

// Resident pages are immutable after Prepare. Disk-backed traversal uses a
// single worker, so an eviction cannot invalidate another thread's ray.
class BakePages {
public:
  static constexpr uint32_t capacity=512;
  static constexpr size_t Cost(size_t n) { return n*sizeof(BakeFace)+BakeTree::LocalBytes(n); }
  void Allocate(BakeCounts& plan,BakeLimits limits);
  void Append(BakePage&& page);
  bool Prepare(const std::atomic<bool>* cancel);
  const BakePage& Get(uint32_t index) const;
  bool Spilled() const { return file!=nullptr; }
private:
  struct Entry {
    long offset=0;
    uint32_t count=0;
    uint64_t checksum=0;
    mutable uint32_t previous=UINT32_MAX,next=UINT32_MAX;
    mutable std::unique_ptr<BakePage> page;
  };
  std::vector<Entry> entries;
  std::unique_ptr<FILE,decltype(&std::fclose)> file{nullptr,&std::fclose};
  size_t slots=0;
  mutable uint64_t clock=0, misses=0;
  mutable size_t loaded=0;
  mutable uint32_t oldest=UINT32_MAX,newest=UINT32_MAX;
  bool ready=false;
};
} // namespace cave::carver
