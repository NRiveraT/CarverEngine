#pragma once
#include "LevelSelection.h"
#include <engine/scene/LevelMotion.h>
#include <set>

namespace cave {
// One optional record per edited item. Folders do not own transforms and
// changing a link never modifies Scene::objects or the Carver operation list.
struct LevelHierarchy {
  Scene& scene;
  const LevelLink* Find(LevelKey k) const {
    for (auto& link:scene.organization) if (link.key==k) return &link;
    return nullptr;
  }
  LevelLink& Edit(LevelKey k) {
    for (auto& link:scene.organization) if (link.key==k) return link;
    return scene.organization.emplace_back(LevelLink{k});
  }
  LevelKey Parent(LevelKey k) const {
    const auto* link=Find(k);
    return link?link->parent:LevelKey{};
  }
  void Validate(carver::Layout& layout) {
    std::set<LevelKey> valid;
    LevelItems{scene,layout}.Visit([&](LevelKey k,auto&){valid.insert(k);});
    ValidateLevelLinks(scene.organization,valid);
  }
  void Compact() {
    std::erase_if(scene.organization,[](const auto& l){return !l.group && !l.parent && !l.prototype && l.folder.empty();});
  }
  bool ParentTo(const LevelSelection& set,LevelKey parent) {
    auto links=scene.organization;
    for (auto k:set.keys) {
      int depth=0;
      for (auto p=parent;p;p=Parent(p))
        if (p==k || ++depth>128) {scene.organization=std::move(links);return false;}
      Edit(k).parent=parent;
    }
    Compact();
    return true;
  }
  LevelSelection Descendants(LevelSelection set) const {
    std::map<LevelKey,std::vector<LevelKey>> children;
    for (auto& r:scene.organization) if (r.parent) children[r.parent].push_back(r.key);
    std::set<LevelKey> visited(set.keys.begin(),set.keys.end());
    for (size_t i=0;i<set.keys.size();i++) {
      auto it=children.find(set.keys[i]);
      if (it!=children.end()) for (auto child:it->second)
        if (visited.insert(child).second) set.keys.push_back(child);
    }
    return set;
  }
  uint32_t NewGroup() const {
    std::set<uint32_t> used;
    for (auto& r:scene.organization) used.insert(r.group);
    uint32_t id=1;
    while (used.contains(id)) ++id;
    return id;
  }
  void Group(const LevelSelection& set,bool release) {
    if (!release && set.keys.size()<2) return;
    auto id=release?0:NewGroup();
    for (auto k:set.keys) Edit(k).group=id;
    Compact();
  }
  void Pick(LevelSelection& set,LevelKey key,bool add,bool toggle) const {
    auto* r=Find(key);
    if (!r || !r->group) {set.Pick(key,add,toggle);return;}
    bool remove=toggle && set.Has(key);
    if (!toggle && !add) set.keys.clear();
    for (auto& other:scene.organization) if (other.group==r->group) {
      if (remove) std::erase(set.keys,other.key);
      else set.Pick(other.key,true);
    }
    if (!remove) set.Pick(key,true);
  }
  void CloneLinks(const std::map<LevelKey,LevelKey>& ids) {
    const auto originals=scene.organization;
    std::map<uint32_t,uint32_t> groups;
    for (auto& r:originals) if (ids.contains(r.key)) {
      auto copy=r;
      copy.key=ids.at(r.key);
      if (ids.contains(r.parent)) copy.parent=ids.at(r.parent);
      if (ids.contains(r.prototype)) copy.prototype=ids.at(r.prototype);
      if (r.group) {
        if (!groups.contains(r.group)) groups[r.group]=NewGroup();
        copy.group=groups[r.group];
      }
      scene.organization.push_back(copy);
    }
  }
};
}
