#pragma once

#include <carver/Aabb.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace cave::carver {

class CaveSdf;

// Roundings narrower than this count as sharp. The mesher sets it while it looks for the sides of an edge whose rounding
// is thinner than its cells: a read on the rounding itself would belong to neither side.
struct Rounding {
  static inline thread_local float narrow = 0;
  static float Of(float radius) { return radius < narrow ? 0 : radius; }
};

// How deep a point lies behind two surfaces that meet in a rounded edge: the quadratic smooth minimum of
// https://iquilezles.org/articles/smin/, which the rim has always used. "soft" is 1 minus the cosine of the angle by which the
// surface turns. With it the rounding begins as far from the edge as an arc of radius r would, at every angle, and an outline
// drawn with many small turns is not worn away.
inline float Rounded(float a, float b, float r, float soft = 1)
{
  const float k=Rounding::Of(r)*soft, h=std::max(k-std::abs(a-b),0.f);
  return std::min(a,b)-(h>0 ? .25f*h*h/k : 0.f);
}

// The elements of a level that can matter inside one box. While a chunk is built, a field read visits these and not the
// whole level. A read outside the box still visits everything, so the answer never depends on this list.
struct Near {
  // How far beyond its own samples a chunk may read, in voxels: the box of its list, and what an edit nearby rebuilds.
  static constexpr float reach = 2;
  // Reads of this thread beyond the box. More than none means that something does not keep to `reach`.
  static thread_local uint64_t outside;
  // For a read that goes elsewhere on purpose. The rebuild must know by itself which edits such a read can see.
  struct Elsewhere {
    const uint64_t before = outside;
    ~Elsewhere() { outside = before; }
  };
  Aabb box;
  // Everything that is not listed is at least this far away, for lands, for rooms and for free shapes.
  float land = 0, room = 0, shape = 0;
  std::vector<uint32_t> lands, chambers, passages, shapes, late;
  // The same once more for small blocks of the box, made when a read first comes to one. Beside a surface that is all a
  // read needs. Where a value gets beyond the distances above, something unlisted could have changed it: the read is "in
  // doubt" and is made again with the list of the whole box. So blocks change the time, never the answer.
  struct Blocks {
    const CaveSdf* sdf;
    float side, reach;
    glm::ivec3 count;
    mutable std::vector<std::atomic<const Near*>> list; // several threads work on one chunk
    Blocks(const CaveSdf* sdf, float side, float reach, glm::ivec3 count)
        : sdf(sdf), side(side), reach(reach), count(count), list(size_t(count.x) * count.y * count.z) {}
    ~Blocks() { for (auto& block : list) delete block.load(std::memory_order_relaxed); }
  };
  std::unique_ptr<const Blocks> blocks;
  static const Near* At(const glm::vec3& p) {
    const Near* near = current;
    if (!near) return nullptr;
    if (!near->box.Contains(p)) { ++outside; return nullptr; }
    return near->blocks && !whole ? near->Block(p) : near;
  }
  static thread_local const Near* current;
  static thread_local bool whole, doubt;
  template <class Read> static auto Sure(const Read& read) {
    if (whole || !current || !current->blocks) return read();
    doubt = false;
    const auto first = read();
    if (!doubt) return first;
    struct Whole { Whole() { whole = true; } ~Whole() { whole = doubt = false; } } all;
    return read();
  }
  // A value got beyond this distance. Is something missing here that the list of the whole box has?
  void Check(bool beyond, float Near::*away) const { if (beyond && this->*away < current->*away) doubt = true; }

private:
  const Near* Block(const glm::vec3& p) const;
};

// Walks through a whole vector, or only through the picked entries.
template <class T> class Picked {
public:
  Picked(const std::vector<T>& all, const std::vector<uint32_t>* some)
      : all_(all.data()), some_(some ? some->data() : nullptr), count_(some ? some->size() : all.size()) {}
  struct Step {
    const T* all;
    const uint32_t* some;
    size_t i;
    const T& operator*() const { return all[some ? some[i] : i]; }
    Step& operator++() { ++i; return *this; }
    bool operator!=(const Step& o) const { return i != o.i; }
  };
  Step begin() const { return {all_, some_, 0}; }
  Step end() const { return {all_, some_, count_}; }
private:
  const T* all_;
  const uint32_t* some_;
  size_t count_;
};

} // namespace cave::carver
