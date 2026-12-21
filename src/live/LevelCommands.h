#pragma once
#include "LevelHierarchy.h"
#include <carver/PrimitiveResize.h>
#include <carver/Terrain.h>
#include <engine/scene/ModelUse.h>
#include <engine/scene/FogFloor.h>
#include <set>

namespace cave {
inline json LevelSnapshot(const Scene& scene,const carver::Layout& layout)
{
  return json{{"scene",scene},{"layout",layout}};
}

struct LevelCommands {
  using K=LevelKind;
  using Mapping=std::map<LevelKey,LevelKey>;
  Scene& scene;
  carver::Layout& layout;

  // A drag moves the selected operations of the source stack in their
  // authored order. Non-brush slots and organization links never move.
  bool Reorder(const OperationMove& move) {
    const auto kind = move.source.kind;
    if (kind != move.target.kind || !move.source || !move.target ||
        move.source == move.target || move.moving.Has(move.target)) return false;

    auto reorder = [&](auto& list) {
      std::vector<size_t> slots, picked, order;
      std::set<LevelKey> selected(move.moving.keys.begin(), move.moving.keys.end());
      bool foundSource = false, foundTarget = false;
      size_t insert = 0;
      for (size_t i = 0; i < list.size(); ++i) {
        if (!LevelItems::IsBrush(list[i])) continue;
        LevelKey key{kind, list[i].id};
        size_t index = slots.size();
        slots.push_back(i);
        if (key == move.source) foundSource = true;
        if (key == move.target) {
          foundTarget = true;
          insert = order.size() + (move.after ? 1 : 0);
        }
        (key == move.source || selected.contains(key) ? picked : order).push_back(index);
      }
      if (!foundSource || !foundTarget) return false;
      order.insert(order.begin() + insert, picked.begin(), picked.end());
      if (std::is_sorted(order.begin(), order.end())) return false;
      if (kind == K::Shape) layout.EnableShapeOrder();

      // Apply the permutation in cycles. Only one shape's storage is in
      // transit, even for a large path or a selection of many bevelled brushes.
      for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == i) continue;
        auto first = std::move(list[slots[i]]);
        size_t j = i;
        while (order[j] != i) {
          size_t next = order[j];
          list[slots[j]] = std::move(list[slots[next]]);
          order[j] = j;
          j = next;
        }
        list[slots[j]] = std::move(first);
        order[j] = j;
      }
      return true;
    };
    if (kind == K::Shape) return reorder(layout.shapes);
    if (kind == K::Object) return reorder(scene.objects);
    return false;
  }

  static LevelKey Attached(const carver::Attach& a) {
    return a.kind==carver::AttachKind::Chamber ? LevelKey{K::Chamber,a.id} :
           a.kind==carver::AttachKind::Passage ? LevelKey{K::Passage,a.id} : LevelKey{};
  }
  static uint32_t Remap(const Mapping& ids,LevelKey from) {
    auto i=ids.find(from);
    return i==ids.end()?from.id:i->second.id;
  }
  // Stage copies only. The originals are left untouched on budget rejection.
  bool Duplicate(LevelSelection& selection) {
    if (selection.keys.empty()) return false;
    const auto copies=LevelHierarchy{scene}.Descendants(selection);
    Scene next=scene;
    auto cave=layout;
    Mapping ids;
    LevelItems{scene,layout}.Visit([&](LevelKey k,auto&){
      if (copies.Has(k)) ids[k]={k.kind,k.Carver()?cave.NewId():next.NewId()};
    });
    if (ids.size()!=copies.keys.size()) return false;
    // A stored cut lives on the lower ID of its two brushes. Outliner
    // reorder must not swap that relationship when duplicating the pair.
    std::vector<uint32_t> objectIds;
    for (const auto& [old,key] : ids) if (old.kind == K::Object) objectIds.push_back(key.id);
    std::sort(objectIds.begin(),objectIds.end());
    size_t objectIndex = 0;
    for (auto& [old,key] : ids) if (old.kind == K::Object) key.id = objectIds[objectIndex++];
    auto clone=[&](auto& list,K kind) {
      const size_t count=list.size();
      for (size_t i=0;i<count;i++) {
        auto it=ids.find({kind,list[i].id});
        if (it==ids.end()) continue;
        auto copy=list[i];
        copy.id=it->second.id;
        copy.name+=" copy";
        if constexpr (requires {copy.bindings;})
          for (auto& binding:copy.bindings) binding.instance=Remap(ids,{K::Actor,binding.instance});
        if constexpr (requires {copy.cutBevels;}) {
          std::erase_if(copy.cutBevels.entries, [&](auto& cut) {
            auto peer = ids.find({K::Object,cut.other});
            if (peer == ids.end()) return true;
            cut.other = peer->second.id;
            return false;
          });
        }
        if constexpr (requires {copy.attach;}) copy.attach.id=Remap(ids,Attached(copy.attach));
        if constexpr (requires {copy.wallPaths;}) for (auto& wall:copy.wallPaths) wall.id=cave.NewId();
        if constexpr (requires {copy.fromAttach;}) {
          copy.from=Remap(ids,{K::Chamber,copy.from});
          copy.to=Remap(ids,{K::Chamber,copy.to});
          for (auto* a:{&copy.fromAttach,&copy.toAttach}) a->id=Remap(ids,Attached(*a));
        }
        list.push_back(std::move(copy));
      }
    };
    clone(next.objects,K::Object);clone(next.actors,K::Actor);clone(next.lights,K::Light);
    clone(next.render.fogZones,K::Fog);clone(next.render.reflectionProbes,K::Reflection);
    clone(cave.chambers,K::Chamber);clone(cave.passages,K::Passage);clone(cave.shapes,K::Shape);
    if (next.render.fogZones.size()>FogZone::limit || next.render.reflectionProbes.size()>ReflectionProbe::limit ||
        next.actors.size()>ActorWorld::kMaxActors || next.lights.size()>256 || !ModelPlacementsFit(next)) return false;
    size_t forms=0,points=0;
    for (const auto& shape:cave.shapes) if (shape.IsTerrain()) {
      points+=shape.pathPoints.size();
      if (++forms>carver::TerrainField::maxForms || points>carver::TerrainField::maxTotalPoints ||
          shape.name.size()>1024) return false;
    }
    LevelHierarchy{next}.CloneLinks(ids);
    for (auto& k:selection.keys) k=ids.at(k);
    scene=std::move(next);
    layout=std::move(cave);
    return true;
  }

  void Erase(LevelSelection& selection) {
    auto removing=[&](LevelKey k){return selection.Has(k);};
    // A passage cannot survive the removal of an endpoint or host.
    bool changed;
    do {
      changed=false;
      for (auto& p:layout.passages) if (!removing({K::Passage,p.id}) &&
          (removing({K::Chamber,p.from}) || removing({K::Chamber,p.to}) ||
           removing(Attached(p.fromAttach)) || removing(Attached(p.toAttach)))) {
        selection.Pick({K::Passage,p.id},true);
        changed=true;
      }
    } while (changed);
    for (auto& s:layout.shapes) if (removing(Attached(s.attach))) {
      carver::ShapeFrame frame;
      if (ShapeFrameOf(layout,s,frame)) SetShapeWorldFrame(s,{},frame);
      s.attach={};
    }
    auto clear=[&](ActorBindings& bindings) {
      std::erase_if(bindings,[&](auto& b){return removing({K::Actor,b.instance});});
    };
    for (auto& o : scene.objects)
      std::erase_if(o.cutBevels.entries,[&](const CutBevel& c){ return removing({K::Object,c.other}); });
    clear(scene.playerBindings);
    for (auto& a:scene.actors) clear(a.bindings);
    auto erase=[&](auto& list,K kind){std::erase_if(list,[&](auto& v){return removing({kind,v.id});});};
    erase(scene.objects,K::Object);erase(scene.lights,K::Light);erase(scene.actors,K::Actor);
    erase(scene.render.fogZones,K::Fog);erase(scene.render.reflectionProbes,K::Reflection);
    erase(layout.chambers,K::Chamber);erase(layout.passages,K::Passage);erase(layout.shapes,K::Shape);
    LevelHierarchy{scene}.Validate(layout);
    selection.keys.clear();
  }

  Transform Anchor(LevelKey k) const {
    Transform t;
    LevelItems{scene,layout}.Visit([&](LevelKey key,const auto& v) {
      if (k!=key) return;
      if constexpr (requires {v.transform;}) t=v.transform;
      else if constexpr (requires {v.position;}) {t.position=v.position;t.rotationDeg=v.rotationDeg;}
      else if constexpr (requires {v.attach;}) {
        carver::ShapeFrame f;
        if (ShapeFrameOf(layout,v,f)) {t.position=f.origin;t.rotationDeg=RotationDegFromMatrix(f.rot);}
      } else if constexpr (requires {v.footprint;}) {
        glm::vec3 x,z;ChamberBasis(v,x,z);
        t.position=v.pos;t.rotationDeg=RotationDegFromMatrix(glm::mat3(x,v.up,z));
      } else if (!v.points.empty()) t.position=v.points.front().pos;
    });
    return t;
  }
  void TransformSet(const LevelSelection& selection,glm::vec3 pivot,glm::vec3 delta,
                    glm::mat3 turn=glm::mat3(1),glm::vec3 scale=glm::vec3(1),
                    bool individual=false,glm::mat3 axes=glm::mat3(1),LevelKey alreadyEdited={}) {
    // Details and face handles write the primary before propagating its delta.
    // Exclude it after expanding descendants, even if its parent is selected.
    const auto moving=LevelHierarchy{scene}.Descendants(selection);
    scale=glm::clamp(scale,glm::vec3(.001f),glm::vec3(1000));
    const bool rotate=turn!=glm::mat3(1);
    const bool scaling=scale!=glm::vec3(1);
    auto resize=[&](glm::vec3 v){return axes*(scale*(glm::transpose(axes)*v));};
    LevelItems{scene,layout}.Visit([&](LevelKey k,auto& v){
      if (k==alreadyEdited || !moving.Has(k)) return;
      auto center=individual?Anchor(k).position:pivot;
      auto move=[&](glm::vec3 p){return !scaling && !rotate ? p+delta : center+delta+turn*resize(p-center);};
      if constexpr (requires {v.transform;}) {
        auto& t=v.transform;
        t.position=move(t.position);
        if (rotate) t.rotationDeg=RotationDegFromMatrix(turn*RotationMatrix(t.rotationDeg));
        if (!scaling) return;
        t.scale=glm::max(t.scale*scale,glm::vec3(.01f));
        if constexpr (requires {v.density;}) t=FogTransform(t);
        else if (k.kind==K::Reflection) t.scale=glm::clamp(t.scale,glm::vec3(.1f),glm::vec3(20000));
      } else if constexpr (requires {v.position;}) {
        v.position=move(v.position);
        if (rotate) v.rotationDeg=RotationDegFromMatrix(turn*RotationMatrix(v.rotationDeg));
      } else if constexpr (requires {v.attach;}) {
        carver::ShapeFrame f,attach;
        if (!ShapeFrameOf(layout,v,f) || !ShapeAttachFrame(layout,v,attach)) return;
        // The host supplies translation and rotation to attached shapes.
        if (!moving.Has(Attached(v.attach))) {
          f.origin=move(f.origin);f.rot=turn*f.rot;
          SetShapeWorldFrame(v,attach,f);
        } else v.pos*=scale;
        if (!scaling) return;
        carver::ResizeCompound(v,scale);
        for (auto& p:v.pathPoints) p*=scale;
        v.pathRadius*=scale.x;v.terrain.depth*=scale.y;
        auto width=[&](auto& profile){profile.width*=scale.x;profile.left*=scale.x;profile.right*=scale.x;};
        width(v.terrain.profile);
        for (auto& o:v.terrain.overrides) width(o.profile);
      } else if constexpr (requires {v.footprint;}) {
        glm::vec3 x,z;ChamberBasis(v,x,z);
        v.pos=move(v.pos);v.up=glm::normalize(turn*v.up);
        glm::vec3 a,b;carver::ChamberBasis(v.up,0.f,a,b);
        v.yawDeg=glm::degrees(std::atan2(glm::dot(turn*x,b),glm::dot(turn*x,a)));
        if (v.footprint.empty() && scale.x!=scale.z) FootprintToPoints(v,24);
        for (auto& p:v.footprint) p*=glm::vec2(scale.x,scale.z);
        v.height*=scale.y;v.radius*=scale.x;v.domeStart*=scale.y;
        if (scaling) for (auto& path:v.wallPaths) {
          path.height*=scale.y;
          for (auto& p:path.profile) p*=glm::vec2(scale.y,scale.x);
        }
      } else {
        for (auto& p:v.points) {p.pos=move(p.pos);p.width*=scale.x;p.height*=scale.y;}
        v.width*=scale.x;v.height*=scale.y;
      }
    });
  }
};
}
