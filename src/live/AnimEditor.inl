struct AnimEditor {
  MeshPreview preview;
  bool stateView=false,falling=false;
  float signal=0;
  JointPose machine;
  float travel=0,aim=0,weight=0,ik=0;
  glm::vec3 goal{};
  AssetDraft<AnimBoard> asset{"animboard","Animation board",[this] {
    machine={};machine.cursor=0;signal=travel=0;falling=false;
    preview={};
  }};
  AnimBoard& draft=asset.value;
  AnimEditor()=default;
  AnimEditor(const AnimEditor&)=delete; // draft belongs to this one
  // An existing board by its key, or a new one that starts as `fresh`.
  void Open(App& app,const std::string& key,AnimBoard fresh={}) {
    asset.Show(app,Boards().dir,key.empty()?NewContentId():key,key.empty()?std::move(fresh):Boards().entries.at(key));
  }
  ModelAsset* Mesh(Scene& scene) const {
    auto it=std::find_if(scene.models.begin(),scene.models.end(),[&](auto& m){return draft.Matches(m);});
    auto* mesh=it==scene.models.end()?nullptr:it->Geometry();
    return mesh && mesh->skin && !mesh->skin->clips.empty()?&*it:nullptr;
  }
  // Its clips can only be checked against a mesh of the open level. Without
  // one it is saved as it is: a board that does not fit its mesh is not played.
  std::string Save(Scene& scene) {
    auto* mesh=Mesh(scene);
    if (mesh?!draft.Valid(*mesh->Geometry()->skin):draft.name.empty() || draft.name.size()>128)
      return asset.message="Enter a name and select valid clips.";
    if (!Boards().Save(asset.id,draft)) return asset.message="Check file permissions and the 256 board limit.";
    asset.saved=draft;
    asset.message="Saved";
    return {};
  }
  void DrawStates(const Skeleton& rig) {
    auto& states=draft.states;
    auto& edges=draft.edges;
    if (states.size()<16 && ImGui::Button("+ State")) {
      int i=int(states.size());
      states.push_back({"State "+std::to_string(i+1),rig.clips.front().name,245.f+210.f*(i%3),25.f+120.f*(i/3)});
    }
    ImGui::SameLine();
    if (!states.empty() && edges.size()<48 && ImGui::Button("+ Transition"))
      edges.push_back({0,1,1});
    auto title=[&](int id) { return id>0 && id<=int(states.size())?states[id-1].name.c_str():"Base pose"; };
    auto point=[&](int id) {
      return id>0 && id<=int(states.size())?ImVec2(states[id-1].x,states[id-1].y):ImVec2(draft.baseX,draft.baseY);
    };
    ImGui::BeginChild("States",{0,240},ImGuiChildFlags_Borders,ImGuiWindowFlags_HorizontalScrollbar);
    auto p=ImGui::GetCursorScreenPos();
    auto* dl=ImGui::GetWindowDrawList();
    for (auto& edge:edges) {
      auto a=point(edge.from),b=point(edge.to);
      auto x=ImVec2(p.x+a.x+180,p.y+a.y+40),y=ImVec2(p.x+b.x,p.y+b.y+40);
      dl->AddBezierCubic(x,{x.x+65,x.y}, {y.x-65,y.y},y,0xffafdf59,2);
      dl->AddTriangleFilled(y,{y.x-9,y.y-4},{y.x-9,y.y+4},0xffafdf59);
    }
    int erase=-1;
    for (int i=0;i<=int(states.size());++i) {
      auto at=point(i);
      ImGui::SetCursorScreenPos({p.x+at.x,p.y+at.y});
      ImGui::PushID(i);
      ImGui::BeginChild("Node",{180,104},ImGuiChildFlags_Borders);
      ImGui::TextColored(machine.state==i?ImVec4(.3f,1,.7f,1):ImVec4(.7f,.8f,.9f,1),"::  %d  %s",i,title(i));
      if (ImGui::IsItemHovered() && ImGui::IsMouseDown(0)) {
        auto d=ImGui::GetIO().MouseDelta;
        (i?states[i-1].x:draft.baseX)=std::clamp(at.x+d.x,0.f,2000.f);
        (i?states[i-1].y:draft.baseY)=std::clamp(at.y+d.y,0.f,2000.f);
      }
      if (i) {
        auto& state=states[i-1];
        ImGui::SetNextItemWidth(120);
        ImGui::InputText("##name",&state.name);
        ImGui::SameLine();
        if (ImGui::SmallButton("X")) erase=i;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##clip",state.clip.c_str())) {
          for (auto& c:rig.clips) if (ImGui::Selectable(c.name.c_str(),state.clip==c.name)) state.clip=c.name;
          ImGui::EndCombo();
        }
      } else ImGui::TextDisabled("From Pose tab");
      ImGui::EndChild();
      ImGui::PopID();
    }
    ImGui::EndChild();
    if (erase>0) {
      states.erase(states.begin()+erase-1);
      std::erase_if(edges,[&](auto& e){return e.from==erase || e.to==erase;});
      for (auto& e:edges) {if(e.from>erase)--e.from;if(e.to>erase)--e.to;}
      machine={};preview.time=0;
    }
    ImGui::SeparatorText("Transitions in priority order");
    const char* inputs[]={"Ground speed","State signal","Falling"};
    for (int i=0;i<int(edges.size());++i) {
      ImGui::PushID(500+i);
      auto& e=edges[i];
      auto choose=[&](const char* label,int& value) {
        ImGui::SetNextItemWidth(130);
        if (ImGui::BeginCombo(label,title(value))) {
          for (int j=0;j<=int(states.size());++j) {
            ImGui::PushID(j);
            if (ImGui::Selectable(title(j),value==j)) value=j;
            ImGui::PopID();
          }
          ImGui::EndCombo();
        }
      };
      choose("From",e.from);ImGui::SameLine();choose("To",e.to);
      ImGui::SameLine();
      bool remove=ImGui::SmallButton("Remove");
      ImGui::SetNextItemWidth(135);
      if (ImGui::Combo("##field",&e.input,inputs,3) && e.IsBoolean()) e.less=false;
      ImGui::SameLine();
      if (e.IsBoolean()) {
        ImGui::TextUnformatted("==");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(85);
        int expected=e.Expected()?0:1;
        if (ImGui::Combo("##expected",&expected,"True\0False\0")) e.less=expected==1;
      } else {
        if (ImGui::Button(e.less?" < ":" >= ")) e.less=!e.less;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(78);
        ImGui::DragFloat("##threshold",&e.threshold,.01f);
      }
      ImGui::SameLine();
      ImGui::SetNextItemWidth(65);
      ImGui::DragFloat("Fade s",&e.seconds,.01f,0,10);
      ImGui::PopID();
      if (remove) {edges.erase(edges.begin()+i);break;}
    }
  }
  void Draw(App& app) {
    if (!asset.open) return;
    if (std::exchange(asset.focus,false)) ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowSize({890,540},ImGuiCond_FirstUseEver);
    bool keep=true;
    if (ImGui::Begin((draft.name+".animboard"+(asset.Unsaved()?" *":"")+"###AnimEditor").c_str(),&keep)) DrawBoard(app.scene,app.gpu);
    ImGui::End();
    if (!keep) asset.Close(app);
  }
  void DrawBoard(Scene& scene,Gpu& gpu) {
    ImGui::SetNextItemWidth(180);
    ImGui::InputText("Name",&draft.name);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(180);
    if (ImGui::BeginCombo("Skeleton",draft.modelName.empty()?"Pick level mesh":draft.modelName.c_str())) {
      for (auto& m:scene.models) if (IsSkinned(scene,m.name) && ImGui::Selectable(m.name.c_str())) {
        draft.modelId=m.assetId;
        draft.modelName=m.name;
        draft.output={};
        preview={};
      }
      ImGui::EndCombo();
    }
    auto* it=Mesh(scene);
    if (!it) {
      ImGui::TextWrapped("Choose a skeletal mesh in this level with imported clips.");
      return;
    }
    auto* mesh=it->Geometry();
    auto& rig=*mesh->skin;
    auto& pose=draft.output;
    ImGui::SameLine();
    if (ImGui::Button("Save")) Save(scene);
    ImGui::SameLine();
    if (ImGui::Button("Compile")) asset.message=draft.Valid(rig)?"Pose validated":"Enter a name and select valid clips.";
    ImGui::SameLine();
    if (ImGui::Button(preview.playing?"Pause":"Preview")) preview.playing=!preview.playing;
    ImGui::TextDisabled("%s",asset.message.c_str());
    ImGui::BeginChild("Preview",{ImGui::GetContentRegionAvail().x*.42f,-42});
    machine.travel=travel;
    machine.cursor=preview.time;
    if (preview.playing) draft.Step(machine,ImGui::GetIO().DeltaTime,signal,falling);
    preview.time=machine.cursor;
    auto sample=draft.Sample(machine);
    sample.aim=aim;sample.layerWeight=weight;sample.ikWeight=ik;sample.ikTarget=goal;
    preview.Draw(*it,*mesh,scene.materials,&sample,&gpu);
    ImGui::SeparatorText("Parameters");
    ImGui::Checkbox("Locomotion",&draft.locomotion);
    ImGui::DragFloat("State signal",&signal,.02f);
    ImGui::Checkbox("Falling",&falling);
    if (ImGui::Button("Reset state")) {machine={};preview.time=0;}
    ImGui::SameLine();
    ImGui::TextDisabled("State %d",machine.state);
    if (draft.locomotion) {
      ImGui::SliderFloat("Ground m/s",&travel,0,std::max(1.f,draft.runAt*1.4f));
      ImGui::DragFloat("Walk m/s",&draft.walkAt,.05f,.01f,100);
      ImGui::DragFloat("Run m/s",&draft.runAt,.05f,.02f,150);
      ImGui::SliderFloat("Smoothing (s)",&draft.transition,0,2);
    } else ImGui::SliderFloat("Blend",&pose.blend,0,1);
    ImGui::SliderFloat("Speed",&pose.speed,.05f,4,"%.2fx",ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("Loop",&pose.loop);
    RootMotionPicker(rig,pose);
    if (!pose.lockedRoot.empty()) ImGui::Checkbox("Drive character (horizontal)",&draft.driveRoot);
    ImGui::SliderFloat("Notify phase",&draft.marker,0,1);
    auto bone=[&](const char* title,std::string& name) {
      if (ImGui::BeginCombo(title,name.empty()?"None":name.c_str())) {
        if (ImGui::Selectable("None")) name.clear();
        for (const auto& n:rig.nodes) if (!n.name.empty()) {
          ImGui::PushID(&n);
          if (ImGui::Selectable(n.name.c_str(),n.name==name)) name=n.name;
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
    };
    bone("Child socket",draft.socket);
    bone("Layer root",draft.layerBone);
    ImGui::SliderFloat("Layer preview",&weight,0,1);
    bone("Aim joint",draft.aimBone);
    ImGui::SliderFloat("Pitch preview",&aim,-90,90);
    bone("IK tip",draft.ikTip);
    ImGui::DragFloat3("Target (mesh m)",&goal.x,.01f);
    ImGui::SliderFloat("IK preview",&ik,0,1);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("Pose graph",{0,-42});
    if (ImGui::Button("Pose")) stateView=false;
    ImGui::SameLine();
    if (ImGui::Button("State Machine")) stateView=true;
    if (stateView) DrawStates(rig);
    else {
    auto p=ImGui::GetCursorScreenPos();
    float w=ImGui::GetContentRegionAvail().x;
    auto* dl=ImGui::GetWindowDrawList();
    auto card=[&](float x,float y,const char* title,std::string* clip) {
      ImGui::SetCursorScreenPos({p.x+x,p.y+y});
      ImGui::PushID(title);
      ImGui::BeginChild("Card",{w*.42f,84},ImGuiChildFlags_Borders);
      ImGui::TextColored({.34f,.88f,.8f,1},"%s",title);
      if (clip) {
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##clip",clip->empty()?"Choose clip":clip->c_str())) {
          if (ImGui::Selectable("None")) clip->clear();
          for (auto& c:rig.clips) if (ImGui::Selectable(c.name.c_str(),*clip==c.name)) *clip=c.name;
          ImGui::EndCombo();
        }
      } else ImGui::TextDisabled("%s",title[0]=='B'?"Weight from Blend":"Skeletal mesh");
      ImGui::EndChild();
      ImGui::PopID();
    };
    for (float y:{62.f,212.f}) dl->AddLine({p.x+w*.42f,p.y+y},{p.x+w*.55f,p.y+137},0xffb6cf57,2);
    dl->AddLine({p.x+w*.76f,p.y+179},{p.x+w*.76f,p.y+248},0xffb6cf57,2);
    card(0,20,draft.locomotion?"Idle":"Clip A",&pose.clip);
    card(0,170,draft.locomotion?"Walk":"Clip B (optional)",&pose.blendClip);
    if (draft.locomotion) {
      dl->AddLine({p.x+w*.42f,p.y+315},{p.x+w*.55f,p.y+137},0xffb6cf57,2);
      card(0,273,"Run",&draft.run);
    }
    card(0,375,"Layer clip",&draft.layerClip);
    card(w*.55f,95,"Blend poses",nullptr);
    card(w*.55f,248,"Final pose",nullptr);
    }
    ImGui::EndChild();
    auto* a=rig.FindClip(sample.clip);
    auto* b=rig.FindClip(sample.blendClip);
    float duration=std::max(a?a->duration:0.f,b?b->duration:0.f);
    if (sample.stride) duration=1;
    if (duration>0) {
      if (preview.playing) {
        float period=sample.stride && a && b?glm::mix(a->duration,b->duration,sample.blend):1.f;
        preview.time+=ImGui::GetIO().DeltaTime*pose.speed/std::max(period,.001f);
      }
      if (preview.time>=duration) {
        if (pose.loop) preview.time=std::fmod(preview.time,duration);
        else {preview.time=duration;preview.playing=false;}
      }
      ImGui::SetNextItemWidth(-1);
      if (ImGui::SliderFloat("##timeline",&preview.time,0,duration,sample.stride?"Cycle %.3f":"%.3f s")) preview.playing=false;
    }
  }
};
static AnimEditor& BoardEditor() {static AnimEditor editor;return editor;}
