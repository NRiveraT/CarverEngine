// Included inside namespace cave by ActorBoard.cpp.
// The direct target picker and typed reference nodes share exactly the same
// binding rules. A named lookup keeps the asset and component ID for type safety.
static std::string InputName(const ActorAsset& actor,uint64_t id)
{
  if (auto* input=FindSlot(actor,id)) return input->name;
  return id ? "Missing input" : "Choose input";
}

static bool PickInput(ActorAsset& actor,BehaviorNode& node,SlotKind kind,const std::string& owner="")
{
  auto& slots=actor.logic.slots;
  const std::string type=kind==SlotKind::Trigger ? "Trigger" : kind==SlotKind::Actor ? "Actor" :
                         kind==SlotKind::Object ? "Object" : owner;
  auto select=[&](const ActorSlot& slot) {
    node.slotId=slot.id;
    node.target=slot.name;
    node.instanceId=0;
    node.componentId=0;
    node.targetAsset.clear();
    node.findName.clear();
  };
  ImGui::SeparatorText(("Instance inputs / "+type).c_str());
  for (auto& slot:slots) if (slot.kind==kind && slot.owner==owner) {
    if (ImGui::Selectable((slot.name+"##"+std::to_string(slot.id)).c_str(),slot.id==node.slotId)) {
      select(slot);
      return true;
    }
  }
  if (slots.size()<256 && ImGui::Selectable(("+ New "+type+" input").c_str())) {
    auto& slot=slots.emplace_back();
    slot.kind=kind;
    slot.owner=owner;
    slot.name=type+" "+std::to_string(slots.size());
    select(slot);
    return true;
  }
  return false;
}

static void EditInputs(ActorAsset& actor)
{
  ImGui::SameLine();
  if (ImGui::Button("Bindings")) ImGui::OpenPopup("Instance inputs");
  if (!ImGui::BeginPopup("Instance inputs")) return;
  ImGui::TextUnformatted("Create inputs in node target menus. Assign them in level Details.");
  auto& slots=actor.logic.slots;
  for (size_t i=0;i<slots.size();++i) {
    auto& slot=slots[i];
    ImGui::PushID(int(i));
    ImGui::InputText("##name",&slot.name);
    bool used=false;
    for (auto& g:actor.logic.behaviors) for (auto& n:g.nodes) used|=n.slotId==slot.id;
    for (auto& v:actor.logic.variables) used|=v.slotId==slot.id;
    ImGui::SameLine();
    if (used) ImGui::TextDisabled("In use");
    else if (ImGui::SmallButton("Remove")) { slots.erase(slots.begin()+i); ImGui::PopID(); break; }
    ImGui::PopID();
  }
  ImGui::EndPopup();
}

static std::string TargetCaption(const App& app,const ActorAsset& self,const BehaviorNode& n)
{
  if (n.slotId) return InputName(self,n.slotId);
  if (!n.componentId) return "Choose component";
  const auto* source=n.targetAsset.empty() ? &self : FindActorAsset(app.actorAssets,n.targetAsset);
  std::string prefix="Self";
  if (!n.targetAsset.empty()) {
    prefix="Find "+n.findName;
    if (n.instanceId) {
      prefix="Missing actor";
      for (const auto& a:app.scene.actors)
        if (a.id==n.instanceId && a.asset==n.targetAsset && a.enabled) prefix=a.name+" #"+std::to_string(a.id);
    }
  }
  if (source) for (size_t i=0;i<source->components.size();++i) {
    const auto& c=source->components[i];
    if (ComponentId(c)==n.componentId) return prefix+" / "+ComponentName(c)+" #"+std::to_string(i+1);
  }
  return "Missing "+n.target;
}
// Play Move and its relatives: the body, the move, the layer and what goes with them.
static void MoveDetails(App& app,ActorAsset& actor,BehaviorNode& n)
{
  std::vector<const MeshPart*> bodies;
  const MeshPart* body=nullptr;
  for (const auto& c:actor.components) if (const auto* m=std::get_if<MeshPart>(&c);m && !m->model.empty()) {
    const auto* model=FindModel(app.scene,m->model);
    if (!model || !model->Geometry() || !model->Geometry()->skin) continue;
    bodies.push_back(m);
    if (m->componentId==n.componentId || (!body && !n.componentId)) body=m;
  }
  if (bodies.size()>1) {
    if (ImGui::BeginCombo("Body",n.componentId && body?body->name.c_str():"The first one")) {
      if (ImGui::Selectable("The first one",!n.componentId)) n.componentId=0;
      for (const auto* m:bodies) if (ImGui::Selectable(m->name.c_str(),n.componentId==m->componentId)) n.componentId=m->componentId;
      ImGui::EndCombo();
    }
  }
  if (bodies.empty()) ImGui::TextWrapped("This actor has no body with moves yet. Add a mesh with bones.");
  const auto* model=body?FindModel(app.scene,body->model):nullptr;
  const auto* rig=model?model->Geometry()->skin.get():nullptr;
  const auto* set=model?BoardFor(*model,body->pose):nullptr;
  const auto choose=[&](const char* label,std::string& value,const char* empty,const std::vector<std::string>& names) {
    if (ImGui::BeginCombo(label,value.empty()?empty:value.c_str())) {
      for (const auto& name:names) if (ImGui::Selectable(name.empty()?empty:name.c_str(),name==value)) value=name;
      ImGui::EndCombo();
    }
  };
  if (n.op==Operation::PlayMove || n.op==Operation::MoveTime) {
    std::vector<std::string> moves;
    if (rig) for (const auto& c:rig->clips) moves.push_back(c.name);
    for (const auto& m:Moves()) moves.push_back(m.name);
    std::sort(moves.begin(),moves.end());
    moves.erase(std::unique(moves.begin(),moves.end()),moves.end());
    choose("Move",n.target,"Choose a move",moves);
    ImGui::InputText("Name of the move",&n.target);
    bool exact=true;
    if (rig && !n.target.empty()) if (const auto* clip=NearestMove(*rig,n.target,&exact);!exact)
      ImGui::TextWrapped("This body has no move of that name. It plays %s.",clip?clip->name.c_str():"nothing");
  }
  if (n.op==Operation::PlayMove || n.op==Operation::MoveTime || n.op==Operation::StopMove) {
    std::vector<std::string> layers{""};
    if (set) for (size_t i=1;i<set->layers.size();++i) layers.push_back(set->layers[i].name);
    for (const auto& mask:MaskNames()) if (mask!="whole body" && std::find(layers.begin(),layers.end(),mask)==layers.end()) layers.push_back(mask);
    choose("On",n.binding,"The whole body",layers);
  }
  if (n.op==Operation::PlayMove || n.op==Operation::StopMove) ImGui::DragFloat("Fade (s)",&n.value,.01f,0,5,"%.2f");
  if (n.op==Operation::PlayMove) {
    bool round=n.repeats<0;
    if (ImGui::Checkbox("Again and again",&round)) n.repeats=round?-1:0;
    ImGui::SeparatorText("Marks");
    int gone=-1;
    for (int k=0;k<int(n.marks.size());++k) {
      ImGui::PushID(k);
      ImGui::SetNextItemWidth(90);
      ImGui::InputText("##mark",&n.marks[k].name);
      ImGui::SameLine();
      ImGui::SetNextItemWidth(80);
      ImGui::SliderFloat("##at",&n.marks[k].at,0,1,"%.2f");
      ImGui::SameLine();
      if (ImGui::Button("x")) gone=k;
      ImGui::PopID();
    }
    if (gone>=0) n.marks.erase(n.marks.begin()+gone);
    if (n.marks.size()<30 && ImGui::Button("Add mark")) n.marks.push_back({"hit",.5f});
    if (const auto* info=FindMove(n.target);info && !info->marks.empty() && n.marks.empty()) {
      ImGui::SameLine();
      if (ImGui::Button("Take those of the move")) for (const auto& m:info->marks) if (m.name!="step") n.marks.push_back(m);
    }
    ImGui::TextWrapped("Each mark has its own output, 0 is the start of the move and 1 its end. Finished comes at the end, or when another move takes its place.");
  }
  if (n.op==Operation::MoveTime) ImGui::TextWrapped("Holds the move at this part of its way: 0 the first moment, 1 the last. For doors and levers. Stop Move lets go.");
  if (n.op==Operation::SetStateValue || n.op==Operation::SendSignal) {
    std::vector<std::string> names;
    if (set) for (const auto& v:set->values) if ((v.kind=="signal")==(n.op==Operation::SendSignal)) names.push_back(v.name);
    choose("Value",n.target,n.op==Operation::SendSignal?"Choose a signal":"Choose a value",names);
    ImGui::InputText("Its name",&n.target);
    if (n.op==Operation::SetStateValue) {
      int kind=n.type==Port::Switch;
      if (ImGui::Combo("Kind",&kind,"Number\0Switch\0")) n.type=kind?Port::Switch:Port::Number;
    }
  }
  if (n.op==Operation::OnMark) {
    std::vector<std::string> names{"","step"};
    if (set) for (const auto& layer:set->layers) for (const auto& s:layer.states) for (const auto& m:s.marks)
      if (std::find(names.begin(),names.end(),m.name)==names.end()) names.push_back(m.name);
    choose("Mark",n.target,"Any mark",names);
    ImGui::InputText("Its name",&n.target);
    ImGui::TextWrapped("Fires once each time the move passes the mark. step comes from every foot that lands.");
  }
}

static void PickComponentTarget(App& app,ActorAsset& self,BehaviorNode& n,const std::string& owner,bool named=true)
{
  auto parts=[&](const ActorAsset& asset,const ActorInstance* placed) {
    for (size_t i=0;i<asset.components.size();++i) {
      const auto& c=asset.components[i];
      if (ComponentType(c)!=owner) continue;
      auto label=ComponentName(c)+" #"+std::to_string(i+1);
      if (ImGui::Selectable(label.c_str(),n.componentId==ComponentId(c) && n.instanceId==(placed ? placed->id : 0))) {
        n.componentId=ComponentId(c);
        n.target=ComponentName(c);
        n.instanceId=0;
        n.slotId=0;
        n.targetAsset=placed ? asset.name : "";
        n.findName=placed ? placed->name : "";
      }
    }
  };
  ImGui::SeparatorText("Self");
  parts(self,nullptr);
  PickInput(self,n,SlotKind::Component,owner);
  if (!named) return;
  ImGui::SeparatorText("Find by actor name");
  for (const auto& a:app.scene.actors) {
    const auto* asset=FindActorAsset(app.actorAssets,a.asset);
    if (!a.enabled || !asset || !std::any_of(asset->components.begin(),asset->components.end(),
        [&](const auto& part){return ComponentType(part)==owner;})) continue;
    auto label=a.name+" #"+std::to_string(a.id)+" / "+asset->name;
    if (ImGui::BeginMenu(label.c_str())) {
      parts(*asset,&a);
      ImGui::EndMenu();
    }
  }
}

void PlayerEditor::BehaviorCanvas(ActorAsset& actor, App& app)
{
  auto& graphs = actor.logic.behaviors;
  auto choose = [&](int index) {
    graphIndex_ = index;
    card_ = wire_ = selectedWire_ = -1;
    panX_ = panY_ = 0;
    zoom_ = .8f;
  };
  if (boardOwner_ != actor.name) {
    boardOwner_ = actor.name;
    choose(0);
  }
  const int total = int(graphs.size());
  if (graphIndex_ >= total) choose(std::max(0,total-1));
  if (!fragmentMode_) {
    bool first=true;
    for (int i=0;i<total;++i) if (!graphs[i].fragmentId.empty()) {
      if (first) {ImGui::TextDisabled("FRAGMENTS");first=false;}
      if (ImGui::GetContentRegionAvail().x>ImGui::CalcTextSize(graphs[i].name.c_str()).x+120) ImGui::SameLine();
      ImGui::PushID(i);
      if (graphIndex_==i) ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(.08f,.36f,.33f,1.f));
      bool active=graphIndex_==i;
      if (ImGui::Button(graphs[i].name.c_str())) choose(i);
      if (active) ImGui::PopStyleColor();
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) level_.openFragment=graphs[i].fragmentId;
      ImGui::SetItemTooltip("Select this fragment. Double-click to edit it for all actors.");
      ImGui::PopID();
    }
  }
  ImGui::SetNextItemWidth(155);
  if (ImGui::BeginCombo("##behaviors",total ? graphs[graphIndex_].name.c_str() : "Behaviors")) {
    for (int i=0; i<total; ++i) {
      ImGui::PushID(i);
      if (ImGui::Selectable(graphs[i].name.c_str(),i == graphIndex_)) choose(i);
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  if (!fragmentMode_) {
    if (ImGui::Button("+ Fragment")) {fragmentMessage_.clear();ImGui::OpenPopup("Attach fragment");}
    if (ImGui::BeginPopup("Attach fragment")) {
      ImGui::TextWrapped("Choose a shared graph. Attach adds a listener. Use inline calls a function.");
      if (ImGui::Button("Create fragment")) {level_.openFragment="new";ImGui::CloseCurrentPopup();}
      auto& library=Fragments().assets;
      if (ImGui::BeginCombo("Definition",library.contains(fragmentPick_)?library.at(fragmentPick_).name.c_str():"Select...")) {
        for (auto& [key,asset]:library) {
          ImGui::PushID(key.c_str());
          if (ImGui::Selectable(asset.name.c_str(),fragmentPick_==key)) {
            fragmentPick_=key;attachmentName_=asset.name;fragmentMessage_.clear();
            fragmentTargets_.clear();
            for (auto& required:asset.components) {
              uint64_t selected=0;
              for (auto& c:actor.components) if (CompatiblePart(required,c)) {
                if (selected) {selected=0;break;}
                selected=ComponentId(c);
              }
              fragmentTargets_.push_back(selected);
            }
          }
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      if (library.contains(fragmentPick_)) {
        auto& asset=library.at(fragmentPick_);
        ImGui::InputText("Instance",&attachmentName_);
        fragmentTargets_.resize(asset.components.size());
        for (int i=0;i<int(asset.components.size());++i) {
          auto& required=asset.components[i];
          auto& target=fragmentTargets_[i];
          ImGui::PushID(i);
          std::string current="Choose compatible component";
          for (auto& c:actor.components) if (ComponentId(c)==target) current=ComponentName(c);
          if (ImGui::BeginCombo(ComponentName(required).c_str(),current.c_str())) {
            for (auto& c:actor.components) if (CompatiblePart(required,c)) {
              ImGui::PushID(&c);
              if (ImGui::Selectable(ComponentName(c).c_str(),target==ComponentId(c))) target=ComponentId(c);
              ImGui::PopID();
            }
            ImGui::EndCombo();
          }
          ImGui::PopID();
        }
        if (ImGui::Button("Open definition")) level_.openFragment=fragmentPick_;
        ImGui::SameLine();
        bool attach=ImGui::Button("Attach");
        ImGui::SameLine();
        bool run=ImGui::Button("Use inline");
        if (attach || run) {
          fragmentMessage_=AttachFragment(actor,asset,fragmentPick_,attachmentName_,fragmentTargets_,run);
          if (fragmentMessage_.empty()) {
            if (run) {
              if (!total) {
                graphs.emplace(graphs.begin())->name=attachmentName_=="Main"?"Caller":"Main";
                choose(0);
              }
              BehaviorNode call;
              call.op=Operation::InlineFragment;call.target=attachmentName_;
              for (auto& e:graphs.back().nodes) if (e.op==Operation::Entry) call.type=e.type;
              call.x=(50-panX_)/zoom_;call.y=(50-panY_)/zoom_;
              graphs[graphIndex_].nodes.push_back(call);
              card_=int(graphs[graphIndex_].nodes.size())-1;
            } else choose(int(graphs.size())-1);
            ImGui::CloseCurrentPopup();
          }
        }
        ImGui::TextWrapped("Attach listens for events. Use inline inserts a function call. Saving the definition refreshes linked actors.");
        ImGui::TextWrapped("%s",fragmentMessage_.c_str());
      }
      ImGui::EndPopup();
    }
    ImGui::SameLine();
  }
  ImGui::BeginDisabled(fragmentMode_ && total>0); // a fragment is one graph
  if (ImGui::Button("+ Behavior")) {
    graphs.emplace_back().name = "Behavior " + std::to_string(total+1);
    choose(total);
  }
  ImGui::SameLine();
  if (ImGui::Button("Paste") && copied_) {
    graphs.push_back(clipboard_);
    choose(int(graphs.size())-1);
  }
  ImGui::EndDisabled();
  if (!fragmentMode_) EditInputs(actor);
  if (graphs.empty()) {
    ImGui::TextWrapped("Create a behavior or open Level > Add security light for a working example.");
    return;
  }
  auto& graph = graphs[graphIndex_];
  auto& cards = graph.nodes;
  auto visibleVariable=[&](uint64_t id) {
    for (auto& owner:graphs) if (&owner!=&graph &&
        std::find(owner.privateVariables.begin(),owner.privateVariables.end(),id)!=owner.privateVariables.end()) return false;
    return true;
  };
  ImGui::SameLine();
  if (ImGui::Button("Copy")) { clipboard_ = graph; copied_ = true; }
  ImGui::SameLine();
  if (!graph.fragmentId.empty()) {
    if (ImGui::Button("Open definition")) level_.openFragment=graph.fragmentId;
    ImGui::SetItemTooltip("Changes here apply only to this actor.");
    ImGui::SameLine();
  }
  if (!fragmentMode_ && ImGui::Button("Remove")) ImGui::OpenPopup("Remove behavior?");
  if (ImGui::BeginPopup("Remove behavior?")) {
    if (ImGui::Button("Delete this behavior")) {
      auto owned=graph.privateVariables;
      graphs.erase(graphs.begin()+graphIndex_);
      std::erase_if(actor.logic.variables,[&](const auto& v){
        if (std::find(owned.begin(),owned.end(),v.id)==owned.end()) return false;
        for (auto& g:graphs) for (auto& n:g.nodes) if (IsVariable(n.op) && n.componentId==v.id) return false;
        return true;
      });
      choose(0);
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      return;
    }
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Frame")) {
    float left = 0, top = 0, right = 200, bottom = 100;
    for (auto& n : cards) {
      left = std::min(left,n.x-15); top = std::min(top,n.y-15);
      right = std::max(right,n.x+205); bottom = std::max(bottom,n.y+158);
    }
    auto room = ImGui::GetContentRegionAvail();
    zoom_ = std::clamp(std::min((room.x-265)/(right-left),(room.y-55)/(bottom-top)),.35f,1.3f);
    panX_ = -left*zoom_; panY_ = -top*zoom_;
  }
  ImGui::SameLine();
  auto editName=[&](BoardVariable& v,float width) {
    std::string name=v.name;
    ImGui::SetNextItemWidth(width);
    if (ImGui::InputText("##variable",&name,ImGuiInputTextFlags_AutoSelectAll)) {
      if (!RenameVariable(actor.logic,v.id,name))
        ImGui::SetTooltip("Use a unique name, 1-96 characters, without #.");
    }
  };
  auto editDefault=[&](BoardVariable& v) {
    auto& d=v.initial;
    if (v.list) {ImGui::TextDisabled("Empty when Play starts");return;}
    if (v.type==Port::Number) ImGui::DragFloat("Float",&d.number,.01f);
    else if (v.type==Port::Switch) {
      bool on=d.number!=0;
      if (ImGui::Checkbox("Bool",&on)) d.number=on;
    } else if (v.type==Port::Pose || v.type==Port::Vector) {
      ImGui::DragFloat3(v.type==Port::Pose ? "Position" : "Vector",&d.pose.position.x,.05f);
      if (v.type==Port::Pose) {
        ImGui::DragFloat3("Rotation",&d.pose.rotationDeg.x,.5f);
        ImGui::DragFloat3("Scale",&d.pose.scale.x,.01f);
      }
    } else {
      BehaviorNode ref;
      ref.componentId=v.initialComponent;
      ref.slotId=v.slotId;
      ref.instanceId=v.initialActor;
      ref.targetAsset=v.initialAsset;
      std::string caption=ref.slotId ? InputName(actor,ref.slotId) : "None";
      if (v.type==Port::ComponentRef && ref.componentId) caption=TargetCaption(app,actor,ref);
      if (v.type==Port::ActorRef && v.initialPlayer) caption="Player";
      if (v.type==Port::ActorRef && ref.instanceId) {
        caption="Missing actor";
        for (const auto& p:app.scene.actors)
          if (p.enabled && p.id==ref.instanceId && p.asset==ref.targetAsset)
            caption=p.name+" #"+std::to_string(p.id);
      }
      if (ImGui::BeginCombo("##defaultReference",caption.c_str())) {
        if (ImGui::Selectable("None")) {
          ref={};
          v.initialPlayer=false;
        }
        if (v.type==Port::ComponentRef) PickComponentTarget(app,actor,ref,v.owner,false);
        else {
          if (ImGui::Selectable("Player")) {
            ref={};
            v.initialPlayer=true;
          }
          if (PickInput(actor,ref,SlotKind::Actor)) v.initialPlayer=false;
        }
        v.slotId=ref.slotId;
        v.initialActor=ref.instanceId;
        v.initialComponent=ref.componentId;
        v.initialAsset=ref.targetAsset;
        ImGui::EndCombo();
      }
    }
  };
  if (ImGui::Button("Variables")) ImGui::OpenPopup("Board variables");
  if (ImGui::BeginPopup("Board variables")) {
    auto& vars=actor.logic.variables;
    ImGui::TextDisabled("Per instance  /  Shared by this actor's behaviors");
    auto unique=[&](const std::string& name,uint64_t except) {
      return name.find_first_not_of(" \t")!=std::string::npos && name.find('#')==std::string::npos &&
        std::none_of(vars.begin(),vars.end(),[&](auto& v){return v.id!=except && v.name==name;});
    };
    auto add=[&](const char* label,Port type,std::string owner="",bool list=false) {
      if (!ImGui::MenuItem(label)) return;
      BoardVariable v;
      v.type=type;
      v.list=list;
      v.owner=owner;
      for (int j=1;;++j) {
        v.name=std::string(label)+" "+std::to_string(j);
        if (unique(v.name,0)) break;
      }
      vars.push_back(v);
    };
    if (ImGui::BeginMenu("+ Variable")) {
      add("Float",Port::Number);
      add("Bool",Port::Switch);
      add("Vector",Port::Vector);
      add("Transform",Port::Pose);
      add("Actor reference",Port::ActorRef);
      if (ImGui::BeginMenu("List of many")) {
        add("Actors",Port::ActorRef,"",true);
        add("Floats",Port::Number,"",true);
        add("Bools",Port::Switch,"",true);
        add("Vectors",Port::Vector,"",true);
        add("Transforms",Port::Pose,"",true);
        ImGui::EndMenu();
      }
      std::string last;
      for (const auto& f:BoardFields()) if (last!=f.owner) {
        last=f.owner;
        add((f.category+" reference").c_str(),Port::ComponentRef,f.owner);
      }
      ImGui::EndMenu();
    }
    int remove=-1;
    ImGui::BeginChild("Variable list",{360,310});
    for (int i=0;i<int(vars.size());++i) {
      auto& v=vars[i];
      if (!visibleVariable(v.id)) continue;
      ImGui::PushID(i);
      ImGui::Separator();
      editName(v,190);
      for (auto op:{v.list ? Operation::ListAdd : Operation::GetVariable,v.list ? Operation::ForEach : Operation::SetVariable}) {
        ImGui::SameLine();
        if (ImGui::Button(op==Operation::GetVariable ? "Get" : op==Operation::SetVariable ? "Set" : op==Operation::ListAdd ? "Add to" : "For each")) {
          auto& node=cards.emplace_back();
          node.op=op;
          node.componentId=v.id;
          node.type=v.type;
          node.binding=v.owner;
          node.target=v.name;
          node.first=v.initial;
          node.x=((op==Operation::GetVariable || op==Operation::ListAdd ? 30.f : 245.f)-panX_)/zoom_;
          node.y=(40.f-panY_)/zoom_;
          card_=int(cards.size())-1;
          wire_=selectedWire_=-1;
          ImGui::CloseCurrentPopup();
        }
      }
      if (v.list) ImGui::SetItemTooltip("Get, Replace, Remove, Clear, Count, Find: + Add node and type the name of the list.");
      bool used=false;
      for (auto& behavior:graphs) for (auto& n:behavior.nodes)
        used|=IsVariable(n.op) && n.componentId==v.id;
      ImGui::SameLine();
      ImGui::BeginDisabled(used);
      if (ImGui::SmallButton("Delete")) remove=i;
      ImGui::EndDisabled();
      if (used) ImGui::SetItemTooltip("Remove the nodes that use it before deleting.");
      ImGui::PushItemWidth(220);
      editDefault(v);
      ImGui::PopItemWidth();
      ImGui::PopID();
    }
    ImGui::EndChild();
    if (remove>=0) vars.erase(vars.begin()+remove);
    ImGui::TextDisabled("Defaults saved with asset. Values reset on Play.");
    ImGui::EndPopup();
  }
  if (ImGui::Button("+ Add node")) {
    openNodeSearch_ = true;
    insertX_ = (30-panX_)/zoom_;
    insertY_ = (30-panY_)/zoom_;
  }
  if (openNodeSearch_) {
    nodeSearch_.clear();
    ImGui::OpenPopup("Operations");
    openNodeSearch_ = false;
  }
  if (ImGui::BeginPopup("Operations")) {
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(350);
    ImGui::InputTextWithHint("##nodeSearch","Search functions, properties or component type",&nodeSearch_);
    ImGui::Checkbox("Context sensitive",&contextSensitive_);
    const int from = wire_ >= 0 && wire_ < int(cards.size()) ? wire_ : -1;
    const Port type = from < 0 ? Port::None : execWire_ ? Port::Exec : OutputPort(cards[from],wireSignal_);
    const std::string owner = type == Port::ComponentRef ? cards[from].binding : "";
    auto options = NodePalette(actor,contextSensitive_,type,owner);
    for (auto& [id,d]:Events().entries) for (auto op:{Operation::Listen,Operation::Emit}) {
      BehaviorNode n;
      n.op=op;
      EventLibrary::Apply(n,id,d);
      bool compatible=!contextSensitive_ || type==Port::None;
      for (int p=0;p<BehaviorNode::pinCount && !compatible;++p) compatible=InputPort(n,p)==type;
      if (compatible) options.push_back(n);
    }
    if (contextSensitive_ && type==Port::None) {
      for (const auto& candidate:NodePalette(actor,false)) {
        if (candidate.op!=Operation::Reference || std::any_of(options.begin(),options.end(),
            [&](auto& n){return n.op==candidate.op && n.binding==candidate.binding;})) continue;
        for (auto& placed:app.scene.actors) {
          const auto* asset=FindActorAsset(app.actorAssets,placed.asset);
          if (placed.enabled && asset && std::any_of(asset->components.begin(),asset->components.end(),
              [&](auto& c){return ComponentType(c)==candidate.binding;})) {
            options.push_back(candidate);
            break;
          }
        }
      }
    }
    auto clean = [](std::string s) {
      std::erase_if(s,[](unsigned char c){ return !std::isalnum(c); });
      for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
      return s;
    };
    const auto search = clean(nodeSearch_);
    bool any = false;
    if (ImGui::BeginChild("Results",{360,320})) {
      if (from>=0 && type!=Port::None && type!=Port::Exec &&
          std::string("promotetovariablecache").find(search)!=std::string::npos) {
        any=true;
        if (ImGui::Selectable("Promote to variable")) {
          BoardVariable v;
          v.type=type;
          v.owner=owner;
          for (int k=1;;++k) {
            v.name="Variable "+std::to_string(k);
            if (std::none_of(actor.logic.variables.begin(),actor.logic.variables.end(),
                [&](const auto& other){return other.name==v.name;})) break;
          }
          actor.logic.variables.push_back(v);
          auto& setter=cards.emplace_back();
          setter.op=Operation::SetVariable;
          setter.type=type;
          setter.componentId=v.id;
          setter.binding=owner;
          setter.target=v.name;
          setter.x=insertX_;
          setter.y=insertY_;
          card_=int(cards.size())-1;
          graph.wires.push_back({from,card_,0});
          if (IsEvent(cards[from].op) || HasExecution(cards[from]))
            graph.wires.push_back({from,card_,2});
          selectedWire_=wire_=-1;
          ImGui::CloseCurrentPopup();
        }
      }
      for (const auto& prototype : options) {
        if (IsVariable(prototype.op) && !visibleVariable(prototype.componentId)) continue;
        auto label = NodeTitle(prototype);
        auto* field = FieldFor(prototype);
        if (IsVariable(prototype.op)) label+=IsListNode(prototype.op) ? "    / List" : "    / Variable";
        if (field) label += "    / "+field->category;
        if (prototype.op == Operation::Reference) {
          for (const auto& f : BoardFields())
            if (f.owner == prototype.binding) { label = f.category+" reference"; break; }
        }
        if (prototype.op==Operation::Reference) label+="  / Find or cache";
        if (clean(label+" "+prototype.binding).find(search)==std::string::npos &&
            (!field || clean(std::string(prototype.op==Operation::ReadField ? "Get " : "Set ")+field->label).find(search)==std::string::npos)) continue;
        any = true;
        if (!ImGui::Selectable(label.c_str())) continue;
        auto& n = cards.emplace_back(prototype);
        selectedWire_ = -1;
        if (n.op == Operation::Input || n.op == Operation::Output) n.target = "Value";
        n.x = insertX_;
        n.y = insertY_;
        // Start from identity so a rotation-only blend introduces no travel.
        card_ = int(cards.size())-1;
        if (from >= 0 && type != Port::None)
          for (int pin=0;pin<BehaviorNode::pinCount;++pin) {
            if (n.op==Operation::Tween && (cards[from].op==Operation::OverlapEnd || cards[from].op==Operation::InteractEnd) && pin==0) continue;
            if (InputPort(n,pin) != type) continue;
            if (type==Port::ComponentRef && n.op!=Operation::Attach && n.op!=Operation::ComponentWorld && n.op!=Operation::Emit && (n.op==Operation::SetVariable ? n.binding!=owner : !field || field->owner!=owner)) continue;
            if (n.op==Operation::FilterActor && !IsVariable(cards[from].op) && OutputPort(cards[from],wireSignal_)==Port::ActorRef) {
              graph.wires.push_back({from,card_,0});
              graph.wires.push_back({from,card_,2});
            } else graph.wires.push_back({from,card_,pin,511,wireSignal_});
            break;
          }
        wire_ = -1;
        ImGui::CloseCurrentPopup();
        break;
      }
      if (!any) ImGui::TextDisabled("No matching nodes");
    }
    ImGui::EndChild();
    ImGui::EndPopup();
  }
  auto& wires = graph.wires;
  if (selectedWire_ >= int(wires.size())) selectedWire_ = -1;
  if (deletePressed_) {
    if (selectedWire_>=0) wires.erase(wires.begin()+selectedWire_);
    else actor_edits::DeleteNode(graph,card_);
    card_=wire_=selectedWire_=-1;
    draggingCard_=false;
  }
  if (graph.implicitTick) ImGui::Checkbox("Legacy implicit Tick", &graph.implicitTick);
  int count = int(cards.size());
  if (card_ >= count) card_ = -1;
  if (wire_ >= count) wire_ = -1;
  ImGui::SameLine();
  ImGui::TextDisabled(wire_ < 0 ? "Output then input  |  Middle drag to pan  |  Wheel to zoom" : "Pick an input or right-click to search. Esc cancels");
  auto issue = CheckBehavior(graph,actor);
  if (!issue.empty()) ImGui::TextColored(ui::kWarning,"%s",issue.c_str());
  const float width = std::max(160.f,ImGui::GetContentRegionAvail().x-242);
  if (ImGui::BeginChild("Graph",{width,0},ImGuiChildFlags_Borders,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)) {
    auto origin = ImGui::GetCursorScreenPos();
    auto room = ImGui::GetContentRegionAvail();
    const auto canvasEnd = ImVec2(origin.x+room.x,origin.y+room.y);
    auto* dl = ImGui::GetWindowDrawList();
    const auto& io = ImGui::GetIO();
    auto mouse = io.MousePos;
    bool hover = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin,canvasEnd);
    if (hover && io.MouseWheel) {
      float old = zoom_;
      zoom_ = std::clamp(old+io.MouseWheel*.1f,.35f,1.5f);
      panX_ += (mouse.x-origin.x-panX_)*(1-zoom_/old);
      panY_ += (mouse.y-origin.y-panY_)*(1-zoom_/old);
    }
    if (hover && ImGui::IsMouseDragging(2)) {
      panX_ += io.MouseDelta.x; panY_ += io.MouseDelta.y;
    }
    if (hover && ImGui::IsMouseClicked(1)) {
      insertX_ = (mouse.x-origin.x-panX_)/zoom_;
      insertY_ = (mouse.y-origin.y-panY_)/zoom_;
      openNodeSearch_ = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) wire_ = -1;
    if (!ImGui::IsMouseDown(0)) draggingCard_ = false;
    if (draggingCard_ && card_ >= 0 && ImGui::IsMouseDown(0)) {
      cards[card_].x += io.MouseDelta.x/zoom_;
      cards[card_].y += io.MouseDelta.y/zoom_;
    }
    auto point = [&](int i,float x,float y) {
      return ImVec2(origin.x+panX_+(cards[i].x+x)*zoom_,origin.y+panY_+(cards[i].y+y)*zoom_);
    };
    auto color = [](Port p) -> ImU32 {
      switch (p) {
        case Port::ActorRef: return IM_COL32(255,191,98,255);
        case Port::ComponentRef: return IM_COL32(252,126,194,255);
        case Port::Exec: return IM_COL32_WHITE;
        case Port::Switch: return IM_COL32(249,167,91,255);
        case Port::Pose: return IM_COL32(186,150,255,255);
        case Port::Vector: return IM_COL32(127,189,255,255);
        default: return IM_COL32(85,220,191,255);
      }
    };
    auto name = [](Port p) {
      switch (p) {
        case Port::ActorRef: return "Actor";
        case Port::ComponentRef: return "Target";
        case Port::Exec: return "Exec";
        case Port::Vector: return "XYZ";
        case Port::Switch: return "Bool";
        case Port::Number: return "Float";
        case Port::Pose: return "TRS";
        default: return "";
      }
    };
    // Child pins keep fixed IDs even when another socket is collapsed.
    auto rowsBefore = [&](int i,int parent) {
      int rows = 0;
      for (int p : {0,1,3}) if (p < parent && cards[i].split(p)) {
        auto type = InputPort(cards[i],p);
        rows += type == Port::Pose ? 9 : type == Port::Vector ? 3 : 0;
      }
      return rows;
    };
    auto height = [&](int i){
      if (cards[i].op==Operation::LineTrace) return 242.f+27.f*rowsBefore(i,4);
      if (cards[i].op==Operation::Tween) return 262.f;
      if (cards[i].op==Operation::PlayMove) return std::max(145.f,54.f+28.f*LastSignal(cards[i]));
      if (cards[i].op==Operation::Hit) return 172.f;
      return 145.f+27.f*rowsBefore(i,4)+28.f*std::min<size_t>(6,cards[i].eventFields.size());
    };
    auto pinY = [&](int i,int pin) {
      if (cards[i].op==Operation::Tween) return 39.f+29.f*pin;
      if (pin>=BehaviorNode::firstExtra) return 126.f+28.f*(pin-BehaviorNode::firstExtra);
      if (pin < 4) return pin == 2 ? 39.f : pin == 3 ? 124.f : 70.f+float(pin)*28.f;
      return (cards[i].op==Operation::LineTrace?245.f:158.f)+28.f*float(cards[i].eventFields.size())+27.f*(rowsBefore(i,BehaviorNode::parentOf(pin))+BehaviorNode::channel(pin));
    };
    auto inputPoint = [&](int i,int pin) { return point(i,0,pinY(i,pin)); };
    dl->AddRectFilled(origin,canvasEnd,IM_COL32(19,24,30,255));
    const float spacing = zoom_ < .65f ? 44*zoom_ : 22*zoom_;
    for (float x=origin.x+std::fmod(panX_,spacing); x<canvasEnd.x; x+=spacing)
      for (float y=origin.y+std::fmod(panY_,spacing); y<canvasEnd.y; y+=spacing)
        dl->AddCircleFilled({x,y},1.f,IM_COL32(54,65,74,190),4);
    // Execution owns the first row only on nodes that actually have it.
    auto outputY = [&](int i,bool exec,int signal=0) {
      if (cards[i].op==Operation::Tween) return 39.f+29.f*(exec ? signal : 7);
      const int row = !exec && (IsEvent(cards[i].op) || HasExecution(cards[i])) ? (IsLoop(cards[i].op) ? 2 : 1) : 0;
      return 39.f + 31.f*row + 28.f*signal;
    };
    auto outputPoint = [&](int i,bool exec,int signal=0) { return point(i,180,outputY(i,exec,signal)); };
    auto dist2 = [&](ImVec2 p) {
      float x = p.x-mouse.x, y = p.y-mouse.y;
      return x*x+y*y;
    };
    float best = 64;
    int hit = -1;
    for (int j=0; j<int(wires.size()); ++j) {
      const auto& w = wires[j];
      if (w.from < 0 || w.to < 0 || w.from >= count || w.to >= count) continue;
      const auto p = InputPort(cards[w.to],w.pin);
      auto a = outputPoint(w.from,p==Port::Exec,w.signal), b = inputPoint(w.to,w.pin);
      float tangent = std::clamp(std::abs(b.x-a.x)*.45f,18.f,100.f);
      ImVec2 c{a.x+tangent,a.y}, d{b.x-tangent,b.y};
      auto col = color(p);
      unsigned all = p == Port::Pose ? 511u : p == Port::Vector ? 7u : 1u;
      if (p != Port::Exec && !(w.fields & all)) col = IM_COL32(96,96,96,255);
      if (selectedWire_ == j) dl->AddBezierCubic(a,c,d,b,IM_COL32(40,150,225,255),7);
      dl->AddBezierCubic(a,c,d,b,col,2.5f);
      ImVec2 mid{(a.x+b.x)*.5f,(a.y+b.y)*.5f};
      dl->AddCircleFilled(mid,5,col);
      if ((w.fields & all) != all) dl->AddCircle(mid,8,IM_COL32_WHITE);
      // Hit test actual cubic segments, including nearly vertical wires.
      ImVec2 last = a;
      for (int k=1; k<=32; ++k) {
        float t = k/32.f, s = 1-t;
        ImVec2 q{s*s*s*a.x+3*s*s*t*c.x+3*s*t*t*d.x+t*t*t*b.x,
                 s*s*s*a.y+3*s*s*t*c.y+3*s*t*t*d.y+t*t*t*b.y};
        float dx = q.x-last.x, dy = q.y-last.y;
        float f = std::clamp(((mouse.x-last.x)*dx+(mouse.y-last.y)*dy)/std::max(.001f,dx*dx+dy*dy),0.f,1.f);
        float distance = dist2({last.x+dx*f,last.y+dy*f});
        if (distance < best) { best = distance; hit = j; }
        last = q;
      }
    }
    if (wire_ >= 0) {
      auto a = outputPoint(wire_,execWire_,wireSignal_);
      dl->AddBezierCubic(a,{a.x+40,a.y},{mouse.x-40,mouse.y},mouse,
          color(execWire_ ? Port::Exec : OutputPort(cards[wire_],wireSignal_)),2);
    }
    for (int i=0; i<count; ++i) {
      auto& n = cards[i];
      auto spec = DescribeCard(n);
      auto a = point(i,0,0), b = point(i,180,height(i));
      const auto accent = IsEvent(n.op) ? IM_COL32(249,181,103,255) :
          HasExecution(n) ? IM_COL32(102,219,190,255) : color(spec.output);
      dl->AddRectFilled({a.x+2,a.y+5},{b.x+2,b.y+5},IM_COL32(0,0,0,85),8);
      dl->AddRectFilled(a,b,IM_COL32(32,39,47,255),8);
      dl->AddRectFilled(a,point(i,180,27),IM_COL32(47,57,68,255),8,ImDrawFlags_RoundCornersTop);
      dl->AddLine(point(i,1,27),point(i,179,27),accent,1.5f);
      dl->AddRect(a,b,i == card_ ? accent : IM_COL32(79,91,105,255),8,0,i == card_ ? 2.f : 1.f);
      if (height(i)>145 && n.op!=Operation::Tween && n.op!=Operation::PlayMove && n.op!=Operation::Hit) dl->AddLine(point(i,6,144),point(i,174,144),IM_COL32(79,91,105,255));
      auto text = [&](float x,float y,std::string s) {
        dl->AddText(ImGui::GetFont(),14*zoom_,point(i,x,y),IM_COL32(231,236,242,255),s.c_str());
      };
      const auto title = NodeTitle(n);
      auto heading=std::to_string(i+1)+" "+title;
      float width=ImGui::CalcTextSize(heading.c_str()).x/ImGui::GetFontSize();
      float font=std::clamp(163.f/std::max(width,1.f),10.f,14.f);
      if (width*font>163) heading=heading.substr(0,22)+"...";
      dl->AddText(ImGui::GetFont(),font*zoom_,point(i,8,6),IM_COL32(231,236,242,255),heading.c_str());
      for (int p=0; p<BehaviorNode::pinCount; ++p) {
        Port port = InputPort(n,p);
        if (port == Port::None) continue;
        const bool expanded = n.split(p) && (port == Port::Vector || port == Port::Pose);
        if (!expanded) dl->AddCircleFilled(inputPoint(i,p),5,color(port));
        std::string pinLabel = name(port);
        if (p == 1 && port != Port::ComponentRef) pinLabel = "B "+pinLabel;
        if (p == 3) pinLabel = "C "+pinLabel;
        if (p == 0 && n.op == Operation::Timeline) pinLabel = "Pause";
        if (p != 2 && n.op == Operation::Function) {
          if (n.binding == "Make transform") pinLabel = p == 0 ? "Position" : p == 1 ? "Rotation" : "Scale";
          if (n.binding == "Make vector") pinLabel = p == 0 ? "X" : p == 1 ? "Y" : "Z";
          if (n.binding == "Rotate around pivot") pinLabel = p == 0 ? "Point" : p == 1 ? "Pivot" : "Rotation";
          if (n.binding == "Rotate around axis") pinLabel = p == 0 ? "Vector" : p == 1 ? "Axis" : "Degrees";
          if (n.binding == "Orbit actor") pinLabel = p == 0 ? "Pivot" : "Rotation";
          if (n.binding == "Project on plane") pinLabel = p == 0 ? "Vector" : "Normal";
          if (n.binding == "Project point on plane") pinLabel = p == 0 ? "Point" : p == 1 ? "Origin" : "Normal";
        }
        const int parent = BehaviorNode::parentOf(p);
        if (n.op==Operation::Emit && p==0 && !n.payloadName.empty()) pinLabel=n.payloadName.substr(0,9);
        if (p==1 && port==Port::ActorRef) pinLabel="Target";
        if (n.op>=Operation::ParentActor && n.op<=Operation::ChildCount && p==0) pinLabel="Target";
        if (n.op==Operation::ChildActor && p==1) pinLabel="Index";
        if ((n.op==Operation::Attach || n.op==Operation::AttachActor) && p<2)
          pinLabel=p?"Offset":"Parent";
        if ((n.op==Operation::LineTrace || (n.op>=Operation::TraceActor && n.op<=Operation::TraceNormal)) && p<2) pinLabel=p?"End":"Start";
        if (p>=BehaviorNode::firstExtra) pinLabel=n.eventFields[p-BehaviorNode::firstExtra].name.substr(0,9);
        if (p >= 4 && p<BehaviorNode::firstExtra && n.op!=Operation::Tween) {
          const int k = BehaviorNode::channel(p);
          pinLabel = parent == 0 ? "A " : parent == 1 ? "B " : "C ";
          if (InputPort(n,parent) == Port::Pose) pinLabel += k<3 ? "Pos " : k<6 ? "Rot " : "Scl ";
          pinLabel += "XYZ"[k%3];
        }
        if (n.op==Operation::Tween) pinLabel=tweenCommands[p];
        if (const char* better=GamePinLabel(n,p)) pinLabel=better;
        if (p==0 && n.op==Operation::PlayMove) pinLabel="Speed";
        if (p==0 && n.op==Operation::MoveTime) pinLabel="0 to 1";
        text(10,pinY(i,p)-7.f,pinLabel);
        if ((port==Port::ComponentRef && !FieldFor(n)) || port == Port::ActorRef || port == Port::Exec || std::any_of(wires.begin(),wires.end(),
            [&](const Wire& w){ return w.to == i && w.pin == p; })) continue;

        // Only the topmost card under the pointer owns its controls.
        bool covered = false;
        for (int j=i+1; j<count; ++j)
          if (ImGui::IsMouseHoveringRect(point(j,0,0),point(j,180,height(j)))) covered = true;
        ImGui::PushID(i);
        ImGui::PushID(p);
        auto& value = n.defaultFor(parent);
        const float left = pinLabel.size() > 7 ? 84.f : 63.f;
        const float right = n.op==Operation::LineTrace ? 100.f : (p==0 && spec.output!=Port::None && spec.output!=Port::Exec ? 124.f : 171.f);
        const float widthPx = (right-left)*zoom_;
        auto at = inputPoint(i,p);
        ImGui::SetCursorScreenPos({at.x+left*zoom_,at.y-10*zoom_});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(2,1));
        ImGui::SetNextItemWidth(widthPx);
        const bool disabled = covered && !ImGui::IsPopupOpen("Fields");
        if (disabled) ImGui::BeginDisabled();
        if (port == Port::Number) {
          float& number = p>=4 && p<BehaviorNode::firstExtra ? BehaviorNode::axisValue(value.pose,BehaviorNode::channel(p))
                              : n.usesThreshold(p) ? n.value : value.number;
          ImGui::DragFloat("##number",&number,.05f,0,0,"%.4g");
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("Drag or Ctrl+click to type");
        } else if (port == Port::Switch) {
          bool on = value.number != 0;
          if (ImGui::Checkbox("##switch",&on)) value.number = on ? 1.f : 0.f;
        } else {
          const char* label = expanded ? "Split" : port == Port::Pose ? "TRS..." : port == Port::Vector ? "XYZ..." : "Choose...";
          if (ImGui::Button(label,{widthPx,20*zoom_})) ImGui::OpenPopup("Fields");
        }
        if (!covered && (ImGui::IsItemHovered() || ImGui::IsItemActive())) {
          hover = false;
          if (ImGui::IsMouseClicked(0)) {
            card_ = i;
            selectedWire_ = wire_ = -1;
            draggingCard_ = false;
          }
        }
        if (disabled) ImGui::EndDisabled();
        ImGui::PopStyleVar();
        if (ImGui::BeginPopup("Fields")) {
          ImGui::PushItemWidth(240);
          if (port == Port::ComponentRef) {
            if (auto* field=FieldFor(n)) PickComponentTarget(app,actor,n,field->owner);
          } else {
            const bool linked = std::any_of(wires.begin(),wires.end(),[&](const Wire& w){
              return w.to == i && w.pin >= 4 && BehaviorNode::parentOf(w.pin) == p;
            });
            ImGui::BeginDisabled(linked || p>=BehaviorNode::firstExtra);
            if (ImGui::Button(expanded ? "Merge channels" : "Split into float pins")) {
              n.splitInputs ^= 1u<<p;
              ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            if (linked) ImGui::TextDisabled("Disconnect channel wires to merge.");
            if (!expanded) {
            ImGui::DragFloat3(port == Port::Pose ? "Position" : "XYZ",&value.pose.position.x,.05f);
            if (port == Port::Pose) {
              ImGui::DragFloat3("Rotation",&value.pose.rotationDeg.x,.5f);
              ImGui::DragFloat3("Scale",&value.pose.scale.x,.01f);
            }
            }
          }
          ImGui::PopItemWidth();
          ImGui::EndPopup();
        }
        ImGui::PopID();
        ImGui::PopID();
      }
      if (n.op==Operation::Tween) {
        for (int k=0;k<7;++k) {
          dl->AddCircleFilled(outputPoint(i,true,k),5,IM_COL32_WHITE);
          text(105,outputY(i,true,k)-7.f,tweenSignals[k]);
        }
      } else if (LastSignal(n)>0) {
        for (int k=0;k<=LastSignal(n);++k) {
          dl->AddCircleFilled(outputPoint(i,true,k),5,IM_COL32_WHITE);
          text(114,outputY(i,true,k)-7.f,IsLoop(n.op)?std::string(loopSignals[k]):SignalName(n,k).substr(0,9));
        }
      } else if (IsEvent(n.op) || HasExecution(n)) {
        dl->AddCircleFilled(outputPoint(i,true),5,IM_COL32_WHITE);
        text(130,outputY(i,true)-7.f,"Exec");
      }
      if (spec.output != Port::None && spec.output != Port::Exec) {
        dl->AddCircleFilled(outputPoint(i,false),5,color(spec.output));
        if (n.op==Operation::ComponentWorld || n.op==Operation::LineTrace) {
          const char* outputs[]={"Hit Actor","Component","Position","Normal","Distance","Hit","Pose","Position","Rotation","Forward"};
          for (int k=0;k<(n.op==Operation::LineTrace?6:4);++k) {
            dl->AddCircleFilled(outputPoint(i,false,k),5,color(OutputPort(n,k)));
            text(103,outputY(i,false,k)-7.f,outputs[n.op==Operation::LineTrace?k:k+6]);
          }
        } else if (GameOutputLabel(n,0)) {
          for (int k=0;k<=MoreOutputs(n);++k) {
            dl->AddCircleFilled(outputPoint(i,false,k),5,color(OutputPort(n,k)));
            text(125,outputY(i,false,k)-7.f,GameOutputLabel(n,k));
          }
        } else if (OverlapEvent(n.op)) text(51,outputY(i,false)-7.f,"Overlapping Actor");
        else if (n.op==Operation::Listen) {
          text(52,outputY(i,false)-7.f,n.payloadName.empty()?name(spec.output):n.payloadName.substr(0,15));
          for (int k=0;k<std::min(6,int(n.eventFields.size()));++k) {
            dl->AddCircleFilled(outputPoint(i,false,k+1),5,color(n.eventFields[k].type));
            text(52,outputY(i,false,k+1)-7.f,n.eventFields[k].name.substr(0,15));
          }
        }
        else text(130,outputY(i,false)-7.f,n.op==Operation::Tween ? "Alpha" : name(spec.output));
      }
      if (FieldFor(n) || n.op == Operation::Reference) {
        std::string target = TargetCaption(app,actor,n);
        for (const auto& w : wires) if (w.to == i && w.pin == 1) target = "Wired";
        text(10,117,target.substr(0,18));
      } else if (!n.target.empty() && !IsVariable(n.op) && n.op<Operation::Entry && InputPort(n,3)==Port::None)
        text(10,118,n.target.substr(0,18));
    }
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(room);
    if (hover && ImGui::IsMouseClicked(0)) {
      draggingCard_ = false;
      selectedWire_ = -1;
      card_ = -1;
      for (int i=count-1; i>=0; --i) {
        auto a = point(i,0,0), b = point(i,180,height(i));
        if (mouse.x < a.x-9 || mouse.x > b.x+9 || mouse.y < a.y || mouse.y > b.y) continue;
        card_ = i;
        const auto& node = cards[i];
        const auto output = DescribeCard(node).output;
        bool exec = (IsEvent(node.op) || HasExecution(node)) && dist2(outputPoint(i,true)) <= 80;
        int signal=0;
        const int lastExec=ExecOutputs(node)-1;
        if (lastExec>0)
          for (int k=1;k<=lastExec;++k)
            if (dist2(outputPoint(i,true,k))<=80) { signal=k; exec=true; }
        const int extra=MoreOutputs(node);
        if (!exec)
          for (int k=1;k<=extra;++k)
            if (dist2(outputPoint(i,false,k))<=80) signal=k;
        if (exec || signal || (output != Port::None && output != Port::Exec && dist2(outputPoint(i,false)) <= 80)) {
          wire_ = i;
          execWire_ = exec;
          wireSignal_=signal;
        } else if (wire_ >= 0 && wire_ != i) {
          auto type = execWire_ ? Port::Exec : OutputPort(cards[wire_],wireSignal_);
          for (int p=0; p<BehaviorNode::pinCount; ++p) {
            if (node.split(p) || type != InputPort(node,p) || dist2(inputPoint(i,p)) > 110) continue;
            if (type==Port::ComponentRef && node.op==Operation::SetVariable && node.binding!=cards[wire_].binding) continue;
            if (type == Port::ComponentRef && FieldFor(node) && (cards[wire_].op==Operation::Reference || IsVariable(cards[wire_].op)) && FieldFor(node)->owner != cards[wire_].binding) continue;
            std::erase_if(wires,[&](const Wire& w){ return w.to == i && w.pin == p; });
            if (node.op==Operation::FilterActor && !IsVariable(cards[wire_].op) && OutputPort(cards[wire_],wireSignal_)==Port::ActorRef) {
              int other=p==0 ? 2 : 0;
              std::erase_if(wires,[&](const Wire& w){return w.to==i && w.pin==other;});
              wires.push_back({wire_,i,other});
            }
            wires.push_back({wire_,i,p,511,wireSignal_});
            selectedWire_ = int(wires.size())-1;
            card_ = wire_ = -1;
            break;
          }
        } else draggingCard_ = true;
        break;
      }
      if (card_ < 0 && selectedWire_ < 0) {
        selectedWire_ = hit;
        wire_ = -1;
      }
    }
  }
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("Properties",{0,0},ImGuiChildFlags_Borders)) {
    ImGui::TextDisabled("BEHAVIOR");
    ImGui::SetNextItemWidth(-1);
    ImGui::BeginDisabled(!graph.fragmentId.empty());
    ImGui::InputText("##name",&graph.name);
    ImGui::EndDisabled();
    if (!graph.fragmentId.empty()) {
      ImGui::SeparatorText(graph.inlineOnly?"Inline fragment":"Attached fragment");
      ImGui::TextWrapped("This graph belongs to the actor. Edit values here for overrides. Open definition to change wiring for all actors.");
      for (auto& node:graph.nodes) if (node.op==Operation::Listen)
        ImGui::TextWrapped("Runs on %s",node.target.c_str());
    }
    if (selectedWire_ >= 0) {
      auto& w = wires[selectedWire_];
      ImGui::SeparatorText("WIRE");
      ImGui::Text("Card %d to %d",w.from+1,w.to+1);
      auto port = w.to >= 0 && w.to < count ? InputPort(cards[w.to],w.pin) : Port::None;
      if (port==Port::Exec && w.from>=0 && w.from<count && cards[w.from].op==Operation::Tween) {
        ImGui::TextUnformatted("Fire on");
        ImGui::Combo("##signal",&w.signal,tweenSignals,7);
      }
      if (port == Port::Pose || port == Port::Vector) {
        const char* groups[] = {"Location","Rotation (deg)","Scale"};
        for (int j=0; j<(port == Port::Pose ? 3 : 1); ++j) {
          ImGui::PushID(j);
          ImGui::TextUnformatted(port == Port::Vector ? "Vector" : groups[j]);
          for (int k=0; k<3; ++k) {
            if (k) ImGui::SameLine();
            ImGui::CheckboxFlags(k == 0 ? "X" : k == 1 ? "Y" : "Z",&w.fields,1u<<(3*j+k));
          }
          ImGui::PopID();
        }
        ImGui::TextWrapped("Unchecked axes retain destination values. Pure calculations use defaults.");
      } else if (port != Port::Exec) ImGui::CheckboxFlags("Transfer value",&w.fields,1u);
      if (ImGui::Button("Disconnect")) {
        wires.erase(wires.begin()+selectedWire_);
        selectedWire_ = -1;
      }
    } else if (card_ >= 0) {
      auto& n = cards[card_];
      ImGui::PushID(card_);
      ImGui::SeparatorText(NodeTitle(n).c_str());
      if (!graph.fragmentBase.empty() && n.definitionNode && graph.fragmentBase.size()<=262144) {
        auto source=json::parse(graph.fragmentBase,nullptr,false);
        if (source.is_object() && source.contains("nodes")) for (auto& node:source.at("nodes")) {
          if (!node.is_object() || !node.contains("definitionNode") || node["definitionNode"]!=n.definitionNode) continue;
          auto local=json(n);
          local["x"]=node["x"];local["y"]=node["y"];
          if (local!=node) {
            ImGui::TextDisabled("Overridden on this actor");
            if (ImGui::Button("Reset node to definition")) {
              try {
                auto reset=node.get<BehaviorNode>();
                reset.x=n.x;reset.y=n.y;
                n=std::move(reset);
              } catch (const std::exception&) {fragmentMessage_="Invalid node snapshot";}
            }
          } else ImGui::TextDisabled("Inherited from definition");
          break;
        }
      }
      if (n.op==Operation::InputAction) {
        if (ImGui::BeginCombo("Action",n.target.empty()?"Choose input":n.target.c_str())) {
          for (auto& action:ActionNames(actor)) if (ImGui::Selectable(action.c_str(),n.target==action)) n.target=action;
          ImGui::EndCombo();
        }
        ImGui::InputText("Action name",&n.target);
        ImGui::TextWrapped("Bind this action in the actor Input tab. Held fires every step while down.");
      }
      if ((n.op>=Operation::PlayMove && n.op<=Operation::OnMark)) MoveDetails(app,actor,n);
      if (n.op==Operation::FindComponent) {
        ImGui::InputText("Component name",&n.target);
        ImGui::TextWrapped("Requires a unique name on the supplied actor.");
      }
      if (n.op==Operation::Attach || n.op==Operation::AttachActor) {
        if (n.op==Operation::Attach && n.binding.empty()) {
          ImGui::TextWrapped("Legacy carry socket. The component offset follows the holder and the item counts as held.");
        } else {
          bool wired=std::any_of(wires.begin(),wires.end(),[&](const Wire& w){
            return w.to>=0 && w.to<int(cards.size()) && &cards[w.to]==&n && (w.pin==1 || (w.pin>=4 && w.pin<BehaviorNode::firstExtra && BehaviorNode::parentOf(w.pin)==1));
          });
          ImGui::BeginDisabled(wired);
          if (ImGui::BeginCombo("Attachment rule",n.binding.c_str())) {
            for (auto rule:{"Keep World","Keep Relative","Snap","Offset"})
              if (ImGui::Selectable(rule,n.binding==rule)) n.binding=rule;
            ImGui::EndCombo();
          }
          ImGui::EndDisabled();
          if (wired) ImGui::TextWrapped("Disconnect the offset before changing the attachment rule.");
          ImGui::TextWrapped("Attaches this actor. Disable physics simulation first. Detach keeps the current world pose.");
        }
      }
      if (n.op>=Operation::ParentActor && n.op<=Operation::ChildCount)
        ImGui::TextWrapped("Target defaults to Self. Child indices start at zero. Use Actor Valid to check a missing result.");
      if (n.op==Operation::SetVariable && n.type==Port::ActorRef) {
        if (ImGui::Checkbox("Clear reference",&n.excludeMatch) && n.excludeMatch)
          std::erase_if(wires,[&](auto& w){return w.to==card_ && w.pin==0;});
      }
      if (n.op==Operation::Hold) ImGui::SliderFloat("Carry distance (m)",&n.value,.25f,4.f);
      if (n.op==Operation::Release) ImGui::SliderFloat("Throw speed (m/s)",&n.value,0,100);
      if (n.op==Operation::RequestInteraction) ImGui::InputTextWithHint("Verb","Interact",&n.target);
      if (n.op==Operation::AddImpulse || n.op==Operation::AddForce) ImGui::TextWrapped("Uses mass from the first collision box on the actor.");
      if (n.op==Operation::LineTrace || (n.op>=Operation::TraceActor && n.op<=Operation::TraceNormal)) {
        ImGui::TextWrapped("First vector is the world start, second is the world end.");
        if (ImGui::BeginCombo("Channel",n.binding.empty()?"World + Actors":n.binding.c_str())) {
          for (auto s:{"World + Actors","World","Actors","Triggers","Player","Everything"})
            if (ImGui::Selectable(s,n.binding==s)) n.binding=s;
          ImGui::EndCombo();
        }
        if (n.op==Operation::LineTrace) ImGui::TextWrapped("With a radius a ball of that size is tested on its way, instead of a thin line.");
      }
      GameNodeDetails(app,actor,n,[&]{std::erase_if(wires,[&](auto& w){return w.to==card_ && w.pin!=2;});});
      if (n.binding.starts_with("event/")) {
        ImGui::TextWrapped("Shared event  /  %s",n.target.c_str());
        if (ImGui::Button("Edit event definition")) level_.openEvent=n.binding.substr(6);
        if (n.op==Operation::Emit) ImGui::TextWrapped("Target defaults to self.");
      } else if (n.op>=Operation::Entry && n.op<=Operation::InlineFragment) {
        if (n.op!=Operation::Return) ImGui::InputText("Name",&n.target);
        auto typePicker=[](const char* label,Port& type) {
          int selected=type==Port::ActorRef?4:int(type)-1;
          if (ImGui::Combo(label,&selected,"Bool\0Float\0Transform\0Vector\0Actor\0"))
            type=selected==4?Port::ActorRef:Port(selected+1);
        };
        typePicker("Payload",n.type);
        if (n.op==Operation::Listen || n.op==Operation::Emit) {
          ImGui::InputTextWithHint("##primary","Primary field name",&n.payloadName);
          ImGui::SeparatorText(n.op==Operation::Listen?"Event outputs":"Event inputs");
          for (int k=0;k<int(n.eventFields.size());++k) {
            ImGui::PushID(k);
            auto& field=n.eventFields[k];
            ImGui::InputText("Field",&field.name);
            typePicker("Type",field.type);
            bool remove=ImGui::SmallButton("Remove field");
            ImGui::PopID();
            if (remove) {
              std::erase_if(wires,[&](Wire& w){
                if (n.op==Operation::Emit && w.to==card_) {
                  if (w.pin==BehaviorNode::firstExtra+k) return true;
                  if (w.pin>BehaviorNode::firstExtra+k) --w.pin;
                }
                if (n.op==Operation::Listen && w.from==card_) {
                  if (w.signal==k+1) return true;
                  if (w.signal>k+1) --w.signal;
                }
                return false;
              });
              n.eventFields.erase(n.eventFields.begin()+k);
              break;
            }
          }
          if (n.eventFields.size()<BehaviorNode::maxExtra && ImGui::Button("+ Event field"))
            n.eventFields.push_back({"Field"+std::to_string(n.eventFields.size()+2)});
          ImGui::TextWrapped("Add Dispatch Event by name from the node search to copy these ports.");
        }
        if (n.op==Operation::Call || n.op==Operation::Emit)
          ImGui::TextWrapped("Leave Actor disconnected for self. Wire an actor reference for another target.");
        if (n.op==Operation::Listen) {
          ImGui::TextWrapped("Connect execution and the fields your handler uses.");
        }
      }
      if (n.op==Operation::SpawnActor && ImGui::BeginCombo("Actor class",n.targetAsset.empty()?"Choose...":n.targetAsset.c_str())) {
        for (auto& a:app.actorAssets) if (a.kind==ActorKind::Object && ImGui::Selectable(a.name.c_str(),n.targetAsset==a.name))
          n.targetAsset=a.name;
        ImGui::EndCombo();
      }
      if (n.op==Operation::FindActor) ImGui::InputText("Instance name",&n.findName);
      ImGui::PushItemWidth(-1);
      if (IsVariable(n.op)) {
        for (auto& v:actor.logic.variables) if (v.id==n.componentId) {
          ImGui::TextUnformatted("Variable name");
          editName(v,-1.f);
          ImGui::TextUnformatted("Default at Play start");
          ImGui::PushItemWidth(std::max(80.f,ImGui::GetContentRegionAvail().x-70.f));
          editDefault(v);
          ImGui::PopItemWidth();
          ImGui::TextWrapped(v.list ? "Every behavior of this actor sees the same list." : "Shared by Get and Set in this actor. A Set input replaces the default when it executes.");
          break;
        }
      }
      if (n.op==Operation::FilterActor) {
        ImGui::TextUnformatted("Match");
        if (ImGui::BeginCombo("##match",n.binding.c_str())) {
          for (auto mode:{"Any","Player","Class","Tag","Instance"})
            if (ImGui::Selectable(mode,n.binding==mode)) {
              n.slotId=0;
              n.binding=mode;
              n.instanceId=0;
              n.targetAsset.clear();
              n.target=n.binding=="Tag" ? "" : mode;
            }
          ImGui::EndCombo();
        }
        if (n.binding=="Class" && ImGui::BeginCombo("##class",n.targetAsset.empty() ? "Choose class" : n.targetAsset.c_str())) {
          for (const auto& a:app.actorAssets)
            if (ImGui::Selectable(a.name.c_str())) n.target=n.targetAsset=a.name;
          ImGui::EndCombo();
        }
        if (n.binding=="Tag") TagPicker(app,"filterTag",n.target);
        if (n.binding=="Instance" && ImGui::BeginCombo("##inst",InputName(actor,n.slotId).c_str())) {
          PickInput(actor,n,SlotKind::Actor);
          ImGui::EndCombo();
        }
        ImGui::Checkbox("Exclude matches",&n.excludeMatch);
        ImGui::Checkbox("First in / last out",&n.occupancyEdge);
        ImGui::TextWrapped("First in / last out counts only matching actors. Connect the same filter on Begin and End to keep a plate active until empty.");
      }
      if (VolumeEvent(n.op)) {
        ImGui::TextUnformatted("Listen to trigger");
        bool found=false;
        auto visit=[&](bool menu) {
          auto list=[&](const ActorAsset& owner,uint32_t id,const std::string& label) {
            for (const auto& c:owner.components) {
              auto* box=std::get_if<MeshPart>(&c);
              if (!box || !box->triggerBox) continue;
              const bool match=n.componentId==box->componentId && n.instanceId==id &&
                  (!id || n.targetAsset==owner.name);
              const auto name=label+" / "+box->name;
              if (match) found=true;
              if (!menu) continue;
              if (ImGui::Selectable((name+"##"+std::to_string(id)+"-"+std::to_string(box->componentId)).c_str(),match)) {
                n.slotId=0;
                n.instanceId=id;
                n.componentId=box->componentId;
                n.targetAsset=id ? owner.name : "";
                n.target=name;
              }
            }
          };
          list(actor,0,"Self");
          if (menu) PickInput(actor,n,SlotKind::Trigger);
        };
        visit(false);
        if (n.slotId) found=FindSlot(actor,n.slotId)!=nullptr;
        if (ImGui::BeginCombo("##trigger",n.slotId ? InputName(actor,n.slotId).c_str() : found ? n.target.c_str() : "Choose trigger...")) {
          visit(true);
          ImGui::EndCombo();
        }
        ImGui::TextWrapped("Use the same input for Begin and End. Assign a plate per door in level Details.");
        if (!found) ImGui::TextColored(ui::kWarning,"Missing trigger binding");
        ImGui::TextWrapped("Add Component > Trigger Box on this actor or a placed actor.");
        if (OverlapEvent(n.op)) ImGui::TextWrapped("Player capsule and actor boxes with Moving collision or Overlap participant. Drag Overlapping Actor to Filter actor.");
        if (n.op==Operation::Interact || n.op==Operation::InteractEnd)
          ImGui::TextWrapped("Player Input > Interact (default E). Release also fires when the player leaves while holding.");
      }
      if (n.op==Operation::Tween) {
        ImGui::TextUnformatted("Duration per leg (seconds)");
        ImGui::DragFloat("##seconds",&n.value,.01f,.01f,3600.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        ImGui::TextUnformatted("Curve");
        ImGui::Combo("##curve",&n.easing,"Linear\0Smooth step\0Ease in\0Ease out\0");
        bool forever=n.repeats<0;
        if (ImGui::Checkbox("Loop forever",&forever)) n.repeats=forever ? -1 : 0;
        if (!forever) {
          ImGui::TextUnformatted("Additional legs");
          ImGui::DragInt("##repeat",&n.repeats,1,0,10000,"%d",ImGuiSliderFlags_AlwaysClamp);
        }
        if (n.repeats!=0) ImGui::Checkbox("Ping pong",&n.pingPong);
        ImGui::TextWrapped("Forward and Reverse keep the current position. Toggle changes direction. Restart plays from zero. Stop resets Alpha.");
        ImGui::TextWrapped("Wire Update to a setter and Alpha to Blend transform or math. Finished runs at either end after the final update.");
      }
      if (n.op == Operation::TargetTransform) {
        ImGui::TextUnformatted("Level object");
        if (ImGui::BeginCombo("##object",InputName(actor,n.slotId).c_str())) {
          PickInput(actor,n,SlotKind::Actor);
          PickInput(actor,n,SlotKind::Object);
          ImGui::EndCombo();
        }
        ImGui::TextWrapped("Read the world transform in Play. Use Break position for an orbit pivot.");
      }
      const auto* field = FieldFor(n);
      if (field || n.op == Operation::Reference) {
        const auto& owner = field ? field->owner : n.binding;
        bool wired = std::any_of(wires.begin(),wires.end(),[&](const Wire& w){ return w.to == card_ && w.pin == 1; });
        auto current=TargetCaption(app,actor,n);
        ImGui::TextUnformatted(wired ? "Target from wire" : "Target component");
        ImGui::BeginDisabled(wired);
        if (ImGui::BeginCombo("##target",wired ? "Component reference" : current.c_str())) {
          PickComponentTarget(app,actor,n,owner);
          ImGui::EndCombo();
        }
        if (!n.targetAsset.empty()) {
          ImGui::TextWrapped("%s",current.c_str());
          if (n.instanceId) {
            if (ImGui::Button("Find by actor name")) {
              for (const auto& a:app.scene.actors) if (a.id==n.instanceId) {
                n.findName=a.name;
                n.instanceId=0;
                break;
              }
            }
          } else {
            ImGui::InputText("##findName",&n.findName);
            auto matches=std::count_if(app.scene.actors.begin(),app.scene.actors.end(),
              [&](const auto& a){return a.enabled && a.name==n.findName && a.asset==n.targetAsset;});
            if (matches!=1) ImGui::TextColored(ui::kWarning,"Expected one matching actor");
          }
          ImGui::TextWrapped("Cached on first use in Play. Choose a placed actor again to bind by ID.");
        }
        ImGui::EndDisabled();
        if (n.op==Operation::Reference) ImGui::TextWrapped("Connect the pink output to one or more matching Target pins.");
        if (field) ImGui::TextWrapped("%s / %s",field->category.c_str(),field->label.c_str());
      }
      if (HasExecution(n) && n.op!=Operation::Tween && n.op!=Operation::FilterActor) {
        ImGui::TextUnformatted("Execution source");
        auto title = [&](int i) { return std::to_string(i+1)+" "+NodeTitle(cards[i]); };
        std::string active = graph.implicitTick ? "Implicit Tick" : "Connect white pin";
        for (auto& w : wires)
          if (w.to == card_ && w.pin == 2 && w.from >= 0 && w.from < count) active = title(w.from)+(cards[w.from].op==Operation::Tween && w.signal>=0 && w.signal<7 ? std::string(" / ")+tweenSignals[w.signal] : "");
        if (ImGui::BeginCombo("##exec",active.c_str())) {
          for (int i=0; i<count; ++i) {
            if (i == card_ || (!IsEvent(cards[i].op) && !HasExecution(cards[i]))) continue;
            const bool tween=cards[i].op==Operation::Tween;
            for (int k=0;k<(tween ? 7 : 1);++k)
            if (ImGui::Selectable((title(i)+(tween ? std::string(" / ")+tweenSignals[k] : "")).c_str())) {
              std::erase_if(wires,[&](const Wire& w){ return w.to == card_ && w.pin == 2; });
              wires.push_back({i,card_,2,511,k});
              wire_ = -1;
            }
          }
          ImGui::EndCombo();
        }
        ImGui::TextWrapped("Add node > Begin Play runs once. Tick updates every frame. Use an action's white output to run after it.");
      }
      if (n.op == Operation::Input || n.op == Operation::Output || n.op == Operation::Print) {
        ImGui::TextUnformatted(n.op == Operation::Print ? "Message" : "Port name");
        ImGui::InputText("##port",&n.target);
      }
      if (n.op == Operation::Input || n.op == Operation::Output) {
        int type = int(n.type)-1;
        if (ImGui::Combo("##type",&type,"Bool\0Float\0Transform\0Vector\0")) {
          n.type = Port(type+1);
          n.binding.clear();
          wire_ = -1;
        }
        if (n.op == Operation::Input) {
          ImGui::TextUnformatted("Read from");
          if (ImGui::BeginCombo("##binding",n.binding.empty() ? "Local default" : n.binding.c_str())) {
            if (ImGui::Selectable("Local default")) n.binding.clear();
            for (int j=0; j<graphIndex_; ++j)
              for (auto& out : graphs[j].nodes)
                if (out.op == Operation::Output && out.type == n.type) {
                  auto label = graphs[j].name+"."+out.target;
                  if (ImGui::Selectable(label.c_str())) n.binding = label;
                }
            ImGui::EndCombo();
          }
          if (n.binding.empty()) {
            if (n.type == Port::Switch) {
              bool v = n.value != 0;
              if (ImGui::Checkbox("Default",&v)) n.value = v ? 1.f : 0.f;
            } else if (n.type == Port::Number) ImGui::DragFloat("##default",&n.value,.05f);
            else {
              ImGui::DragFloat3("##position",&n.end.position.x,.05f);
              if (n.type == Port::Pose) {
                ImGui::TextUnformatted("Rotation / Scale");
                ImGui::DragFloat3("##rot",&n.end.rotationDeg.x,.5f);
                ImGui::DragFloat3("##scale",&n.end.scale.x,.01f);
              }
            }
          }
        }
      }
      auto number = [&](const char* name,float& v) {
        ImGui::TextUnformatted(name);
        ImGui::DragFloat((std::string("##")+name).c_str(),&v,.05f);
      };
      switch (n.op) {
        case Operation::AtMost: number("B if unwired",n.value); break;
        case Operation::Point: ImGui::DragFloat3("##xyz",&n.end.position.x,.05f); break;
        case Operation::Nearby: number("Radius (m)",n.value); break;
        case Operation::Timeline: number("One way (s)",n.value); break;
        case Operation::Interpolate:
          ImGui::TextWrapped("From identity to local offset");
          ImGui::TextUnformatted("Position (m)");
          ImGui::DragFloat3("##pos",&n.end.position.x,.05f);
          ImGui::TextUnformatted("Rotation (degrees)");
          ImGui::DragFloat3("##rot",&n.end.rotationDeg.x,.5f);
          ImGui::TextUnformatted("Scale");
          ImGui::DragFloat3("##scl",&n.end.scale.x,.01f,.001f,100.f);
          break;
        case Operation::Select: number("True",n.value); number("False",n.alternate); break;
        case Operation::Number: number("Value",n.value); break;
        case Operation::Multiply: number("Factor",n.value); break;
        case Operation::Intensity:
          ImGui::TextUnformatted("Light component");
          if (ImGui::BeginCombo("##light",n.target.c_str())) {
            for (auto& c : actor.components)
              if (auto* lamp = std::get_if<LightComponent>(&c); lamp && ImGui::Selectable(lamp->name.c_str())) n.target = lamp->name;
            ImGui::EndCombo();
          }
          break;
        default: break;
      }
      ImGui::PopItemWidth();
      ImGui::Separator();
      if (ImGui::Button("Delete node")) {
        actor_edits::DeleteNode(graph,card_);
        card_ = wire_ = selectedWire_ = -1;
      }
      ImGui::PopID();
    } else ImGui::TextWrapped("White pins carry execution. Click a wire to filter fields. Copy and Paste reuse a behavior across actors.");
  }
  ImGui::EndChild();
}
