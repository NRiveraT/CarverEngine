#pragma once

#include "LevelCommands.h"
#include <map>
#include <set>

namespace cave {

// Level-local prototypes. Members retain their real runtime IDs, so detaching
// or losing a source never removes content or changes gameplay references.
struct LinkedMembers {
  using K=LevelKind;

  static bool Place(LevelCommands edit,LevelSelection& selection,glm::vec3 offset) {
    if (selection.keys.empty() ||
        !glm::all(glm::lessThan(glm::abs(offset),glm::vec3(100000.f)))) return false;
    auto members=LevelHierarchy{edit.scene}.Descendants(selection);
    if (members.keys.size()>512 || edit.scene.organization.size()+members.keys.size()>4096) return false;
    LevelCommands::Mapping mapping;
    if (!edit.Duplicate(selection,&mapping)) return false;
    LevelHierarchy tree{edit.scene};
    for (const auto& [source,copy]:mapping) tree.Edit(copy).prototype=source;
    edit.TransformSet(selection,{},offset);
    tree.Group(selection,false);
    return true;
  }

  // Only propagate fields still inherited from the previous source. Compare
  // at the property boundary so changing a local material doesn't freeze
  // unrelated geometry. References, placement and edit state belong to the
  // copy. Never transplant a source ID, binding or cut endpoint into it.
  static bool Merge(const json& old,const json& current,json& copy,int depth=0) {
    if (depth>4 || !old.is_object() || !current.is_object() || !copy.is_object()) return false;
    bool changed=false;
    for (auto it=old.begin();it!=old.end();++it) {
      const auto& key=it.key();
      if (!current.contains(key) || !copy.contains(key) || current.at(key)==*it) continue;
      if (key=="id" || key=="order" || key=="name" || key=="bindings" || key=="layer" || key=="attach" ||
          key=="from" || key=="to" || key=="fromAttach" || key=="toAttach" || key=="booleanScope" ||
          key=="cutBevels" || key=="wallPaths" || key=="position" || key=="rotationDeg" || key=="pos" ||
          key=="yawDeg" || key=="turnDeg" || key=="up" || key=="asset" || key=="model" || key=="modelId" ||
          (depth==0 && key=="overrides") || key=="playback") continue;
      auto& dst=copy.at(key);
      const auto& value=current.at(key);
      if (key=="transform" || key=="faceMaterials" || key=="terrain") {
        changed|=Merge(*it,value,dst,depth+1);
      } else if (dst==*it) {
        dst=value;
        changed=true;
      }
    }
    return changed;
  }

  // Inheriting a resize must carry strokes authored on the instance.
  // A layer inherited from the source already contains the new mapping.
  static bool FollowResize(const carver::Shape& from,carver::Shape& to) {
    if (from.terrain.kind==carver::TerrainKind::Landmass)
      return to.sculpt.Scale(to.terrain.domainScale/from.terrain.domainScale);
    if (from.primitives.size()>1 && from.primitives.size()==to.primitives.size() &&
        from.primitives!=to.primitives && !from.IsTerrain() && from.pathPoints.empty()) {
      // A whole resize from a linked source can arrive without its sculpt
      // mapping if the instance has its own strokes. Only take that shortcut
      // when replaying the resize reproduces the entire operand list.
      const auto scale=carver::PrimitiveExtent(to.primitives.front())/
                       carver::PrimitiveExtent(from.primitives.front());
      carver::Shape copy;
      copy.primitives=from.primitives;
      carver::ResizeCompound(copy,scale);
      if (copy.primitives==to.primitives) return to.sculpt.Scale(scale);
    }
    if (from.primitives.size()==1 && to.primitives.size()==1) {
      auto& p=to.primitives.front();
      const auto requested=p;
      carver::FollowPrimitive(to,from.primitives.front(),p);
      return p.pos==requested.pos && p.rotationDeg==requested.rotationDeg &&
             p.size==requested.size && p.stretch==requested.stretch;
    }
    return true;
  }
  static bool FollowResize(const carver::Chamber& from,carver::Chamber& to) {
    if (!(from.height>0 && from.radius>0)) return false;
    glm::vec2 ratio(1.f);
    if (from.footprint.empty() && to.footprint.empty()) ratio=glm::vec2(to.radius/from.radius);
    else if (from.footprint!=to.footprint) {
      // Unequal horizontal scales convert a circle to explicit points.
      // Reject arbitrary point edits as evidence of a whole-room stretch.
      carver::Chamber circle;
      circle.radius=from.radius;
      if (from.footprint.empty()) carver::FootprintToPoints(circle,24);
      const auto& points=from.footprint.empty()?circle.footprint:from.footprint;
      if (points.size()==to.footprint.size()) {
        glm::vec2 oldExtent(0),newExtent(0);
        for (size_t i=0;i<points.size();++i) {
          oldExtent=glm::max(oldExtent,glm::abs(points[i]));
          newExtent=glm::max(newExtent,glm::abs(to.footprint[i]));
        }
        if (oldExtent.x>0 && oldExtent.y>0) {
          ratio=newExtent/oldExtent;
          for (size_t i=0;i<points.size();++i)
            if (glm::distance(points[i]*ratio,to.footprint[i])>1.e-5f*(1.f+glm::length(newExtent))) {
              ratio=glm::vec2(1.f);
              break;
            }
        }
      }
    }
    return to.sculpt.Scale({ratio.x,to.height/from.height,ratio.y});
  }

  struct CarverBudget {
    size_t points=0,primitives=0,blocks=0;
    template<class Item>
    bool Accept(const Item& from,const Item& to) {
      const auto nextBlocks=blocks-from.sculpt.blocks.size()+to.sculpt.blocks.size();
      if (nextBlocks>carver::SculptLayer::limit) return false;
      if constexpr (requires {to.terrain;}) {
        if (from.terrain.kind!=to.terrain.kind) return false;
        auto count=points;
        if (to.IsTerrain()) {
          count=count-from.pathPoints.size()+to.pathPoints.size();
          if (count>carver::TerrainField::maxTotalPoints || to.pathPoints.size()>carver::TerrainField::maxPoints ||
              to.terrain.overrides.size()>carver::TerrainField::maxPoints) return false;
        }
        auto stamps=primitives-from.primitives.size()+to.primitives.size();
        if (stamps>carver::Layout::maxPrimitives) return false;
        primitives=stamps;
        points=count;
      }
      blocks=nextBlocks;
      return true;
    }
  };
  template<class List>
  static void SyncList(const List& old,List& current,K kind,const std::map<LevelKey,LevelKey>& links,
                       size_t& remaining,int& conflicts,CarverBudget* budget=nullptr) {
    using Item=typename List::value_type;
    std::map<uint32_t,const Item*> before;
    std::map<uint32_t,Item*> now;
    for (const auto& v:old) before[v.id]=&v;
    for (auto& v:current) now[v.id]=&v;
    std::set<uint32_t> done;
    // Resolve source before child. A hostile cycle or excessive nesting must
    // terminate without writing to any member of that chain.
    auto sync=[&](auto& self,LevelKey k,int depth)->bool {
      if (done.contains(k.id) || !links.contains(k)) return true;
      const auto source=links.at(k);
      if (depth>=32 || k.kind!=source.kind || !now.contains(k.id) || !now.contains(source.id) ||
          !self(self,source,depth+1)) return false;
      if (!before.contains(source.id) || !before.contains(k.id)) return true;
      const auto& prior=*before.at(source.id);
      const auto& master=*now.at(source.id);
      auto& target=*now.at(k.id);
      if constexpr (requires {target.Editable();}) {
        if (!target.Editable()) return true;
        if (prior.pathPoints.size()!=master.pathPoints.size() &&
            (prior.pathPoints!=target.pathPoints || json(prior.terrain.overrides)!=json(target.terrain.overrides))) return false;
      }
      if constexpr (requires {target.model;})
        if (master.model!=target.model || master.brushType!=target.brushType || master.shape!=target.shape) return true;
      if constexpr (requires {target.asset;})
        if (master.asset!=target.asset) return true;
      // Passage points are world-space. Keep their instance translation.
      json original=prior, edited=master, dest=target;
      if constexpr (requires {target.fromAttach;}) {
        if (!prior.points.empty() && !target.points.empty()) {
          const auto delta=target.points.front().pos-prior.points.front().pos;
          for (auto* document:{&original,&edited}) for (auto& point:document->at("points"))
            point["pos"]=point.at("pos").template get<glm::vec3>()+delta;
        }
      }
      if (original==edited) return true;
      if (Merge(original,edited,dest)) {
        auto bytes=dest.dump().size();
        if (bytes>remaining) return false;
        auto candidate=dest.template get<Item>();
        if constexpr (requires {FollowResize(target,candidate);}) {
          if (!target.sculpt.blocks.empty() && candidate.sculpt.blocks==target.sculpt.blocks &&
              candidate.sculpt.grids==target.sculpt.grids && candidate.sculpt.lifts==target.sculpt.lifts) {
            if (!FollowResize(target,candidate)) return false;
            if (candidate.sculpt.grids!=target.sculpt.grids) {
              dest["sculpt"]=candidate.sculpt;
              bytes=dest.dump().size();
              if (bytes>remaining) return false;
            }
          }
        }
        if constexpr (requires {candidate.sculpt;}) {
          if (!budget || !budget->Accept(target,candidate)) return false;
        }
        remaining-=bytes;
        target=std::move(candidate);
      }
      done.insert(k.id);
      return true;
    };
    for (const auto& [k,_]:links) if (k.kind==kind && !sync(sync,k,0)) ++conflicts;
  }

  static int Refresh(const Scene& before,const carver::Layout& old,Scene& scene,carver::Layout& layout) {
    std::map<LevelKey,LevelKey> links;
    for (const auto& l:scene.organization) if (l.prototype) links.emplace(l.key,l.prototype);
    if (links.empty()) return 0;
    int conflicts=0;
    size_t remaining=4u*1024*1024;
    SyncList(before.objects,scene.objects,K::Object,links,remaining,conflicts);
    SyncList(before.actors,scene.actors,K::Actor,links,remaining,conflicts);
    SyncList(before.lights,scene.lights,K::Light,links,remaining,conflicts);
    SyncList(before.render.fogZones,scene.render.fogZones,K::Fog,links,remaining,conflicts);
    SyncList(before.render.reflectionProbes,scene.render.reflectionProbes,K::Reflection,links,remaining,conflicts);
    SyncList(before.render.water.bodies,scene.render.water.bodies,K::Water,links,remaining,conflicts);
    // Debit each resolved child. Its own children may expand again when
    // the original source changes, even if they were untouched at entry.
    CarverBudget budget;
    budget.blocks=layout.SculptBlockCount();
    for (const auto& s:layout.shapes) if (s.IsTerrain()) budget.points+=s.pathPoints.size();
    budget.primitives=layout.PrimitiveCount();
    SyncList(old.shapes,layout.shapes,K::Shape,links,remaining,conflicts,&budget);
    SyncList(old.chambers,layout.chambers,K::Chamber,links,remaining,conflicts,&budget);
    SyncList(old.passages,layout.passages,K::Passage,links,remaining,conflicts,&budget);
    return conflicts;
  }
};
} // namespace cave
