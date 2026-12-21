// Included by Gameplay.cpp after the common component and player frame helpers.
static LevelKey ActorKey(const ActorState& a) {return {LevelKind::Actor,a.instance};}

ActorState* ActorWorld::LiveActor(LevelKey key,MotionNode& node)
{
  if (node.slot<0 || node.slot>=int(actors_.size())) return nullptr;
  auto& a=actors_[node.slot];
  return a.alive && ActorKey(a)==key ? &a : nullptr;
}

void ActorWorld::PublishActor(int slot)
{
  auto& actor=actors_[slot];
  auto& n=motion_.nodes[ActorKey(actor)];
  n.slot=slot;
  n.movable=n.dynamic=actor.mobility==Mobility::Movable;
  n.pose=actor.Pose();
}

void ActorWorld::InstallParents(const LogicContext& context)
{
  if (context.scene) motion_.Build(*context.scene);
  motion_.runtime=true;
  for (int slot=0;slot<int(actors_.size());++slot) PublishActor(slot);
  motion_.Sort();
  for (auto key:motion_.order) {
    auto& n=motion_.nodes.at(key);
    if (!n.parent || key.kind!=LevelKind::Actor) continue;
    auto* child=LiveActor(key,n);
    if (!child || child->simulating) {
      if (child) AppendLog(log_,child->name+": stop simulation before attaching");
      n.parent={};
      continue;
    }
    auto& p=motion_.nodes.at(n.parent);
    if (n.parent.kind==LevelKind::Actor && !LiveActor(n.parent,p)) {n.parent={};continue;}
    child->parented=true;
    child->parentFrame=p.pose;
    child->Rebase(n.offset);
  }
  if (!context.scene) return;
  size_t reserved=0;
  for (const auto& actor:actors_) for (auto& part:actor.asset.components)
    if (auto* mesh=std::get_if<MeshPart>(&part);mesh && mesh->collisionBox) ++reserved;
  // Movable standalone colliders use one bounded kinematic box. Model bounds
  // include local centre offsets, so a mesh need not have a centred pivot.
  for (const auto& object:context.scene->objects) {
    LevelKey key{LevelKind::Object,object.id};
    if (!object.collides || !motion_.Moving(key)) continue;
    if (reserved+motion_.colliders.size()>=1024) {AppendLog(log_,"Kinematic collider limit reached");break;}
    Transform box;
    if (object.shape==PrimitiveShape::Plane) box.scale.y=kPlaneThickness;
    if (!object.model.empty()) {
      auto* asset=FindModel(*context.scene,object.model);
      if (!asset || asset->slots.empty()) continue;
      auto lo=asset->slots.front().lo,hi=asset->slots.front().hi;
      for (const auto& slot:asset->slots) {
        lo=glm::min(lo,slot.lo);
        hi=glm::max(hi,slot.hi);
      }
      box.position=(lo+hi)*.5f;
      box.scale=glm::max(hi-lo,glm::vec3(.01f));
    }
    motion_.colliders.emplace_back(key,box);
  }
}

void ActorWorld::Detach(ActorState& child)
{
  if (!child.parented) return;
  auto& node=motion_.nodes.at(ActorKey(child));
  const auto world=child.Pose();
  child.parented=false;
  child.parentFrame={};
  child.Rebase(world);
  node.parent={};
  node.component=-1;
  node.player=false;
  node.pose=world;
}

bool ActorWorld::Attach(ActorState& child,int parent,int component,const LogicContext& context,
                        const std::string& rule,const Transform& offset)
{
  if (child.asset.kind!=ActorKind::Object || child.mobility!=Mobility::Movable ||
      child.simulating || child.holder!=-2 || !motion_.nodes.contains(ActorKey(child))) return false;
  auto* owner=ResolveActor(context,parent);
  if (!owner || owner==&child) return false;
  const bool player=parent==-1;
  auto key=player?LevelKey{}:ActorKey(*owner);
  auto& node=motion_.nodes.at(ActorKey(child));
  if (rule=="Keep World" && node.Attached() && node.parent==key &&
      node.player==player && node.component==component) return true;
  int depth=0;
  for (auto k=key;k;) {
    auto it=motion_.nodes.find(k);
    if (++depth>128 || k==ActorKey(child) || it==motion_.nodes.end()) return false;
    auto* a=LiveActor(k,it->second);
    if (a && a->holder>=0 && a->holder<int(actors_.size())) k=ActorKey(actors_[a->holder]);
    else k=it->second.parent;
  }
  // Moving an existing subtree must not exceed the maximum depth either.
  for (auto& [candidate,other]:motion_.nodes) {
    int levels=0;
    for (auto k=other.parent;k;k=motion_.nodes.at(k).parent) {
      if (++levels>128) return false;
      if (k==ActorKey(child)) {if (levels+depth>128) return false;break;}
    }
  }
  Transform frame=player?context.playerBody:owner->Pose();
  if (component>=0 && !ComponentFrame(context,parent,component,frame)) return false;
  if (!UsableFrame(frame)) return false;
  auto local=Relative(frame,child.Pose());
  if (rule=="Snap") local={};
  else if (rule=="Keep Relative") local=child.RelativePose();
  else if (rule=="Offset") local=offset;
  else if (rule!="Keep World") return false;
  if (!UsableFrame(local)) return false;
  node.parent=key;
  node.player=player;
  node.component=component;
  child.parented=true;
  child.parentFrame=frame;
  child.Rebase(local);
  node.pose=child.Pose();
  motion_.Sort();
  return true;
}

int ActorWorld::ParentSlot(const ActorState& child) const
{
  if (!child.parented) return -2;
  auto it=motion_.nodes.find(ActorKey(child));
  while (it!=motion_.nodes.end()) {
    if (it->second.player) return -1;
    auto k=it->second.parent;
    if (!k) break;
    it=motion_.nodes.find(k);
    if (it!=motion_.nodes.end() && k.kind==LevelKind::Actor) {
      int slot=it->second.slot;
      if (slot>=0 && slot<int(actors_.size()) && actors_[slot].alive && ActorKey(actors_[slot])==k) return slot;
      break;
    }
  }
  return -2;
}

int ActorWorld::RootSlot(int slot) const
{
  for (int depth=0;depth<=128;++depth) {
    if (slot==-1) return -1;
    if (slot<0 || slot>=int(actors_.size()) || !actors_[slot].alive) return -2;
    int parent=ParentSlot(actors_[slot]);
    if (parent==-2) return slot;
    slot=parent;
  }
  return -2;
}

int ActorWorld::ChildSlot(int parent,int index,int& count) const
{
  count=0;
  int found=-2;
  for (int i=0;i<int(actors_.size());++i)
    if (actors_[i].alive && ParentSlot(actors_[i])==parent) {
      if (count==index) found=i;
      ++count;
    }
  return found;
}

// The normal pass runs after boards and carry. Only branches rooted at a
// simulated body need another update when Jolt has published its final poses.
bool ActorWorld::ResolveParents(const LogicContext& context,bool afterPhysics)
{
  bool moved=false;
  for (auto key:motion_.order) {
    auto& n=motion_.nodes.at(key);
    auto* child=LiveActor(key,n);
    auto* parent=n.parent?&motion_.nodes.at(n.parent):nullptr;
    n.simulatedBranch=(child && child->dynamicBody) || (parent && parent->simulatedBranch);
    if (afterPhysics && !n.simulatedBranch) continue;
    if (n.Attached()) {
      bool valid=!parent || n.parent.kind!=LevelKind::Actor || LiveActor(n.parent,*parent);
      Transform frame=parent?parent->pose:context.playerBody;
      if (n.player && !context.playerState) valid=false;
      if (valid && n.component>=0)
        valid=ComponentFrame(context,n.player?-1:parent->slot,n.component,frame);
      if (!valid || !UsableFrame(frame)) {
        if (child) Detach(*child);
        else {n.parent={};n.player=false;}
      } else {
        if (child) child->parentFrame=frame;
        else n.pose=Compose(frame,n.offset);
        moved=true;
      }
    }
    if (child) n.pose=child->Pose();
  }
  return moved;
}
