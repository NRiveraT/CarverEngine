// Model conversion owns no editor pointers. A completed job publishes on
// the UI thread and only attaches to the level that initiated the request.
#include "MeshPreview.inl"
struct ContentBrowser {
  MeshPreview preview;
  std::string textureKey;
  bool focusTexture=false,newFragment=false,newEvent=false;
  enum Kind { All, Mesh, Material, Texture, Actor, Level, Board, Fragment, EventAsset, Favorite, LevelMaterials };
  struct Entry {
    Kind kind;
    std::string label,key;
    int index=-1;
    bool skeletal=false;
  };
  std::vector<Entry> catalog;
  std::set<std::string> favorites;
  std::vector<std::string> levels;
  std::string source,name,id,target,previousLabel,selection,focusMesh,editName,details;
  float scale=1, size=104, materialSize=36;
  int node=-1;
  bool advanced=false,analysis=false,initialized=false,ready=false,preserve=true;
  bool pickQuick=false,focusEditor=false;
  std::string animationTarget;
  Kind folder=All;
  ImGuiTextFilter filter;
  ImportProgress progress;
  std::future<ContentResult> task;
  ContentAsset report;
  void Refresh(App& app,std::string& status) {
    catalog.clear();levels.clear();
    initialized=true;
    for (bool material:{false,true}) for (auto& key:ContentIndex(material)) {
      try {
        if (material) catalog.push_back({Material,ReadSurface(key).name,key});
        else {
          auto a=ReadContent(key);
          std::ifstream file(ProjectRoot()/"assets"/"imported"/(a.model.revision+".cmesh"),std::ios::binary);
          uint32_t tag=0;
          file.read(reinterpret_cast<char*>(&tag),sizeof(tag));
          catalog.push_back({Mesh,a.label,key,-1,tag==0x324d5643});
        }
      } catch (const std::exception& e) {status=e.what();}
    }
    std::error_code ec;
    namespace fs=std::filesystem;
    auto path=fs::path(app.options.scenePath).parent_path();
    for (fs::directory_iterator i(path,ec),end;!ec && i!=end;i.increment(ec)) {
      auto file=i->path().filename().string();
      if (file.ends_with(".scene.json")) levels.push_back(file.substr(0,file.size()-11));
    }
  }
  void Browse(bool quick) {
    animationTarget.clear();
    pickQuick=quick;
    static const SDL_DialogFileFilter types[]={{"glTF 2.0","gltf;glb"}};
    {std::lock_guard lock(picker.mutex);picker.open=true;}
    SDL_ShowOpenFileDialog(PickedModel,nullptr,nullptr,types,1,nullptr,false);
  }
  void Reset() {
    id.clear();previousLabel.clear();source.clear();name.clear();
    scale=1;node=-1;ready=false;preserve=true;
  }
  void Start(App& app,bool scan,std::string& status) {
    if (task.valid()) return;
    target=app.options.scenePath;
    analysis=scan;ready=false;report={};
    progress.cancel=false;progress.percent=0;
    status.clear();
    try {
      task=std::async(std::launch::async,ConvertContent,std::filesystem::path(source),name,scale,id,
                      analysis,std::ref(progress),analysis?-1:node,false);
    } catch (const std::exception& e) {status=e.what();}
  }
  void Poll(App& app,std::string& status) {
    std::string picked;
    {std::lock_guard lock(picker.mutex);picked.swap(picker.picked);}
    if (!picked.empty() && !animationTarget.empty()) {
      auto key=std::exchange(animationTarget,{});
      target=app.options.scenePath;
      analysis=false;
      preserve=true;
      previousLabel.clear();
      progress.cancel=false;
      progress.percent=0;
      status="Importing animation...";
      try {
        task=std::async(std::launch::async,AttachAnimation,std::filesystem::path(picked),key,std::ref(progress));
      } catch (const std::exception& e) { status=e.what(); }
      return;
    }
    if (!picked.empty()) {
      source=picked;
      if (id.empty()) name=std::filesystem::path(source).stem().string();
      if (pickQuick) {
        // Picking the same source again refreshes the existing asset.
        for (auto& row:catalog) if (row.kind==Mesh) {
          try {
            auto a=ReadContent(row.key);
            std::error_code ec;
            if (a.selectedNode<0 && std::filesystem::equivalent(a.model.source,source,ec)) {
              id=row.key;name=a.model.name;previousLabel=row.label;scale=a.model.scale;break;
            }
          } catch (const std::exception&) {}
        }
        if (id.empty()) {
          auto stem=name;
          for (int n=2;FindModel(app.scene,name) || std::any_of(catalog.begin(),catalog.end(),
               [&](auto& row){return row.label==name;});n++) name=stem+" "+std::to_string(n);
        }
        Start(app,false,status);
      }
    }
    if (!task.valid() || task.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready) return;
    try {
      auto result=task.get();
      if (progress.cancel) {status="Import cancelled.";return;}
      if (!result.error.empty()) {status=result.error;return;}
      report=std::move(result.asset);
      if (analysis) {ready=true;return;}
      if (!previousLabel.empty()) report.label=previousLabel;
      bool same=target==app.options.scenePath;
      // Only advance the pinned mesh revision. Keep level materials and collision intact.
      if (!result.clipBaseRevision.empty()) {
        auto& models=app.scene.models;
        auto current=std::find_if(models.begin(),models.end(),[&](const auto& m){
          return m.assetId==report.model.assetId;
        });
        bool pinned=same && current!=models.end() && current->revision==result.clipBaseRevision;
        if (pinned) {
          Scene check;
          check.models=models;
          check.objects=app.scene.objects;
          check.materials=app.scene.materials;
          if (!AttachContent(check,report,status,true)) {report={};return;}
        }
        if (!PublishContent(report,status)) {report={};return;}
        if (pinned) {
          current->revision=report.model.revision;
          current->mesh=report.model.mesh;
          current->attempted=report.model.attempted;
        }
        status=pinned ? "Animation imported. Save the level to retain the new clips." :
          "Animation imported to project. Existing level revisions kept.";
        report={};
        Refresh(app,status);
        return;
      }
      // Validate the prospective level before replacing any manifest.
      Scene staged;
      if (same) {
        staged.models=app.scene.models;
        staged.objects=app.scene.objects;
        staged.materials=app.scene.materials;
        if (!AttachContent(staged,report,status,preserve)) {report={};return;}
      }
      if (!PublishContent(report,status)) {report={};return;}
      if (same) {
        app.scene.models.swap(staged.models);
        app.scene.materials=std::move(staged.materials);
        app.MarkCollisionDirty();
      }
      selection=report.model.assetId;
      status=report.label+(same?" imported. Drag into the viewport to place.":" imported to project. Active level changed.");
      if (report.masked) status+=" Alpha settings imported.";
      report={};filter.Clear();folder=Mesh;package.clear();Refresh(app,status);
    } catch (const std::exception& e) {status=e.what();}
  }
  void Reimport(App& app,const std::string& key,bool options,std::string& status) {
    auto a=ReadContent(key);
    id=key; previousLabel=a.label;name=a.model.name;source=a.model.source;
    scale=a.model.scale;node=a.selectedNode;preserve=true;
    if (options) advanced=true; else Start(app,false,status);
  }
  void Toolbar(App& app,std::string& status,MaterialBrowser& editor) {
    bool busy;
    {std::lock_guard lock(picker.mutex);busy=picker.open;}
    if (ImGui::Button("+ Event")) newEvent=true;
    ImGui::SameLine();
    if (ImGui::Button("+ Fragment")) newFragment=true;
    ImGui::SameLine();
    if (ImGui::Button("+ States")) BoardEditor().Open(app,{});
    ImGui::SetItemTooltip("Which move a person plays when");
    ImGui::SameLine();
    if (ImGui::Button("+ Material")) {
      auto& m=NewMaterial(app.scene.materials);
      selection=m.assetId;
      folder=Material; package.clear(); filter.Clear();
    }
    ImGui::SetItemTooltip("Create a level material and open it for editing");
    ImGui::SameLine();
    ImGui::BeginDisabled(task.valid() || busy || ready);
    if (ImGui::Button("Import")) {Reset();Browse(true);}
    ImGui::SetItemTooltip("Import a GLB or glTF into the project.");
    ImGui::SameLine();
    if (ImGui::Button("Options...")) {Reset();advanced=true;}
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) Refresh(app,status);
    ImGui::SameLine();
    filter.Draw("Search",155);
    if (advanced) {advanced=false; ImGui::OpenPopup("Import options");}
    if (ImGui::BeginPopupModal("Import options",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::BeginDisabled(busy);
      if (ImGui::Button("Browse...")) Browse(false);
      ImGui::SameLine();ImGui::InputText("File",&source);
      ImGui::BeginDisabled(!id.empty());
      ImGui::InputText("Name",&name);
      ImGui::EndDisabled();
      ImGui::DragFloat("Scale",&scale,.01f,.0001f,10000.f);
      if (!id.empty()) ImGui::Checkbox("Keep level overrides",&preserve);
      ImGui::BeginDisabled(source.empty() || name.empty());
      if (ImGui::Button("Inspect nodes")) {Start(app,true,status);ImGui::CloseCurrentPopup();}
      ImGui::SameLine();
      if (ImGui::Button("Import")) {Start(app,false,status);ImGui::CloseCurrentPopup();}
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (ImGui::Button("Back")) ImGui::CloseCurrentPopup();
      ImGui::EndDisabled();
      ImGui::EndPopup();
    }
    if (ready) {
      ImGui::Text("%zu vertices / %zu triangles / %zu images",report.vertices,report.indices/3,report.images);
      if (ImGui::BeginCombo("Selection",node>=0 && node<int(report.nodes.size()) ? report.nodes[node].name.c_str():"Whole scene")) {
        if (ImGui::Selectable("Whole scene",node<0)) node=-1;
        for (int i=0;i<int(report.nodes.size());i++) {
          auto& n=report.nodes[i];
          if (!n.active || n.mesh<0) continue;
          ImGui::PushID(i);
          if (ImGui::Selectable(n.name.c_str(),node==i)) node=i;
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      if (ImGui::Button("Import selection")) Start(app,false,status);
      ImGui::SameLine();
      if (ImGui::Button("Discard")) {ready=false;report={};}
    }
    if (task.valid()) {
      ImGui::ProgressBar(progress.percent.load()/100.f,{220,0},analysis?"Inspecting":"Importing textures and geometry");
      ImGui::SameLine();
      if (ImGui::Button("Cancel")) progress.cancel=true;
    } else if (!status.empty()) {
      ImGui::TextWrapped("%s",status.c_str());
    }
  }

  static const char* Layer(const MaterialLibrary& library,const SurfaceMaterial& material) {
    auto matches=[&](const std::string& value) {
      return MatchesLevelMaterial(material,value);
    };
    if (matches(library.rock)) return "Terrain base";
    if (library.cliff.enabled && matches(library.cliff.material)) return "Cliff faces";
    if (library.snow.enabled && matches(library.snow.material)) return "Snow cover";
    return nullptr;
  }
  void EditMaterial(MaterialLibrary& library,const Entry& e,std::string& status) {
    if (e.index>=0) Surfaces().Edit(library.entries[e.index].name);
    else if (UseSurface(library,e.key,status)) {
      if (const auto* found=library.Parent(e.key)) Surfaces().Edit(found->name);
    }
  }
  std::vector<Entry> Entries(App& app) {
    auto list=catalog;
    auto& scene=app.scene;
    auto merge=[&](Kind kind,const std::string& key,const std::string& name,int index) {
      for (auto& e:list) if (e.kind==kind && e.key==key && e.index<0) {
        e.index=index;
        if (kind==Material) e.label=name; // The level copy can have a different name.
        return;
      }
      list.push_back({kind,name,key,index});
    };
    int i=0;
    for (auto& m:scene.models) merge(Mesh,m.assetId.empty()?"mesh/"+m.name:m.assetId,m.name,i++);
    i=0;
    for (auto& m:scene.materials.entries)
      merge(Material,m.assetId.empty()?"material/"+m.name:m.assetId,m.name,i++);
    if (auto pages=scene.materials.cached) {
      for (int j=0;j<int(pages->names.size());j++) {
        auto& key=pages->names[j];
        std::string label=std::filesystem::path(key.substr(2)).filename().string();
        for (auto& m:scene.materials.entries) {
          std::string path=key.substr(2);
          const char* channel=m.baseMap==path?"Base":m.normalMap==path?"Normal":m.ormMap==path?"ORM":m.emissionMap==path?"Emit":nullptr;
          if (channel) {label=std::string(channel)+" "+m.name.substr(m.name.rfind('/')+1);break;}
        }
        list.push_back({Texture,label,key,j});
      }
    }
    list.push_back({Actor,app.playerAsset.name,"actor/player",-1});
    for(int j=0;j<int(app.actorAssets.size());j++) {
      auto& a=app.actorAssets[j];
      list.push_back({Actor,a.name,"actor/"+a.name,j});
    }
    for (auto& [id,e]:Events().entries) list.push_back({EventAsset,e.name,"event/"+id});
    for (auto& [id,b]:Fragments().assets) list.push_back({Fragment,b.name,"fragment/"+id});
    for (auto& [id,b]:Boards().entries) list.push_back({Board,b.name,"board/"+id});
    for(auto& level:levels) list.push_back({Level,level,"level/"+level});
    if (folder==LevelMaterials || (folder==Material && package.empty())) {
      // The current level stays above reusable project copies, with the
      // actual terrain layers at the top even after a project rename.
      auto end=std::stable_partition(list.begin(),list.end(),[](const Entry& e) {
        return e.kind==Material && e.index>=0;
      });
      std::stable_partition(list.begin(),end,[&](const Entry& e) {
        return Layer(scene.materials,scene.materials.entries[e.index])!=nullptr;
      });
    }
    return list;
  }

  static void Thumbnail(Scene& scene,const Entry& e,ImVec2 p,float w) {
    auto* dl=ImGui::GetWindowDrawList();
    auto point=[&](float x,float y){return ImVec2(p.x+w*x,p.y+w*y);};
    dl->AddRectFilled(p,point(1,1),IM_COL32(21,27,34,255),5);
    if (e.index>=0 && e.kind==Mesh && scene.models[e.index].mesh) {
      const auto& asset=scene.models[e.index];
      auto& mesh=*asset.mesh;
      glm::vec3 lo(1e10f),hi(-1e10f);
      for(auto& s:asset.slots) {lo=glm::min(lo,s.lo);hi=glm::max(hi,s.hi);}
      if (glm::length(hi-lo)<.0001f) {
        for(size_t i=0;i<mesh.vertices.size();i+=1+mesh.vertices.size()/512) {
          lo=glm::min(lo,mesh.vertices[i].position);hi=glm::max(hi,mesh.vertices[i].position);
        }
      }
      auto project=[&](size_t k){
        auto v=(mesh.vertices[mesh.indices[k]].position-(lo+hi)*.5f)/std::max(.001f,glm::length(hi-lo));
        return point(.5f+.76f*v.x-.42f*v.z,.5f-.81f*v.y+.18f*v.x+.31f*v.z);
      };
      dl->PushClipRect(p,point(1,1),true);
      for(size_t k=0;k+2<mesh.indices.size();k+=3*(1+mesh.indices.size()/1200)) {
        auto a=project(k),b=project(k+1),c=project(k+2);
        dl->AddTriangleFilled(a,b,c,IM_COL32(120,180,199,155));
        dl->AddLine(a,b,IM_COL32(180,225,237,165));
      }
      dl->PopClipRect();
    } else if (e.index>=0 && (e.kind==Material || e.kind==Texture)) {
      auto pages=scene.materials.cached;
      glm::vec3 tint(1);
      int layer=e.index;
      if (e.kind==Material) {
        auto m=scene.materials.Effective(scene.materials.entries[e.index]);
        tint=m.baseColor.rgb;
        layer=pages?pages->Find(m.baseMap,true):-1;
      }
      constexpr int n=16;
      for(int y=0;y<n;y++) for(int x=0;x<n;x++) {
        glm::vec2 uv((x+.5f)/n,(y+.5f)/n);
        glm::vec3 c=tint;
        if (pages && layer>=0) c*=pages->Sample(layer,uv);
        if (e.kind==Material) {
          auto q=(uv-.5f)*2.3f;
          float z=1-glm::dot(q,q);
          if(z<=0) continue;
          c*=.16f+std::max(0.f,glm::dot(glm::vec3(q,std::sqrt(z)),glm::vec3(-.45f,-.6f,.65f)));
        }
        if (e.kind==Material || IsColorPage(e.key)) c=glm::sqrt(glm::max(c,glm::vec3(0)));
        auto a=point(float(x)/n,float(y)/n),b=point(float(x+1)/n,float(y+1)/n);
        dl->AddRectFilled(a,{b.x+.35f,b.y+.35f},ImGui::GetColorU32({c.r,c.g,c.b,1}));
      }
    } else {
      auto icon=e.kind==Actor?ICON_LC_GAMEPAD_2:e.kind==Mesh?ICON_LC_BOX:e.kind==Level?ICON_LC_MOUNTAIN:ICON_LC_LIGHTBULB;
      dl->AddText(ImGui::GetFont(),w*.38f,point(.31f,.31f),IM_COL32(129,196,202,255),icon);
    }
  }
  void Context(App& app,const Entry& e,std::string& status) {
    if (!ImGui::BeginPopupContextItem()) return;
    auto& scene=app.scene;
    try {
      if (ImGui::MenuItem(favorites.contains(e.key)?"Remove favorite":"Favorite")) {
        if (!favorites.erase(e.key)) favorites.insert(e.key);
      }
      if (e.kind==Mesh && !e.key.starts_with("mesh/")) {
        if (ImGui::MenuItem("Reimport",nullptr,false,!task.valid())) Reimport(app,e.key,false,status);
        if (ImGui::MenuItem("Reimport options",nullptr,false,!task.valid())) Reimport(app,e.key,true,status);
        if (ImGui::MenuItem("Copy source path")) ImGui::SetClipboardText(ReadContent(e.key).model.source.c_str());
        if (ImGui::MenuItem("Open source folder")) {
          auto dir=std::filesystem::path(ReadContent(e.key).model.source).parent_path();
          if (std::filesystem::is_directory(dir)) SDL_OpenURL(("file:///"+dir.generic_string()).c_str());
        }
        if (ImGui::MenuItem("Rename...")) {renameKey=e.key;editName=e.label;}
        if (ImGui::MenuItem("Duplicate")) {
          auto a=ReadContent(e.key);
          a.model.assetId=NewContentId();
          a.label+=" copy "+a.model.assetId.substr(0,4);
          a.model.name=a.label;
          for (size_t i=0;i<a.materials.size();i++) {
            auto& d=a.materials[i];
            d.surface.assetId=a.model.assetId+"/"+d.key;
            a.model.slots[i].material=d.surface.name=a.label+" / "+d.key;
          }
          if (PublishContent(a,status)) initialized=false;
        }
      }
      if (e.kind==Material) {
        if (ImGui::MenuItem("Edit material")) EditMaterial(scene.materials,e,status);
        if (ImGui::MenuItem("Create material instance")) {
          auto& library=scene.materials;
          if (e.index>=0) CreateInstance(library,library.entries[e.index]);
          else if (UseSurface(library,e.key,status)) CreateInstance(library,library.entries.back());
        }
        if (ImGui::MenuItem("Duplicate")) {
          auto m=e.index<0?ReadSurface(e.key):scene.materials.entries[e.index];
          m.assetId=NewContentId();
          m.name+=" copy "+m.assetId.substr(0,4);
          if (SaveSurface(m,status)) initialized=false;
        }
        if (ImGui::MenuItem(e.index<0 ? "Rename project material..." : "Rename in level...")) {renameKey=e.key;editName=e.label;}
      }
      if (ImGui::MenuItem("Inspect references")) {
        inspectTexture=-1;
        details=e.label+"   /   level references";
        if (e.kind==Mesh && e.index>=0) {
          auto& m=scene.models[e.index];
          for (auto& o:scene.objects) if(o.model==m.name) details+="\nPlaced on "+o.name;
          for (auto& slot:m.slots) details+="\n"+slot.key+"  >  "+slot.material;
        }
        if (e.kind==Material && e.index>=0) {
          auto& selected=scene.materials.entries[e.index];
          auto uses=[&](const std::string& ref){return MatchesLevelMaterial(selected,ref);};
          if (!selected.assetId.empty()) for (auto& child:scene.materials.entries)
            if (child.parentId==selected.assetId) details+="\nInstance / "+child.name;
          if (auto role=Layer(scene.materials,selected)) details+="\n"+std::string(role);
          for (auto& stamp:scene.rockPaint) if (uses(stamp.materialId)) {
            details+="\nTerrain paint";
            break;
          }
          for (auto& rule:scene.scatter.rules) if (uses(rule.material)) details+="\nScatter / "+rule.model;
          for(auto& m:scene.models) for(auto& slot:m.slots) if(uses(slot.material)) details+="\n"+m.name+" / "+slot.key;
          for(auto& o:scene.objects) {
            if(uses(o.material)) details+="\n"+o.name;
            for(int f=0;f<6;f++) if(uses(o.faceMaterials.At(f))) details+="\n"+o.name+" / face "+std::to_string(f);
            for(auto& slot:o.overrides) if(uses(slot.material)) details+="\n"+o.name+" / "+slot.key;
          }
        }
        if(e.kind==Texture) for(auto& entry:scene.materials.entries) {
          auto m=scene.materials.Effective(entry);
          auto path=e.key.substr(2);
          if(m.baseMap==path || m.normalMap==path || m.ormMap==path || m.emissionMap==path) details+="\n"+m.name;
        }
      }
    } catch (const std::exception& ex) {status=ex.what();}
    ImGui::EndPopup();
  }
  std::string renameKey,package;
  int inspectTexture=-1;

  void Draw(App& app,std::string& status,MaterialBrowser& editor,LiveEditor& owner,bool& dragging,bool& openLevel) {
    if (!initialized) Refresh(app,status);
    Toolbar(app,status,editor);
    auto& scene=app.scene;
    auto entries=Entries(app);
    if (std::exchange(newEvent,false)) owner.openEvent="new";
    if (std::exchange(newFragment,false)) owner.openFragment="new";
    const char* titles[]={"Content","Meshes","Materials","Textures","Actors","Levels","States","Fragments","Events","Favorites","Level materials"};
    if (!renameKey.empty()) {
      ImGui::InputText("##rename",&editName);
      ImGui::SameLine();
      if (ImGui::Button("Rename") && !editName.empty()) {
        for(auto& e:entries) if(e.key==renameKey) {
          try {
            if (e.kind==Mesh) {
              auto a=ReadContent(e.key);a.label=editName;
              if (PublishContent(a,status)) initialized=false;
            } else if(e.kind==Material && e.index<0) {
              auto m=ReadSurface(e.key);
              m.name=editName;
              if(SaveSurface(m,status)) initialized=false;
            } else if(e.kind==Material && e.index>=0) {
              auto& m=scene.materials.entries[e.index];
              if (!RenameLevelMaterial(scene,m,editName)) status="Name is already in use.";
              else status="Renamed in this level. Save to project to update the shared material.";
            }
          } catch(const std::exception& ex) {status=ex.what();}
        }
        renameKey.clear();
      }
      ImGui::SameLine();if(ImGui::Button("Cancel rename")) renameKey.clear();
    }
    if (!details.empty()) {ImGui::OpenPopup("Asset details");}
    if (ImGui::BeginPopupModal("Asset details",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
      if(ImGui::BeginChild("references",{400,340})) {
        ImGui::TextWrapped("%s",details.c_str());
        auto pages=scene.materials.cached;
        if(pages && inspectTexture>=0 && inspectTexture<int(pages->names.size())) {
          ImVec2 p=ImGui::GetCursorScreenPos();
          auto* draw=ImGui::GetWindowDrawList();
          for(int y=0;y<64;y++) for(int x=0;x<64;x++) {
            auto c=pages->Sample(inspectTexture,{(x+.5f)/64,(y+.5f)/64});
            if(IsColorPage(pages->names[inspectTexture])) c=glm::sqrt(c);
            draw->AddRectFilled({p.x+4*x,p.y+4*y},{p.x+4*x+4,p.y+4*y+4},ImGui::GetColorU32(ImVec4(c.r,c.g,c.b,1)));
          }
          ImGui::Dummy({256,256});
        }
      }
      ImGui::EndChild();
      if (ImGui::Button("Close")) {details.clear();ImGui::CloseCurrentPopup();}
      ImGui::EndPopup();
    }
    float footer=ImGui::GetFrameHeightWithSpacing()+5;
    if (ImGui::BeginChild("Folders",{145,-footer},ImGuiChildFlags_Borders|ImGuiChildFlags_ResizeX)) {
      ImGui::TextDisabled("PROJECT");
      if (ImGui::Selectable("All content",folder==All)) {folder=All;package.clear();}
      if (ImGui::Selectable("Level materials",folder==LevelMaterials)) {
        folder=LevelMaterials;
        package.clear();
        filter.Clear();
      }
      ImGui::SetItemTooltip("Show every material in the current level, including imported slots and terrain layers.");
      if (ImGui::TreeNodeEx("Imports",ImGuiTreeNodeFlags_DefaultOpen)) {
        for (auto& entry:entries) if (entry.kind==Mesh && entry.index>=0) {
          ImGui::PushID(entry.key.c_str());
          if (ImGui::TreeNodeEx("source",0,"%s",entry.label.c_str())) {
            for (int k=Mesh;k<=Texture;k++)
              if (ImGui::Selectable(titles[k],folder==k && package==entry.key)) {
                package=entry.key;
                folder=Kind(k);
              }
            ImGui::TreePop();
          }
          ImGui::PopID();
        }
        ImGui::TreePop();
      }
      for(int i=1;i<=Favorite;i++) {
        if(i==Favorite) ImGui::Separator();
        if(ImGui::Selectable(titles[i],folder==i && package.empty())) {folder=Kind(i);package.clear();}
      }
    }
    ImGui::EndChild();ImGui::SameLine();
    int shown=0;
    if (ImGui::BeginChild("Grid",{0,-footer})) {
      std::set<std::string> dependencies;
      std::string crumb;
      for(auto& entry:entries) if (!package.empty() && entry.kind==Mesh && entry.key==package && entry.index>=0) {
        auto& model=scene.models[entry.index];
        crumb=entry.label+"   /   ";
        dependencies.insert(entry.key);
        for(auto& slot:model.slots) for(auto& material:entries) {
          if(material.kind!=Material || material.index<0) continue;
          const auto& entryMaterial=scene.materials.entries[material.index];
          if (!MatchesLevelMaterial(entryMaterial,slot.material)) continue;
          auto m=scene.materials.Effective(entryMaterial);
          dependencies.insert(material.key);
          dependencies.insert(PageName(m.baseMap,true));
          dependencies.insert(PageName(m.normalMap,false));
          dependencies.insert(PageName(m.ormMap,false));
          dependencies.insert(PageName(m.emissionMap,true));
        }
      }
      if (dependencies.empty()) package.clear();
      if (ImGui::SmallButton("Project")) {folder=All;package.clear();}
      ImGui::SameLine();
      ImGui::TextDisabled("/   %s%s",crumb.c_str(),titles[folder]);

      if (folder==LevelMaterials || folder==Material) {
        const auto found=std::find_if(entries.begin(),entries.end(),[&](const Entry& e) {
          return e.kind==Material && e.key==selection && (folder!=LevelMaterials || e.index>=0) &&
                 (package.empty() || dependencies.contains(e.key)) && filter.PassFilter(e.label.c_str());
        });
        if (found!=entries.end()) {
          if (ImGui::SmallButton("Edit material")) EditMaterial(scene.materials,*found,status);
          ImGui::SameLine();
          ImGui::TextUnformatted(found->label.c_str());
        } else ImGui::TextDisabled("Double-click a material to edit it.");
      }
      // A shallow browser dock still needs to show the material name and layer.
      const bool rows=folder==LevelMaterials || folder==Material;
      const float line=ImGui::GetTextLineHeight();
      const float thumb=rows ? materialSize : size;
      const float available=std::max(1.f,ImGui::GetContentRegionAvail().x);
      const float pitch=thumb+(rows ? 11*line : 0.f)+10;
      const int cols=std::max(1,int((available+10)/pitch));
      const float width=rows ? std::floor((available+10)/cols)-10 : size;
      const float height=rows ? std::max(thumb,2*line+6) : thumb+2*line+8;
      for(auto& e:entries) {
        if(!package.empty() && !dependencies.contains(e.key)) continue;
        if (folder==LevelMaterials) {
          if (e.kind!=Material || e.index<0) continue;
        } else if(folder==Favorite ? !favorites.contains(e.key) : folder!=All && e.kind!=folder) continue;
        if(!filter.PassFilter(e.label.c_str())) continue;
        if(shown++%cols) ImGui::SameLine(0,10);
        ImGui::PushID(e.key.c_str());
        auto p=ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("asset",{width,height});
        bool hovered=ImGui::IsItemHovered();
        bool activate=hovered && ImGui::IsMouseDoubleClicked(0);
        if(hovered && ImGui::IsMouseClicked(0)) selection=e.key;
        if (ImGui::IsItemVisible()) {
          auto* dl=ImGui::GetWindowDrawList();
          Thumbnail(scene,e,p,thumb);
          const char* kind=e.kind==Mesh ? ((e.index>=0 ? IsSkinned(scene,scene.models[e.index].name) : e.skeletal)
              ? "Skeletal mesh" : "Static mesh") : titles[e.kind];
          if (e.kind==Material) {
            const auto* role=e.index>=0 ? Layer(scene.materials,scene.materials.entries[e.index]) : nullptr;
            kind=role ? role : e.index>=0 ? "Level material" : "Project material";
          }
          const float x=p.x+(rows ? thumb+6 : 3);
          const float y=p.y+(rows ? std::floor((height-2*line)*.5f) : thumb+3);
          dl->PushClipRect(p,{p.x+width,p.y+height},true);
          dl->AddText({x,y},IM_COL32(225,233,240,255),e.label.c_str());
          dl->AddText({x,y+line+1},IM_COL32(114,192,189,255),kind);
          dl->PopClipRect();
          if(selection==e.key || hovered) dl->AddRect(p,{p.x+width,p.y+height},selection==e.key?IM_COL32(82,220,195,255):IM_COL32(92,134,160,255),5);
          if (hovered) ImGui::SetTooltip("%s\n%s",e.label.c_str(),e.kind==Texture?e.key.c_str():kind);
        }
        if ((e.kind==Material || e.kind==Mesh || e.kind==Texture || e.kind==Actor) && ImGui::BeginDragDropSource()) {
          std::string value=e.key;
          const char* type="CARVER_MAP";
          if(e.kind==Texture) value=e.key.substr(2);
          else if(e.kind==Material) {
            type="CARVER_SURFACE";
            value=e.index>=0?scene.materials.entries[e.index].name:"project://"+e.key;
            if(e.index<0) dragProject=e.key; else dragProject.clear();
            dragMaterial=value;
          } else if (e.kind==Actor) {
            type="CAVE_PLACE";
            value=e.index<0?"scene.playerstart":"scene.actor."+e.label;
            app.placing=value;
            dragging=true;
          } else {
            type="CAVE_PLACE";
            if(e.index>=0) {
              value="scene.model."+scene.models[e.index].name;
              app.placing=value;dragging=true;
            } else dragMesh=e.key;
          }
          ImGui::SetDragDropPayload(type,value.c_str(),value.size()+1);
          ImGui::TextUnformatted(e.label.c_str());
          ImGui::EndDragDropSource();
          if(e.kind==Texture && editor.selected.size()) editor.open=true;
        }
        Context(app,e,status);
        if (activate) try {
          if(auto person=e.kind==Mesh?PersonOf(e.index<0?e.key:scene.models[e.index].assetId):"";!person.empty()) owner.openPerson=person;
          else if(e.kind==Mesh) {
            if(e.index<0) {
              auto a=ReadContent(e.key);
              if(AttachContent(scene,a,status)) {app.MarkCollisionDirty();focusEditor=true;focusMesh=a.model.name;}
            } else {focusEditor=true;focusMesh=scene.models[e.index].name;}
          } else if(e.kind==Material) {
            EditMaterial(scene.materials,e,status);
          } else if(e.kind==Actor) {
            auto person=PersonOf(e.index<0?app.playerAsset:app.actorAssets[e.index]);
            if (!person.empty()) owner.openPerson=person;
            else owner.openActorIndex=e.index;
          }
          else if(e.kind==EventAsset) owner.openEvent=e.key.substr(6);
          else if(e.kind==Fragment) owner.openFragment=e.key.substr(9);
          else if(e.kind==Board) BoardEditor().Open(app,e.key.substr(6));
          else if(e.kind==Level) {owner.openLevel=e.label;openLevel=true;}
          else {textureKey=e.key;focusTexture=true;}
        } catch(const std::exception& ex) {status=ex.what();}
        ImGui::PopID();
      }
      if (!shown) ImGui::TextDisabled("No matching assets");
    }
    ImGui::EndChild();
    ImGui::Text("%d assets",shown);ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    if (folder==LevelMaterials || folder==Material) ImGui::SliderFloat("Thumbnail",&materialSize,30,96,"%.0f");
    else ImGui::SliderFloat("Thumbnail",&size,72,170,"%.0f");
  }
  std::string dragMaterial,dragProject,dragMesh;
};
static ContentBrowser& Content() {static ContentBrowser c;return c;}
static void UpdateContent(App& app,CarverEditor& carver,std::string& status,bool& dragging)
{
  auto& c=Content();
  c.Poll(app,status);
  BoardEditor().Draw(app);
  if (!c.textureKey.empty()) {
    bool open=true;
    if (std::exchange(c.focusTexture,false)) ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowSize({450,490},ImGuiCond_FirstUseEver);
    if (ImGui::Begin((c.textureKey.substr(2)+"###TexturePreview").c_str(),&open)) {
      auto pages=app.scene.materials.Pages();
      auto it=std::find(pages->names.begin(),pages->names.end(),c.textureKey);
      if (it!=pages->names.end()) {
        int layer=int(it-pages->names.begin());
        auto* dl=ImGui::GetWindowDrawList();
        auto origin=ImGui::GetCursorScreenPos();
        float size=std::max(32.f,std::min(ImGui::GetContentRegionAvail().x,ImGui::GetContentRegionAvail().y-40));
        float d=size/96;
        for (int y=0;y<96;++y) for (int x=0;x<96;++x) {
          auto rgb=pages->Sample(layer,{(x+.5f)/96,(y+.5f)/96});
          if (IsColorPage(c.textureKey)) rgb=glm::sqrt(rgb);
          dl->AddRectFilled({origin.x+x*d,origin.y+y*d},{origin.x+(x+1)*d,origin.y+(y+1)*d},
                            ImGui::GetColorU32(ImVec4(rgb.x,rgb.y,rgb.z,1)));
        }
        ImGui::Dummy({size,size});
        ImGui::TextWrapped("%s",c.textureKey.substr(2).c_str());
      } else ImGui::TextDisabled("Texture no longer resident");
    }
    ImGui::End();
    if (!open) c.textureKey.clear();
  }
  if (!c.focusMesh.empty()) {
    auto& scene=app.scene;
    auto found=std::find_if(scene.models.begin(),scene.models.end(),[&](auto& a){return a.name==c.focusMesh;});
    if (found==scene.models.end()) c.focusMesh.clear();
    else {
      auto& asset=*found;
      bool open=true;
      if (std::exchange(c.focusEditor,false)) ImGui::SetNextWindowFocus();
      ImGui::SetNextWindowSize({680,720},ImGuiCond_FirstUseEver);
      if (ImGui::Begin((asset.name+"###MeshEditor").c_str(),&open)) {
        const auto* mesh=asset.Geometry();
        if (!mesh) ImGui::TextWrapped("Missing mesh cache. Reimport the source.");
        else {
          c.preview.Draw(asset,*mesh,scene.materials);
          ImGui::Text("%s   /   %u vertices   /   %u triangles",mesh->skin?"Skeletal mesh":"Static mesh",
                      unsigned(mesh->vertices.size()),unsigned(mesh->indices.size()/3));
          ImGui::TextWrapped("%s",asset.source.c_str());
          if (mesh->skin) {
            const auto& rig=*mesh->skin;
            ImGui::SeparatorText("Skeleton and animations");
            if (auto* clip=rig.FindClip(c.preview.pose.clip)) {
              ImGui::PushID(clip);
              auto& m=clip->motion;
              bool changed=ImGui::Checkbox("Override board root motion",&m.overrideBoard);
              if (m.overrideBoard) {
                changed|=ImGui::Checkbox("Enable Root Motion",&m.enable);
                ImGui::SetItemTooltip("Allow extraction when Drive character is enabled on the board.");
                changed|=ImGui::Checkbox("Force Root Lock",&m.force);
                auto node=rig.MotionNode(*clip,{});
                std::string automatic=node<0?"No motion track":"Auto / "+rig.nodes[node].name;
                if (ImGui::BeginCombo("Root Motion Bone",m.bone.empty()?automatic.c_str():m.bone.c_str())) {
                  if (ImGui::Selectable("Automatic",m.bone.empty())) {m.bone.clear();changed=true;}
                  for (const auto& n:rig.nodes) if (!n.name.empty()) {
                    ImGui::PushID(&n);
                    if (ImGui::Selectable(n.name.c_str(),n.name==m.bone)) {m.bone=n.name;changed=true;}
                    ImGui::PopID();
                  }
                  ImGui::EndCombo();
                }
                const char* origins[]={"First frame","Reference pose","Zero"};
                changed|=ImGui::Combo("Root Lock",&m.origin,origins,3);
                changed|=ImGui::Checkbox("Lock Rotation",&m.rotation);
                changed|=ImGui::Checkbox("Preserve Vertical Motion",&m.vertical);
              }
              if (changed && !rig.MotionFile(asset.assetId,true)) status="Root motion settings could not be saved.";
              ImGui::PopID();
            }
            ImGui::Text("%u joint bindings   /   %u clips",unsigned(rig.joints.size()),unsigned(MovesOf(rig).size()));
            bool busy;
            {std::lock_guard lock(picker.mutex);busy=picker.open;}
            ImGui::BeginDisabled(busy || c.task.valid() || asset.assetId.empty());
            if (ImGui::Button("Import animation...")) {
              c.Reset();
              c.Browse(false);
              c.animationTarget=asset.assetId;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Create states")) {
              AnimBoard fresh;
              fresh.modelName=asset.name;
              fresh.modelId=asset.assetId;
              fresh.name=asset.name+" Motion";
              if (const auto move=FirstMove(rig);!move.empty()) {
                auto& first=fresh.layers.emplace_back().states.emplace_back();
                first.name=first.moves.emplace_back().clip=move;
              }
              BoardEditor().Open(app,{},std::move(fresh));
            }
            ImGui::TextWrapped("Choose the states of a mesh in its Details.");
            for (const auto& clip:rig.clips) ImGui::Text("%s   %.2f s",clip.name.c_str(),clip.duration);
            if (!status.empty()) ImGui::TextWrapped("%s",status.c_str());
          }
        }
        if (asset.assetId.empty() && ImGui::Button("Reimport legacy model")) {
          if (ImportModel(scene,asset.source,asset.name,asset.scale,status)) app.MarkCollisionDirty();
        }
        ImGui::SeparatorText("Material slots");
        for (auto& slot:asset.slots) {
          ImGui::PushID(&slot);
          auto& entries=scene.materials.entries;
          auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& m){return MatchesLevelMaterial(m,slot.material);});
          ImGui::BeginDisabled(found==entries.end());
          if (ImGui::SmallButton("Edit") && found!=entries.end()) Surfaces().Edit(found->name);
          ImGui::EndDisabled();
          ImGui::SameLine();
          MaterialPicker(slot.key.c_str(),slot.material,scene.materials);
          ImGui::PopID();
        }
      }
      ImGui::End();
      if (!open) c.focusMesh.clear();
    }
  }
  if (!ImGui::IsMouseReleased(0)) return;
  auto mesh=std::exchange(c.dragMesh,{});
  auto material=std::exchange(c.dragMaterial,{});
  auto project=std::exchange(c.dragProject,{});
  if ((mesh.empty() && material.empty() && project.empty()) || !app.CursorInView() ||
      ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow|ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) return;
  try {
    if (!mesh.empty()) {
      auto a=ReadContent(mesh);
      if (AttachContent(app.scene,a,status)) {
        app.placing="scene.model."+a.model.name;
        dragging=true;
      }
      return;
    }
    auto& scene=app.scene;
    if (!project.empty()) {
      if (!UseSurface(scene.materials,project,status)) return;
      for (auto& m:scene.materials.entries) if(m.assetId==project) material=m.name;
    }
    glm::vec3 ro,rd;
    app.CursorRay(ro,rd);
    float distance=1e30f,caveDistance=1e30f;
    uint32_t id=0;
    size_t index=0;
    uint32_t cut=0;
    bool hit=RaycastObjects(scene,ro,rd,distance,cut,&index,nullptr,&id);
    if (carver.RaycastSurface(app,ro,rd,caveDistance) && (!hit || caveDistance<distance)) {
      if (carver.painting) {
        carver.brush.materialId=material;
        status="Brush loaded. Click rock to paint.";
        return;
      }
      scene.materials.rock=material;
      status="Carver base material updated across this level.";
    } else if (hit) {
      for(auto& o:scene.objects) if(o.id==id) {
        if (o.brushType!=BrushType::Standalone) {
          auto geometry=scene.Geometry();
          auto& counts=geometry->surfaces.at(id)->faceCounts;
          for(int f=0;f<6;f++) {
            if(index<counts[f]) {o.faceMaterials.At(f)=material;break;}
            index-=counts[f];
          }
        } else if(auto* model=FindModel(scene,o.model)) {
          for(auto& slot:model->slots) {
            if(index<slot.count) {o.AssignSlot(slot.key,material);break;}
            index-=slot.count;
          }
        } else o.material=material;
        status="Assigned "+material+" to "+o.name;
        break;
      }
    }
  } catch(const std::exception& ex) {status=ex.what();}
}
