#include "SculptStack.h"

#include <algorithm>
#include <stdexcept>

namespace cave::carver {
namespace {
Aabb WorldBox(const ShapeFrame& frame,const Aabb& box)
{
  const auto center=frame.ToWorld(.5f*(box.max+box.min));
  const auto half=.5f*(box.max-box.min);
  const auto ext=glm::abs(frame.rot[0])*half.x+glm::abs(frame.rot[1])*half.y+glm::abs(frame.rot[2])*half.z;
  return {center-ext,center+ext};
}
}

void SculptStack::Add(uint32_t id,const ShapeFrame& frame,const SculptLayer& layer)
{
  if (!layer.enabled || layer.blocks.empty()) return;
  if (layer.blocks.size()>SculptLayer::limit-boxes_.size() || Has(id))
    throw std::invalid_argument("Invalid or duplicate sculpt layer.");
  const auto at=std::lower_bound(ids_.begin(),ids_.end(),id)-ids_.begin();
  ids_.insert(ids_.begin()+at,id);
  entries_.insert(entries_.begin()+at,{id,frame,SculptField(layer)});
  const auto& field=entries_[size_t(at)].field;
  for (const auto& block:layer.blocks) {
    boxes_.push_back(WorldBox(frame,field.LocalBox(block)));
    bounds_.Expand(boxes_.back());
  }
}

// Keep the acceleration structure independent of mesh resolution. A large
// stroke in one valley must not force fine ray steps across the whole level.
void SculptStack::Finish(float voxelSize)
{
  if (boxes_.empty()) return;
  for (const auto& e:entries_) {
    for (const auto& b:e.field.Data().blocks) if (e.field.LocalPitch(b)<=.25001f*voxelSize)
      fineBoxes_.push_back(WorldBox(e.frame,e.field.LocalBox(b)));
  }
  nodes_.resize(1);
  Split(0,0,boxes_.size());
}

void SculptStack::Split(size_t index,size_t first,size_t end)
{
  Node node;
  for (size_t i=first;i<end;++i) node.bounds.Expand(boxes_[i]);
  node.first=first;
  node.end=end;
  if (end-first>8) {
    const auto d=node.bounds.max-node.bounds.min;
    const int axis=d.x>d.y?(d.x>d.z?0:2):(d.y>d.z?1:2);
    const auto mid=(first+end)/2;
    std::nth_element(boxes_.begin()+first,boxes_.begin()+mid,boxes_.begin()+end,
        [axis](const Aabb& a,const Aabb& b){return a.min[axis]+a.max[axis]<b.min[axis]+b.max[axis];});
    node.child=nodes_.size();
    nodes_.resize(node.child+2);
    Split(node.child,first,mid);
    Split(node.child+1,mid,end);
  }
  nodes_[index]=node;
}

bool SculptStack::Overlaps(const Aabb& box) const
{
  return !nodes_.empty() && Overlaps(0,box);
}

bool SculptStack::Overlaps(size_t index,const Aabb& box) const
{
  const auto& n=nodes_[index];
  if (!n.bounds.Overlaps(box)) return false;
  if (n.child) return Overlaps(n.child,box) || Overlaps(n.child+1,box);
  for (size_t i=n.first;i<n.end;++i) if (boxes_[i].Overlaps(box)) return true;
  return false;
}

float SculptStack::Step(glm::vec3 p,float step,float minStep) const
{
  return nodes_.empty()?step:Step(0,p,step,minStep);
}

float SculptStack::Step(size_t index,glm::vec3 p,float step,float minStep) const
{
  const auto& n=nodes_[index];
  if (step<=minStep || n.bounds.Distance(p)>=step) return step;
  if (n.child) return Step(n.child+1,p,Step(n.child,p,step,minStep),minStep);
  for (size_t i=n.first;i<n.end;++i) step=std::min(step,std::max(minStep,boxes_[i].Distance(p)));
  return step;
}

void SculptStack::Dirty(const SculptStack* previous,std::vector<Aabb>& dirty,float pad) const
{
  auto emit=[&](const Entry& entry,const SculptField* old) {
    std::vector<Aabb> local;
    entry.field.ChangesSince(old,local,0.f);
    for (const auto& box:local) dirty.push_back(WorldBox(entry.frame,box).Inflated(pad));
  };
  for (const auto& entry:entries_) {
    const SculptField* old=nullptr;
    if (const auto* prior=previous?previous->Find(entry.id):nullptr) {
      if (entry.frame.origin==prior->frame.origin && entry.frame.rot==prior->frame.rot) old=&prior->field;
      else emit(*prior,nullptr);
    }
    emit(entry,old);
  }
  if (previous) for (const auto& prior:previous->entries_)
    if (!Has(prior.id)) emit(prior,nullptr);
}
} // namespace cave::carver
