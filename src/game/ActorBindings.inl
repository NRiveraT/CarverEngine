// Asset contracts are resolved once, on a private copy before BeginPlay.
// The editor and runtime share the same checks and never modify a template.
const ActorSlot* FindSlot(const ActorAsset& a,uint64_t id)
{
  for (const auto& slot:a.logic.slots) if (slot.id==id) return &slot;
  return nullptr;
}

bool SlotAccepts(const ActorSlot& slot,const Component& c)
{
  if (slot.kind==SlotKind::Trigger) {
    const auto* mesh=std::get_if<MeshPart>(&c);
    return mesh && mesh->triggerBox;
  }
  return slot.kind==SlotKind::Component && ComponentType(c)==slot.owner;
}

static std::string SlotOwner(const BehaviorNode& n)
{
  if (auto* f=FieldFor(n)) return f->owner;
  return n.binding;
}

static bool AcceptsNode(const ActorSlot& s,const BehaviorNode& n)
{
  if (VolumeEvent(n.op)) return s.kind==SlotKind::Trigger;
  if (n.op==Operation::TargetTransform) return s.kind==SlotKind::Actor || s.kind==SlotKind::Object;
  if (n.op==Operation::FilterActor) return n.binding=="Instance" && s.kind==SlotKind::Actor;
  return (n.op==Operation::Reference || n.op==Operation::ReadField || n.op==Operation::WriteField) &&
         s.kind==SlotKind::Component && s.owner==SlotOwner(n);
}

// A legacy actor file contains no trustworthy scene provenance. Preserve
// the old target in the slot label for manual reassignment. Matching Begin
// and End nodes share one slot. Repeat reads before saving give the same ID.
void MigrateActorBindings(ActorAsset& a)
{
  std::map<std::string,uint64_t> migrated;
  auto expose=[&](SlotKind kind,std::string owner,uint32_t instance,uint64_t part,const std::string& asset) {
    const auto key=std::to_string(int(kind))+"/"+owner+"/"+std::to_string(instance)+"/"+
                   std::to_string(part)+"/"+asset;
    auto& id=migrated[key];
    if (!id) {
      id=14695981039346656037ull;
      for (unsigned char ch:a.name+"/"+key) id=(id^ch)*1099511628211ull;
      while (!id || FindSlot(a,id)) ++id;
      std::string label=kind==SlotKind::Trigger ? "Trigger" : kind==SlotKind::Component ? owner :
                        kind==SlotKind::Actor ? "Actor" : "Object";
      label+=" (was "+asset+" #"+std::to_string(instance);
      if (part) label+=" / "+std::to_string(part);
      a.logic.slots.push_back({id,label+")",kind,owner});
      a.needsMigration=true;
    }
    return id;
  };
  for (auto& g:a.logic.behaviors) for (auto& n:g.nodes) {
    if (!n.instanceId || n.slotId) continue;
    SlotKind kind;
    std::string owner;
    if (VolumeEvent(n.op)) kind=SlotKind::Trigger;
    else if (n.op==Operation::TargetTransform) kind=n.binding=="static" ? SlotKind::Object : SlotKind::Actor;
    else if (n.op==Operation::FilterActor && n.binding=="Instance") kind=SlotKind::Actor;
    else if (n.op==Operation::ReadField || n.op==Operation::WriteField || n.op==Operation::Reference) {
      kind=SlotKind::Component;
      owner=SlotOwner(n);
    } else continue;
    n.slotId=expose(kind,owner,n.instanceId,n.componentId,n.op==Operation::TargetTransform?n.binding:n.targetAsset);
    n.instanceId=0; n.componentId=0; n.targetAsset.clear(); n.findName.clear();
  }
  for (auto& v:a.logic.variables) if (v.initialActor && !v.slotId &&
      (v.type==Port::ActorRef || v.type==Port::ComponentRef)) {
    v.slotId=expose(v.type==Port::ActorRef ? SlotKind::Actor : SlotKind::Component,
      v.owner,v.initialActor,v.initialComponent,v.initialAsset);
    v.initialActor=0; v.initialComponent=0; v.initialAsset.clear(); v.initialPlayer=false;
  }
}

std::string ActorIssue::Text() const
{
  auto text=asset;
  if (instance) text+=" #"+std::to_string(instance);
  if (!behavior.empty()) text+=" / "+behavior;
  if (node>=0) text+=" / node "+std::to_string(node+1);
  return text+" - "+message;
}

struct BindingScope {
  const std::vector<ActorInstance>& placements;
  const std::vector<ActorAsset>& assets;
  const std::vector<Object>* objects;

  std::string Check(const ActorSlot& slot,const ActorBinding& link) const {
    if (!link.instance) return "Unassigned";
    if (slot.kind==SlotKind::Object) {
      if (objects && std::count_if(objects->begin(),objects->end(),
          [&](auto& o){return o.id==link.instance;})==1) return {};
      return "Missing or ambiguous level object";
    }
    const ActorInstance* target=nullptr;
    for (const auto& p:placements) if (p.id==link.instance) {
      if (target) return "Ambiguous actor ID";
      target=&p;
    }
    if (!target || !target->enabled || target->asset!=link.asset)
      return "Missing, disabled or replaced actor #"+std::to_string(link.instance);
    const auto* asset=FindActorAsset(assets,link.asset);
    if (!asset || asset->kind!=ActorKind::Object) return "Unavailable actor class "+link.asset;
    if (slot.kind==SlotKind::Actor) return {};
    for (auto& c:asset->components)
      if (ComponentId(c)==link.component && SlotAccepts(slot,c)) return {};
    return slot.kind==SlotKind::Trigger ? "Missing trigger box" : "Missing or incompatible "+slot.owner;
  }
};

static void ReportLimits(const ActorAsset& a,uint32_t instance,std::vector<ActorIssue>* errors)
{
  auto limit=[&](bool exceeded,const char* cause) {
    if (!exceeded) return;
    ActorIssue issue{instance,a.name,"",cause};
    if (errors) errors->push_back(issue);
    else SDL_Log("%s",issue.Text().c_str());
  };
  limit(a.logic.behaviors.size()>LogicBoard::maxBehaviors,"Behavior limit exceeded");
  limit(a.logic.variables.size()>LogicBoard::maxVariables,"Variable limit exceeded");
  limit(a.logic.rules.size()>LogicBoard::kMaxRules,"Rule limit exceeded");
  limit(std::any_of(a.logic.rules.begin(),a.logic.rules.end(),[](auto& r){
    return r.actions.size()>LogicBoard::kMaxActions;
  }),"Rule action limit exceeded");
}

static std::vector<ActorIssue> ResolveBindings(ActorAsset& a,uint32_t instance,const ActorBindings& bindings,
                                             const BindingScope& scope,std::vector<bool>* blocked=nullptr)
{
  std::vector<ActorIssue> errors;
  auto resolve=[&](uint64_t id,const std::string& graph,int node)->const ActorBinding* {
    const auto* s=FindSlot(a,id);
    const ActorBinding* result=nullptr;
    std::string reason;
    for (auto& b:bindings) if (b.slot==id) {
      if (result) {reason="Duplicate assignment";break;}
      result=&b;
    }
    if (!s) reason="Unknown binding slot";
    else if (!result) reason="Unassigned";
    else if (reason.empty()) reason=scope.Check(*s,*result);
    if (reason.empty()) return result;
    errors.push_back({instance,a.name,graph,(s ? s->name+" - " : "")+reason,node});
    return nullptr;
  };
  for (auto& g:a.logic.behaviors) {
    const auto before=errors.size();
    for (int i=0;i<int(g.nodes.size());++i) {
      auto& n=g.nodes[i];
      if (!n.slotId) continue;
      if (std::any_of(g.wires.begin(),g.wires.end(),[&](auto& w){return w.to==i && w.pin==1 &&
          (n.op==Operation::WriteField || n.op==Operation::ReadField);})) continue;
      const auto* s=FindSlot(a,n.slotId);
      if (s && !AcceptsNode(*s,n)) {
        errors.push_back({instance,a.name,g.name,"Incompatible slot "+s->name,i});
        continue;
      }
      auto* b=resolve(n.slotId,g.name,i);
      if (!b) continue;
      n.instanceId=b->instance;
      n.targetAsset=b->asset;
      n.componentId=b->component;
      if (n.op==Operation::TargetTransform) n.binding=s->kind==SlotKind::Object ? "static" : b->asset;
      n.slotId=0;
    }
    if (blocked && errors.size()!=before) (*blocked)[&g-a.logic.behaviors.data()]=true;
  }
  for (auto& v:a.logic.variables) if (v.slotId) {
    auto* s=FindSlot(a,v.slotId);
    v.initialActor=0; v.initialComponent=0; v.initialPlayer=false; v.initialAsset.clear();
    if (!s || !((v.type==Port::ActorRef && s->kind==SlotKind::Actor) ||
        (v.type==Port::ComponentRef && s->kind==SlotKind::Component && v.owner==s->owner))) {
      errors.push_back({instance,a.name,v.name,"Incompatible variable binding"});
      continue;
    }
    if (auto* b=resolve(v.slotId,v.name,-1)) {
      v.initialActor=b->instance; v.initialComponent=b->component; v.initialAsset=b->asset;
    }
  }
  for (auto& b:bindings) if (!FindSlot(a,b.slot))
    errors.push_back({instance,a.name,"","Assignment refers to a removed slot"});
  return errors;
}

template<class Report>
static void CountShapes(const ActorAsset& asset,uint32_t id,size_t& boxes,size_t& participants,Report report)
{
  for (auto& c:asset.components) if (auto* m=std::get_if<MeshPart>(&c)) {
    if (m->collisionBox && ++boxes==1025)
      report(ActorIssue{id,asset.name,"","Collision box capacity exceeded (1024), starting at "+m->name});
    if ((m->collisionBox || m->overlapBox) && ++participants==1025)
      report(ActorIssue{id,asset.name,"","Overlap participant capacity exceeded (1024), starting at "+m->name});
  }
}

std::vector<ActorIssue> ValidateActors(const Scene& scene,const std::vector<ActorAsset>& assets,const ActorAsset* player)
{
  std::vector<ActorIssue> issues;
  auto check=[&](const ActorAsset& asset,uint32_t id,const ActorBindings& bindings) {
    ReportLimits(asset,id,&issues);
    ActorAsset copy=asset;
    std::vector<bool> blocked(copy.logic.behaviors.size());
    auto errors=ResolveBindings(copy,id,bindings,{scene.actors,assets,&scene.objects},&blocked);
    issues.insert(issues.end(),errors.begin(),errors.end());
    std::unordered_set<std::string> available;
    for (auto& graph:copy.logic.behaviors) {
      bool valid=!blocked[&graph-copy.logic.behaviors.data()];
      auto key=[](const std::string& path,Port type){return path+"#"+std::to_string(int(type));};
      for (int i=0;i<int(graph.nodes.size());++i) {
        const auto& n=graph.nodes[i];
        if (n.op==Operation::Input && !n.binding.empty() && !available.contains(key(n.binding,n.type))) {
          issues.push_back({id,asset.name,graph.name,"Unavailable input "+n.binding,i});
          valid=false;
        }
      }
      auto error=CheckBehavior(graph,copy);
      if (!error.empty()) issues.push_back({id,asset.name,graph.name,error,std::atoi(error.c_str())-1});
      else if (valid) for (auto& n:graph.nodes) if (n.op==Operation::Output)
        available.insert(key(graph.name+"."+n.target,n.type));
    }
  };
  if (player) check(*player,0,scene.playerBindings);
  size_t count=0,boxes=0,participants=0;
  for (auto& p:scene.actors) if (p.enabled) {
    const auto* asset=FindActorAsset(assets,p.asset);
    if (!asset || asset->kind!=ActorKind::Object) issues.push_back({p.id,p.asset,"","Missing actor class"});
    else if (++count>ActorWorld::kMaxActors) {
      issues.push_back({p.id,p.asset,"","Actor capacity reached. Remaining placements skipped."});
      break;
    } else {
      CountShapes(*asset,p.id,boxes,participants,[&](ActorIssue issue){issues.push_back(issue);});
      check(*asset,p.id,p.bindings);
    }
  }
  return issues;
}
