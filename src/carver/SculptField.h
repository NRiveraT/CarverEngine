#pragma once

#include <carver/Aabb.h>
#include <carver/Layout.h>
#include <array>
#include <span>
#include <unordered_map>
#include <vector>

namespace cave::carver {

// Runtime index for a single sculpt layer. A stroke edits its own draft.
// Published fields are immutable and can be sampled on mesher threads.
class SculptField {
public:
  SculptField()=default;
  explicit SculptField(const SculptLayer& layer);
  const SculptLayer& Data() const { return layer_; }
  bool Empty() const { return !layer_.enabled || layer_.blocks.empty(); }
  float Pitch(int level=0) const;
  int Level(float radius) const;
  float Sample(glm::vec3 p) const;
  // Field units depend on the operand. A terrain height uses the vertical
  // stretch, while a metric distance uses the stretch along its normal.
  template<class Gain>
  float Sample(glm::vec3 p,Gain gain) const {
    if (Empty() || !glm::all(glm::greaterThanEqual(p,bounds_.min)) ||
        !glm::all(glm::lessThanEqual(p,bounds_.max))) return 0;
    float sum=0, delta=0;
    int grid=0;
    auto flush=[&] {
      if (delta!=0.f) sum+=grid?delta*gain(layer_.grids[grid-1].Basis(),delta):delta;
      delta=0;
    };
    for (const auto& band:bands_) {
      if (glm::any(glm::lessThan(p,band.box.min)) || glm::any(glm::greaterThan(p,band.box.max))) continue;
      if (grid!=band.grid) {flush();grid=band.grid;}
      delta+=Tap(p,band);
    }
    flush();
    return sum;
  }
  Aabb LocalBox(const SculptBlock& block) const;
  float LocalPitch(const SculptBlock& block) const;
  Aabb Bounds() const { return bounds_; }
  static Aabb Box(const SculptBlock& block,float baseSpacing);
  void ChangesSince(const SculptField* previous,std::vector<Aabb>& dirty,float pad) const;

  struct Change { glm::ivec3 point; float delta; };
  enum class Result { NoChange, Changed, Full };
  // maxBlocks is the total allowance for this target after accounting
  // for the other layers. Rejected dabs leave all prior samples intact.
  Result Apply(int level,std::span<const Change> changes,size_t maxBlocks);

private:
  static constexpr int lastLevel=13;
  using Key=std::array<int,5>;
  struct Hash { size_t operator()(const Key& key) const noexcept; };
  struct Band { int code,grid,level; float pitch; Aabb box,source; };
  float Tap(glm::vec3 p,const Band& band) const;
  using Index=std::unordered_map<Key,size_t,Hash>;
  static Key KeyOf(const SculptBlock& b) { return {b.x,b.y,b.z,b.level,b.grid}; }
  static bool Valid(const SculptBlock& block,float baseSpacing);
  const SculptBlock* Find(const Key& key) const;
  void AddIndex(size_t slot);
  void Reindex();

  SculptLayer layer_;
  Index index_,liftIndex_;
  std::vector<bool> lifted_;
  float Lift(glm::vec2 q,const Band& band) const;
  std::vector<Band> bands_;
  std::vector<glm::mat3> inverse_;
  std::vector<float> maxFrequency_;
  Aabb bounds_;
};

} // namespace cave::carver
