// Included by Gameplay.cpp. Commands latch during event dispatch. Only the
// scheduler emits signals, so a chain of controls cannot recurse into itself.
using TweenMotion = BehaviorRuntime::Inputs::Motion;

static void CommandTween(TweenMotion& m,int cmd)
{
  if (cmd==3) {
    if (m.active) { m.active=false; m.paused=true; m.emitPause=true; }
    return;
  }
  if (cmd==6) {
    if (m.active || m.paused) { m={}; m.stopped=true; }
    return;
  }
  if (cmd==5 && !m.paused) return;
  if (cmd==4) m={};
  int direction=cmd==1 ? -1 : 1;
  if (cmd==2) direction=m.active || m.paused ? -m.direction : m.phase>=1 ? -1 : 1;
  if (cmd==5) direction=m.direction;
  if (m.active && direction==m.direction) return;
  if ((direction<0 && m.phase<=0) || (direction>0 && m.phase>=1)) {
    m.active=m.paused=m.started=false;
    return;
  }
  m.reversed=(m.active || m.paused) && direction!=m.direction;
  if (!m.active && !m.paused) m.loops=0;
  m.direction=direction;
  m.active=true;
  m.started=!m.reversed;
  m.paused=false;
}

template<class Emit>
static void AdvanceTween(const BehaviorNode& n,TweenMotion& m,float dt,Emit emit)
{
  auto signal=[&](int pin) {
    float t=m.phase;
    if (n.easing==1) t=t*t*(3-2*t);
    if (n.easing==2) t=t*t;
    if (n.easing==3) t=t*(2-t);
    emit(pin,t);
  };
  if (m.stopped) { m.stopped=false; signal(0); signal(5); }
  if (m.emitPause) { m.emitPause=false; signal(4); }
  if (!m.active) return;
  if (m.started) { m.started=false; signal(1); }
  if (m.reversed) { m.reversed=false; signal(6); }
  float remaining=dt/n.value;
  // The minimum duration and clamped world step bound the number of loops.
  for (int steps=0;steps<32 && remaining>0;++steps) {
    const float distance=m.direction>0 ? 1-m.phase : m.phase;
    if (remaining+1e-6f<distance) {
      m.phase+=remaining*m.direction;
      signal(0);
      break;
    }
    remaining-=distance;
    m.phase=m.direction>0 ? 1.f : 0.f;
    signal(0);
    if (n.repeats>=0 && m.loops>=n.repeats) {
      m.active=false;
      signal(3);
      break;
    }
    if (n.repeats>=0) ++m.loops;
    signal(2);
    if (n.pingPong) m.direction=-m.direction;
    else m.phase=1-m.phase;
  }
}

// Squared distance from a capsule spine to an oriented box is convex along
// the segment. Work in metres to keep the radius independent of box scale.
static bool CapsuleInBox(const glm::mat4& world,const LogicContext& context)
{
  const glm::mat3 axes(world);
  const glm::vec3 size(glm::length(axes[0]),glm::length(axes[1]),glm::length(axes[2]));
  if (!(std::min({size.x,size.y,size.z})>.0001f)) return false;
  const auto inv=glm::inverse(world);
  const float radius=context.radius;
  const auto a=glm::vec3(inv*glm::vec4(context.playerPosition+glm::vec3(0,radius,0),1));
  const auto delta=glm::vec3(inv[1])*std::max(0.f,context.height-2*radius);
  auto distance=[&](float t) {
    glm::vec3 gap=glm::max(glm::abs(a+t*delta)-.5f,glm::vec3(0))*size;
    return glm::dot(gap,gap);
  };
  float lo=0,hi=1;
  for (int i=0;i<18;++i) {
    float l=(2*lo+hi)/3,r=(lo+2*hi)/3;
    if (distance(l)<distance(r)) lo=l;
    else hi=r;
  }
  return std::min({distance(0),distance(1),distance((lo+hi)*.5f)})<=radius*radius;
}

static const ActorState* TriggerSource(const ActorState& self,const BehaviorNode& n,
                                       BehaviorRuntime::Inputs& pins,const LogicContext& context,glm::mat4& world)
{
  const ActorState* source=&self;
  if (n.instanceId) {
    if (!context.actors) return nullptr;
    if (!pins.resolved) {
      pins.resolved=true;
      for (int i=0;i<int(context.actors->size());++i) {
        const auto& candidate=(*context.actors)[i];
        if (candidate.instance!=n.instanceId || candidate.asset.name!=n.targetAsset) continue;
        pins.actorIndex=i;
        pins.component=ResolvePart(candidate.asset,n);
        break;
      }
    }
    if (pins.actorIndex<0 || pins.actorIndex>=int(context.actors->size())) return nullptr;
    source=&(*context.actors)[pins.actorIndex];
  }
  if (!source->alive || pins.component<0 || pins.component>=int(source->asset.components.size())) return nullptr;
  const auto& parts=source->asset.components;
  auto* box=std::get_if<MeshPart>(&parts[pins.component]);
  if (!box || !box->triggerBox) return nullptr;
  auto root=source->Pose();
  if (source->asset.kind==ActorKind::Player) {
    if (context.playerFrames) root=UsesBodyRoot(parts,pins.component)?context.playerBody:context.playerView;
    else root.position=context.playerPosition;
  }
  world=ToMatrix(root)*PartTransform(parts,pins.component);
  return source;
}

// Test two transformed unit boxes. Face normals and edge cross products
// cover all separating axes, including nonuniform parent transforms.
static bool BoxesOverlap(const glm::mat4& box,const glm::mat4& other)
{
  const glm::mat3 a(box),b(other);
  const glm::vec3 delta(other[3]-box[3]);
  if (!(std::abs(glm::determinant(a))>0 && std::abs(glm::determinant(b))>0)) return false;
  auto separated=[&](glm::vec3 axis) {
    float span=0;
    for (int k=0;k<3;++k)
      span+=std::abs(glm::dot(axis,a[k]))+std::abs(glm::dot(axis,b[k]));
    return 2*std::abs(glm::dot(axis,delta))>span;
  };
  for (int i=0;i<3;++i) {
    if (separated(glm::cross(a[i],a[(i+1)%3])) || separated(glm::cross(b[i],b[(i+1)%3]))) return false;
    for (int j=0;j<3;++j) if (separated(glm::cross(a[i],b[j]))) return false;
  }
  return true;
}

struct Participant { int slot; glm::mat4 box; };
static bool TooFarApart(const glm::mat4& box,const glm::mat4& other)
{
  auto reach=[](const glm::mat4& m) {
    return .5f*std::sqrt(glm::dot(m[0],m[0])+glm::dot(m[1],m[1])+glm::dot(m[2],m[2]));
  };
  const glm::vec3 between(other[3]-box[3]);
  const float limit=reach(box)+reach(other);
  return glm::dot(between,between)>limit*limit;
}
static void SnapshotOverlaps(ActorState& self,const LogicContext& context,std::vector<Participant>& bodies)
{
  for (int b=0;b<int(self.behaviors.size());++b) {
    auto& run=self.behaviors[b];
    if (run.sensors.empty() || !(run.subscriptions & EventBit(Operation::OverlapBegin))) continue;
    if (bodies.empty() && context.actors) {
      // Build once per step on demand. Reserve the first entry as a sentinel
      // so a world without participants does not repeatedly scan the scene.
      bodies.push_back({0,glm::mat4(1)});
      for (int j=0;j<int(context.actors->size());++j) {
        auto& actor=(*context.actors)[j];
        if (!actor.alive || !actor.collisionEnabled || (actor.holder!=-2 && actor.parentComponent<0)) continue;
        const auto& parts=actor.asset.components;
        for (int k=0;k<int(parts.size());++k) {
          const auto* m=std::get_if<MeshPart>(&parts[k]);
          if (m && (m->collisionBox || m->overlapBox))
            bodies.push_back({j+1,ToMatrix(actor.Pose())*PartTransform(parts,k)});
        }
      }
    }
    for (int i:run.order) {
      auto& input=run.inputs[i];
      if (input.sensor<0) continue;
      auto& sensor=run.sensors[input.sensor];
      sensor.previous=sensor.current;
      sensor.current.reset();
      const auto& n=self.asset.logic.behaviors[b].nodes[i];
      glm::mat4 world;
      const ActorState* owner=TriggerSource(self,n,input,context,world);
      if (!owner) continue;
      if (owner->asset.kind!=ActorKind::Player && context.hasPlayer && CapsuleInBox(world,context))
        sensor.current.set(0);
      for (const auto& p:bodies) {
        if (!p.slot || TooFarApart(world,p.box)) continue;
        if (sensor.current[p.slot] || &(*context.actors)[p.slot-1]==owner) continue;
        if (BoxesOverlap(world,p.box)) sensor.current.set(p.slot);
      }
    }
  }
}

static bool MatchActor(const BehaviorNode& n,int slot,const LogicContext& context)
{
  const ActorState* a=slot && context.actors && slot<=int(context.actors->size()) ?
                      &(*context.actors)[slot-1] : nullptr;
  bool match=n.binding=="Any" || (n.binding=="Player" && !slot) ||
             (n.binding=="Tag" && (a ? a->HasTag(n.target) : !slot && n.target=="Player")) ||
             (n.binding=="Class" && a && a->asset.name==n.targetAsset) ||
             (n.binding=="Instance" && a && a->instance==n.instanceId && a->asset.name==n.targetAsset);
  return match!=n.excludeMatch;
}

static bool PassActor(const BehaviorNode& n,int slot,const BehaviorRuntime::Sensor& sensor,
                      const LogicContext& context)
{
  if (!MatchActor(n,slot,context)) return false;
  if (!n.occupancyEdge) return true;
  // If an occupant is replaced in one step, the plate stays pressed.
  const bool entering=sensor.current[slot];
  auto& before=entering ? sensor.previous : sensor.current;
  auto& after=entering ? sensor.current : sensor.previous;
  for (int j:before.slots) if (MatchActor(n,j,context)) return false;
  for (int j:after.slots) if (j<slot && MatchActor(n,j,context)) return false;
  return true;
}

static bool TriggerEvent(const ActorState& self,const BehaviorNode& n,BehaviorRuntime::Inputs& pins,
                         const LogicContext& context)
{
  glm::mat4 world;
  pins.inside=context.hasPlayer && TriggerSource(self,n,pins,context,world) && CapsuleInBox(world,context);
  const bool pressed=pins.inside && context.interactPressed;
  if (pressed) pins.interacting=true;
  bool released=pins.interacting && (!pins.inside || context.interactReleased);
  if (released) pins.interacting=false;
  return n.op==Operation::Interact ? pressed : released;
}
