#include "LevelMotion.h"
#include "Scene.h"
#include <algorithm>

namespace cave {
using Kind=LevelKind;

void ValidateLevelLinks(std::vector<LevelLink>& links,const std::set<LevelKey>& valid)
{
  std::set<LevelKey> seen;
  std::erase_if(links,[&](const LevelLink& r){
    return !valid.contains(r.key) || !seen.insert(r.key).second;
  });
  std::map<LevelKey,LevelKey> parents;
  std::map<uint32_t,int> groups;
  for (auto& r:links) {
    if (!valid.contains(r.parent)) r.parent={};
    int depth=0;
    for (auto p=r.parent;p;) {
      if (p==r.key || ++depth>128) {r.parent={};break;}
      auto it=parents.find(p);
      p=it==parents.end()?LevelKey{}:it->second;
    }
    parents[r.key]=r.parent;
    if (r.folder.size()>100) r.folder.clear();
    ++groups[r.group];
  }
  for (auto& r:links) {
    int depth=0;
    for (auto k=r.parent;k;k=parents[k])
      if (++depth>128) {r.parent={};parents[r.key]={};break;}
    if (groups[r.group]<2) r.group=0;
  }
  std::erase_if(links,[](auto& l){return !l.group && !l.parent && !l.prototype && l.folder.empty();});
}

void LevelMotion::Sort()
{
  order.clear();
  std::set<LevelKey> seen;
  auto visit=[&](auto& self,LevelKey key)->void {
    if (!seen.insert(key).second) return;
    const auto parent=nodes.at(key).parent;
    if (parent && nodes.contains(parent)) self(self,parent);
    order.push_back(key);
  };
  for (auto& [key,node]:nodes) visit(visit,key);
}

void LevelMotion::Build(const Scene& scene)
{
  runtime=false;
  nodes.clear();
  colliders.clear();
  std::set<LevelKey> wanted,valid;
  for (const auto& link:scene.organization) if (link.parent) {
    wanted.insert(link.key);
    wanted.insert(link.parent);
  }
  auto add=[&](LevelKey key,Transform t,bool movable) {
    if (!wanted.contains(key) && key.kind!=Kind::Actor) return;
    valid.insert(key);
    auto& n=nodes[key];
    n.pose=t;
    n.movable=movable;
    n.dynamic=movable && key.kind==Kind::Actor;
  };
  for (const auto& a:scene.actors) if (a.enabled)
    add({Kind::Actor,a.id},a.transform,a.mobility==Mobility::Movable);
  for (const auto& o:scene.objects)
    add({Kind::Object,o.id},o.transform,o.brushType==BrushType::Standalone && o.mobility==Mobility::Movable);
  for (const auto& l:scene.lights) add({Kind::Light,l.id},{l.position,l.rotationDeg},true);
  for (const auto& z:scene.render.fogZones) add({Kind::Fog,z.id},z.transform,true);
  for (const auto& p:scene.render.reflectionProbes) add({Kind::Reflection,p.id},p.transform,false);
  // Water has one place for as long as a level plays. It is known here so that what it holds stays linked and what
  // holds it can be told that it does not follow.
  for (const auto& w:scene.render.water.bodies) add({Kind::Water,w.id},{w.position,{0,w.turnDeg,0}},false);
  // Carver geometry is immutable in Play. Its children start in world space.
  for (auto k:wanted) if (k.Carver()) add(k,{},false);
  auto links=scene.organization;
  ValidateLevelLinks(links,valid);
  for (const auto& link:links) nodes.at(link.key).parent=link.parent;
  Sort();
  for (auto key:order) {
    auto& n=nodes.at(key);
    if (!n.parent) continue;
    const auto& p=nodes.at(n.parent);
    if (!n.movable || !UsableFrame(p.pose) || n.parent.Carver()) {
      n.blocked=p.dynamic || !UsableFrame(p.pose);
      n.parent={};
      continue;
    }
    n.offset=Relative(p.pose,n.pose);
    n.dynamic|=p.dynamic;
  }
}

bool LevelMotion::Moving(LevelKey key) const
{
  auto it=nodes.find(key);
  return it!=nodes.end() && it->second.dynamic;
}

Transform LevelMotion::World(LevelKey key,const Transform& authored) const
{
  auto it=nodes.find(key);
  return it==nodes.end()?authored:it->second.pose;
}

void LevelMotion::AppendLights(const std::vector<Light>& placed,std::vector<Light>& out,bool dynamic) const
{
  for (const auto& l:placed) {
    LevelKey key{Kind::Light,l.id};
    if (Moving(key)!=dynamic) continue;
    auto& light=out.emplace_back(l);
    if (dynamic && runtime) {
      const auto& pose=nodes.at(key).pose;
      light.position=pose.position;
      light.rotationDeg=pose.rotationDeg;
    }
  }
}

void LevelMotion::ApplyFog(RenderSettings& settings) const
{
  for (auto& zone:settings.fogZones)
    zone.transform=World({Kind::Fog,zone.id},zone.transform);
}

void LevelMotion::AppendBoxes(std::vector<MovingBox>& out) const
{
  for (const auto& [key,box]:colliders) out.push_back({key,0,ToMatrix(nodes.at(key).pose)*ToMatrix(box)});
}
} // namespace cave
