#include "Gameplay.h"
#include <unordered_set>
#include <engine/scene/Scene.h>
#include <map>

#include <SDL3/SDL_log.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <glm/gtc/quaternion.hpp>

namespace cave {

namespace {

// Whether `event` happens this step, for the rule whose state is `state`.
// `position` is where the actor is (PlayerEnter / PlayerLeave).
bool EventFires(const LogicEventNode& event, RuleState& state, float dt, const ActorAsset& actor, const glm::vec3& position,
                const LogicContext& context)
{
  switch (event.type) {
  case LogicEventType::PlayStart: {
    const bool first = !state.done;
    state.done = true;
    return first;
  }
  case LogicEventType::Timer: {
    if (state.done) return false;
    const float period = std::max(event.seconds, 0.05f);
    state.timer += dt;
    if (state.timer < period) return false;
    state.timer = std::min(state.timer - period, period);  // at most once a step
    state.done = !event.repeat;
    return true;
  }
  case LogicEventType::ActionPressed:
    return !event.action.name.empty() && context.pressed && context.pressed(actor, event.action.name);
  case LogicEventType::PlayerEnter:
  case LogicEventType::PlayerLeave: {
    const bool inside = context.hasPlayer && glm::distance(context.playerPosition, position) <= std::max(event.radius, 0.0f);
    const bool fire = event.type == LogicEventType::PlayerEnter ? inside && !state.inside : !inside && state.inside;
    state.inside = inside;
    return fire;
  }
  }
  return false;
}

// A Log action's line, keeping the last ActorWorld::kMaxLog.
void AppendLog(std::vector<std::string>& log, std::string line)
{
  if (log.size() >= ActorWorld::kMaxLog) log.erase(log.begin());
  log.push_back(std::move(line));
  SDL_Log("Actor %s", log.back().c_str());
}

}  // namespace

float MoverFraction(const Mover& mover, float time)
{
  if (!(mover.seconds > 1e-4f)) return 0.0f;
  const float u = time / mover.seconds;
  float f = 0.0f;
  if (mover.mode == MoverMode::Loop) {
    f = u - std::floor(u);
  } else {  // there and back: a triangle wave, the same in both time directions
    const float p = std::fmod(std::abs(u), 2.0f);
    f = p <= 1.0f ? p : 2.0f - p;
  }
  return mover.smooth ? f * f * (3.0f - 2.0f * f) : f;
}

Transform ActorState::Pose() const
{
  Transform pose = base;
  glm::vec3 travelled = local.position;
  pose.rotationDeg += local.rotationDeg;
  pose.scale *= local.scale;
  for (size_t i = 0; i < asset.components.size() && i < movers.size(); ++i)
    if (const Mover* mover = std::get_if<Mover>(&asset.components[i])) {
      travelled += mover->travel * MoverFraction(*mover, movers[i].time);
      pose.rotationDeg += mover->spinDegPerSecond * movers[i].time;
    }
  pose.position += RotationMatrix(base.rotationDeg) * travelled;  // travel is in the actor's placed axes
  return pose;
}

const ActorAsset* FindActorAsset(const std::vector<ActorAsset>& assets, const std::string& name)
{
  for (const ActorAsset& a : assets)
    if (a.name == name) return &a;
  return nullptr;
}

uint64_t ParentId(const Component& part)
{
  if (auto* mesh=std::get_if<MeshPart>(&part)) return mesh->parentId;
  if (auto* lamp=std::get_if<LightComponent>(&part)) return lamp->parentId;
  return 0;
}
static int ParentIndex(const std::vector<Component>& parts,int child)
{
  const auto id=ParentId(parts[child]);
  if (id) for(int i=0;i<int(parts.size());++i) if (ComponentId(parts[i])==id) return i;
  return -1;
}
bool SetParent(std::vector<Component>& parts,int child,int parent)
{
  if (child<0 || child>=int(parts.size()) || parent< -1 || parent>=int(parts.size())) return false;
  if (parent>=0 && !(std::holds_alternative<MeshPart>(parts[parent]) ||
                     std::holds_alternative<LightComponent>(parts[parent]) ||
                     std::holds_alternative<PlayerCamera>(parts[parent]))) return false;
  int depth=0;
  for (int i=parent;i>=0;i=ParentIndex(parts,i))
    if (i==child || ++depth>64) return false;
  const auto id=parent<0 ? 0 : ComponentId(parts[parent]);
  if (auto* m=std::get_if<MeshPart>(&parts[child])) m->parentId=id;
  else if (auto* l=std::get_if<LightComponent>(&parts[child])) l->parentId=id;
  else return false;
  return true;
}
glm::mat4 PartTransform(const std::vector<Component>& parts,int index,bool includeSelf)
{
  glm::mat4 model(1);
  if (index<0 || index>=int(parts.size())) return model;
  int depth=0;
  for(int i=includeSelf ? index : ParentIndex(parts,index);i>=0;i=ParentIndex(parts,i)) {
    if (++depth>65) return glm::mat4(1);
    if (auto* m=std::get_if<MeshPart>(&parts[i])) model=ToMatrix({m->offset,m->rotationDeg,m->scale})*model;
    if (auto* l=std::get_if<LightComponent>(&parts[i])) model=ToMatrix({l->offset,l->rotationDeg,glm::vec3(1)})*model;
  }
  return model;
}
glm::mat3 PartRotation(const std::vector<Component>& parts,int index,bool includeSelf)
{
  glm::mat3 basis(1);
  if (index<0 || index>=int(parts.size())) return basis;
  int depth=0;
  for(int i=includeSelf ? index : ParentIndex(parts,index);i>=0 && depth++<65;i=ParentIndex(parts,i)) {
    if (auto* m=std::get_if<MeshPart>(&parts[i])) basis=RotationMatrix(m->rotationDeg)*basis;
    if (auto* l=std::get_if<LightComponent>(&parts[i])) basis=RotationMatrix(l->rotationDeg)*basis;
  }
  return basis;
}
Light NestedLight(const std::vector<Component>& parts,int index,const Transform& root)
{
  auto lamp=std::get<LightComponent>(parts[index]);
  if (lamp.parentId) {
    lamp.offset=glm::vec3(PartTransform(parts,index)[3]);
    lamp.rotationDeg=RotationDegFromMatrix(PartRotation(parts,index,true));
  }
  return AttachedLight(lamp,root);
}

void AppendActorDraws(const ActorAsset& asset, const glm::mat4& root, uint32_t instance, std::vector<ActorDraw>& out)
{
  for (const Component& c : asset.components) {
    const MeshPart* part = std::get_if<MeshPart>(&c);
    if (!part || !part->visible) continue;
    auto model=root*PartTransform(asset.components,int(&c-asset.components.data()));
    out.push_back({instance,part->shape,model,glm::clamp(part->albedo.rgb,0.f,1.f),part->material,part->model});
  }
}

Light AttachedLight(const LightComponent& part, const Transform& root)
{
  const auto basis = RotationMatrix(root.rotationDeg);
  Light light;
  light.name = part.name;
  light.type = part.lightType;
  light.castShadows = part.castShadows;
  light.lightsFog=part.lightsFog;
  light.fogScattering=glm::clamp(part.fogScattering,0.f,5.f);
  light.emitterRadius = glm::clamp(part.emitterRadius,0.f,.5f);
  light.position = root.position + basis*(root.scale*part.offset);
  light.rotationDeg = RotationDegFromMatrix(basis*RotationMatrix(part.rotationDeg));
  light.color = part.color;
  light.intensity = glm::max(0.f,part.intensity);
  light.range = glm::max(.01f,part.range);
  light.spotAngleDeg = glm::clamp(part.spotAngleDeg,1.f,89.f);
  light.spotSoftness = glm::clamp(part.spotSoftness,.001f,1.f);
  return light;
}

void AppendActorLights(const ActorAsset& asset, const Transform& root,
                       const std::vector<bool>* enabled, std::vector<Light>& out)
{
  for (size_t i = 0; i < asset.components.size() && out.size() < 256; ++i) {
    const auto* light = std::get_if<LightComponent>(&asset.components[i]);
    if (light && (enabled && i < enabled->size() ? (*enabled)[i] : light->startEnabled))
      out.push_back(NestedLight(asset.components,int(i),root));
  }
}

#include "BoardRegistry.inl"

CardSpec DescribeCard(const BehaviorNode& node)
{
  using P = Port;
  switch (node.op) {
    case Operation::Function:
      if (auto* fn = FunctionFor(node)) return {fn->label,fn->first,fn->output};
      break;
    case Operation::Reference: return {"Component reference",P::None,P::ComponentRef};
    case Operation::ReadField:
    case Operation::WriteField:
      if (auto* f = FieldFor(node)) return node.op == Operation::ReadField ?
          CardSpec{"Get property",P::None,f->type} : CardSpec{"Set property",f->type,P::None};
      break;
    case Operation::GetVariable: return {"Get variable",P::None,node.type};
    case Operation::SetVariable: return {"Set variable",node.type,node.type};
    case Operation::Tween: return {"Tween",P::Exec,P::Number};
    case Operation::OverlapBegin: return {"Begin overlap",P::None,P::ActorRef};
    case Operation::OverlapEnd: return {"End overlap",P::None,P::ActorRef};
    case Operation::FilterActor: return {"Filter actor",P::ActorRef,P::ActorRef};
    case Operation::ActorPosition: return {"Actor position",P::ActorRef,P::Vector};
    case Operation::Interact: return {"Interact pressed",P::None,P::Exec};
    case Operation::InteractEnd: return {"Interact released",P::None,P::Exec};
    case Operation::BeginPlay: return {"Begin Play",P::None,P::Exec};
    case Operation::Tick: return {"Tick",P::None,P::Exec};
    case Operation::EndPlay: return {"End Play",P::None,P::Exec};
    case Operation::DeltaTime: return {"Delta seconds",P::None,P::Number};
    case Operation::TargetTransform: return {"Get object transform",P::None,P::Pose};
    case Operation::SelfPosition: return {"Self position",P::None,P::Vector};
    case Operation::PlayerPosition: return {"Player position",P::None,P::Vector};
    case Operation::Point: return {"World point",P::None,P::Vector};
    case Operation::Distance: return {"Distance",P::Vector,P::Number};
    case Operation::AtMost: return {"Less or equal",P::Number,P::Switch};
    case Operation::Input: return {"Input",P::None,node.type};
    case Operation::Output: return {"Output",node.type,P::None};
    case Operation::Print: return {"Log message",P::None,P::None};
    case Operation::Nearby: return {"Player nearby",P::None,P::Switch};
    case Operation::Timeline: return {"Ping pong",P::Switch,P::Number};
    case Operation::Smooth: return {"Smooth step",P::Number,P::Number};
    case Operation::Interpolate: return {"Blend transform",P::Number,P::Pose};
    case Operation::ApplyPose: return {"Set local pose",P::Pose,P::None};
    case Operation::Select: return {"Choose number",P::Switch,P::Number};
    case Operation::Intensity: return {"Set intensity",P::Number,P::None};
    case Operation::Number: return {"Number",P::None,P::Number};
    case Operation::Multiply: return {"Multiply by factor",P::Number,P::Number};
    case Operation::Invert: return {"Invert",P::Switch,P::Switch};
  }
  return {"Unknown",P::None,P::None};
}

bool IsEvent(Operation op)
{
  return VolumeEvent(op) || op == Operation::BeginPlay || op == Operation::Tick || op == Operation::EndPlay;
}

bool CanAddOperation(const ActorAsset& actor, Operation op)
{
  if (op == Operation::Nearby) return false; // Load older assets only.
  if (op == Operation::Intensity)
    return std::any_of(actor.components.begin(), actor.components.end(),
                       [](const auto& c) { return std::holds_alternative<LightComponent>(c); });
  return true;
}

bool HasExecution(const BehaviorNode& node)
{
  if (const auto* fn = FunctionFor(node)) return fn->output == Port::None;
  return node.op == Operation::SetVariable || node.op == Operation::FilterActor || node.op == Operation::Tween || node.op == Operation::WriteField || node.op == Operation::Intensity || node.op == Operation::ApplyPose ||
         node.op == Operation::Print || node.op == Operation::Timeline || node.op == Operation::Output;
}

Port InputPort(const BehaviorNode& node, int pin)
{
  if (pin < 0 || pin >= BehaviorNode::pinCount) return Port::None;
  if (node.op==Operation::Tween) return pin<7 ? Port::Exec : Port::None;
  if (pin >= 4) {
    const int parent = BehaviorNode::parentOf(pin);
    if (!node.split(parent)) return Port::None;
    const Port type = InputPort(node,parent);
    return type == Port::Pose || (type == Port::Vector && BehaviorNode::channel(pin)<3)
        ? Port::Number : Port::None;
  }
  if (pin == 0) return DescribeCard(node).input;
  if (pin == 1 && FieldFor(node)) return Port::ComponentRef;
  if (auto* fn = FunctionFor(node)) {
    if (pin == 1) return fn->second;
    if (pin == 3) return fn->third;
  }
  if (pin == 2 && HasExecution(node)) return Port::Exec;
  if (pin == 1 && node.op == Operation::Distance) return Port::Vector;
  if (pin == 1 && node.op == Operation::AtMost) return Port::Number;
  return Port::None;
}

bool RenameVariable(LogicBoard& board,uint64_t id,const std::string& name)
{
  if (!id || name.empty() || name.size()>96 || name.find_first_not_of(" \t")==std::string::npos ||
      name.find('#')!=std::string::npos) return false;
  BoardVariable* selected=nullptr;
  for (auto& var:board.variables) {
    if (var.id==id) selected=&var;
    else if (var.name==name) return false;
  }
  if (!selected) return false;
  selected->name=name;
  for (auto& graph:board.behaviors) for (auto& node:graph.nodes)
    if (IsVariable(node.op) && node.componentId==id) node.target=name;
  return true;
}

static int VariableSlot(const ActorAsset& asset,const BehaviorNode& node)
{
  if (!IsVariable(node.op) || !node.componentId) return -1;
  const auto& vars=asset.logic.variables;
  for (int j=0;j<int(vars.size()) && j<int(LogicBoard::maxVariables);++j)
    if (vars[j].id==node.componentId && vars[j].type==node.type && vars[j].owner==node.binding) return j;
  return -1;
}

#include "ActorBindings.inl"

std::string CheckBehavior(const Behavior& graph, const ActorAsset& asset, std::vector<int>* order)
{
  if (order) order->clear();
  if (graph.nodes.size() > Behavior::limit || graph.wires.size() > Behavior::limit*4) return "Graph limit exceeded";
  const int count = int(graph.nodes.size());
  int sources[Behavior::limit][BehaviorNode::pinCount]{};
  for (const auto& w : graph.wires) {
    if (w.from < 0 || w.from >= count || w.to < 0 || w.to >= count || w.pin < 0 || w.pin >= BehaviorNode::pinCount)
      return std::to_string(w.to>=0 && w.to<count ? w.to+1 : 0)+" input "+std::to_string(w.pin)+" - Invalid wire endpoint";
    const std::string location=std::to_string(w.to+1)+" input "+std::to_string(w.pin)+" - ";
    const auto pin = InputPort(graph.nodes[w.to],w.pin);
    if (graph.nodes[w.to].split(w.pin) && (pin == Port::Pose || pin == Port::Vector))
      return location+"Merge split channels before connecting the whole input";
    const auto& source = graph.nodes[w.from];
    if (w.signal<0 || w.signal>6 || (w.signal && (source.op!=Operation::Tween || pin!=Port::Exec)))
      return location+"Invalid execution output";
    if (pin == Port::None || (pin == Port::Exec ? !(IsEvent(source.op) || HasExecution(source))
                                                : DescribeCard(source).output != pin)) return location+"Incompatible wire";
    if (pin==Port::ComponentRef) {
      const auto& dest=graph.nodes[w.to];
      const auto* field=FieldFor(dest);
      if ((source.op!=Operation::Reference && !IsVariable(source.op)) ||
          (field ? field->owner!=source.binding : dest.op!=Operation::SetVariable || dest.binding!=source.binding))
        return location+"Incompatible component reference";
    }
    if (sources[w.to][w.pin]) return location+"Input already connected";
    sources[w.to][w.pin] = w.from+1;
  }
  std::vector<int> sorted;
  bool done[Behavior::limit+1]{true};
  for (int i=0; i<count; ++i) {
    const auto& node = graph.nodes[i];
    const auto prefix = std::to_string(i+1)+" "+NodeTitle(node)+" - ";
    if (node.slotId) {
      auto* s=FindSlot(asset,node.slotId);
      if (!s || !AcceptsNode(*s,node)) return prefix+"missing or incompatible slot";
    }
    if (IsVariable(node.op)) {
      if (VariableSlot(asset,node)<0 || node.type==Port::Exec || node.type==Port::None)
        return prefix+"missing or incompatible variable";
      if (node.op==Operation::SetVariable && (node.type==Port::ActorRef || node.type==Port::ComponentRef) && !sources[i][0])
        return prefix+"connect a reference";
    }
    if (node.op == Operation::Input || node.op == Operation::Output) {
      if (node.target.empty() || node.type == Port::None || node.type == Port::Exec) return prefix+"name and type required";
      for (int j=0; j<i; ++j)
        if (graph.nodes[j].op == node.op && graph.nodes[j].target == node.target) return prefix+"duplicate port name";
      if (node.op == Operation::Input && !node.binding.empty()) {
        int matches = 0;
        for (const auto& earlier : asset.logic.behaviors) {
          if (&earlier == &graph) break;
          for (const auto& out : earlier.nodes)
            if (out.op == Operation::Output && out.type == node.type && earlier.name+"."+out.target == node.binding) ++matches;
        }
        if (matches != 1) return prefix+"select a matching earlier output";
      }
    }
    if (node.op==Operation::FilterActor || node.op==Operation::ActorPosition) {
      if (!sources[i][0]) return prefix+"connect Overlapping Actor";
      if (node.op==Operation::FilterActor) {
        bool cached=IsVariable(graph.nodes[sources[i][0]-1].op);
        if (cached && node.occupancyEdge) return prefix+"first/last requires a live overlap";
        if (!cached && sources[i][2]!=sources[i][0]) return prefix+"connect Exec and Actor from the same event or filter";
        if (node.binding=="Instance" && !node.instanceId && !node.slotId) return prefix+"choose a placed actor";
        if (node.binding=="Class" && node.targetAsset.empty()) return prefix+"choose an actor class";
      }
    }
    if (VolumeEvent(node.op) && !node.slotId) {
      if (!node.componentId) return prefix+"choose a trigger box";
      if (!node.instanceId) {
        int part=ResolvePart(asset,node);
        auto* m=part>=0 ? std::get_if<MeshPart>(&asset.components[part]) : nullptr;
        if (!m || !m->triggerBox) return prefix+"missing trigger box";
      }
    }
    if (node.op==Operation::Tween) {
      if (!sources[i][0] && !sources[i][1] && !sources[i][2] && !sources[i][4])
        return prefix+"connect Forward, Reverse, Toggle or Restart";
      if (!std::isfinite(node.value) || node.value<.01f || node.repeats < -1 || node.repeats>10000 ||
          node.easing<0 || node.easing>3) return prefix+"invalid duration, repeat count or curve";
      continue;
    }
    if (node.op == Operation::TargetTransform && !node.instanceId && !node.slotId) return prefix+"choose a level object";
    if (node.op == Operation::Function) {
      const auto* fn = FunctionFor(node);
      if (!fn) return prefix+"missing function";
      if (asset.kind == ActorKind::Player && fn->world && fn->output == Port::None)
        return prefix+"character movement owns the player root";
    }
    if (node.op == Operation::Reference || node.op == Operation::ReadField || node.op == Operation::WriteField) {
      auto* f = FieldFor(node);
      if (node.op != Operation::Reference && (!f || (!f->writable && node.op == Operation::WriteField)))
        return prefix+"unavailable property";
      if (!sources[i][1] && !node.slotId && !node.targetAsset.empty()) {
        if (!node.componentId || (!node.instanceId && node.findName.empty())) return prefix+"choose an external component";
      } else if (!sources[i][1] && !node.slotId) {
        const int part = ResolvePart(asset,node);
        if (part < 0 || (f ? f->owner : node.binding) != ComponentType(asset.components[part]))
          return prefix+"missing target "+node.target+" - choose a component";
      }
    }
    for (int p=0; p<4; ++p) {
      if (InputPort(node,p) == Port::Exec && !sources[i][p] && !graph.implicitTick)
        return prefix+"connect execution";
    }
    if (node.op == Operation::Intensity) {
      int matches = 0;
      for (const auto& c : asset.components)
        if (auto* lamp = std::get_if<LightComponent>(&c); lamp && lamp->name == node.target) ++matches;
      if (matches != 1) return prefix+"choose a uniquely named light";
    }
  }
  while (int(sorted.size()) < count) {
    auto before = sorted.size();
    for (int i=0; i<count; ++i)
      if (!done[i+1] && std::all_of(sources[i],sources[i]+BehaviorNode::pinCount,[&](int src){ return done[src]; })) {
        done[i+1] = true;
        sorted.push_back(i);
      }
    if (before == sorted.size()) return "Feedback loop - disconnect one input";
  }
  if (order) *order = std::move(sorted);
  return {};
}

ActorAsset MakeSecurityLight()
{
  auto a = MakeObjectActor("Security Light");
  std::get<MeshPart>(a.components.front()).scale = {.4f,.2f,.35f};
  LightComponent lamp;
  lamp.name = "Spot";
  lamp.offset = {0,-.15f,0};
  lamp.rotationDeg = {-55,0,0};
  lamp.toggleAction.name.clear();
  a.components.push_back(lamp);
  Behavior rail;
  rail.name = "Patrol and alert";
  auto add = [&](Operation op, int from, float x, float y) -> BehaviorNode& {
    auto& n = rail.nodes.emplace_back();
    n.op = op;
    if (from >= 0) rail.wires.push_back({from,int(rail.nodes.size())-1});
    n.x = x;
    n.y = y;
    return n;
  };
  add(Operation::SelfPosition,-1,20,170);
  add(Operation::PlayerPosition,-1,20,320);
  add(Operation::Distance,0,260,170);
  rail.wires.push_back({1,2,1});
  add(Operation::Input,-1,260,320).target = "Radius";
  rail.nodes.back().value = 3;
  add(Operation::AtMost,2,500,170);
  rail.wires.push_back({3,4,1});
  add(Operation::Tick,-1,500,15);
  add(Operation::Timeline,4,740,15).value = 3;
  add(Operation::Smooth,6,980,15);
  add(Operation::Interpolate,7,1220,15).end.position.x = 6;
  add(Operation::ApplyPose,8,1460,15);
  rail.wires.back().fields = 1;
  auto& select = add(Operation::Select,4,740,200);
  select.value = 180;
  select.alternate = 65;
  auto& set = add(Operation::WriteField,10,980,200);
  set.componentId = lamp.componentId;
  set.binding = "PlayerLight.intensity";
  set.target = lamp.name;
  add(Operation::Output,4,740,355).target = "Alert";
  rail.nodes.back().type = Port::Switch;
  for (int id : {6,9,11,12}) rail.wires.push_back({5,id,2});
  a.logic.behaviors.push_back(std::move(rail));
  return a;
}

// The receiving value retains all unchecked components. For a pure function
// the initial destination is its default argument, not a previous actor pose.
static void Transfer(Transform& dst, const Transform& src, unsigned mask)
{
  for (int k=0; k<3; ++k) {
    if (mask & (1u<<k)) dst.position[k] = src.position[k];
    if (mask & (8u<<k)) dst.rotationDeg[k] = src.rotationDeg[k];
    if (mask & (64u<<k)) dst.scale[k] = src.scale[k];
  }
}

static unsigned EventBit(Operation op)
{
  if (OverlapEvent(op)) return 8u;
  if (VolumeEvent(op)) return 32u;
  if (op==Operation::Tween) return 16u;
  return op == Operation::BeginPlay ? 1u : op == Operation::Tick ? 2u : op == Operation::EndPlay ? 4u : 0u;
}

#include "Tween.inl"

static void RunBehaviors(ActorState& actor, Operation event, float dt, const LogicContext& context,
                         std::vector<std::string>& log, int board=-1,int source=-1,int signal=0)
{
  const auto position = actor.asset.kind == ActorKind::Player ? context.playerPosition : actor.Pose().position;
  for (size_t b=0; b<actor.behaviors.size(); ++b) {
    auto& run = actor.behaviors[b];
    const auto& graph = actor.asset.logic.behaviors[b];
    if (board>=0 && int(b)!=board) continue;
    const auto dispatch = EventBit(event);
    if (!(run.subscriptions & dispatch)) continue;
    bool fired[Behavior::limit]{};
    for (int i : run.order) {
      if (!(run.inputs[i].events & dispatch)) continue;
      const auto& n = graph.nodes[i];
      auto& out = run.values[i];
      auto& pins = run.inputs[i];
      if (OverlapEvent(n.op)) {
        out.valid=fired[i]=dispatch==8 && i==source;
        if (out.valid) out.actorIndex=signal-1;
        continue;
      }
      if (VolumeEvent(n.op)) {
        fired[i]=dispatch==32 && TriggerEvent(actor,n,pins,context);
        continue;
      }
      if (IsEvent(n.op)) { fired[i] = n.op == event; continue; }
      auto pulse=[&](int index) {
        if (index<0) return false;
        const auto& wire=graph.wires[index];
        return fired[wire.from] && (graph.nodes[wire.from].op!=Operation::Tween || wire.signal==signal);
      };
      if (n.op==Operation::Tween) {
        fired[i]=i==source;
        for (int cmd=0;cmd<7;++cmd)
          if (pulse(pins.wire[cmd])) CommandTween(pins.motion,cmd);
        continue;
      }
      if (HasExecution(n)) {
        int exec = pins.wire[2];
        if (exec < 0 ? event != Operation::Tick : !pulse(exec)) continue;
      }
      bool blockedChannel = false;
      unsigned channelMask = 511u;
      auto valueAt=[&](int from) -> const BoardValue& {
        if (graph.nodes[from].op==Operation::GetVariable)
          return actor.variables[run.inputs[from].variable];
        return run.values[from];
      };
      auto read = [&](int p) {
        BoardValue result;
        int index = pins.wire[p];
        if (index < 0) {
          const auto port = InputPort(n,p);
          if (port == Port::None || port == Port::ComponentRef || port == Port::Exec) return result;
          const auto& fallback = n.defaultFor(p);
          result.number = n.usesThreshold(p) ? n.value : fallback.number;
          result.pose = fallback.pose;
          if (n.split(p) && (port == Port::Vector || port == Port::Pose)) {
            for (int k=0; k<(port == Port::Pose ? 9 : 3); ++k) {
              int child = pins.wire[BehaviorNode::child(p,k)];
              if (child < 0) continue;
              const auto& link = graph.wires[child];
              if (!(link.fields & 1u)) {
                if (p == 0) channelMask &= ~(1u<<k);
                continue;
              }
              const auto& scalar = valueAt(link.from);
              if (!scalar.valid || scalar.missing) { blockedChannel = true; break; }
              BehaviorNode::axisValue(result.pose,k) = scalar.number;
            }
          }
          result.valid = true;
          return result;
        }
        const auto& w = graph.wires[index];
        const auto& value = valueAt(w.from);
        if (!value.valid) return result;
        auto port = InputPort(n,p);
        if (port == Port::Pose || port == Port::Vector) {
          Transfer(result.pose,value.pose,w.fields);
          result.valid = (w.fields & (port == Port::Pose ? 511u : 7u)) != 0;
        } else if (w.fields & 1u) result = value;
        result.missing = value.missing;
        return result;
      };
      auto a = read(0);
      auto second = read(1);
      auto third = read(3);
      if (blockedChannel || (pins.wire[3] >= 0 && (!third.valid || third.missing))) { out.valid = false; continue; }
      if (n.op != Operation::Output && n.op != Operation::Timeline) out.valid = false;
      if (InputPort(n,0) != Port::None && !a.valid && n.op != Operation::Timeline) continue;
      if (pins.wire[1] >= 0 && !second.valid) continue;
      out.valid = true;
      out.missing = false;
      if ((a.missing || second.missing) && n.op != Operation::AtMost) {
        out.missing = true;
        continue;
      }
      fired[i] = true;
      const float input = a.number;
      const unsigned inputMask = pins.wire[0] < 0 ? channelMask : graph.wires[pins.wire[0]].fields;
      // Resolve a placed reference once per Play session. Actor storage is
      // fixed between Begin and End. Never redirect a missing target to self.
      if (!n.targetAsset.empty() && !pins.resolved && context.targets &&
          (n.op==Operation::Reference || pins.field) && pins.wire[1]<0) {
        pins.resolved=true;
        pins.component=-1;
        for (int k=0;k<int(context.targets->size());++k) {
          auto& other=(*context.targets)[k];
          if (other.asset.name!=n.targetAsset ||
              (n.instanceId ? other.instance!=n.instanceId : other.name!=n.findName)) continue;
          if (pins.actorIndex>=0) { pins.actorIndex=-1; pins.component=-1; break; }
          pins.actorIndex=k;
          pins.component=ResolvePart(other.asset,n);
        }
        if (pins.component<0) AppendLog(log,actor.name+": missing or ambiguous target "+n.targetAsset+" / "+n.target);
      }
      switch (n.op) {
        case Operation::GetVariable:
          out=actor.variables[pins.variable];
          break;
        case Operation::SetVariable: {
          auto& slot=actor.variables[pins.variable];
          if (n.type==Port::Vector || n.type==Port::Pose)
            Transfer(slot.pose,a.pose,inputMask & (n.type==Port::Vector ? 7u : 511u));
          else slot=a;
          out=slot;
          break;
        }
        case Operation::FilterActor: {
          out=a;
          const bool pass=n.occupancyEdge ?
            dispatch==8 && source>=0 && run.inputs[source].sensor>=0 &&
              PassActor(n,a.actorIndex+1,run.sensors[run.inputs[source].sensor],context) :
            MatchActor(n,a.actorIndex+1,context);
          if (!pass)
            fired[i]=out.valid=false;
          break;
        }
        case Operation::ActorPosition:
          if (a.actorIndex<0) out.pose.position=context.playerPosition;
          else if (context.actors && a.actorIndex<int(context.actors->size()))
            out.pose.position=(*context.actors)[a.actorIndex].stepPose.position;
          else out.valid=false;
          break;
        case Operation::Reference:
          out.component=pins.component;
          out.actorIndex=pins.actorIndex;
          out.valid=out.component>=0 && (n.targetAsset.empty() || pins.actorIndex>=0);
          break;
        case Operation::ReadField:
        case Operation::WriteField: {
          const int index = pins.wire[1] >= 0 ? second.component : pins.component;
          int external=pins.wire[1]>=0 ? second.actorIndex : pins.actorIndex;
          if ((external>=0 && (!context.targets || external>=int(context.targets->size()))) ||
              (pins.wire[1]<0 && !n.targetAsset.empty() && external<0)) {
            fired[i]=out.valid=false; break;
          }
          auto& receiver=external<0 ? actor : (*context.targets)[external];
          const bool write = n.op == Operation::WriteField;
          const auto& field = *pins.field;
          if (index < 0 || index >= int(receiver.asset.components.size()) ||
              field.owner != ComponentType(receiver.asset.components[index])) {
            fired[i] = out.valid = false;
            break;
          }
          auto& value = write ? a : out;
          if (field.key == "PlayerLight.startEnabled") {
            if (write) receiver.lights[index] = input != 0;
            else out.number = receiver.lights[index];
          } else if (field.key == "Mover.startMoving") {
            if (write) receiver.movers[index].moving = input != 0;
            else out.number = receiver.movers[index].moving;
          } else field.access(receiver.asset.components[index],value,write,
                              write ? inputMask : 511u);
          break;
        }
        case Operation::Function: {
          const auto& fn = *pins.function;
          Transform pose = fn.world ? actor.Pose() : actor.local;
          if (fn.world && actor.asset.kind == ActorKind::Player) pose.position = context.playerPosition;
          const auto before = pose;
          fn.apply({a,second,third,out,pose,inputMask});
          if (fn.output == Port::None) {
            if (fn.world) {
              // Compensate for placement and existing mover contributions.
              actor.local.position += glm::transpose(RotationMatrix(actor.base.rotationDeg))*(pose.position-before.position);
              actor.local.rotationDeg += pose.rotationDeg-before.rotationDeg;
              actor.local.scale = SafeDivide(pose.scale,actor.base.scale);
            } else actor.local = pose;
          }
          break;
        }
        case Operation::Input:
          if (pins.graph >= 0) out = actor.behaviors[pins.graph].values[pins.output];
          else { out.pose = n.end; out.number = n.value; }
          break;
        case Operation::Output:
          Transfer(out.pose,a.pose,inputMask);
          out.number = input;
          break;
        case Operation::Print: AppendLog(log,actor.name+": "+n.target); break;
        case Operation::DeltaTime: out.number = dt; break;
        case Operation::TargetTransform:
          out.missing = true;
          if (n.binding == "static" && context.objects) {
            for (const auto& object : *context.objects)
              if (object.id == n.instanceId) { out.pose = object.transform; out.missing = false; break; }
          } else if (context.actors) {
            for (const auto& other : *context.actors)
              if (other.instance == n.instanceId && other.asset.name == n.binding) {
                out.pose = other.stepPose;
                out.missing = false;
                break;
              }
          }
          break;
        case Operation::SelfPosition: out.pose.position = position; break;
        case Operation::PlayerPosition:
          out.pose.position = context.playerPosition;
          out.missing = !context.hasPlayer;
          break;
        case Operation::Point: out.pose.position = n.end.position; break;
        case Operation::Distance: out.number = glm::distance(a.pose.position,second.pose.position); break;
        case Operation::AtMost: out.number = !a.missing && !second.missing && input <= (second.valid ? second.number : n.value); break;
        case Operation::Nearby:
          out.number = context.hasPlayer && glm::distance(position,context.playerPosition) <= std::max(0.f,n.value);
          break;
        case Operation::Timeline: {
          auto& phase = run.time[i];
          if (!a.valid || input == 0) phase = std::fmod(phase+dt/std::max(.01f,n.value),2.f);
          out.number = 1.f-std::abs(phase-1.f);
          break;
        }
        case Operation::Smooth: out.number = glm::smoothstep(0.f,1.f,input); break;
        case Operation::Multiply: out.number = input*n.value; break;
        case Operation::Number: out.number = n.value; break;
        case Operation::Invert: out.number = input == 0; break;
        case Operation::Select: out.number = input != 0 ? n.value : n.alternate; break;
        case Operation::Interpolate: {
          float t = std::clamp(input,0.f,1.f);
          out.pose.position = n.end.position*t;
          out.pose.rotationDeg = n.end.rotationDeg*t;
          out.pose.scale = glm::mix(glm::vec3(1),n.end.scale,t);
          break;
        }
        case Operation::ApplyPose: Transfer(actor.local,a.pose,inputMask); break;
        case Operation::Intensity:
          if (std::isfinite(input))
            for (auto& c : actor.asset.components)
              if (auto* lamp = std::get_if<LightComponent>(&c); lamp && lamp->name == n.target)
                lamp->intensity = std::clamp(input,0.f,100000.f);
          break;
        default: break;
      }
    }
  }
}

static void Initialize(ActorState& state,const ActorAsset& source,const ActorBindings& links,
                       const BindingScope& scope,std::vector<std::string>& log)
{
  ReportLimits(source,state.instance,nullptr);
  state.asset=source;
  std::vector<bool> blocked(source.logic.behaviors.size());
  const auto issues=ResolveBindings(state.asset,state.instance,links,scope,&blocked);
  for (auto& issue:issues) AppendLog(log,issue.Text());
  const auto& asset=state.asset;
  state.local = {};
  state.behaviors.clear();
  state.variables.clear();
  for (const auto& v:asset.logic.variables) {
    if (state.variables.size()>=LogicBoard::maxVariables) break;
    auto& slot=state.variables.emplace_back();
    slot.valid=v.type!=Port::ActorRef && v.type!=Port::ComponentRef;
    slot.pose=v.initial.pose;
    slot.number=v.initial.number;
  }
  for (const auto& graph : asset.logic.behaviors) {
    if (state.behaviors.size() == LogicBoard::maxBehaviors) break;
    auto& run = state.behaviors.emplace_back();
    if (blocked[state.behaviors.size()-1]) continue;
    if (auto issue=CheckBehavior(graph,asset,&run.order); !issue.empty()) {
      AppendLog(log,ActorIssue{state.instance,asset.name,graph.name,issue}.Text());
      continue;
    }
    run.time.resize(graph.nodes.size());
    run.inputs.resize(graph.nodes.size());
    run.values.resize(graph.nodes.size());
    for (int j=0; j<int(graph.wires.size()); ++j) {
      const auto& w = graph.wires[j];
      run.inputs[w.to].wire[w.pin] = j;
    }
    for (size_t i=0; i<graph.nodes.size(); ++i) {
      const auto& input = graph.nodes[i];
      if (OverlapEvent(input.op)) {
        run.inputs[i].sensor=int(run.sensors.size());
        run.sensors.emplace_back();
      }
      run.inputs[i].variable=VariableSlot(asset,input);
      run.inputs[i].field = FieldFor(input);
      run.inputs[i].component = ResolvePart(asset,input);
      run.inputs[i].function = FunctionFor(input);
      if (input.op != Operation::Input || input.binding.empty()) continue;
      for (int b=0; b+1<int(state.behaviors.size()); ++b) {
        if (state.behaviors[b].order.empty()) continue;
        const auto& prior = asset.logic.behaviors[b];
        for (int j=0; j<int(state.behaviors[b].values.size()); ++j) {
          const auto& output = prior.nodes[j];
          if (output.op == Operation::Output && output.type == input.type &&
              prior.name+"."+output.target == input.binding) {
            run.inputs[i].graph = b;
            run.inputs[i].output = j;
          }
        }
      }
      if (run.inputs[i].graph < 0) {
        AppendLog(log,ActorIssue{state.instance,asset.name,graph.name,"Unavailable input "+input.binding,int(i)}.Text());
        run.order.clear();
      }
    }
    // Propagate white event paths forward, then request only the pure
    // calculations required by those paths. A timeline retains its last
    // output between executions and only advances on its own white wire.
    for (int i : run.order) {
      auto& pins = run.inputs[i];
      const auto& node = graph.nodes[i];
      if (IsEvent(node.op)) pins.events = EventBit(node.op);
      if (node.op==Operation::Tween) {
        pins.events=EventBit(Operation::Tween);
        for (int p=0;p<7;++p)
          if (pins.wire[p]>=0) pins.events|=run.inputs[graph.wires[pins.wire[p]].from].events;
        run.subscriptions|=pins.events;
      } else if (HasExecution(node)) {
        pins.events = pins.wire[2] < 0 ? EventBit(Operation::Tick) :
                      run.inputs[graph.wires[pins.wire[2]].from].events;
        run.subscriptions |= pins.events;
      }
    }
    for (auto it = run.order.rbegin(); it != run.order.rend(); ++it) {
      const auto& pins = run.inputs[*it];
      for (int p=0; p<BehaviorNode::pinCount; ++p) {
        if (pins.wire[p] < 0 || InputPort(graph.nodes[*it],p)==Port::Exec) continue;
        int src = graph.wires[pins.wire[p]].from;
        if (!HasExecution(graph.nodes[src])) run.inputs[src].events |= pins.events;
      }
    }
  }
  state.lights.resize(asset.components.size());
  state.movers.resize(asset.components.size());
  for (size_t i = 0; i < asset.components.size(); ++i) {
    if (const auto* m = std::get_if<Mover>(&asset.components[i])) state.movers[i].moving = m->startMoving;
    if (const auto* l = std::get_if<LightComponent>(&asset.components[i])) state.lights[i] = l->startEnabled;
  }
  state.rules.resize(std::min(asset.logic.rules.size(),LogicBoard::kMaxRules));
}

// Bind only after every enabled actor has spawned. Runtime indices are
// session-local. A stale external ID must never resolve to a self component.
static void BindVariableDefaults(ActorState& state,const LogicContext& context)
{
  for (size_t i=0;i<state.variables.size();++i) {
    const auto& v=state.asset.logic.variables[i];
    auto& value=state.variables[i];
    if (v.type!=Port::ActorRef && v.type!=Port::ComponentRef) continue;
    if (v.type==Port::ActorRef && v.initialPlayer) {
      value.valid=context.hasPlayer;
      continue;
    }
    const ActorAsset* source=&state.asset;
    if (v.initialActor) {
      if (!context.actors) continue;
      for (int j=0;j<int(context.actors->size());++j) {
        const auto& other=(*context.actors)[j];
        if (other.instance!=v.initialActor || other.asset.name!=v.initialAsset) continue;
        value.actorIndex=j;
        source=&other.asset;
        break;
      }
      if (value.actorIndex<0) continue;
    }
    if (v.type==Port::ActorRef) value.valid=value.actorIndex>=0;
    else if (v.initialComponent) {
      BehaviorNode target;
      target.componentId=v.initialComponent;
      int part=ResolvePart(*source,target);
      if (part<0 || ComponentType(source->components[part])!=v.owner) continue;
      value.component=part;
      value.valid=true;
    }
  }
}

void ActorWorld::Begin(const std::vector<ActorInstance>& instances, const std::vector<ActorAsset>& assets, const LogicContext& context)
{
  End();
  log_.clear();
  running_ = true;
  size_t boxes=0,participants=0;
  for (const ActorInstance& placed : instances) {
    if (!placed.enabled) continue;
    if (actors_.size() >= kMaxActors) {
      AppendLog(log_,"Actor capacity reached. Remaining placements skipped.");
      SDL_Log("Actors: more than %d placed; the rest are not spawned", static_cast<int>(kMaxActors));
      break;
    }
    const ActorAsset* asset = placed.enabled ? FindActorAsset(assets, placed.asset) : nullptr;
    if (!asset || asset->kind != ActorKind::Object) {
      if (placed.enabled) AppendLog(log_,ActorIssue{placed.id,placed.asset,"","Missing actor class"}.Text());
      continue;
    }
    CountShapes(*asset,placed.id,boxes,participants,[&](ActorIssue issue){AppendLog(log_,issue.Text());});
    ActorState state;
    state.instance = placed.id;
    state.name = placed.name;
    state.base = placed.transform;
    Initialize(state,*asset,placed.bindings,{instances,assets,context.objects},log_);
    state.stepPose = state.Pose();
    actors_.push_back(std::move(state));
  }
  auto start = context;
  start.actors = &actors_;
  start.targets = &actors_;
  for (auto& actor:actors_) BindVariableDefaults(actor,start);
  for (auto& actor : actors_) RunBehaviors(actor,Operation::BeginPlay,0,start,log_);
}

void ActorWorld::End()
{
  log_.clear();
  LogicContext finish;
  finish.actors=finish.targets=&actors_;
  for (auto& actor : actors_) RunBehaviors(actor,Operation::EndPlay,0,finish,log_);
  actors_.clear();
  running_ = false;
}

static void Fire(ActorState& actor, const LogicRule& rule, std::vector<std::string>& log)
{
  const size_t count = std::min(rule.actions.size(), LogicBoard::kMaxActions);
  for (size_t i = 0; i < count; ++i) {
    const LogicActionNode& action = rule.actions[i];
    if (!LogicActionAllowed(actor.asset.kind,action.type)) continue;
    switch (action.type) {
    case LogicActionType::SetMoving:
      for (MoverState& m : actor.movers) m.moving = action.flag;
      break;
    case LogicActionType::ToggleMoving:
      for (MoverState& m : actor.movers) m.moving = !m.moving;
      break;
    case LogicActionType::ReverseMover: actor.direction = -actor.direction; break;
    case LogicActionType::SetSpeed: actor.speed = std::clamp(action.number, 0.0f, 100.0f); break;
    case LogicActionType::SetVisible: actor.visible = action.flag; break;
    case LogicActionType::ToggleVisible: actor.visible = !actor.visible; break;
    case LogicActionType::Teleport: actor.base.position = action.vector; break;
    case LogicActionType::Translate: actor.base.position += action.vector; break;
    case LogicActionType::Log: AppendLog(log, actor.name + ": " + action.text); break;
    case LogicActionType::SetPlayerLight:
    case LogicActionType::TogglePlayerLight:
      for (size_t c = 0; c < actor.lights.size(); ++c) {
        const auto* lamp = std::get_if<LightComponent>(&actor.asset.components[c]);
        if (!lamp || (action.componentId ? lamp->componentId != action.componentId : (!action.target.empty() && lamp->name != action.target))) continue;
        actor.lights[c] = action.type == LogicActionType::SetPlayerLight ? action.flag : !actor.lights[c];
      }
      break;
    }
  }
}

// A board binding takes precedence over the component shortcut for the
// same lamp. Otherwise one physical press could toggle twice.
static bool BoardControls(const ActorState& actor, const LightComponent& lamp)
{
  for (size_t r = 0; r < actor.rules.size(); ++r) {
    const auto& rule = actor.asset.logic.rules[r];
    if (!rule.enabled || rule.event.type != LogicEventType::ActionPressed || rule.event.action != lamp.toggleAction) continue;
    for (size_t i = 0; i < std::min(rule.actions.size(),LogicBoard::kMaxActions); ++i) {
      const auto& a = rule.actions[i];
      if ((a.type == LogicActionType::TogglePlayerLight || a.type == LogicActionType::SetPlayerLight) &&
          (a.componentId ? a.componentId == lamp.componentId : a.target.empty() || a.target == lamp.name)) return true;
    }
  }
  return false;
}

static void Advance(ActorState& actor, float dt, const LogicContext& context, std::vector<std::string>& log)
{
  dt = std::clamp(dt,0.f,ActorWorld::kMaxStep);
  const auto& asset = actor.asset;
  if (context.pressed) {
    for (size_t i = 0; i < asset.components.size(); ++i) {
      const auto* lamp = std::get_if<LightComponent>(&asset.components[i]);
      if (lamp && !lamp->toggleAction.name.empty() && context.pressed(asset,lamp->toggleAction.name) &&
          !BoardControls(actor,*lamp)) actor.lights[i] = !actor.lights[i];
    }
  }
  const auto position = actor.Pose().position;
  for (int b=0;b<int(actor.behaviors.size());++b) {
    auto& run=actor.behaviors[b];
    if (!(run.subscriptions & EventBit(Operation::OverlapBegin))) continue;
    for (int i:run.order) {
      int index=run.inputs[i].sensor;
      if (index<0) continue;
      const auto& sensor=run.sensors[index];
      if (sensor.previous==sensor.current) continue;
      auto op=actor.asset.logic.behaviors[b].nodes[i].op;
      auto changed=(sensor.previous^sensor.current)&(op==Operation::OverlapBegin ? sensor.current : sensor.previous);
      for (int slot=0;changed.any();++slot) if (changed[slot]) {
        changed.reset(slot);
        RunBehaviors(actor,op,dt,context,log,b,i,slot);
      }
    }
  }
  RunBehaviors(actor,Operation::Interact,dt,context,log);
  RunBehaviors(actor,Operation::Tick,dt,context,log);
  for (int b=0;b<int(actor.behaviors.size());++b) {
    auto& run=actor.behaviors[b];
    if (!(run.subscriptions & EventBit(Operation::Tween))) continue;
    for (int i:run.order) {
      const auto& n=actor.asset.logic.behaviors[b].nodes[i];
      if (n.op!=Operation::Tween) continue;
      AdvanceTween(n,run.inputs[i].motion,dt,[&](int signal,float value) {
        run.values[i].number=value;
        run.values[i].valid=true;
        RunBehaviors(actor,Operation::Tween,dt,context,log,b,i,signal);
      });
    }
  }
  for (size_t r = 0; r < actor.rules.size(); ++r) {
    const auto& rule = asset.logic.rules[r];
    if (!rule.enabled || !LogicEventAllowed(asset.kind,rule.event.type)) continue;
    if (EventFires(rule.event,actor.rules[r],dt,asset,position,context)) Fire(actor,rule,log);
  }
  for (auto& mover : actor.movers)
    if (mover.moving) mover.time += dt*actor.speed*actor.direction;
}

void ActorWorld::Step(float dt, const LogicContext& context)
{
  if (!running_) return;
  auto step = context;
  step.actors = &actors_;
  step.targets = &actors_;
  for (auto& actor : actors_) actor.stepPose = actor.Pose();
  std::vector<Participant> bodies;
  for (auto& actor:actors_) SnapshotOverlaps(actor,step,bodies);
  for (auto& actor : actors_) Advance(actor,dt,step,log_);
}

void ActorWorld::CollectBoxes(std::vector<glm::mat4>& out) const
{
  out.clear();
  for (const auto& actor:actors_) {
    const auto& parts=actor.asset.components;
    for (int i=0;i<int(parts.size());++i) {
      auto* mesh=std::get_if<MeshPart>(&parts[i]);
      if (!mesh || !mesh->collisionBox) continue;
      if (out.size()>=1024) return;
      out.push_back(ToMatrix(actor.Pose())*PartTransform(parts,i));
    }
  }
}

void ActorWorld::Collect(std::vector<ActorDraw>& out) const
{
  for (const ActorState& actor : actors_)
    if (actor.visible) AppendActorDraws(actor.asset, ToMatrix(actor.Pose()), actor.instance, out);
}

void PlayerLogic::Begin(const ActorAsset& player,const LogicContext& context)
{
  End();
  state_.name = player.name;
  log_.clear();
  static const ActorBindings empty;
  static const std::vector<ActorInstance> noPlacements;
  static const std::vector<ActorAsset> noClasses;
  Initialize(state_,player,context.playerBindings ? *context.playerBindings : empty,
    {context.placements ? *context.placements : noPlacements,context.classes ? *context.classes : noClasses,context.objects},log_);
  BindVariableDefaults(state_,context);
  RunBehaviors(state_,Operation::BeginPlay,0,context,log_);
  running_ = true;
}

void PlayerLogic::End()
{
  log_.clear();
  if (running_) RunBehaviors(state_,Operation::EndPlay,0,{},log_);
  state_ = ActorState{};
  running_ = false;
}

void PlayerLogic::Step(const ActorAsset& player, float dt, const LogicContext& context)
{
  if (!running_ || state_.lights.size() != player.components.size() ||
      state_.rules.size() != std::min(player.logic.rules.size(),LogicBoard::kMaxRules)) Begin(player,context);
  std::vector<Participant> bodies;
  SnapshotOverlaps(state_,context,bodies);
  Advance(state_,dt,context,log_);
}
}  // namespace cave
