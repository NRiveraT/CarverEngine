#pragma once
#include "LevelCommands.h"
#include <carver/Spline.h>
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace cave {

// Operate on top-level selections. A selected child is already moved by
// TransformSet when its selected parent moves.
struct ArrangeLevel {
  LevelItems items;
  const std::vector<ActorAsset>& assets;
  using K=LevelKind;

  LevelSelection Roots(const LevelSelection& set) const {
    LevelHierarchy tree{items.scene};
    LevelSelection roots;
    for (auto k:set.keys) {
      bool follows=false;
      int depth=0;
      for (auto p=tree.Parent(k);p && ++depth<=128;p=tree.Parent(p))
        if (set.Has(p)) { follows=true; break; }
      if (k.kind==K::Shape) if (auto* s=items.layout.FindShape(k.id))
        follows|=set.Has(LevelCommands::Attached(s->attach));
      if (!follows) roots.keys.push_back(k);
    }
    return roots;
  }

  // Align to the last selected root. Distribution keeps both endpoints.
  bool Align(const LevelSelection& set,int axis,int side,bool distribute) const {
    auto roots=Roots(set);
    if (roots.keys.size()<(distribute?3u:2u)) return false;
    std::vector<std::pair<float,LevelKey>> points;
    for (auto k:roots.keys) {
      const auto box=items.Bounds(k,assets);
      if (!box.Valid()) return false;
      const float at=side<0?box.min[axis]:side>0?box.max[axis]:(box.min[axis]+box.max[axis])*.5f;
      if (!std::isfinite(at)) return false;
      points.emplace_back(at,k);
    }
    if (distribute) std::sort(points.begin(),points.end());
    LevelCommands commands{items.scene,items.layout};
    for (size_t i=distribute?1:0;i+1<points.size();++i) {
      const float at=distribute?glm::mix(points.front().first,points.back().first,float(i)/float(points.size()-1)):
                                points.back().first;
      glm::vec3 shift(0);
      shift[axis]=at-points[i].first;
      LevelSelection root;
      root.Pick(points[i].second);
      commands.TransformSet(root,{},shift);
    }
    return true;
  }

  // A reflection in world space reverses handedness. A second reflection in
  // local X restores a proper rotation and positive dimensions for the editor.
  static void FlipBevels(Bevels& b) {
    for (int i=4;i<20;i+=2) {
      std::swap(b.width[i],b.width[i+1]);
      std::swap(b.segments[i],b.segments[i+1]);
    }
  }
  bool Mirror(const LevelSelection& set,int axis,glm::vec3 pivot) const {
    auto all=LevelHierarchy{items.scene}.Descendants(set);
    for (const auto& s:items.layout.shapes) if (!s.Editable() && all.Has({K::Shape,s.id})) return false;
    glm::mat3 world(1.f),local(1.f);
    world[axis][axis]=-1;
    local[0][0]=-1;
    auto point=[&](glm::vec3 p){return pivot+world*(p-pivot);};
    auto rotation=[&](glm::vec3 r){return RotationDegFromMatrix(world*RotationMatrix(r)*local);};
    // Reversing an attached room's perimeter also changes the meaning of
    // authored attachment distances. Don't detach or silently rebind a link.
    for (const auto& s:items.layout.shapes)
      if (s.attach.kind!=carver::AttachKind::None &&
          (all.Has({K::Shape,s.id}) || all.Has(LevelCommands::Attached(s.attach)))) return false;
    for (const auto& p:items.layout.passages) {
      const bool selected=all.Has({K::Passage,p.id});
      for (auto a:{p.fromAttach,p.toAttach})
        if (a.kind!=carver::AttachKind::None && (selected || all.Has(LevelCommands::Attached(a)))) return false;
      if (all.Has({K::Chamber,p.from}) || all.Has({K::Chamber,p.to}) ||
          (selected && (p.from || p.to))) return false;
    }
    for (const auto& c:items.layout.chambers)
      if (all.Has({K::Chamber,c.id}) && !c.wallPaths.empty()) return false;
    for (const auto& o:items.scene.objects) for (const auto& cut:o.cutBevels.entries)
      if (all.Has({K::Object,o.id})!=all.Has({K::Object,cut.other})) return false;

    items.Visit([&](LevelKey key,auto& v){
      if (!all.Has(key)) return;
      if constexpr (requires { v.transform; }) {
        auto& t=v.transform;
        t.position=point(t.position);
        t.rotationDeg=rotation(t.rotationDeg);
        if constexpr (requires { v.faceMaterials; }) {
          std::swap(v.faceMaterials.positiveX,v.faceMaterials.negativeX);
          v.profile.MirrorX();
          FlipBevels(v.bevels);
          for (auto& cut:v.cutBevels.entries) {cut.a.x=-cut.a.x;cut.b.x=-cut.b.x;}
        }
      } else if constexpr (requires {v.waveHeight;}) {
        v.position=point(v.position);
        if (axis!=1) v.turnDeg=-v.turnDeg;
      } else if constexpr (requires {v.position;}) {
        v.position=point(v.position);
        v.rotationDeg=rotation(v.rotationDeg);
      } else if constexpr (requires {v.terrain;}) {
        v.pos=point(v.pos);
        v.rotationDeg=rotation(v.rotationDeg);
        for (auto& p:v.primitives) {
          p.pos.x=-p.pos.x;
          p.rotationDeg=RotationDegFromMatrix(local*RotationMatrix(p.rotationDeg)*local);
          FlipBevels(p.bevels);
        }
        // The corrected shape frame already contains the world reflection.
        // Apply only its local counterpart to points and relative handles.
        // Control order (and therefore in/out) stays the same.
        for (auto& p:v.pathPoints) p=local*p;
        auto flip=[axis](auto& p) {
          if (axis!=1) std::swap(p.left,p.right);  // world Y preserves plan view
          p.bankDeg=-p.bankDeg;
        };
        flip(v.terrain.profile);
        for (auto& o:v.terrain.overrides) {
          o.incoming=local*o.incoming;
          o.outgoing=local*o.outgoing;
          flip(o.profile);
        }
      } else if constexpr (requires {v.footprint;}) {
        glm::vec3 x,z,a,b;
        ChamberBasis(v,x,z);
        v.pos=point(v.pos);
        v.up=world*v.up;
        carver::ChamberBasis(v.up,0.f,a,b);
        x=-(world*x);
        v.yawDeg=glm::degrees(std::atan2(glm::dot(x,b),glm::dot(x,a)));
        for (auto& p:v.footprint) p.x=-p.x;
        std::reverse(v.footprint.begin(),v.footprint.end());
      } else {
        for (auto& p:v.points) p.pos=point(p.pos);
        if (axis!=1) for (auto& wall:v.wallPaths) {
          using Side=carver::PassageSide;
          if (wall.side==Side::Left) wall.side=Side::Right;
          else if (wall.side==Side::Right) wall.side=Side::Left;
          else {
            for (auto& p:wall.profile) p.x=1-p.x;
            std::reverse(wall.profile.begin(),wall.profile.end());
          }
        }
      }
    });
    return true;
  }

  // Stage the entire array. No partial clone or ID consumption on rejection.
  bool Repeat(LevelSelection& set,int count,glm::vec3 step,float degrees,glm::vec3 pivot,int axis,
              const std::vector<carver::SplineSample>& line={},bool follow=false,
              glm::vec2 offset={},bool closed=false) const {
    if (set.keys.empty() || count<1 || count>64 || !std::isfinite(degrees) ||
        !glm::all(glm::lessThan(glm::abs(step),glm::vec3(1.e5f)))) return false;
    auto span=LevelHierarchy{items.scene}.Descendants(set);
    if (span.keys.size()>4096u/size_t(count)) return false;
    size_t nodes=0,points=0;
    items.Visit([&](LevelKey k,const auto& v) {
      ++nodes;
      if (!span.Has(k)) return;
      if constexpr (requires {v.pathPoints;}) points+=v.pathPoints.size()+v.primitives.size();
      if constexpr (requires {v.footprint;}) points+=v.footprint.size();
      if constexpr (requires {v.points;}) points+=v.points.size();
    });
    if (nodes+span.keys.size()*count>4096 || points>65536u/size_t(count)) return false;
    auto scene=items.scene;
    auto layout=items.layout;
    LevelCommands edit{scene,layout};
    glm::vec3 up(0);
    up[axis]=1;
    LevelSelection last;
    for (int i=1;i<=count;++i) {
      last=set;
      if (!edit.Duplicate(last)) return false;
      auto turn=glm::mat3(glm::rotate(glm::mat4(1.f),glm::radians(degrees*float(i)),up));
      auto shift=step*float(i);
      if (!line.empty()) {
        const float u=float(i-1)/float(std::max(1,closed?count:count-1));
        const auto frame=carver::SplineAt(line,u*line.back().dist);
        shift=frame.p+frame.b*offset.x+frame.n*offset.y-pivot;
        if (follow) turn=glm::mat3(frame.b,frame.n,-frame.t);
        else turn=glm::mat3(1.f);
        if (!glm::all(glm::lessThan(glm::abs(shift),glm::vec3(1.e6f))) ||
            !(glm::determinant(turn)>.99f)) return false;
      }
      edit.TransformSet(last,pivot,shift,turn);
    }
    items.scene=std::move(scene);
    items.layout=std::move(layout);
    set=std::move(last);
    return true;
  }
};

}  // namespace cave
