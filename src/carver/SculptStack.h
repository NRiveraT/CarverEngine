#pragma once

#include <carver/SculptField.h>
#include <carver/Shapes.h>
#include <algorithm>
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
  bool Has(uint32_t id) const { return Find(id)!=nullptr; }
  const std::vector<Aabb>& Boxes() const { return boxes_; }
  const Aabb& Bounds() const { return bounds_; }
  bool Overlaps(const Aabb& box) const;
  void Dirty(const SculptStack* previous, std::vector<Aabb>& dirty, float pad) const;
  float Step(glm::vec3 p, float step, float minStep) const;
  float Sample(uint32_t id, glm::vec3 p) const {
    if (entries_.empty() || glm::any(glm::lessThan(p,bounds_.min)) || glm::any(glm::greaterThan(p,bounds_.max))) return 0;
    const auto* e=Find(id);
    return e?e->field.Sample(e->frame.ToLocal(p)):0.f;
  }

private:
  friend struct SculptRead;
  struct Entry {
    uint32_t id;
    ShapeFrame frame;
    SculptField field;
  };
  // In order of their IDs. One field read asks for every object around it and few of them have a sculpt, so a no has
  // to be quick: a handful of numbers next to each other instead of a hash table.
  std::vector<uint32_t> ids_;
  std::vector<Entry> entries_;
  const Entry* Find(uint32_t id) const {
    const auto it=std::lower_bound(ids_.begin(),ids_.end(),id);
    return it!=ids_.end() && *it==id ? &entries_[size_t(it-ids_.begin())] : nullptr;
  }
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
  bool turns=false;    // the level has solids that are folded in later, or cuts for one object: ask the two below
  bool uncut=false;    // everything solid and no cut at all. Only for finding the air outside
  bool through=false;  // the owner of a cut surface is what was cut, unless the cut keeps its own look
  bool Late(size_t form) const { return turns && !uncut && IsLate(form); }
  // The cuts that are limited to this one solid. Where one of them made the surface, `id` becomes its id.
  float Trim(uint32_t& id,float rock,glm::vec3 p) const { return turns && !uncut ? Trimmed(id,rock,p) : rock; }
  bool IsLate(size_t form) const;
  float Trimmed(uint32_t& id,float rock,glm::vec3 p) const;
  float World(glm::vec3 p) const {
    if (draft && !draft->id) return draft->field.Sample(p);
    return stack?stack->Sample(0,p):0.f;
  }
  float operator()(uint32_t id,glm::vec3 p) const;
};

} // namespace cave::carver
