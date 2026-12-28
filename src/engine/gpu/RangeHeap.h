#pragma once
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>

namespace cave {
// First-fit suballocation of one buffer, in elements. Freed neighbours merge,
// so a level edit that replaces its meshes finds the same space again.
class RangeHeap {
public:
  explicit RangeHeap(uint32_t size=0) {if(size) free_[0]=size;}
  std::optional<uint32_t> Take(uint32_t count) {
    if(!count) return {};
    for(auto it=free_.begin();it!=free_.end();++it) {
      const auto [first,size]=*it;
      if(size<count) continue;
      free_.erase(it);
      if(size>count) free_[first+count]=size-count;
      return first;
    }
    return {};
  }
  void Give(uint32_t first,uint32_t count) {
    if(!count) return;
    auto next=free_.lower_bound(first);
    if(next!=free_.end() && first+count==next->first) {
      count+=next->second;
      next=free_.erase(next);
    }
    if(next!=free_.begin()) {
      const auto previous=std::prev(next);
      if(previous->first+previous->second==first) {previous->second+=count; return;}
    }
    free_[first]=count;
  }
  size_t Holes() const {return free_.size();}
  uint32_t Free() const {
    uint32_t total=0;
    for(auto [first,size]:free_) total+=size;
    return total;
  }
private:
  std::map<uint32_t,uint32_t> free_; // first -> size
};
} // namespace cave
