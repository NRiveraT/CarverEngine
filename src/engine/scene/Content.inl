// Included by ImportModel.inl inside namespace cave.
namespace modelio {
bool ContentId(const std::string& id) {
  return !id.empty() && id.size()<=20 && id.find_first_not_of("0123456789")==std::string::npos;
}
fs::path Catalog() { return ProjectRoot()/"assets"/"catalog"; }
fs::path Manifest(const std::string& id) {
  Require(ContentId(id),"Invalid project asset ID");
  return Catalog()/(id+".asset");
}
}

// Standalone material documents can be shared without loading a source model.
// Imported materials are forked on first save to avoid replacing a source slot.
namespace modelio {
fs::path MaterialPath(const std::string& id) {
  Require(ContentId(id),"Invalid material ID");
  return Catalog()/(id+".surface");
}
}

std::string NewContentId() {
  std::random_device random;
  std::string id;
  do {
    id=std::to_string((uint64_t(random())<<32)|random());
  } while (std::filesystem::exists(modelio::Manifest(id)) || std::filesystem::exists(modelio::MaterialPath(id)));
  return id;
}

bool SaveSurface(SurfaceMaterial& material,std::string& status) {
  using namespace modelio;
  try {
    SurfaceMaterial saved=material;
    if (!ContentId(saved.assetId)) saved.assetId=NewContentId();
    Require(!saved.name.empty() && saved.name.size()<=300,"Invalid material name");
    // Publishing a child must never publish or overwrite its parent implicitly.
    auto parent=saved.parentId;
    for (size_t depth=1;!parent.empty();++depth) {
      Require(depth<MaterialLibrary::maxChain && parent!=saved.assetId,"Invalid material parent chain");
      Require(ContentId(parent) && fs::exists(MaterialPath(parent)),"Save the parent first or detach this instance");
      parent=ReadSurface(parent).parentId;
    }
    auto path=MaterialPath(saved.assetId);
    auto text=json(saved).dump();
    Require(text.size()<=32768,"Material metadata exceeds 32 KiB");
    fs::create_directories(path.parent_path());
    Require(WriteFileAtomic(path.string(),text),"Could not publish material");
    // A source slot retains its original ID for model updates.
    if (material.assetId.empty()) material.assetId=saved.assetId;
    status=saved.assetId==material.assetId?"Material saved to project.":"Independent material saved. Source slot unchanged.";
    return true;
  } catch (const std::exception& e) {status=e.what();return false;}
}

SurfaceMaterial ReadSurface(const std::string& id) {
  auto m=json::parse(modelio::Read(modelio::MaterialPath(id),32768)).get<SurfaceMaterial>();
  modelio::Require(m.assetId==id && !m.name.empty(),"Invalid project material");
  return m;
}

bool UseSurface(MaterialLibrary& library,const std::string& id,std::string& status) {
  try {
    auto m=ReadSurface(id);
    auto next=library;
    // Load missing ancestors transactionally. Preserve level-local edits
    // to ancestors already present in the scene.
    std::vector<SurfaceMaterial> parents;
    auto parent=m.parentId;
    while (!parent.empty() && !next.Parent(parent)) {
      modelio::Require(parents.size()+1<MaterialLibrary::maxChain && parent!=id,"Invalid parent chain");
      parents.push_back(ReadSurface(parent));
      parent=parents.back().parentId;
    }
    for (auto p=parents.rbegin();p!=parents.rend();++p) {
      auto base=p->name;
      for (int suffix=2;std::any_of(next.entries.begin(),next.entries.end(),[&](auto& e){return e.name==p->name;});++suffix)
        p->name=base+" "+std::to_string(suffix);
      next.entries.push_back(*p);
    }
    auto it=std::find_if(next.entries.begin(),next.entries.end(),[&](auto& e){return e.assetId==id;});
    if (it!=next.entries.end()) {
      m.name=it->name;
      *it=m;
    } else {
      auto name=m.name;
      for (int suffix=2;std::any_of(next.entries.begin(),next.entries.end(),[&](auto& e){return e.name==m.name;});++suffix)
        m.name=name+" "+std::to_string(suffix);
      next.entries.push_back(m);
    }
    std::string issue;
    next.Effective(m,&issue);
    modelio::Require(issue.empty(),issue.c_str());
    auto pages=next.Pages();
    modelio::Require(!pages->overflow && pages->errors.empty(),"Missing map or level texture budget exceeded");
    library=std::move(next);
    status="Level material ready: "+m.name;
    return true;
  } catch (const std::exception& e) {status=e.what();return false;}
}

static ContentResult Convert(const std::filesystem::path& path,const std::string& name,float scale,const std::string& id,
                             bool analysis,ImportProgress& progress,int node,const PersonImport* person,bool leaveMoves) {
  ContentResult out;
  try {
    Scene isolated;
    out.asset.label=name;
    out.asset.selectedNode=node;
    out.asset.model.assetId=id;
    if (id.empty()) out.asset.model.assetId=NewContentId();
    modelio::Manifest(out.asset.model.assetId);
    if (!ConvertModel(isolated,path,name,scale,out.error,&out.asset,&progress,analysis,false,person,leaveMoves)) out.asset={};
  } catch (const std::exception& e) { out.error=e.what(); }
  return out;
}
ContentResult ConvertContent(const std::filesystem::path& path,const std::string& name,float scale,
                             const std::string& id,bool analysis,ImportProgress& progress,int node,bool leaveMoves) {
  return Convert(path,name,scale,id,analysis,progress,node,nullptr,leaveMoves);
}
ContentResult ConvertPerson(const std::filesystem::path& path,const std::string& name,const std::string& id,const RigSettings& settings,
                            BodyReport& report,ImportProgress& progress) {
  const PersonImport person{settings,report};
  return Convert(path,name,1,id,false,progress,-1,&person,true);
}

std::vector<std::string> ContentIndex(bool surfaces) {
  namespace fs=std::filesystem;
  std::vector<std::string> result;
  std::error_code ec;
  for (fs::directory_iterator i(modelio::Catalog(),ec),end;!ec && i!=end;i.increment(ec)) {
    auto path=i->path();
    if (path.extension()==(surfaces?".surface":".asset") && modelio::ContentId(path.stem().string()))
      result.push_back(path.stem().string());
  }
  std::sort(result.begin(),result.end());
  return result;
}

ContentAsset ReadContent(const std::string& id) {
  using namespace modelio;
  auto bytes=Read(Manifest(id),2*MiB);
  auto asset=json::parse(bytes).get<ContentAsset>();
  Require(asset.version==1 && asset.model.assetId==id && ContentId(asset.model.revision) &&
          !asset.model.name.empty() && asset.model.name.size()<=128 &&
          !asset.materials.empty() && asset.materials.size()<=64 &&
          asset.model.slots.size()==asset.materials.size() && asset.nodes.size()<=4096 &&
          asset.textures.size()<=256,"Malformed or unsupported asset manifest");
  return asset;
}

ContentResult AttachAnimation(const std::filesystem::path& path,const std::string& assetId,ImportProgress& progress) {
  ContentResult out;
  try {
    Scene isolated;
    out.asset=ReadContent(assetId);
    out.clipBaseRevision=out.asset.model.revision;
    ConvertModel(isolated,path,out.asset.model.name,1,out.error,&out.asset,&progress,false,true);
  } catch (const std::exception& e) {out.error=e.what();}
  return out;
}

static std::atomic<size_t> catalogGeneration{1};
size_t CatalogGeneration() {return catalogGeneration.load();}
bool PublishContent(const ContentAsset& asset,std::string& error) {
  using namespace modelio;
  try {
    auto path=Manifest(asset.model.assetId);
    Require(!asset.label.empty() && asset.label.size()<=128 && asset.model.Geometry(),"Invalid asset or missing mesh cache");
    auto text=json(asset).dump();
    Require(text.size()<=2*MiB,"Asset manifest exceeds 2 MiB");
    fs::create_directories(path.parent_path());
    Require(WriteFileAtomic(path.string(),text),"Cannot publish project asset");
    ++catalogGeneration;
    error.clear();
    return true;
  } catch (const std::exception& e) {error=e.what(); return false;}
}

// Work on a copy of the two libraries only. Never modify an open scene from
// a worker. Save the prior slot assignments and edited materials by identity.
bool AttachContent(Scene& scene,const ContentAsset& asset,std::string& status,bool preserve) {
  using namespace modelio;
  try {
    auto next=asset.model;
    Require(ContentId(next.assetId) && next.Geometry() && next.slots.size()==asset.materials.size(),
            "Missing or damaged model revision");
    auto old=std::find_if(scene.models.begin(),scene.models.end(),[&](auto& m){
      return m.assetId==next.assetId;
    });
    auto library=scene.materials;
    Require(old!=scene.models.end() || scene.models.size()<levelModels,"The level has more than 4096 models");
    if (old!=scene.models.end()) next.name=old->name;
    size_t remaining=levelBytes;
    for (auto& other:scene.models) {
      if (other.assetId==next.assetId) continue;
      Require(other.name!=next.name,"A different model already uses that level name");
      Require(ContentId(other.revision),"Invalid model revision");
      std::error_code ec;
      const auto bytes=ResidentBytes(Revision(other.revision),ec);
      if (ec) continue; // not made on this computer yet
      Require(bytes<=remaining,"The models of the level need more than 4 GB");
      remaining-=bytes;
    }
    Require(ResidentBytes(Revision(next.revision))<=remaining,"The models of the level need more than 4 GB");
    Require(ModelPlacementsFit(scene,&next),"Updated model exceeds placement limits");

    for (size_t i=0;i<next.slots.size();i++) {
      auto& binding=next.slots[i];
      const auto& src=asset.materials[i];
      auto m=src.surface;
      if (!m.alphaImported) {
        m.alphaImported=true;
        m.alphaMask=src.alpha=="MASK";
        m.alphaCutoff=src.cutoff;
        m.textureOpacity=src.alpha=="BLEND";
      }
      Require(src.key==binding.key && m.assetId==next.assetId+"/"+src.key,"Invalid slot dependency");
      auto found=std::find_if(library.entries.begin(),library.entries.end(),[&](auto& e){return e.assetId==m.assetId;});
      if (found==library.entries.end()) {
        for (auto& e:library.entries) Require(e.name!=m.name,"Material name conflict. Rename the level material.");
        library.entries.push_back(m);
      } else {
        m.name=found->name;
        if (!found->alphaImported) {
          found->alphaImported=true;
          found->alphaMask=m.alphaMask;
          found->alphaCutoff=m.alphaCutoff;
          found->textureOpacity=m.textureOpacity;
        }
        if (preserve && old!=scene.models.end() && !old->completeMaps) {
          // Upgrade a snapshot that dropped bindings under the former 12-map policy.
          if (found->normalMap.empty()) found->normalMap=m.normalMap;
          if (found->ormMap.empty()) found->ormMap=m.ormMap;
          if (found->emissionMap.empty()) found->emissionMap=m.emissionMap;
          if (found->baseMap.empty() && !m.baseMap.empty()) {
            if (glm::length(found->baseColor.rgb-m.baseColor.rgb*src.average)<1e-4f)
              found->baseColor=m.baseColor;
            found->baseMap=m.baseMap;
          }
        }
        if (!preserve) {
          *found=m;
        }
      }
      binding.material=m.name;
      if (old!=scene.models.end() && preserve) {
        for (auto& prior:old->slots) if (prior.key==binding.key) binding.material=prior.material;
      }
    }
    // Every admitted map gets a resident mip tail. Refuse overflow rather
    // than silently clearing a normal, ORM or emission reference.
    auto pages=library.Pages();
    Require(!pages->overflow && pages->errors.empty(),"Texture page budget or decode failure. Level unchanged.");
    next.completeMaps=true;
    status="Ready to place. "+std::to_string(pages->names.size())+"/96 texture previews.";
    if (old==scene.models.end()) scene.models.push_back(std::move(next));
    else *old=std::move(next);
    scene.materials=std::move(library);
    return true;
  } catch (const std::exception& e) {status=e.what();return false;}
}
