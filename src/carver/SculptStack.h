#pragma once

#include <carver/SculptField.h>
#include <carver/Shapes.h>
#include <unordered_map>
#include <vector>

namespace cave::carver {

// ID zero is the world layer. A draft replaces exactly one compiled layer
// during input. Workers always get a separate, immutable layout snapshot.
struct SculptDraft {
  uint32_t id = 0;
  ShapeFrame frame;
  SculptField field;
};

class SculptStack {
public:
  void Add(uint32_t id, const ShapeFrame& frame, const SculptLayer& layer);
  void Finish(float voxelSize);
  const std::vector<Aabb>& FineBoxes() const { return fineBoxes_; }
  bool Empty() const { return boxes_.empty(); }
  const std::vector<Aabb>& Boxes() const { return boxes_; }
  const Aabb& Bounds() const { return bounds_; }
  bool Overlaps(const Aabb& box) const;
  void Dirty(const SculptStack* previous, std::vector<Aabb>& dirty, float pad) const;
  float Step(glm::vec3 p, float step, float minStep) const;
  float Sample(uint32_t id, glm::vec3 p) const {
    if (entries_.empty() || glm::any(glm::lessThan(p,bounds_.min)) || glm::any(glm::greaterThan(p,bounds_.max))) return 0;
    const auto it=entries_.find(id);
    return it==entries_.end()?0.f:it->second.field.Sample(it->second.frame.ToLocal(p));
  }

private:
  friend struct SculptRead;
  struct Entry {
    ShapeFrame frame;
    SculptField field;
  };
  std::unordered_map<uint32_t,Entry> entries_;
  Aabb bounds_;
  std::vector<Aabb> boxes_,fineBoxes_;
  struct Node {
    Aabb bounds;
    size_t first=0,end=0,child=0;
  };
  std::vector<Node> nodes_;
  void Split(size_t index, size_t first, size_t end);
  bool Overlaps(size_t index, const Aabb& box) const;
  float Step(size_t index, glm::vec3 p, float step, float minStep) const;
};

class CaveSdf;
struct SculptRead {
  const SculptStack* stack=nullptr;
  const SculptDraft* draft=nullptr;
  const CaveSdf* sdf=nullptr;
  float World(glm::vec3 p) const {
    if (draft && !draft->id) return draft->field.Sample(p);
    return stack?stack->Sample(0,p):0.f;
  }
  float operator()(uint32_t id,glm::vec3 p) const;
};

} // namespace cave::carver
