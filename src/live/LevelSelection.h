#pragma once
#include <engine/scene/LevelKey.h>
#include <engine/scene/Scene.h>
#include <carver/Shapes.h>
#include <carver/Sdf.h>
#include <game/Gameplay.h>
#include <algorithm>
#include <map>

namespace cave {
// A missed sub-element click may select another object in the same frame.
// Modified clicks remain reserved for inserting, copying and toggling handles.
inline bool LevelPickAllowed(bool points, bool bevels, bool click, bool shift, bool ctrl, bool alt, bool consumed)
{
  if (consumed) return false;
  if (!points && !bevels) return true;
  return click && !shift && !alt && !(bevels && ctrl);
}

struct LevelSelection {
  std::vector<LevelKey> keys;
  LevelKey Primary() const {return keys.empty() ? LevelKey{} : keys.back();}
  bool SameKind() const {
    return !keys.empty() && std::all_of(keys.begin(),keys.end(),[&](auto k){return k.kind==keys.back().kind;});
  }
  // Resolve in selection order, including the primary at the end. A stale
  // or mixed selection must never partially update a different collection.
  template<class T>
  std::vector<T*> Resolve(LevelKind kind,std::vector<T>& source) const {
    if (!SameKind() || Primary().kind!=kind) return {};
    std::map<uint32_t,size_t> indices;
    for (auto k:keys) indices.emplace(k.id,indices.size());
    std::vector<T*> rows(keys.size());
    for (auto& item:source) {
      auto it=indices.find(item.id);
      if (it!=indices.end()) rows[it->second]=&item;
    }
    if (std::find(rows.begin(),rows.end(),nullptr)!=rows.end()) return {};
    return rows;
  }
  bool Has(LevelKey k) const {return std::find(keys.begin(),keys.end(),k)!=keys.end();}
  void Pick(LevelKey key,bool add=false,bool toggle=false) {
    if (!add && !toggle) keys.clear();
    if (!key) return;
    if (std::erase(keys,key) && toggle) return;
    keys.push_back(key);
  }
};

struct OperationMove {
  LevelKey source, target;
  bool after = false;
  LevelSelection moving;
};

enum class RowDrop { Parent, Before, After, Incompatible };

inline RowDrop OutlinerDrop(LevelKey source, LevelKey target, bool brushes, float rowFraction)
{
  if (!brushes || (rowFraction >= .28f && rowFraction <= .72f)) return RowDrop::Parent;
  if (source.kind != target.kind) return RowDrop::Incompatible;
  return rowFraction < .28f ? RowDrop::Before : RowDrop::After;
}

struct LevelItems {
  using K=LevelKind;
  using Box=carver::Aabb;
  struct Row {LevelKey key;std::string name,type;int rank=0;uint32_t scope=0;};
  static bool IsBrush(const Object& o) { return o.brushType != BrushType::Standalone; }
  static bool IsBrush(const carver::Shape& s) { return s.OrderedBrush(); }
  Scene& scene;
  carver::Layout& layout;
  const carver::CaveSdf* built=nullptr;

  template<class F> void Visit(F visit) const {
    for (auto& x:scene.objects) visit(LevelKey{K::Object,x.id},x);
    for (auto& x:scene.actors) visit(LevelKey{K::Actor,x.id},x);
    for (auto& x:scene.lights) visit(LevelKey{K::Light,x.id},x);
    for (auto& x:scene.render.fogZones) visit(LevelKey{K::Fog,x.id},x);
    for (auto& x:scene.render.reflectionProbes) visit(LevelKey{K::Reflection,x.id},x);
    for (auto& x:layout.shapes) visit(LevelKey{K::Shape,x.id},x);
    for (auto& x:layout.chambers) visit(LevelKey{K::Chamber,x.id},x);
    for (auto& x:layout.passages) visit(LevelKey{K::Passage,x.id},x);
  }
  std::vector<Row> Rows() const {
    std::vector<Row> rows;
    int csg = 0, carverOrder = 0;
    Visit([&](LevelKey k,const auto& x){
      const char* type="Object";
      int rank = 0;
      if constexpr (requires {x.brushType;}) {
        if (IsBrush(x)) {
          type = x.brushType == BrushType::Additive ? "Additive" : "Subtractive";
          rank = ++csg;
        } else type = IsSkinned(scene,x.model) ? "Skeletal mesh" : "Mesh";
      } else if constexpr (requires {x.terrain;}) {
        type = x.terrain.kind == carver::TerrainKind::Landmass ? "Landmass" :
               x.IsTerrain() ? "Surface path" : x.IsSmooth() ? "Smooth" : x.mode == carver::ShapeMode::Fill ? "Additive" : "Subtractive";
        if (IsBrush(x)) rank = ++carverOrder;
      }
      else if constexpr (requires {x.asset;}) type=x.asset.c_str();
      else if (k.kind==K::Chamber) type="Chamber";
      else if (k.kind==K::Passage) type="Passage";
      else if (k.kind==K::Light) type="Light";
      else if (k.kind==K::Fog) type="Fog";
      else if (k.kind==K::Reflection) type="Reflection";
      rows.push_back({k,x.name,type,rank});
      if constexpr (requires { x.booleanScope; }) rows.back().scope=x.booleanScope;
    });
    return rows;
  }
  LevelKey CarverKey(uint32_t id) const {
    if (layout.FindShape(id)) return {K::Shape,id};
    if (layout.FindChamber(id)) return {K::Chamber,id};
    if (layout.FindPassage(id)) return {K::Passage,id};
    return {};
  }
  static glm::vec3 Corner(const Box& b,int i) {
    return {i&1?b.max.x:b.min.x,i&2?b.max.y:b.min.y,i&4?b.max.z:b.min.z};
  }
  Box Bounds(LevelKey key,const std::vector<ActorAsset>& assets) const {
    Box b;
    auto mesh=[&](const glm::mat4& matrix,const std::string& name){
      auto* model=FindModel(scene,name);
      Box local;
      if (model) for (const auto& slot:model->slots) {local.Expand(slot.lo);local.Expand(slot.hi);}
      if (!local.Valid()) local={glm::vec3(-.5f),glm::vec3(.5f)};
      for (int j=0;j<8;j++) b.Expand(glm::vec3(matrix*glm::vec4(Corner(local,j),1)));
    };
    Visit([&](LevelKey k,const auto& x){
      if (k!=key) return;
      if constexpr (requires {x.brushType;}) mesh(ToMatrix(x.transform),x.model);
      else if constexpr (requires {x.asset;}) {
        if (auto* definition=FindActorAsset(assets,x.asset)) {
          std::vector<ActorDraw> parts;
          AppendActorDraws(*definition,ToMatrix(x.transform),x.id,parts);
          for (auto& part:parts) mesh(part.model,part.modelAsset);
          for (int i=0;i<int(definition->components.size());i++)
            if (auto* m=std::get_if<MeshPart>(&definition->components[i]);m && m->triggerBox)
              mesh(ToMatrix(x.transform)*PartTransform(definition->components,i),"");
        }
        if (!b.Valid()) b.Expand(x.transform.position);
      } else if constexpr (requires {x.transform;}) mesh(ToMatrix(x.transform),"");
      else if constexpr (requires {x.position;}) {b.Expand(x.position); b=b.Inflated(.23f);}
      else if constexpr (requires {x.terrain;}) {
        carver::ShapeFrame frame;
        if (!ShapeFrameOf(layout,x,frame)) return;
        if (x.pathPoints.empty()) b=carver::ShapeBounds(frame,x.primitives);
        else {
          for (auto& p:x.pathPoints) {
            auto w=frame.ToWorld(p);
            if (x.terrain.relative && built && built->Land()) w.y+=built->Land()->ReferenceHeight({w.x,0,w.z});
            b.Expand(w);
          }
          if (x.IsTerrain()) {
            if (x.terrain.kind==carver::TerrainKind::Landmass) {
              b.min.y=frame.origin.y-x.terrain.depth;
              b.max.y+=x.terrain.ReliefHeight();
            }
            else {
              const glm::vec3 pad(x.terrain.profile.width*.5f,0,x.terrain.profile.width*.5f);
              b.min-=pad;b.max+=pad;
              if (x.terrain.solidPath) b.min.y-=x.terrain.depth;
            }
          } else b=b.Inflated(x.pathRadius);
        }
        if (!b.Valid()) b.Expand(frame.origin);
      } else if constexpr (requires {x.footprint;}) {
        for (auto p:ChamberOutline(x)) {
          auto w=FootprintToWorld(x,p);
          b.Expand(w);b.Expand(w+x.up*x.height);
        }
      } else {
        for (auto& p:x.points) b.Expand(p.pos);
        for (auto id:{x.from,x.to}) if (auto* c=layout.FindChamber(id)) b.Expand(c->pos);
        if (b.Valid()) b=b.Inflated(x.width*.5f);
      }
    });
    return b;
  }
};
}
