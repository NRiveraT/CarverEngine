#pragma once

#include <carver/PrimitiveResize.h>
#include <carver/SculptField.h>
#include <array>
#include <stdexcept>
#include <utility>

namespace cave::carver {
namespace compound_projection {

enum class Owner { Fixed, Edited, Shared };
struct Sample { float distance; Owner owner; };

struct Operand {
  CombineOp op;
  std::vector<CompiledPrimitive> field;
};

// Keep EvalPrimitives' actual metric (including stretch, bevel planes and
// coplanar top correction). A cut owns its exposed wall, not the enclosing
// solid. A later operation may completely cover an earlier blend.
struct Field {
  std::vector<Operand> parts;
  bool floor;
  size_t edited;
  size_t cost=0;

  Field(const Shape& s,size_t index):floor(s.mode==ShapeMode::Carve && s.floorCut),edited(index)
  {
    parts.reserve(s.primitives.size());
    for (const auto& p:s.primitives) {
      auto field=CompilePrimitives({p});
      field.front().op=CombineOp::Union; // evaluate this operand alone
      cost+=1+field.front().bevelPlanes.size();
      parts.push_back({p.op,std::move(field)});
    }
  }

  Sample At(glm::vec3 point) const
  {
    float d=1.e9f;
    Owner owner=Owner::Fixed;
    auto select=[&](float advantage,float blend,Owner next) {
      const float margin=blend+.0001f;
      if (advantage>margin) owner=next;
      else if (advantage>=-margin && owner!=next) owner=Owner::Shared;
    };
    FillFold support;
    for (size_t i=0;i<parts.size();++i) {
      const auto& part=parts[i];
      const auto& c=part.field.front();
      const float raw=EvalPrimitives(part.field,point);
      const float value=part.op==CombineOp::Subtract ? -raw : raw;
      const bool add=part.op==CombineOp::Union;
      select(add ? d-value : value-d,c.smooth,i==edited ? Owner::Edited : Owner::Fixed);
      if (add) d=-support.Add(-d,-value,c.smooth,c.top,point);
      else {
        support.top={};
        d=FillFold{}.Add(d,value,c.smooth,{},point);
      }
    }
    if (floor) {
      select(-point.y-d,0,Owner::Fixed);
      d=std::max(d,-point.y);
    }
    return {d,owner};
  }
};

} // namespace compound_projection

// Transfer a single component's detail in its own frame. The old lattice
// stays intact, including signed samples on either side of the surface.
// Reject the whole transfer if any node has no unambiguous correspondence.
inline bool ReprojectCompound(const Shape& before,Shape& after,size_t capacity=SculptLayer::limit)
{
  using compound_projection::Owner;
  const auto& layer=before.sculpt;
  if (layer.blocks.empty()) return true;
  const size_t count=before.primitives.size();
  if (count!=after.primitives.size() || count>Layout::maxPrimitives ||
      before.IsTerrain() || after.IsTerrain() || !before.pathPoints.empty() || !after.pathPoints.empty() ||
      before.mode!=after.mode || before.floorCut!=after.floorCut || before.LayerStrength()!=after.LayerStrength() ||
      !layer.lifts.empty() || !after.sculpt.lifts.empty() ||
      layer.spacing!=after.sculpt.spacing || layer.blocks!=after.sculpt.blocks || layer.grids!=after.sculpt.grids)
    return false;
  if (count<2) return true; // sole primitives already follow the gizmo
  size_t edited=count;
  for (size_t i=0;i<count;++i) {
    const auto& a=before.primitives[i];
    const auto& b=after.primitives[i];
    if (a.kind!=b.kind || a.op!=b.op || a.smooth!=b.smooth || a.rounding!=b.rounding ||
        a.bevels!=b.bevels || !a.relax.empty() || !b.relax.empty()) return false;
    if (a.pos==b.pos && a.rotationDeg==b.rotationDeg && a.size==b.size && a.stretch==b.stretch) continue;
    if (edited!=count) return false;
    // Changing a radial profile can change topology independently of its extents.
    if (a.size!=b.size && (a.kind==PrimitiveKind::Torus || a.kind==PrimitiveKind::Capsule ||
                           a.kind==PrimitiveKind::Cone)) return false;
    edited=i;
  }
  if (edited==count) return true;

  try {
    (void)SculptField(layer);
    Shape source,target;
    source.primitives=before.primitives;
    target.primitives=after.primitives;
    const float strength=before.LayerStrength();
    if (strength>0 && strength<1) {
      ResizeCompound(source,strength);
      ResizeCompound(target,strength);
    }
    source.mode=target.mode=before.mode;
    source.floorCut=target.floorCut=before.floorCut;
    const auto& a=source.primitives[edited];
    const auto& b=target.primitives[edited];
    const auto ratio=PrimitiveExtent(b)/PrimitiveExtent(a);
    const auto lo=std::min({ratio.x,ratio.y,ratio.z}),hi=std::max({ratio.x,ratio.y,ratio.z});
    if (!(lo>0) || !std::isfinite(hi)) return false;
    const auto from=PrimitiveFrame(a),to=PrimitiveFrame(b);
    glm::mat3 map(1.f);
    if (a.rotationDeg==b.rotationDeg) {
      for (int i=0;i<3;++i) map+=glm::outerProduct(from.rot[i],from.rot[i])*(ratio[i]-1.f);
    } else map=glm::mat3(to.rot[0]*ratio.x,to.rot[1]*ratio.y,to.rot[2]*ratio.z)*glm::transpose(from.rot);
    const auto offset=to.origin-map*from.origin;
    const compound_projection::Field oldField(source,edited),newField(target,edited);
    size_t remaining=4u*1024*1024; // bound primitive and bevel evaluations per settled edit
    SculptLayer result;
    result.enabled=after.sculpt.enabled;
    result.spacing=layer.spacing;
    std::vector<std::array<int,2>> indices(layer.grids.size()+1);
    bool changed=false;
    for (const auto& block:layer.blocks) {
      const auto grid=block.grid ? layer.grids[block.grid-1] : SculptGrid{};
      const auto pitch=std::ldexp(layer.spacing,block.level);
      const auto base=4.f*glm::vec3(block.x,block.y,block.z);
      SculptBlock split[2]={block,block};
      bool used[2]={};
      for (int i=0;i<64;++i) if (block.values[i]) {
        if (remaining<oldField.cost+newField.cost) return false;
        remaining-=oldField.cost+newField.cost;
        const auto node=base+glm::vec3(i&3,(i>>2)&3,i>>4);
        const auto point=grid.offset+grid.Basis()*(node*pitch);
        const auto old=oldField.At(point);
        if (old.owner==Owner::Shared) return false;
        const bool moves=old.owner==Owner::Edited;
        const auto next=newField.At(moves ? map*point+offset : point);
        if (old.owner!=next.owner || !std::isfinite(old.distance) || !std::isfinite(next.distance)) return false;
        const float d1=moves ? old.distance*lo : old.distance;
        const float d2=moves ? old.distance*hi : old.distance;
        if (next.distance<std::min(d1,d2)-.0001f || next.distance>std::max(d1,d2)+.0001f) return false;
        used[moves]=true;
        split[!moves].values[i]=0;
      }
      if (!used[1]) used[0]=true; // preserve empty authored blocks too
      changed|=used[1];
      for (int side=0;side<2;++side) if (used[side]) {
        if (result.blocks.size()>=std::min(capacity,SculptLayer::limit)) return false;
        auto& slot=indices[block.grid][side];
        if (!slot && (block.grid || side)) {
          auto g=grid;
          if (side) g={map*g.x,map*g.y,map*g.z,map*g.offset+offset};
          result.grids.push_back(g);
          slot=int(result.grids.size());
        }
        split[side].grid=slot;
        result.blocks.push_back(split[side]);
      }
    }
    if (!changed) return true;
    (void)SculptField(result); // validate transforms and indexing before publishing
    after.sculpt=std::move(result);
    return true;
  } catch (const std::logic_error&) {
    return false;
  }
}
} // namespace cave::carver
