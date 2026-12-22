#include "ModelDependencies.h"
#include <engine/scene/ModelUse.h>
#include <algorithm>
#include <map>

namespace cave {
namespace {
template<class SceneT,class Player,class Assets,class Visit>
void VisitModels(SceneT& scene,Player& player,Assets& actors,const std::string& preview,Visit visit)
{
  auto parts=[&](auto& actor) {
    for (auto& c:actor.components)
      if (auto* mesh=std::get_if<MeshPart>(&c);mesh && !mesh->model.empty()) visit(*mesh);
  };
  parts(player);
  for (auto& a:actors)
    if (a.name==preview || std::any_of(scene.actors.begin(),scene.actors.end(),
        [&](const auto& placed){return placed.asset==a.name;})) parts(a);
  for (auto& object:scene.objects) if (!object.model.empty()) visit(object);
  for (auto& rule:scene.scatter.rules) if (rule.enabled && !rule.model.empty()) visit(rule);
}
}

size_t ModelDependencies::Key(const Scene& scene,const ActorAsset& player,
                              const std::vector<ActorAsset>& actors,const std::string& preview)
{
  size_t key=CatalogGeneration();
  auto add=[&](const std::string& s){ key=key*16777619u ^ std::hash<std::string>{}(s); };
  for (auto& m:scene.models) { add(m.name); add(m.assetId); add(m.revision); }
  VisitModels(scene,player,actors,preview,[&](const auto& part){add(part.model);add(part.modelId);});
  return key;
}

std::string ModelDependencies::Resolve(Scene& scene,ActorAsset& player,std::vector<ActorAsset>& actors,
                                       const std::string& preview,bool retry)
{
  std::map<std::string,std::string> byName;
  bool indexed=false;
  std::string issue;
  if (retry) for (auto& m:scene.models) if (!m.mesh) m.attempted=false;
  VisitModels(scene,player,actors,preview,[&](auto& part){
    const auto* model=FindModel(scene,part.model);
    if (!part.modelId.empty()) {
      model=nullptr;
      for (auto& m:scene.models) if (m.assetId==part.modelId) {model=&m;break;}
    }
    if (model) {
      const auto prior=part.model;
      part.model=model->name;
      if (prior!=part.model && !ModelPlacementsFit(scene)) {
        part.model=prior;
        issue="Placement budget exceeded: "+model->name;
        return;
      }
      part.modelId=model->assetId;
      if (!model->Geometry()) issue="Missing mesh cache: "+model->name+" ("+model->revision+")";
      return;
    }
    std::string id=part.modelId;
    if (id.empty()) {
      if (!indexed) {
        for (const auto& key:ContentIndex()) try {
          const auto asset=ReadContent(key);
          auto [it,first]=byName.emplace(asset.model.name,key);
          if (!first) it->second.clear();
        } catch (const std::exception&) { /* unrelated broken manifest */ }
        indexed=true;
      }
      auto it=byName.find(part.model);
      if (it==byName.end() || it->second.empty()) {
        issue=(it==byName.end()?"Missing mesh: ":"Ambiguous mesh: ")+part.model;
        return;
      }
      id=it->second;
    }
    try {
      auto asset=ReadContent(id);
      std::string error;
      // AttachContent stages all slots and validates placement, texture pages
      // and total geometry before publishing either library.
      // Resolve an alias before checking the expanded placement budget.
      const auto prior=part.model;
      part.model=asset.model.name;
      if (AttachContent(scene,asset,error)) {
        part.model=asset.model.name;
        part.modelId=id;
        return;
      }
      part.model=prior;
      issue=part.model+" - "+error;
    } catch (const std::exception& e) {issue=part.model+" - "+e.what();}
    // A stale display name must never draw somebody else's asset.
    if (FindModel(scene,part.model)) part.model="missing/"+id;
  });
  return issue;
}
}
