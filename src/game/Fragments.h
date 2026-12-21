#pragma once
#include "Gameplay.h"
#include "EventLibrary.h"
#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <fstream>
#include <map>
#include <set>

namespace cave {
// Reuse the component registry and the existing graph serializer. Components
// in a fragment declare compatible binding targets and are never spawned.
inline void IdentifyNodes(ActorAsset& definition)
{
  std::set<uint64_t> seen;
  for (auto& graph:definition.logic.behaviors) for (auto& n:graph.nodes)
    while (!n.definitionNode || !seen.insert(n.definitionNode).second) n.definitionNode=NewComponentId();
}
struct FragmentLibrary {
  std::map<std::string,ActorAsset> assets;
  std::filesystem::path dir;
  explicit FragmentLibrary(std::filesystem::path folder=ProjectRoot()/"assets"/"fragments"):dir(folder) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir,ec),end; !ec && it!=end && assets.size()<256;it.increment(ec)) {
      auto path=it->path();
      auto id=path.stem().string();
      if (path.extension()!=".fragment" || !Safe(id) || it->file_size(ec)>262144) continue;
      try {
        auto asset=json::parse(std::ifstream(path)).get<ActorAsset>();
        // Assign deterministic IDs to definitions created before node identity existed.
        if (asset.logic.behaviors.size()==1) {
          auto& nodes=asset.logic.behaviors.front().nodes;
          for (size_t i=0;i<nodes.size();++i) if (!nodes[i].definitionNode) nodes[i].definitionNode=i+1;
        }
        if (Check(asset).empty()) {
          Events().Sync(asset);
          assets.emplace(id,std::move(asset));
        }
      } catch (const std::exception&) {}
    }
  }
  static bool Safe(const std::string& id) {
    return !id.empty() && id.size()<=24 && id.find_first_not_of("0123456789")==std::string::npos;
  }
  static std::string Check(const ActorAsset& asset) {
    if (asset.name.empty() || asset.name.size()>80 || asset.name.find('#')!=std::string::npos)
      return "Enter a fragment name (1 to 80 characters)";
    if (asset.components.size()>32 || asset.logic.variables.size()>32 || asset.logic.behaviors.size()!=1)
      return "A fragment has one graph, up to 32 requirements and 32 variables";
    auto& graph=asset.logic.behaviors.front();
    if (!graph.fragmentId.empty() || !graph.fragmentBase.empty()) return "Nested definition links are unsupported";
    if (graph.nodes.empty()) return "Add a function entry or event";
    for (auto& n:graph.nodes) {
      if (n.slotId || n.instanceId || !n.findName.empty() || (!n.targetAsset.empty() && n.op!=Operation::SpawnActor))
        return "Use component requirements instead of level references";
      if (n.op==Operation::Input && !n.binding.empty()) return "Expose a local input";
    }
    for (auto& v:asset.logic.variables)
      if (v.initialActor || v.slotId || v.initialComponent) return "Leave reference defaults unbound";
    return CheckBehavior(graph,asset);
  }
  std::string Save(const std::string& id,const ActorAsset& asset) {
    if (!Safe(id) || (!assets.contains(id) && assets.size()>=256)) return "Invalid ID or fragment limit";
    if (auto error=Check(asset);!error.empty()) return error;
    try {
      auto data=json(asset).dump(2);
      std::filesystem::create_directories(dir);
      if (data.size()>262144 || !WriteFileAtomic((dir/(id+".fragment")).string(),data))
        return "Cannot write fragment (256 KiB limit)";
      assets[id]=asset;
      return {};
    } catch (const std::exception& e) {return e.what();}
  }
};
inline FragmentLibrary& Fragments() {static FragmentLibrary library;return library;}

inline bool CompatiblePart(const Component& required,const Component& candidate) {
  if (ComponentType(required)!=ComponentType(candidate)) return false;
  auto* mesh=std::get_if<MeshPart>(&required);
  return !mesh || !mesh->triggerBox || std::get<MeshPart>(candidate).triggerBox;
}

inline std::string AttachFragment(ActorAsset& actor,const ActorAsset& definition,
    const std::string& id,const std::string& name,const std::vector<uint64_t>& bindings,bool asInline)
{
  if (auto issue=FragmentLibrary::Check(definition);!issue.empty()) return issue;
  if (actor.logic.behaviors.size()>=LogicBoard::maxBehaviors ||
      actor.logic.variables.size()+definition.logic.variables.size()>LogicBoard::maxVariables)
    return "Actor graph or variable budget reached";
  if (name.empty() || name.size()>80 || name.find('#')!=std::string::npos) return "Enter a valid attachment name";
  for (auto& g:actor.logic.behaviors) if (g.name==name) return "Use a unique attachment name";
  if (bindings.size()!=definition.components.size()) return "Choose every target";
  std::map<uint64_t,uint64_t> map;
  for (size_t i=0;i<bindings.size();++i) {
    auto& required=definition.components[i];
    auto found=std::find_if(actor.components.begin(),actor.components.end(),[&](auto& c){
      return ComponentId(c)==bindings[i] && CompatiblePart(required,c);
    });
    if (found==actor.components.end()) return "Bind "+ComponentName(required);
    map[ComponentId(required)]=bindings[i];
  }
  auto graph=definition.logic.behaviors.front();
  graph.name=name;graph.fragmentId=id;graph.inlineOnly=asInline;graph.privateVariables.clear();
  auto before=actor.logic.variables.size();
  for (auto v:definition.logic.variables) {
    auto previous=v.id;
    v.id=NewComponentId();
    v.name=name+"."+v.name;
    for (auto& existing:actor.logic.variables) if (existing.name==v.name) {
      actor.logic.variables.resize(before);
      return "Duplicate variable "+v.name;
    }
    map[previous]=v.id;
    graph.privateVariables.push_back(v.id);
    actor.logic.variables.push_back(std::move(v));
  }
  int entries=0;
  for (auto& n:graph.nodes) {
    if (map.contains(n.componentId)) n.componentId=map.at(n.componentId);
    if (IsVariable(n.op)) n.target=name+"."+n.target;
    if (n.op==Operation::Entry) {++entries;n.target=name;}
  }
  std::string issue=CheckBehavior(graph,actor);
  if (asInline && entries!=1) issue="Inline fragments require a Function Entry";
  if (!issue.empty()) {actor.logic.variables.resize(before);return issue;}
  json base;
  base["nodes"]=graph.nodes;
  base["wires"]=graph.wires;
  for (auto [source,destination]:map) base["bindings"][std::to_string(source)]=destination;
  for (size_t i=before;i<actor.logic.variables.size();++i) {
    auto& v=actor.logic.variables[i];
    base["variables"][std::to_string(v.id)]=v;
  }
  graph.fragmentBase=base.dump();
  if (graph.fragmentBase.size()>262144) {actor.logic.variables.resize(before);return "Fragment snapshot exceeds budget";}
  actor.logic.behaviors.push_back(std::move(graph));
  return {};
}
}

namespace cave {
// Compare individual leaves so overriding X still inherits a new Y.
inline void Inherit(json& next,const json& base,const json& local)
{
  if (local==base) return;
  if (next.is_object() && local.is_object() && base.is_object()) {
    for (auto it=next.begin();it!=next.end();++it)
      if (base.contains(it.key()) && local.contains(it.key()))
        Inherit(it.value(),base.at(it.key()),local.at(it.key()));
  } else if (next.is_array() && local.is_array() && base.is_array() &&
             next.size()==local.size() && base.size()==local.size()) {
    for (size_t i=0;i<local.size();++i) Inherit(next[i],base[i],local[i]);
  } else next=local;
}

inline std::string RefreshAttachment(ActorAsset& actor,size_t index,const ActorAsset& def)
{
  auto& old=actor.logic.behaviors[index];
  if (old.fragmentBase.empty()) {
    // Reconstruct legacy targets only when every corresponding node agrees.
    auto source=def.logic.behaviors.front();
    if (source.nodes.size()!=old.nodes.size() || json(source.wires)!=json(old.wires) ||
        def.logic.variables.size()!=old.privateVariables.size()) return "Legacy wiring differs. Kept local copy.";
    json legacy;
    std::map<uint64_t,uint64_t> mapping;
    for (size_t i=0;i<old.nodes.size();++i) {
      auto& n=source.nodes[i];
      auto& local=old.nodes[i];
      if (n.op!=local.op) return "Legacy node changed";
      local.definitionNode=n.definitionNode;
      if (n.componentId) {
        auto& target=mapping[n.componentId];
        if (target && target!=local.componentId) return "Ambiguous legacy target";
        target=local.componentId;
        n.componentId=target;
      }
      if (IsVariable(n.op)) n.target=old.name+"."+n.target;
      if (n.op==Operation::Entry) n.target=old.name;
    }
    for (size_t i=0;i<old.privateVariables.size();++i) {
      auto v=def.logic.variables[i];
      mapping[v.id]=old.privateVariables[i];
      v.id=old.privateVariables[i];
      v.name=old.name+"."+v.name;
      legacy["variables"][std::to_string(v.id)]=v;
    }
    for (auto [id,value]:mapping) legacy["bindings"][std::to_string(id)]=value;
    legacy["nodes"]=source.nodes;
    legacy["wires"]=source.wires;
    old.fragmentBase=legacy.dump();
  }
  if (old.fragmentBase.size()>262144) return "Invalid snapshot";
  auto base=json::parse(old.fragmentBase);
  if (base.at("wires")!=json(old.wires) || base.at("nodes").size()!=old.nodes.size())
    return "Local wiring changed. Kept local graph.";
  auto graph=def.logic.behaviors.at(0);
  graph.fragmentId=old.fragmentId;
  graph.inlineOnly=old.inlineOnly;
  graph.name=old.name;
  json next;
  std::map<uint64_t,uint64_t> targets;
  for (auto& c:def.components) {
    auto key=std::to_string(ComponentId(c));
    auto id=base["bindings"].value(key,uint64_t(0));
    auto& parts=actor.components;
    if (!id || std::none_of(parts.begin(),parts.end(),[&](auto& p){
        return ComponentId(p)==id && CompatiblePart(c,p);})) return "Rebind "+ComponentName(c);
    targets[ComponentId(c)]=id;
    next["bindings"][key]=id;
  }
  for (auto v:def.logic.variables) {
    auto key=std::to_string(v.id);
    auto id=base["bindings"].value(key,uint64_t(0));
    auto& vars=actor.logic.variables;
    auto found=std::find_if(vars.begin(),vars.end(),[&](auto& x){return x.id==id;});
    if (id && (found==vars.end() || found->type!=v.type ||
        std::find(old.privateVariables.begin(),old.privateVariables.end(),id)==old.privateVariables.end()))
      return "Variable binding changed";
    if (!id) id=NewComponentId();
    targets[v.id]=id;
    next["bindings"][key]=id;
    graph.privateVariables.push_back(id);
    v.id=id;
    v.name=graph.name+"."+v.name;
    auto k=std::to_string(id);
    json candidate=v;
    next["variables"][k]=candidate;
    if (found!=vars.end()) {
      Inherit(candidate,base.at("variables").at(k),json(*found));
      *found=candidate.get<BoardVariable>();
    } else {
      if (vars.size()>=LogicBoard::maxVariables) return "Variable budget reached";
      vars.push_back(v);
    }
  }
  for (auto id:old.privateVariables)
    if (std::find(graph.privateVariables.begin(),graph.privateVariables.end(),id)==graph.privateVariables.end())
      return "Definition removed a variable. Kept instance to protect references.";
  for (auto& n:graph.nodes) {
    if (targets.contains(n.componentId)) n.componentId=targets.at(n.componentId);
    if (IsVariable(n.op)) n.target=graph.name+"."+n.target;
    if (n.op==Operation::Entry) n.target=graph.name;
  }
  next["nodes"]=graph.nodes;
  next["wires"]=graph.wires;
  graph.fragmentBase=next.dump();
  if (graph.fragmentBase.size()>262144) return "Fragment snapshot exceeds budget";
  for (size_t i=0;i<old.nodes.size();++i) {
    auto& local=old.nodes[i];
    auto& original=base.at("nodes").at(i);
    if (json(local)==original) continue;
    auto node=std::find_if(graph.nodes.begin(),graph.nodes.end(),[&](auto& n){
      return n.definitionNode && n.definitionNode==local.definitionNode && n.op==local.op;
    });
    if (node==graph.nodes.end() || original.at("definitionNode")!=local.definitionNode)
      return "An overridden node changed or was removed. Kept instance.";
    json merged=*node;
    Inherit(merged,original,json(local));
    *node=merged.get<BehaviorNode>();
  }
  old=std::move(graph);
  return CheckBehavior(old,actor);
}

// Stage all changes before publishing. A failed rebind leaves every instance intact.
inline std::string RefreshFragments(ActorAsset& actor,const FragmentLibrary& library)
{
  Events().Sync(actor);
  if (std::none_of(actor.logic.behaviors.begin(),actor.logic.behaviors.end(),
      [](auto& g){return !g.fragmentId.empty();})) return {};
  try {
    auto staged=actor;
    for (size_t i=0;i<staged.logic.behaviors.size();++i) {
      auto& g=staged.logic.behaviors[i];
      if (g.fragmentId.empty()) continue;
      auto it=library.assets.find(g.fragmentId);
      if (it==library.assets.end()) return actor.name+" / "+g.name+" missing definition";
      if (auto issue=RefreshAttachment(staged,i,it->second);!issue.empty())
        return actor.name+" / "+g.name+" "+issue;
    }
    if (json(staged.logic)!=json(actor.logic)) {
      actor.logic=std::move(staged.logic);
      actor.needsMigration=true;
    }
    return {};
  } catch (const std::exception& e) {return actor.name+" / "+e.what();}
}
}
