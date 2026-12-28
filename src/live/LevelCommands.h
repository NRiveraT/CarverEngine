#pragma once
#include "LevelHierarchy.h"
#include "WaterResize.h"
#include <carver/PrimitiveResize.h>
#include <carver/PassageGeometry.h>
#include <carver/Terrain.h>
#include <carver/SharedCuts.h>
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

  // Items of one kind that share a place. That is so in levels from before the one order, where the list decides.
  bool SamePlace(LevelKey a,LevelKey b) {
    if (a.kind!=b.kind) return false;
    std::set<uint32_t> places;
    LevelItems{scene,layout}.Visit([&](LevelKey k,const auto& x) {
      if constexpr (requires {LevelItems::IsBrush(x);}) if ((k==a || k==b) && LevelItems::IsBrush(x)) places.insert(x.order);
    });
    return places.size()==1;
  }

  // Moves the dragged items, in their present order, right before or after the target. Everything solid counts, rock and
  // buildings alike.
  bool Reorder(const OperationMove& move) {
    if (!move.source || !move.target || move.source==move.target || move.moving.Has(move.target)) return false;
    if (SamePlace(move.source,move.target)) return ReorderList(move);
    carver::SettleOrder(scene,layout);
    struct Item { LevelKey key; uint32_t* order; bool editable; };
    std::vector<Item> all,moving;
    uint32_t place=0;
    LevelItems{scene,layout}.Visit([&](LevelKey k,auto& x) {
      if constexpr (requires {LevelItems::InOrder(x);}) {
        if (!LevelItems::InOrder(x)) return;
        bool editable=true;
        if constexpr (requires {x.Editable();}) editable=x.Editable();
        all.push_back({k,&x.order,editable});
        if (k==move.target) place=x.order+(move.after ? 1:0);
      }
    });
    if (!place) return false;
    const auto ranks=[&] {
      std::set<uint32_t> used;
      for (const auto& i:all) used.insert(*i.order);
      std::vector<size_t> out;
      for (const auto& i:all) out.push_back(size_t(std::distance(used.begin(),used.find(*i.order))));
      return out;
    };
    const auto before=ranks();
    for (const auto& i:all) if (i.key==move.source || move.moving.Has(i.key)) {
      if (!i.editable) return false;
      moving.push_back(i);
    }
    if (std::none_of(moving.begin(),moving.end(),[&](const Item& i){return i.key==move.source;})) return false;
    std::stable_sort(moving.begin(),moving.end(),[](const Item& a,const Item& b){return *a.order<*b.order;});
    for (const auto& i:all) if (*i.order>=place) *i.order+=uint32_t(moving.size());
    for (const auto& i:moving) *i.order=place++;
    if (ranks()==before) return false;
    carver::SortByOrder(scene,layout);
    return true;
  }

  // The older way: the place in the list decides. Non-brush slots and organization links never move.
  bool ReorderList(const OperationMove& move) {
    const auto kind = move.source.kind;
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
      if constexpr (requires { list[0].Editable(); }) {
        for (size_t i=0;i<order.size();++i)
          if (order[i]!=i && !list[slots[i]].Editable()) return false;
      }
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
  bool Duplicate(LevelSelection& selection,Mapping* mapping=nullptr) {
    if (selection.keys.empty()) return false;
    const auto copies=LevelHierarchy{scene}.Descendants(selection);
    size_t layers=0,primitives=0;
    for (const auto& shape:layout.shapes) if (copies.Has({K::Shape,shape.id})) {
      if (!shape.Editable()) return false;
      ++layers;
      primitives+=shape.primitives.size();
    }
    if (layers && !layout.CanAddBrushes(layers,primitives)) return false;
    size_t blocks=layout.SculptBlockCount();
    auto countCopies=[&](const auto& list,K kind) {
      for (const auto& item:list)
        if (copies.Has({kind,item.id})) blocks+=item.sculpt.blocks.size();
    };
    countCopies(layout.shapes,K::Shape);
    countCopies(layout.chambers,K::Chamber);
    countCopies(layout.passages,K::Passage);
    if (blocks>carver::SculptLayer::limit) return false;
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
    // A complete copy of a local CSG stack must own its cuts independently.
    // A single copied cutter within a larger stack stays with its host.
    std::set<uint32_t> used,partial;
    for (const auto& o:scene.objects) if (o.booleanScope && LevelItems::IsBrush(o)) {
      used.insert(o.booleanScope);
      if (!ids.contains({K::Object,o.id})) partial.insert(o.booleanScope);
    }
    std::map<uint32_t,uint32_t> scopes;
    uint32_t freeScope=1;
    for (auto id:used) if (!partial.contains(id)) {
      while (used.contains(freeScope)) ++freeScope;
      scopes[id]=freeScope++;
    }
    // Copies are placed now, so they come last. Among themselves they keep the order of their originals.
    std::map<uint32_t,uint32_t> turns;
    uint32_t last=0;
    LevelItems{scene,layout}.Visit([&](LevelKey k,const auto& item) {
      if constexpr (requires {item.order;}) {
        last=std::max(last,item.order);
        if (ids.contains(k) && item.order) turns[item.order]=0;
      }
    });
    for (auto& [from,to]:turns) to=++last;
    auto clone=[&](auto& list,K kind) {
      const size_t count=list.size();
      for (size_t i=0;i<count;i++) {
        auto it=ids.find({kind,list[i].id});
        if (it==ids.end()) continue;
        auto copy=list[i];
        copy.id=it->second.id;
        copy.name+=" copy";
        if constexpr (requires {copy.order;}) {
          if (copy.order) copy.order=turns.at(copy.order);
          if (copy.cut.scope==CutScope::OneRock)
            for (auto kind:{K::Shape,K::Chamber,K::Passage}) copy.cut.target=Remap(ids,{kind,copy.cut.target});
          else if (copy.cut.scope==CutScope::OneBuilding) copy.cut.target=Remap(ids,{K::Object,copy.cut.target});
        }
        if constexpr (requires {copy.bindings;})
          for (auto& binding:copy.bindings) binding.instance=Remap(ids,{K::Actor,binding.instance});
        if constexpr (requires {copy.cutBevels;}) {
          if (scopes.contains(copy.booleanScope)) copy.booleanScope=scopes.at(copy.booleanScope);
          std::erase_if(copy.cutBevels.entries, [&](auto& cut) {
            auto peer = ids.find({K::Object,cut.other});
            if (peer == ids.end()) return true;
            cut.other = peer->second.id;
            return false;
          });
        }
        if constexpr (requires {copy.attach;}) {
          copy.attach.id=Remap(ids,Attached(copy.attach));
          copy.layer.support=Remap(ids,{K::Shape,copy.layer.support});
        }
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
    clone(next.render.water.bodies,K::Water);
    clone(cave.chambers,K::Chamber);clone(cave.passages,K::Passage);clone(cave.shapes,K::Shape);
    if (next.render.fogZones.size()>FogZone::limit || next.render.reflectionProbes.size()>ReflectionProbe::limit ||
        next.lights.size()>256 || !ModelPlacementsFit(next)) return false;
    size_t forms=0,points=0;
    for (const auto& shape:cave.shapes) if (shape.IsTerrain()) {
      points+=shape.pathPoints.size();
      if (++forms>carver::TerrainField::maxForms || points>carver::TerrainField::maxTotalPoints ||
          shape.name.size()>1024) return false;
    }
    LevelHierarchy{next}.CloneLinks(ids);
    if (next.organization.size()>4096) return false;
    for (auto& k:selection.keys) k=ids.at(k);
    if (mapping) *mapping=std::move(ids);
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
    for (const auto& s:layout.shapes) if (!s.Editable() &&
        (removing({K::Shape,s.id}) || removing(Attached(s.attach)))) return;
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
    erase(scene.render.water.bodies,K::Water);
    erase(layout.chambers,K::Chamber);erase(layout.passages,K::Passage);erase(layout.shapes,K::Shape);
    LevelHierarchy{scene}.Validate(layout);
    selection.keys.clear();
  }

  Transform Anchor(LevelKey k) const {
    Transform t;
    LevelItems{scene,layout}.Visit([&](LevelKey key,const auto& v) {
      if (k!=key) return;
      if constexpr (requires {v.transform;}) t=v.transform;
      else if constexpr (requires {v.waveHeight;}) {t.position=v.position;t.rotationDeg={0,v.turnDeg,0};}  // water lies flat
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
      if constexpr (requires { v.Editable(); }) if (!v.Editable()) return;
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
      } else if constexpr (requires {v.waveHeight;}) {
        // Water stays level: of a turn it takes the part around the upright axis, of a scale the part along its sides.
        const glm::vec2 sides(glm::length(resize(v.Axis(0))),glm::length(resize(v.Axis(1))));
        v.position=move(v.position);
        if (rotate) v.PointAlong(turn*v.Axis(0));
        if (scaling && !v.Endless()) v.size=glm::clamp(v.size*sides,glm::vec2(minWaterSpan),glm::vec2(maxWaterSpan));
      } else if constexpr (requires {v.position;}) {
        v.position=move(v.position);
        if (rotate) v.rotationDeg=RotationDegFromMatrix(turn*RotationMatrix(v.rotationDeg));
      } else if constexpr (requires {v.attach;}) {
        carver::ShapeFrame f,attach;
        if (!ShapeFrameOf(layout,v,f) || !ShapeAttachFrame(layout,v,attach)) return;
        const bool path=v.IsTerrain() || !v.pathPoints.empty();
        if (scaling && path && !v.sculpt.Scale(scale)) return;
        if (scaling || (!v.sculpt.blocks.empty() && (rotate || delta!=glm::vec3(0))))
          v.terrain.LockDomain(v.pos,v.rotationDeg);
        // The host supplies translation and rotation to attached shapes.
        if (!moving.Has(Attached(v.attach))) {
          f.origin=move(f.origin);f.rot=turn*f.rot;
          SetShapeWorldFrame(v,attach,f);
        } else v.pos*=scale;
        if (!scaling) return;
        if (!path) carver::ResizeCompound(v,scale);
        for (auto& p:v.pathPoints) p*=scale;
        const bool terrain=v.IsTerrain();
        if (terrain) {
          v.terrain.depth=glm::clamp(v.terrain.depth*scale.y,.25f,256.f);
          v.terrain.reach=glm::clamp(v.terrain.reach*scale.y,.1f,64.f);
        } else if (!v.pathPoints.empty()) v.pathRadius=glm::clamp(v.pathRadius*scale.x,.1f,50.f);
        if (v.terrain.kind==carver::TerrainKind::Landmass) {
          v.terrain.domainScale*=scale;
        } else if (v.terrain.relief.enabled) {
          auto& r=v.terrain.relief;
          r.height=glm::clamp(r.height*scale.y,.1f,256.f);
          r.strata=glm::clamp(r.strata*scale.y,0.f,16.f);
          r.scale=glm::clamp(r.scale*std::sqrt(scale.x*scale.z),1.f,512.f);
        }
        auto width=[&](auto& profile) {
          profile.width=glm::clamp(profile.width*scale.x,.2f,terrain?64.f:100.f);
          if (terrain) {
            profile.left=glm::clamp(profile.left*scale.x,0.f,32.f);
            profile.right=glm::clamp(profile.right*scale.x,0.f,32.f);
          }
        };
        if (terrain) width(v.terrain.profile);
        for (auto& o:v.terrain.overrides) {
          // Tangents are local offsets, so apply the point scale once.
          // An enabled Bezier handle need not override its cross-section.
          o.incoming=glm::clamp(o.incoming*scale,glm::vec3(-512.f),glm::vec3(512.f));
          o.outgoing=glm::clamp(o.outgoing*scale,glm::vec3(-512.f),glm::vec3(512.f));
          width(o.profile);
          if (!terrain) o.height=glm::clamp(o.height*scale.y,.2f,100.f);
        }
      } else if constexpr (requires {v.footprint;}) {
        if (scaling && !v.sculpt.Scale(scale)) return;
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
        if (scaling && !v.sculpt.blocks.empty()) {
          // The passage's local Z follows its centreline. Its run can be
          // aligned with any of the level gizmo axes.
          const auto points=carver::PassagePath(layout,v);
          auto factors=scale;
          if (points.size()>=2) {
            auto run=points[1].pos-points[0].pos;
            if (glm::length(run)>1.e-5f) factors.z=glm::length(resize(glm::normalize(run)));
          }
          if (!v.sculpt.Scale(factors)) return;
        }
        for (auto& p:v.points) {p.pos=move(p.pos);p.width*=scale.x;p.height*=scale.y;}
        v.width*=scale.x;v.height*=scale.y;
      }
    });
  }
};
}
