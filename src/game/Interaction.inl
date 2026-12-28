// Where a ball first touches a convex shape. `away` gives the way from the shape's nearest point to a place, which is
// also a step that cannot jump over the shape (conservative advancement).
template<class Away>
static bool TouchOnTheWay(glm::vec3 start,glm::vec3 direction,float length,float radius,Away away,QueryHit& hit)
{
  float at=0;
  for (int k=0;k<128;++k) {
    const auto place=start+direction*at;
    const auto gap=away(place);
    const float distance=glm::length(gap);
    if (distance-radius<.0005f) {
      hit.distance=at;
      hit.normal=at>0 && distance>1e-6f ? gap/distance : -direction;
      hit.point=place-hit.normal*distance;
      return hit.hit=true;
    }
    at+=distance-radius;
    if (at>length) return false;
  }
  return false;
}

// World distances stay in metres even for rotated, non-uniformly scaled boxes.
QueryHit TraceScene(const LogicContext& c,glm::vec3 start,glm::vec3 end,int channels,const ActorState* ignore,float radius)
{
  QueryHit hit;
  float length=glm::length(end-start);
  if (!(length>.00001f && length<100000.f) || !(radius>=0 && radius<1000.f)) return hit;
  glm::vec3 direction=(end-start)/length;
  if (channels&1) {
    if (radius>0 && c.sweep) hit=c.sweep(start,direction,length,radius);
    else if (c.terrain) hit=c.terrain(start,direction,length);
  }
  auto keep=[&](QueryHit found,int actor,int component) {
    if (!found.hit || (hit.hit && found.distance>=hit.distance)) return;
    found.actor=actor;found.component=component;
    hit=found;
  };
  auto ball=[&](const glm::mat4& matrix,PrimitiveShape shape,int i,int j) {
    glm::mat3 axes(matrix);
    glm::vec3 half;
    for (int k=0;k<3;++k) {
      half[k]=glm::length(axes[k])*.5f;
      if (!(half[k]>1e-5f)) return;
      axes[k]/=half[k]*2;
    }
    const glm::vec3 centre(matrix[3]);
    if (shape==PrimitiveShape::Sphere) half=glm::vec3(std::max({half.x,half.y,half.z}));
    if (shape==PrimitiveShape::Cylinder) half.x=half.z=std::max(half.x,half.z);
    const float reach=glm::length(half)+radius,along=glm::clamp(glm::dot(centre-start,direction),0.f,length);
    if (glm::distance(start+direction*along,centre)>reach) return;
    QueryHit found;
    TouchOnTheWay(start,direction,length,radius,[&](glm::vec3 p) {
      const auto local=(p-centre)*axes;
      if (shape==PrimitiveShape::Sphere) return (p-centre)*std::max(0.f,1-half.x/std::max(glm::length(local),half.x));
      if (shape==PrimitiveShape::Cylinder) {
        const glm::vec2 out(local.x,local.z);
        const auto side=out*std::max(0.f,1-half.x/std::max(glm::length(out),half.x));
        return axes*glm::vec3(side.x,local.y-glm::clamp(local.y,-half.y,half.y),side.y);
      }
      return axes*(local-glm::clamp(local,-half,half));
    },found);
    keep(found,i,j);
  };
  auto box=[&](const glm::mat4& matrix,PrimitiveShape shape,int i,int j) {
    if (!(std::abs(glm::determinant(matrix))>1e-10f)) return;
    if (radius>0 || shape!=PrimitiveShape::Box) {ball(matrix,shape,i,j);return;}
    auto inverse=glm::inverse(matrix);
    glm::vec3 p(inverse*glm::vec4(start,1)),d=glm::mat3(inverse)*direction;
    float nearT=0,farT=hit.hit?hit.distance:length;
    glm::vec3 normal(0);
    for (int k=0;k<3;++k) {
      if (std::abs(d[k])<1e-9f) {
        if (std::abs(p[k])>.5f) farT=-1;
        continue;
      }
      float a=(-.5f-p[k])/d[k],b=(.5f-p[k])/d[k];
      if (a>b) std::swap(a,b);
      if (a>nearT) {
        nearT=a;
        normal=glm::vec3(0);
        normal[k]=d[k]>0?-1.f:1.f;
      }
      farT=std::min(farT,b);
    }
    if (nearT>farT || (hit.hit && nearT>=hit.distance)) return;
    auto n=nearT>0?glm::normalize(glm::transpose(glm::mat3(inverse))*normal):-direction;
    hit={true,i,j,nearT,start+direction*nearT,n};
  };
  // Kinematic standalone objects are still world hits, not actor references.
  if ((channels&1) && c.world) {
    const auto& motion=c.world->Motion();
    for (const auto& [key,local]:motion.colliders)
      box(ToMatrix(motion.nodes.at(key).pose)*ToMatrix(local),PrimitiveShape::Box,-1,-1);
  }
  if ((channels&8) && c.hasPlayer && ignore!=c.playerState) {
    const float foot=c.playerPosition.y+c.radius,head=std::max(foot,c.playerPosition.y+c.height-c.radius);
    QueryHit found;
    TouchOnTheWay(start,direction,length,radius+c.radius,[&](glm::vec3 p) {
      return p-glm::vec3(c.playerPosition.x,glm::clamp(p.y,foot,head),c.playerPosition.z);
    },found);
    if (found.hit) found.point+=found.normal*c.radius;
    // The level has no actor either: the player is told apart by its component.
    keep(found,-1,playerHit);
  }
  if (!(channels&6) || !c.actors) return hit;
  for (int i=0;i<int(c.actors->size());++i) {
    const auto& actor=(*c.actors)[i];
    if (&actor==ignore || !actor.alive || !actor.collisionEnabled || (actor.holder!=-2 && actor.parentComponent<0)) continue;
    const auto& parts=actor.asset.components;
    for (int j=0;j<int(parts.size());++j) {
      auto* mesh=std::get_if<MeshPart>(&parts[j]);
      if (!mesh || !(((channels&2) && mesh->collisionBox) || ((channels&4) && mesh->triggerBox))) continue;
      auto matrix=ToMatrix(actor.Pose())*PartTransform(parts,j);
      box(matrix,(channels&4) && mesh->triggerBox ? PrimitiveShape::Box : SolidShape(*mesh),i,j);
    }
  }
  return hit;
}

static bool LiveSlot(const LogicContext& c,int slot)
{
  if (slot==-1) return c.hasPlayer;
  return slot>=0 && c.actors && slot<int(c.actors->size()) && (*c.actors)[slot].alive;
}

RequestStatus RequestUse(const LogicContext& c,int target,int initiator,const std::string& verb)
{
  if (!LiveSlot(c,initiator) || !LiveSlot(c,target) || target==initiator || verb.empty() || verb.size()>96)
    return RequestStatus::Rejected;
  ActorState* receiver=target==-1?c.playerState:
    c.targets && target<int(c.targets->size())?&(*c.targets)[target]:nullptr;
  if (!receiver || (receiver->holder!=-2 && receiver->holder!=initiator)) return RequestStatus::Rejected;
  BoardValue who;
  who.actorIndex=initiator;
  who.valid=true;
  ActorState::Notice request{verb,Port::ActorRef,who};
  if (c.nativeInteraction) {
    auto result=c.nativeInteraction(*receiver,request);
    if (result!=RequestStatus::Rejected) return result;
  }
  if (receiver->inbox.size()>=ActorState::kInbox) return RequestStatus::Rejected;
  for (size_t b=0;b<receiver->behaviors.size();++b) {
    const auto& graph=receiver->asset.logic.behaviors[b];
    for (int i:receiver->behaviors[b].order) {
      auto& n=graph.nodes[i];
      if (n.op==Operation::Listen && n.target==verb && n.type==Port::ActorRef && n.eventFields.empty()) {
        receiver->inbox.push_back(request);
        return RequestStatus::Queued;
      }
    }
  }
  return RequestStatus::Rejected;
}

static glm::vec3 CarrierDirection(const LogicContext& c,int slot)
{
  if (slot<0) return glm::length(c.forward)>.001f?glm::normalize(c.forward):glm::vec3(0,0,-1);
  if (!LiveSlot(c,slot)) return {0,0,-1};
  return RotationMatrix((*c.actors)[slot].Pose().rotationDeg)*glm::vec3(0,0,-1);
}

static const ActorState* ResolveActor(const LogicContext& c,int slot)
{
  if (!LiveSlot(c,slot)) return nullptr;
  return slot==-1?c.playerState:&(*c.actors)[slot];
}

static bool CanAttach(const ActorState& child,const LogicContext& c,int slot)
{
  for (int depth=0;depth<64;++depth) {
    auto* parent=ResolveActor(c,slot);
    if (!parent || parent==&child) return false;
    if (parent->holder==-2) return true;
    slot=parent->holder;
  }
  return false;
}

static bool ComponentFrame(const LogicContext& c,int slot,int index,Transform& frame)
{
  auto* owner=ResolveActor(c,slot);
  if (!owner || index<0 || index>=int(owner->asset.components.size())) return false;
  const auto& parts=owner->asset.components;
  auto root=owner->Pose();
  if (slot==-1) {
    if (std::holds_alternative<PlayerCamera>(parts[index])) {
      frame.position=c.eye;
      auto forward=c.forward;
      if (!(glm::length(forward)>1e-6f)) return false;
      forward=glm::normalize(forward);
      frame.rotationDeg={glm::degrees(std::asin(glm::clamp(forward.y,-1.f,1.f))),
                         glm::degrees(std::atan2(-forward.x,-forward.z)),0};
      frame.scale=glm::vec3(1);
      return true;
    }
    root=UsesBodyRoot(parts,index)?c.playerBody:c.playerView;
  }
  auto world=ToMatrix(root)*PartTransform(parts,index);
  frame.position=glm::vec3(world[3]);
  frame.rotationDeg=RotationDegFromMatrix(RotationMatrix(root.rotationDeg)*PartRotation(parts,index,true));
  for(int k=0;k<3;++k) frame.scale[k]=glm::length(glm::vec3(world[k]));
  return true;
}

// What is carried stops at walls and at the ground: a ball goes from the eye to the place where it is held.
// The ball is never wider than the player, who stands free, so it starts free too.
static glm::vec3 ReachTo(const ActorState& a,const LogicContext& c,glm::vec3 end)
{
  if (a.holder!=-1) return end;
  float half=0;
  for (const auto& part:a.asset.components) if (auto* mesh=std::get_if<MeshPart>(&part); mesh && mesh->collisionBox) {
    const auto size=glm::abs(a.Pose().scale*mesh->scale);
    half=std::max(half,.5f*std::min({size.x,size.y,size.z}));
  }
  if (!(half>0)) return end;
  const auto wall=TraceScene(c,c.eye,end,3,&a,std::min(half,c.radius));
  return wall.hit ? c.eye+(end-c.eye)*(wall.distance/glm::distance(end,c.eye)) : end;
}

static void UpdateAttachment(ActorState& a,const LogicContext& c)
{
  if (a.holder!=-2 && !LiveSlot(c,a.holder)) {a.holder=-2;a.simulating=true;return;}
  auto pose=a.Pose();
  if (a.holder!=-2 && a.parentComponent>=0) {
    Transform anchor;
    if (!ComponentFrame(c,a.holder,a.parentComponent,anchor)) {
      a.holder=-2;a.parentComponent=-1;return;
    }
    auto& offset=a.attachmentOffset;
    auto basis=RotationMatrix(anchor.rotationDeg);
    a.base.rotationDeg=RotationDegFromMatrix(basis*RotationMatrix(offset.rotationDeg))-a.local.rotationDeg;
    a.base.position+=ReachTo(a,c,anchor.position+basis*(anchor.scale*offset.position))-a.Pose().position;
    return;
  }
  auto start=pose.position,end=start;
  if (a.holder!=-2) {
    start=a.holder==-1?c.eye:(*c.actors)[a.holder].Pose().position;
    end=ReachTo(a,c,start+CarrierDirection(c,a.holder)*a.carryDistance);
  }
  a.base.position+=end-pose.position;
}
