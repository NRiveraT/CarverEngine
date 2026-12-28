#include "Gameplay.h"
#include <engine/scene/AnimBoard.h>
#include <unordered_set>
#include <engine/scene/Scene.h>
#include <map>

#include <SDL3/SDL_log.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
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
    // To the nearest point between feet and head: a lamp above the player is near too.
    const glm::vec3 feet = context.playerPosition;
    const glm::vec3 nearest(feet.x, glm::clamp(position.y, feet.y, feet.y + std::max(context.height, 0.0f)), feet.z);
    const bool inside = context.hasPlayer && glm::distance(nearest, position) <= std::max(event.radius, 0.0f);
    const bool fire = event.type == LogicEventType::PlayerEnter ? inside && !state.inside : !inside && state.inside;
    state.inside = inside;
    return fire;
  }
  case LogicEventType::PlayerRespawned: return context.respawned;
  case LogicEventType::Hit: break;  // HitFires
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
  const auto relative=RelativePose();
  return parented ? Compose(parentFrame,relative) : relative;
}

Transform ActorState::RelativePose() const
{
  if (mobility!=Mobility::Movable) return base;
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

// Change the placement without resetting the board offset or mover phase.
void ActorState::Rebase(const Transform& relative)
{
  base={};
  auto delta=RelativePose();
  base.rotationDeg=relative.rotationDeg-delta.rotationDeg;
  base.position=relative.position-RotationMatrix(base.rotationDeg)*delta.position;
  base.scale=SafeDivide(relative.scale,delta.scale);
}

void ActorState::SetWorldPose(const Transform& world)
{
  const auto target=parented ? Relative(parentFrame,world) : world;
  const auto before=RelativePose();
  local.position+=glm::transpose(RotationMatrix(base.rotationDeg))*(target.position-before.position);
  local.rotationDeg+=target.rotationDeg-before.rotationDeg;
  local.scale=SafeDivide(target.scale,base.scale);
}

const ActorAsset* FindActorAsset(const std::vector<ActorAsset>& assets, const std::string& name)
{
  for (const ActorAsset& a : assets)
    if (a.name == name) return &a;
  return nullptr;
}

uint64_t ParentId(const Component& part)
{
  if (auto* camera=std::get_if<PlayerCamera>(&part)) return camera->parentId;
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
// An explicit camera parent opts the rig into a feet/yaw body frame.
// Existing player assets keep their legacy view-relative parts.
bool UsesBodyRoot(const std::vector<Component>& parts,int index)
{
  if (index<0 || index>=int(parts.size())) return false;
  for (auto& p:parts) if (auto* cam=std::get_if<PlayerCamera>(&p);cam && cam->viewAnchor) {
    if (!cam->parentId && !(cam->armLength>0)) return false;
    int depth=0;
    for (int i=index;i>=0 && depth++<65;i=ParentIndex(parts,i))
      if (&parts[i]==&p) return false;
    return true;
  }
  return false;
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
  else if (auto* c=std::get_if<PlayerCamera>(&parts[child])) c->parentId=id;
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
    // Player attachments already use the view as their origin.
    if (auto* cam=std::get_if<PlayerCamera>(&parts[i])) {
      if (i!=index && cam->viewAnchor) break;
      model=glm::translate(glm::mat4(1),cam->Position())*model;
    }
    if (auto* m=std::get_if<MeshPart>(&parts[i])) {
      if (i!=index) model=m->socketPose*model;
      model=ToMatrix({m->offset,m->rotationDeg,m->scale})*model;
    }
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
    if (auto* cam=std::get_if<PlayerCamera>(&parts[i]);cam && i!=index && cam->viewAnchor) break;
    if (auto* m=std::get_if<MeshPart>(&parts[i])) {
      if (i!=index) basis=glm::mat3(m->socketPose)*basis;
      basis=RotationMatrix(m->rotationDeg)*basis;
    }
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

static Mobility PartMobility(const std::vector<Component>& parts,int index,Mobility root)
{
  int depth=0;
  for (int i=index; i>=0 && root!=Mobility::Movable; i=ParentIndex(parts,i)) {
    const auto* mesh=std::get_if<MeshPart>(&parts[i]);
    if (!mesh || ++depth>65) return Mobility::Movable;
    root=InheritMobility(root,mesh->mobility);
  }
  return root;
}

void AppendActorDraws(const ActorAsset& asset, const glm::mat4& root, uint32_t instance, std::vector<ActorDraw>& out,
                      Mobility mobility, bool castShadows,const Transform* body,
                      bool affectsGI,bool visibleInReflectionProbes)
{
  for (const Component& c : asset.components) {
    const MeshPart* part = std::get_if<MeshPart>(&c);
    if (!part || !part->visible) continue;
    int index=int(&c-asset.components.data());
    bool bodyPart=asset.kind==ActorKind::Player && UsesBodyRoot(asset.components,index);
    auto model=(bodyPart?(body?ToMatrix(*body):glm::mat4(1)):root)*PartTransform(asset.components,index);
    out.push_back({instance,part->shape,model,glm::clamp(part->albedo.rgb,0.f,1.f),part->material,part->model,mobility,castShadows && part->castShadows,part->pose,
                   affectsGI && part->affectsGI,visibleInReflectionProbes && part->visibleInReflectionProbes});
    out.back().look={part->tint.rgb,part->glow.rgb*part->glowStrength,part->materialGlow,part->roughness,{part->slideU,part->slideV}};
    out.back().mobility=PartMobility(asset.components,int(&c-asset.components.data()),mobility);
    out.back().onBody=bodyPart;
  }
}

void AppendBakeDraws(const std::vector<ActorInstance>& placed, const std::vector<ActorAsset>& assets,
                     std::vector<ActorDraw>& out)
{
  out.clear();
  for (const auto& actor : placed) {
    if (!actor.enabled || actor.mobility==Mobility::Movable) continue;
    if (const auto* asset=FindActorAsset(assets,actor.asset))
      AppendActorDraws(*asset,ToMatrix(actor.transform),actor.id,out,actor.mobility,actor.castShadows,nullptr,
                       actor.affectsGI,actor.visibleInReflectionProbes);
  }
  std::erase_if(out,[](const ActorDraw& d){ return d.mobility==Mobility::Movable || (!d.affectsGI && !d.visibleInReflectionProbes); });
}

Light AttachedLight(const LightComponent& part, const Transform& root)
{
  const auto basis = RotationMatrix(root.rotationDeg);
  Light light;
  static_cast<LightSettings&>(light)=part;
  light.name = part.name;
  light.type = part.lightType;
  light.position = root.position + basis*(root.scale*part.offset);
  light.rotationDeg = RotationDegFromMatrix(basis*RotationMatrix(part.rotationDeg));
  return light;
}

void AppendActorLights(const ActorAsset& asset, const Transform& root,
                       const std::vector<bool>* enabled, std::vector<Light>& out,const Transform* body)
{
  for (size_t i = 0; i < asset.components.size(); ++i) {
    const auto* light = std::get_if<LightComponent>(&asset.components[i]);
    if (light && (enabled && i < enabled->size() ? (*enabled)[i] : light->startEnabled))
      out.push_back(NestedLight(asset.components,int(i),body && UsesBodyRoot(asset.components,int(i))?*body:root));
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
    case Operation::Entry: return {"Function Entry",P::None,node.type};
    case Operation::Call: return {"Call",node.type,node.type};
    case Operation::Return: return {"Return",node.type,P::None};
    case Operation::Listen: return {"On Event",P::None,node.type};
    case Operation::Emit: return {"Dispatch Event",node.type,P::None};
    case Operation::InputAction: return {"Input Action",P::None,P::Exec};
    case Operation::Branch: return {"Branch",P::Switch,P::Exec};
    case Operation::FindComponent: return {"Find Component",P::ActorRef,P::ComponentRef};
    case Operation::ComponentWorld: return {"Component World Transform",P::ComponentRef,P::Pose};
    case Operation::Attach: return {node.binding.empty()?"Carry at Component (legacy)":"Attach Actor to Component",P::ComponentRef,P::None};
    case Operation::AttachActor: return {"Attach Actor to Actor",P::ActorRef,P::None};
    case Operation::ParentActor: return {"Get Parent Actor",P::ActorRef,P::ActorRef};
    case Operation::RootActor: return {"Get Root Actor",P::ActorRef,P::ActorRef};
    case Operation::ChildActor: return {"Get Child Actor",P::ActorRef,P::ActorRef};
    case Operation::ChildCount: return {"Get Child Count",P::ActorRef,P::Number};
    case Operation::GetRelative: return {"Get Relative Transform",P::None,P::Pose};
    case Operation::SetRelative: return {"Set Relative Transform",P::Pose,P::None};
    case Operation::Detach: return {"Detach Actor",P::None,P::None};
    case Operation::BodySwitch: return {node.binding=="Collision"?"Set Collision Enabled":"Set Physics Simulation",P::Switch,P::None};
    case Operation::LineTrace: return {"Line Trace",P::Vector,P::ActorRef};
    case Operation::TraceActor: return {"Trace Actor",P::Vector,P::ActorRef};
    case Operation::TracePoint: return {"Trace Hit Position",P::Vector,P::Vector};
    case Operation::TraceNormal: return {"Trace Hit Normal",P::Vector,P::Vector};
    case Operation::RequestInteraction: return {"Request Interaction",P::ActorRef,P::Switch};
    case Operation::Hold: return {"Pick Up",P::ActorRef,P::None};
    case Operation::Release: return {"Release",P::ActorRef,P::None};
    case Operation::IsHeld: return {"Is Held",P::None,P::Switch};
    case Operation::AddForce: return {"Add Force",P::Vector,P::None};
    case Operation::AddImpulse: return {"Add Impulse",P::Vector,P::None};
    case Operation::InlineFragment: return {"Run Fragment",node.type,node.type};
    case Operation::SpawnActor: return {"Spawn Actor",P::Pose,P::ActorRef};
    case Operation::DestroyActor: return {"Destroy Actor",P::ActorRef,P::None};
    case Operation::ActorValid: return {"Is Actor Valid",P::ActorRef,P::Switch};
    case Operation::SelfActor: return {"Self Actor",P::None,P::ActorRef};
    case Operation::FindActor: return {"Find Actor by Name",P::None,P::ActorRef};
    case Operation::ActorPosition: return {"Actor position",P::ActorRef,P::Vector};
    case Operation::Interact: return {"Interact pressed",P::None,P::Exec};
    case Operation::InteractEnd: return {"Interact released",P::None,P::Exec};
    case Operation::PlayMove: return {"Play Move",P::Number,P::None};
    case Operation::StopMove: return {"Stop Move",P::None,P::None};
    case Operation::MoveTime: return {"Set Move Time",P::Number,P::None};
    case Operation::SetStateValue: return {"Set State Value",node.type,P::None};
    case Operation::SendSignal: return {"Send Signal",P::None,P::None};
    case Operation::OnMark: return {"On Mark",P::None,P::Exec};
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
    case Operation::TeleportPlayer:
      return node.binding=="Actor" ? CardSpec{"Teleport Player to Actor",P::ActorRef,P::None} : CardSpec{"Teleport Player",P::Vector,P::None};
    case Operation::LaunchPlayer: return {"Launch Player",P::Vector,P::None};
    case Operation::SetCheckpoint: return {"Set Checkpoint",node.binding=="Position"?P::Vector:P::None,P::None};
    case Operation::RespawnPlayer: return {"Respawn Player",P::None,P::None};
    case Operation::DamagePlayer: return {"Damage Player",P::Number,P::None};
    case Operation::RestartLevel: return {"Restart Level",P::None,P::None};
    case Operation::PlayerRespawned: return {"Player Respawned",P::None,P::Exec};
    case Operation::EnterWater: return {node.binding=="Player"?"Player Enters Water":"Enters Water",P::None,P::Exec};
    case Operation::LeaveWater: return {node.binding=="Player"?"Player Leaves Water":"Leaves Water",P::None,P::Exec};
    case Operation::WaterDepth: return {"Water Depth",P::Vector,P::Number};
    case Operation::PlayerActor: return {"Player Actor",P::None,P::ActorRef};
    case Operation::ActorVelocity: return {"Get Velocity",P::ActorRef,P::Vector};
    case Operation::Hit: return {"Hit",P::None,P::ActorRef};
    case Operation::HasTag: return {"Has Tag",P::ActorRef,P::Switch};
    case Operation::CountTagged: return {"Count Actors with Tag",P::None,P::Number};
    case Operation::NearestTagged: return {"Nearest Actor with Tag",P::None,P::ActorRef};
    case Operation::Random: return {"Random",P::Number,P::Number};
    case Operation::Repeat: return {"Repeat",P::Number,P::Number};
    case Operation::ForEach: return {"For Each in",P::None,node.type};
    case Operation::ListAdd: return {"Add to",node.type,P::None};
    case Operation::ListGet: return {"Get Item of",P::Number,node.type};
    case Operation::ListSet: return {"Replace Item of",node.type,P::None};
    case Operation::ListRemove: return {"Remove Item of",P::Number,P::None};
    case Operation::ListClear: return {"Clear",P::None,P::None};
    case Operation::ListCount: return {"Count of",P::None,P::Number};
    case Operation::ListFind: return {"Find in",node.type,P::Number};
    case Operation::ListTagged: return {"Fill with Tagged Actors",P::None,P::None};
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
  return op==Operation::OnMark || op==Operation::EnterWater || op==Operation::LeaveWater || op==Operation::Hit || op==Operation::PlayerRespawned || op==Operation::InputAction || op==Operation::Entry || op==Operation::Listen || VolumeEvent(op) || op == Operation::BeginPlay || op == Operation::Tick || op == Operation::EndPlay;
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
  if (node.op>=Operation::TeleportPlayer && node.op<=Operation::RestartLevel) return true;
  if (IsLoop(node.op) || node.op==Operation::ListAdd || node.op==Operation::ListSet || node.op==Operation::ListRemove ||
      node.op==Operation::ListClear || node.op==Operation::ListTagged) return true;
  if (node.op>=Operation::PlayMove && node.op<=Operation::SendSignal) return true;
  return node.op==Operation::Branch || (node.op>=Operation::Attach && node.op<=Operation::AttachActor) || node.op==Operation::SetRelative || (node.op>=Operation::AddImpulse && node.op<=Operation::Release) ||
    node.op==Operation::Call || node.op==Operation::Return || node.op==Operation::Emit ||
    node.op==Operation::InlineFragment || node.op==Operation::SpawnActor || node.op==Operation::DestroyActor || node.op == Operation::SetVariable || node.op == Operation::FilterActor || node.op == Operation::Tween || node.op == Operation::WriteField || node.op == Operation::Intensity || node.op == Operation::ApplyPose ||
         node.op == Operation::Print || node.op == Operation::Timeline || node.op == Operation::Output;
}

int ExecOutputs(const BehaviorNode& node)
{
  if (node.op==Operation::Tween) return 7;
  if (node.op==Operation::InputAction) return 3;
  if (node.op==Operation::PlayMove) return 2+int(std::min<size_t>(node.marks.size(),30));
  if (node.op==Operation::Branch || IsLoop(node.op)) return 2;
  return IsEvent(node.op) || HasExecution(node) ? 1 : 0;
}

Port InputPort(const BehaviorNode& node, int pin)
{
  if (pin < 0 || pin >= BehaviorNode::pinCount) return Port::None;
  if (node.op==Operation::Tween) return pin<7 ? Port::Exec : Port::None;
  if (pin>=BehaviorNode::firstExtra) {
    int field=pin-BehaviorNode::firstExtra;
    return node.op==Operation::Emit && field<int(node.eventFields.size()) ? node.eventFields[field].type : Port::None;
  }
  if (pin >= 4) {
    const int parent = BehaviorNode::parentOf(pin);
    if (!node.split(parent)) return Port::None;
    const Port type = InputPort(node,parent);
    return type == Port::Pose || (type == Port::Vector && BehaviorNode::channel(pin)<3)
        ? Port::Number : Port::None;
  }
  if (pin==0 && node.op==Operation::SetVariable && node.type==Port::ActorRef && node.excludeMatch) return Port::None;
  if (pin==1 && node.op==Operation::ChildActor) return Port::Number;
  if (pin==1 && (node.op==Operation::Attach || node.op==Operation::AttachActor) &&
      (node.binding=="Offset" || (node.op==Operation::Attach && node.binding.empty()))) return Port::Pose;
  if (pin==1 && node.op==Operation::LineTrace) return Port::Vector;
  if (pin==3 && node.op==Operation::LineTrace) return Port::Number;  // the radius
  if (pin==1 && (node.op==Operation::Random || node.op==Operation::ListSet)) return Port::Number;
  if (pin == 0) return DescribeCard(node).input;
  if (pin==1 && node.op>=Operation::TraceActor && node.op<=Operation::TraceNormal) return Port::Vector;
  if (pin==1 && (node.op==Operation::Call || node.op==Operation::Emit)) return Port::ActorRef;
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
  for (int j=0;j<int(vars.size());++j)
    if (vars[j].id==node.componentId && vars[j].list==IsListNode(node.op) && vars[j].type==node.type && vars[j].owner==node.binding) return j;
  return -1;
}

#include "ActorBindings.inl"

int LastSignal(const BehaviorNode& node)
{
  return std::max(0,ExecOutputs(node)-1);
}

std::string SignalName(const BehaviorNode& node,int signal)
{
  if (signal<0 || signal>LastSignal(node)) return {};
  if (node.op==Operation::PlayMove) return signal==0?"Started":signal==1?"Finished":node.marks[signal-2].name;
  if (node.op==Operation::InputAction) return signal==0?"Pressed":signal==1?"Held":"Released";
  if (node.op==Operation::Branch) return signal?"False":"True";
  if (IsLoop(node.op)) return signal?"Done":"Each";
  return "Exec";
}

std::string CheckBehavior(const Behavior& graph, const ActorAsset& asset, std::vector<int>* order)
{
  if (order) order->clear();
  const int count = int(graph.nodes.size());
  std::vector<std::array<int,BehaviorNode::pinCount>> sources(count);  // node + 1, 0: nothing connected
  for (const auto& w : graph.wires) {
    if (w.from < 0 || w.from >= count || w.to < 0 || w.to >= count || w.pin < 0 || w.pin >= BehaviorNode::pinCount)
      return std::to_string(w.to>=0 && w.to<count ? w.to+1 : 0)+" input "+std::to_string(w.pin)+" - Invalid wire endpoint";
    const std::string location=std::to_string(w.to+1)+" input "+std::to_string(w.pin)+" - ";
    const auto pin = InputPort(graph.nodes[w.to],w.pin);
    if (graph.nodes[w.to].split(w.pin) && (pin == Port::Pose || pin == Port::Vector))
      return location+"Merge split channels before connecting the whole input";
    const auto& source = graph.nodes[w.from];
    if (w.signal<0 || (pin==Port::Exec ? w.signal>=std::max(1,ExecOutputs(source)) : w.signal>6))
      return location+"Invalid execution output";
    if (pin == Port::None || (pin == Port::Exec ? !(IsEvent(source.op) || HasExecution(source))
                                                : OutputPort(source,w.signal) != pin)) return location+"Incompatible wire";
    if (pin==Port::ComponentRef) {
      const auto& dest=graph.nodes[w.to];
      const auto* field=FieldFor(dest);
      const bool dynamic=source.op==Operation::FindComponent || source.op==Operation::LineTrace || source.op==Operation::Listen;
      if (!dynamic && dest.op!=Operation::Attach && dest.op!=Operation::ComponentWorld && dest.op!=Operation::Emit &&
          ((source.op!=Operation::Reference && !IsVariable(source.op)) ||
          (field ? field->owner!=source.binding : dest.op!=Operation::SetVariable || dest.binding!=source.binding)))
        return location+"Incompatible component reference";
    }
    if (sources[w.to][w.pin]) return location+"Input already connected";
    sources[w.to][w.pin] = w.from+1;
  }
  std::vector<int> sorted;
  std::vector<char> done(size_t(count)+1);
  done[0]=true;
  for (int i=0; i<count; ++i) {
    const auto& node = graph.nodes[i];
    const auto prefix = std::to_string(i+1)+" "+NodeTitle(node)+" - ";
    if ((node.op==Operation::InputAction || node.op==Operation::FindComponent) && node.target.empty())
      return prefix+"name required";
    if ((node.op==Operation::AttachActor || node.op==Operation::Attach || node.op==Operation::ComponentWorld || node.op==Operation::FindComponent) && !sources[i][0])
      return prefix+"connect target";
    if (node.slotId) {
      auto* s=FindSlot(asset,node.slotId);
      if (!s || !AcceptsNode(*s,node)) return prefix+"missing or incompatible slot";
    }
    if (IsVariable(node.op)) {
      for (auto& owner:asset.logic.behaviors) if (owner.name!=graph.name &&
          std::find(owner.privateVariables.begin(),owner.privateVariables.end(),node.componentId)!=owner.privateVariables.end())
        return prefix+"private variable of "+owner.name;
      if (VariableSlot(asset,node)<0 || node.type==Port::Exec || node.type==Port::None)
        return prefix+"missing or incompatible variable";
      if (node.op==Operation::SetVariable && InputPort(node,0)!=Port::None && (node.type==Port::ActorRef || node.type==Port::ComponentRef) && !sources[i][0])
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
    if ((node.op==Operation::RequestInteraction || node.op==Operation::Hold || node.op==Operation::Release) && !sources[i][0])
      return prefix+"connect an actor reference";
    if (!node.eventFields.empty()) {
      if ((node.op!=Operation::Listen && node.op!=Operation::Emit) || node.eventFields.size()>BehaviorNode::maxExtra)
        return prefix+"invalid event signature";
      std::unordered_set<std::string> names{node.payloadName};
      for (int k=0;k<int(node.eventFields.size());++k) {
        auto& field=node.eventFields[k];
        if (field.name.empty() || field.name.size()>40 || !names.insert(field.name).second ||
            field.type==Port::Exec || field.type==Port::None)
          return prefix+"provide unique names and supported event types";
        if (node.op==Operation::Emit && (field.type==Port::ActorRef || field.type==Port::ComponentRef) && !sources[i][BehaviorNode::firstExtra+k])
          return prefix+"connect "+field.name;
      }
    }
    if (node.op==Operation::Emit && node.type==Port::ActorRef && !sources[i][0]) return prefix+"connect actor payload";
    if (node.op>=Operation::Entry && node.op<=Operation::InlineFragment) {
      if (node.op!=Operation::Return && (node.target.empty() || node.target.size()>96))
        return prefix+"enter a name";
      if (node.type==Port::None || node.type==Port::Exec || node.type==Port::ComponentRef)
        return prefix+"unsupported payload";
      if (node.op==Operation::Entry || node.op==Operation::Return) {
        int entries=0;
        for (auto& e:graph.nodes) if (e.op==Operation::Entry && e.type==node.type) ++entries;
        if (entries!=1) return prefix+"one matching function entry required";
      }
    }
    if (graph.inlineOnly && (node.op==Operation::Tween || (IsEvent(node.op) && node.op!=Operation::Entry)))
      return prefix+"use an attached fragment for persistent events or tween updates";
    if ((node.op==Operation::Call || node.op==Operation::InlineFragment) && !sources[i][1]) {
      int matches=0;
      for (auto& candidate:asset.logic.behaviors) {
        if (candidate.inlineOnly!=(node.op==Operation::InlineFragment)) continue;
        for (auto& entry:candidate.nodes) if (entry.op==Operation::Entry && entry.type==node.type && entry.target==node.target) {
          if (&candidate==&graph) return prefix+"recursive call";
          ++matches;
        }
      }
      if (matches!=1) return prefix+"missing or ambiguous function "+node.target;
    }
    if ((node.op==Operation::PlayMove || node.op==Operation::MoveTime) && node.target.empty()) return prefix+"choose a move";
    if ((node.op==Operation::SetStateValue || node.op==Operation::SendSignal) && node.target.empty()) return prefix+"choose a value of the states";
    if (node.op==Operation::SpawnActor && node.targetAsset.empty()) return prefix+"choose an actor class";
    if (node.op==Operation::FindActor && node.findName.empty()) return prefix+"enter an instance name";
    if ((node.op==Operation::DestroyActor || node.op==Operation::ActorValid) && !sources[i][0])
      return prefix+"connect an actor reference";
    if (node.op==Operation::FilterActor || node.op==Operation::ActorPosition) {
      if (!sources[i][0]) return prefix+"connect Overlapping Actor";
      if (node.op==Operation::FilterActor) {
        bool cached=IsVariable(graph.nodes[sources[i][0]-1].op);
        if (cached && node.occupancyEdge) return prefix+"first/last requires a live overlap";
        if (!cached && sources[i][2]!=sources[i][0]) return prefix+"connect Exec and Actor from the same event or filter";
        if (node.binding=="Instance" && !node.instanceId && !node.slotId) return prefix+"choose a placed actor";
        if (node.binding=="Class" && node.targetAsset.empty()) return prefix+"choose an actor class";
        if (node.binding=="Tag" && node.target.empty()) return prefix+"enter a tag";
      }
    }
    if ((node.op==Operation::HasTag || node.op==Operation::CountTagged || node.op==Operation::NearestTagged) && node.target.empty())
      return prefix+"enter a tag";
    if (node.op==Operation::ListTagged && (node.findName.empty() || node.type!=Port::ActorRef))
      return prefix+(node.findName.empty() ? "enter a tag" : "choose a list of actors");
    if ((node.op==Operation::HasTag || (node.op==Operation::TeleportPlayer && node.binding=="Actor")) && !sources[i][0])
      return prefix+"connect an actor reference";
    if ((node.op==Operation::ListAdd || node.op==Operation::ListSet || node.op==Operation::ListFind) &&
        (node.type==Port::ActorRef || node.type==Port::ComponentRef) && !sources[i][0]) return prefix+"connect a reference";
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
      if (!done[i+1] && std::all_of(sources[i].begin(),sources[i].end(),[&](int src){ return done[src]; })) {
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
  if (op==Operation::InputAction) return 2u;
  if (op==Operation::Entry) return 64u;
  if (op==Operation::Listen) return 128u;
  if (OverlapEvent(op)) return 8u;
  if (VolumeEvent(op)) return 32u;
  if (op==Operation::Tween) return 16u;
  if (op==Operation::Hit) return 256u;
  if (op==Operation::PlayerRespawned) return 512u;
  if (op==Operation::PlayMove) return 1024u;
  if (op==Operation::OnMark) return 2048u;
  if (op==Operation::EnterWater || op==Operation::LeaveWater) return 4096u;
  return op == Operation::BeginPlay ? 1u : op == Operation::Tick ? 2u : op == Operation::EndPlay ? 4u : 0u;
}

#include "Tween.inl"
#include "Interaction.inl"
#include "PlayLinks.inl"

// The moving body a node speaks to: the chosen one, or the first that has states or a move.
static MeshPart* MovingBody(ActorAsset& asset,const BehaviorNode& n)
{
  MeshPart* first=nullptr;
  for (auto& c:asset.components) if (auto* m=std::get_if<MeshPart>(&c)) {
    if (n.componentId) {if (m->componentId==n.componentId) return m;}
    else if (!m->pose.board.empty() || !m->pose.clip.empty()) return m;
    else if (!first && !m->model.empty()) first=m;
  }
  return first;
}

bool ActorState::HasTag(const std::string& tag) const
{
  auto in=[&](const std::vector<std::string>& list){return std::find(list.begin(),list.end(),tag)!=list.end();};
  return in(tags) || in(asset.tags) || (asset.kind==ActorKind::Player && tag=="Player");
}

// PCG, O'Neill 2014 (pcg-random.org, Apache-2.0 / MIT), as a hash of a counter.
static float NextRandom(uint32_t& state)
{
  state=state*747796405u+2891336453u;
  uint32_t word=((state>>((state>>28u)+4u))^state)*277803737u;
  word=(word>>22u)^word;
  return float(word>>8)/16777216.f;
}

static int SlotOf(const ActorState& actor,const LogicContext& context)
{
  if (actor.asset.kind==ActorKind::Player) return -1;
  if (context.actors && !context.actors->empty() && &actor>=context.actors->data() && &actor<context.actors->data()+context.actors->size())
    return int(&actor-context.actors->data());
  return -2;
}

static bool SameItem(Port type,const BoardValue& a,const BoardValue& b)
{
  if (type==Port::ActorRef) return a.actorIndex==b.actorIndex;
  if (type==Port::ComponentRef) return a.actorIndex==b.actorIndex && a.component==b.component;
  if (type==Port::Vector) return a.pose.position==b.pose.position;
  if (type==Port::Pose) return a.pose.position==b.pose.position && a.pose.rotationDeg==b.pose.rotationDeg && a.pose.scale==b.pose.scale;
  return a.number==b.number;
}

static float YawOf(const Transform& pose)
{
  const auto ahead=-RotationMatrix(pose.rotationDeg)[2];
  return glm::length(glm::vec2(ahead.x,ahead.z))>1e-3f ? glm::degrees(std::atan2(-ahead.x,-ahead.z)) : 0.f;
}

// Along the axes of the actor. The player's own board: where the player looks, level with the ground.
static glm::vec3 LaunchVelocity(const ActorState& actor,const LogicContext& context,glm::vec3 local)
{
  if (actor.asset.kind==ActorKind::Player) return RotationMatrix({0,context.playerBody.rotationDeg.y,0})*local;
  return RotationMatrix(actor.Pose().rotationDeg)*local;
}

static void RunBehaviors(ActorState& actor, Operation event, float dt, const LogicContext& context,
                         std::vector<std::string>& log, int board=-1,int source=-1,int signal=0,
                         const ActorState::Notice* notice=nullptr,BoardValue* reply=nullptr)
{
  const auto position = actor.asset.kind == ActorKind::Player ? context.playerPosition : actor.Pose().position;
  for (size_t b=0; b<actor.behaviors.size(); ++b) {
    auto& run = actor.behaviors[b];
    const auto& graph = actor.asset.logic.behaviors[b];
    if (board>=0 && int(b)!=board) continue;
    if (graph.inlineOnly && event!=Operation::Entry) continue;
    const auto dispatch = EventBit(event);
    if (!(run.subscriptions & dispatch)) continue;
    if (run.executing) continue;
    struct Scope {
      bool& executing;
      ~Scope(){executing=false;}
    } scope{run.executing};
    run.executing=true;
    auto& fired=run.fired;
    auto& signals=run.signals;
    fired.assign(graph.nodes.size(),0);
    signals.assign(graph.nodes.size(),0);
    bool returned=false;
    // Every node once, in order. A loop calls this again for its own nodes.
    auto visit=[&](auto& self,const std::vector<int>& nodes)->void { for (int i : nodes) {
      if (returned) return;
      if (!(run.inputs[i].events & dispatch)) continue;
      const auto& n = graph.nodes[i];
      auto& out = run.values[i];
      auto& pins = run.inputs[i];
      if (n.op==Operation::Entry || n.op==Operation::Listen) {
        out={};
        if (notice && event==n.op && (n.binding.starts_with("event/")?n.binding:n.target)==notice->name && n.type==notice->type) {
          bool match=notice->arguments.size()==n.eventFields.size();
          for (auto& f:n.eventFields)
            match=match && std::any_of(notice->arguments.begin(),notice->arguments.end(),
              [&](auto& arg){return arg.name==f.name && arg.type==f.type;});
          if (!match) {AppendLog(log,"Event signature mismatch: "+n.target);continue;}
          out=notice->payload;
          fired[i]=true;
        }
        continue;
      }
      if (OverlapEvent(n.op)) {
        out.valid=fired[i]=dispatch==8 && i==source;
        if (out.valid) out.actorIndex=signal-1;
        continue;
      }
      if (n.op==Operation::Hit) {
        if (!(fired[i]=dispatch==256 && i==source)) continue;
        const auto& touch=actor.hits[signal];
        out={};
        out.actorIndex=std::max(touch.other,-1);
        out.valid=touch.other!=ActorHit::world;
        for (auto& hit:run.hits) if (hit.node==i) {
          hit.distance.valid=hit.point.valid=hit.normal.valid=true;
          hit.distance.number=touch.speed;
          hit.point.pose.position=touch.point;
          hit.normal.pose.position=touch.normal;
        }
        continue;
      }
      if (VolumeEvent(n.op)) {
        fired[i]=dispatch==32 && TriggerEvent(actor,n,pins,context);
        continue;
      }
      if (n.op==Operation::InputAction) {
        const bool pressed=context.pressed && context.pressed(actor.asset,n.target);
        const bool held=context.down?context.down(actor.asset,n.target):pressed;
        signals[i]=(pressed?1u:0u)|(held?2u:0u)|(!held && (pins.inside || pressed)?4u:0u);
        pins.inside=held;
        fired[i]=signals[i]!=0;
        continue;
      }
      if (n.op==Operation::OnMark) { fired[i]=event==n.op && i==source; continue; }
      if (n.op==Operation::EnterWater || n.op==Operation::LeaveWater) { fired[i]=n.op==event && (n.binding=="Player")==(signal==1); continue; }
      if (IsEvent(n.op)) { fired[i] = n.op == event; continue; }
      if (n.op==Operation::PlayMove) signals[i]=event==n.op && i==source?1u<<signal:0u;
      auto pulse=[&](int index) {
        if (index<0) return false;
        const auto& wire=graph.wires[index];
        auto op=graph.nodes[wire.from].op;
        if (op==Operation::InputAction || op==Operation::Branch || op==Operation::PlayMove || IsLoop(op))
          return (signals[wire.from] & (1u<<wire.signal))!=0;
        return fired[wire.from] && (op!=Operation::Tween || wire.signal==signal);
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
      auto valueAt=[&](int from) -> BoardValue {
        if (graph.nodes[from].op==Operation::GetVariable)
          return actor.variables[run.inputs[from].variable];
        if (graph.nodes[from].op==Operation::ListCount) {
          BoardValue count;
          count.valid=true;
          count.number=float(actor.lists[run.inputs[from].variable].size());
          return count;
        }
        return run.values[from];
      };
      auto wireValue = [&](const Wire& link) -> BoardValue {
        const auto& src=graph.nodes[link.from];
        if (src.op==Operation::ComponentWorld && link.signal) {
          auto result=valueAt(link.from);
          if (link.signal==2) result.pose.position=result.pose.rotationDeg;
          if (link.signal==3) result.pose.position=RotationMatrix(result.pose.rotationDeg)*glm::vec3(0,0,-1);
          return result;
        }
        if (src.op==Operation::ForEach && link.signal) {
          BoardValue index;
          index.valid=true;
          index.number=run.time[link.from];
          return index;
        }
        if (src.op==Operation::Hit && link.signal) {
          for (auto& hit:run.hits) if (hit.node==link.from) return link.signal==1?hit.distance:link.signal==2?hit.point:hit.normal;
          return {};
        }
        if (src.op==Operation::LineTrace && link.signal) {
          for (auto& hit:run.hits) if (hit.node==link.from) {
            if (link.signal==1) return hit.component;
            if (link.signal==2) return hit.point;
            if (link.signal==3) return hit.normal;
            return link.signal==4?hit.distance:hit.success;
          }
          return {};
        }
        if (src.op!=Operation::Listen || !link.signal) return valueAt(link.from);
        if (!notice || !fired[link.from] || link.signal>int(src.eventFields.size())) return {};
        auto& field=src.eventFields[link.signal-1];
        for (auto& arg:notice->arguments) if (arg.name==field.name && arg.type==field.type) return arg.value;
        return {};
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
              const auto scalar = wireValue(link);
              if (!scalar.valid || scalar.missing) { blockedChannel = true; break; }
              BehaviorNode::axisValue(result.pose,k) = scalar.number;
            }
          }
          result.valid = true;
          return result;
        }
        const auto& w = graph.wires[index];
        const auto value = wireValue(w);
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
      if (n.op==Operation::ActorValid) {
        out={};out.valid=true;
        out.number=a.valid && !a.missing && (a.actorIndex<0 ? context.hasPlayer :
          context.actors && a.actorIndex<int(context.actors->size()) && (*context.actors)[a.actorIndex].alive);
        continue;
      }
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
          if (!other.alive || other.asset.name!=n.targetAsset ||
              (n.instanceId ? other.instance!=n.instanceId : other.name!=n.findName)) continue;
          if (pins.actorIndex>=0) { pins.actorIndex=-1; pins.component=-1; break; }
          pins.actorIndex=k;
          pins.component=ResolvePart(other.asset,n);
        }
        if (pins.component<0) AppendLog(log,actor.name+": missing or ambiguous target "+n.targetAsset+" / "+n.target);
      }
      switch (n.op) {
        case Operation::Branch: signals[i]=a.number!=0?1:2;break;
        case Operation::PlayMove:
          if (auto* body=MovingBody(actor.asset,n)) {
            pins.ticket=body->run.Play(n.target,n.binding,std::max(0.f,n.value),a.number,n.repeats<0,n.marks);
            signals[i]|=1u;
          } else AppendLog(log,actor.name+": no body for the move "+n.target);
          break;
        case Operation::StopMove:
          if (auto* body=MovingBody(actor.asset,n)) body->run.Stop(n.binding,std::max(0.f,n.value));
          break;
        case Operation::MoveTime:
          if (auto* body=MovingBody(actor.asset,n)) body->run.Hold(n.target,n.binding,glm::clamp(a.number,0.f,1.f));
          break;
        case Operation::SetStateValue:
          if (auto* body=MovingBody(actor.asset,n)) body->run.Set(n.target,a.number);
          break;
        case Operation::SendSignal:
          if (auto* body=MovingBody(actor.asset,n)) body->run.Send(n.target);
          break;
        case Operation::OnMark: break;
        case Operation::FindComponent: {
          auto* owner=ResolveActor(context,a.actorIndex);
          out={};out.actorIndex=a.actorIndex;
          if (!owner) break;
          for (int j=0;j<int(owner->asset.components.size());++j) {
            auto& part=owner->asset.components[j];
            if (ComponentName(part)!=n.target) continue;
            if (out.valid) {out.valid=false;break;}
            out.valid=true;out.component=j;
          }
          break;
        }
        case Operation::ComponentWorld:
          out.valid=ComponentFrame(context,a.actorIndex,a.component,out.pose);
          break;
        case Operation::GetRelative:
          out.pose=actor.RelativePose();
          break;
        case Operation::SetRelative: {
          if (actor.mobility!=Mobility::Movable || actor.asset.kind!=ActorKind::Object) {fired[i]=false;break;}
          auto pose=actor.RelativePose();
          Transfer(pose,a.pose,inputMask);
          if (!UsableFrame(pose)) {fired[i]=false;break;}
          actor.SetWorldPose(actor.parented?Compose(actor.parentFrame,pose):pose);
          break;
        }
        case Operation::ParentActor:
        case Operation::RootActor:
        case Operation::ChildActor:
        case Operation::ChildCount: {
          auto* world=context.world;
          int slot=a.actorIndex;
          if (pins.wire[0]<0) {
            slot=actor.asset.kind==ActorKind::Player?-1:-2;
            if (context.actors) for (int j=0;j<int(context.actors->size());++j)
              if (&actor==&(*context.actors)[j]) {slot=j;break;}
          }
          if (!world || !LiveSlot(context,slot)) {out.valid=false;break;}
          int result=-2,count=0;
          if (n.op==Operation::ParentActor) {
            if (slot>=0) result=world->ParentSlot(world->Actors()[slot]);
          } else if (n.op==Operation::RootActor) result=world->RootSlot(slot);
          else {
            int index=(second.number>=0 && second.number<1e6f)?int(second.number):-1;
            result=world->ChildSlot(slot,index,count);
          }
          out.actorIndex=result;
          out.number=float(count);
          out.valid=n.op==Operation::ChildCount || result>=-1;
          break;
        }
        case Operation::AttachActor:
        case Operation::Attach: {
          if (n.op==Operation::AttachActor || !n.binding.empty()) {
            const int component=n.op==Operation::Attach?a.component:-1;
            fired[i]=out.valid=context.world && (n.op!=Operation::Attach || component>=0) &&
              context.world->Attach(actor,a.actorIndex,component,context,
                n.binding.empty()?"Keep World":n.binding,second.pose);
            if (!out.valid) AppendLog(log,actor.name+": invalid parent, cycle, or child still simulating");
            break;
          }
          // Unversioned component attachments are carry sockets in old cup boards.
          Transform anchor;
          out.valid=fired[i]=actor.asset.kind==ActorKind::Object && actor.mobility==Mobility::Movable &&
            ComponentFrame(context,a.actorIndex,a.component,anchor) && CanAttach(actor,context,a.actorIndex);
          if (out.valid) {
            if (context.world) context.world->Detach(actor);
            actor.holder=a.actorIndex;
            actor.parentComponent=a.component;
            actor.attachmentOffset=second.pose;
          }
          break;
        }
        case Operation::Detach:
          if (context.world) context.world->Detach(actor);
          actor.holder=-2;actor.parentComponent=-1;
          break;
        case Operation::BodySwitch:
          if (actor.asset.kind!=ActorKind::Object || actor.mobility!=Mobility::Movable) {fired[i]=false;break;}
          if (n.binding=="Collision") actor.collisionEnabled=a.number!=0;
          else {
            if (a.number!=0 && actor.parented) {
              AppendLog(log,actor.name+": detach before enabling simulation");
              fired[i]=false;break;
            }
            actor.simulating=a.number!=0;
            if (!actor.simulating) actor.velocity=actor.impulse=actor.force=glm::vec3(0);
          }
          break;
        case Operation::LineTrace:
        case Operation::TraceActor:
        case Operation::TraceNormal:
        case Operation::TracePoint: {
          int mask=n.binding=="World"?1:n.binding=="Actors"?2:n.binding=="Triggers"?4:n.binding=="Player"?8:n.binding=="Everything"?11:3;
          auto hit=TraceScene(context,a.pose.position,second.pose.position,mask,&actor,
                              n.op==Operation::LineTrace?std::max(0.f,third.number):0.f);
          if (n.op==Operation::LineTrace) for (auto& h:run.hits) if (h.node==i) {
            h.success.valid=true;h.success.number=hit.hit;
            h.point.valid=h.normal.valid=h.distance.valid=hit.hit;
            h.point.pose.position=hit.point;h.normal.pose.position=hit.normal;h.distance.number=hit.distance;
            h.component.valid=hit.hit && hit.component>=0;
            h.component.actorIndex=hit.actor;h.component.component=hit.component;
          }
          out.valid=hit.hit && ((n.op!=Operation::TraceActor && n.op!=Operation::LineTrace) || hit.actor>=0 || hit.Player());
          out.actorIndex=hit.actor;
          out.pose.position=n.op==Operation::TraceNormal?hit.normal:hit.point;
          break;
        }
        case Operation::RequestInteraction: {
          int self=actor.asset.kind==ActorKind::Player?-1:-2;
          if (context.actors) for (int j=0;j<int(context.actors->size());++j)
            if (&(*context.actors)[j]==&actor) self=j;
          out.number=RequestUse(context,a.actorIndex,self,n.target.empty()?"Interact":n.target)!=RequestStatus::Rejected;
          break;
        }
        case Operation::IsHeld: out.number=actor.holder!=-2;break;
        case Operation::Hold:
        case Operation::Release: {
          bool take=n.op==Operation::Hold;
          bool allowed=actor.mobility==Mobility::Movable && actor.asset.kind==ActorKind::Object &&
              (take?actor.holder==-2:actor.holder==a.actorIndex);
          if (!allowed || !LiveSlot(context,a.actorIndex)) {fired[i]=false;break;}
          if (take && context.actors) {
            for (auto& other:*context.actors) if (other.alive && other.holder==a.actorIndex) allowed=false;
            if (!allowed) {fired[i]=false;break;}
          }
          if (take && context.world) context.world->Detach(actor);
          actor.holder=take?a.actorIndex:-2;
          actor.carryDistance=std::clamp(n.value,.25f,4.f);
          actor.velocity=actor.impulse=actor.force=glm::vec3(0);
          actor.simulating=!take;
          if (!take && n.value>0) actor.velocity=CarrierDirection(context,a.actorIndex)*std::min(100.f,n.value);
          break;
        }
        case Operation::AddForce:
        case Operation::AddImpulse: {
          if (actor.mobility!=Mobility::Movable || actor.parented || actor.holder!=-2 || actor.asset.kind!=ActorKind::Object ||
              !glm::all(glm::lessThan(glm::abs(a.pose.position),glm::vec3(1e5f)))) {fired[i]=false;break;}
          auto& target=n.op==Operation::AddForce?actor.force:actor.impulse;
          target+=a.pose.position;
          actor.simulating=true;
          break;
        }
        case Operation::Return:
          if (reply) {*reply=a;returned=true;return;}
          break;
        case Operation::Call:
        case Operation::InlineFragment:
        case Operation::Emit: {
          ActorState* receiver=&actor;
          if (pins.wire[1]>=0 && second.actorIndex==-1 && context.playerState) receiver=context.playerState;
          else if (pins.wire[1]>=0) {
            if (!context.targets || second.actorIndex<0 || second.actorIndex>=int(context.targets->size()) ||
                !(*context.targets)[second.actorIndex].alive) {out.valid=fired[i]=false;break;}
            receiver=&(*context.targets)[second.actorIndex];
          }
          ActorState::Notice message{n.binding.starts_with("event/")?n.binding:n.target,n.type,a};
          if (n.op==Operation::Emit) {
            for (int k=0;k<int(n.eventFields.size());++k) {
              auto& field=n.eventFields[k];
              auto param=read(BehaviorNode::firstExtra+k);
              if (!param.valid || param.missing) {fired[i]=false;break;}
              message.arguments.push_back({field.name,field.type,param});
            }
            if (!fired[i]) break;
            if (receiver->inbox.size()<ActorState::kInbox) receiver->inbox.push_back(std::move(message));
            else {fired[i]=false;AppendLog(log,"Event queue full");}
            break;
          }
          int match=-1;
          bool inlineCall=n.op==Operation::InlineFragment;
          for (int j=0;j<int(receiver->behaviors.size());++j) {
            const auto& candidate=receiver->asset.logic.behaviors[j];
            if (candidate.inlineOnly!=inlineCall || receiver->behaviors[j].order.empty()) continue;
            for (auto& e:candidate.nodes) if (e.op==Operation::Entry && e.type==n.type && e.target==n.target)
              match=match==-1?j:-2;
          }
          static thread_local int nesting=0;
          if (receiver->invocations>=LogicBoard::maxCalls) {
            if (receiver->invocations==LogicBoard::maxCalls) {
              ++receiver->invocations;  // one past the limit: already reported
              AppendLog(log,receiver->name+": stopped after "+std::to_string(LogicBoard::maxCalls)+
                            " function calls in one step, at "+n.target);
            }
            out.valid=fired[i]=false;break;
          }
          const bool itself=match>=0 && (receiver->behaviors[match].executing || (&actor==receiver && int(b)==match));
          if (match<0 || nesting>=64 || itself) {
            AppendLog(log,receiver->name+": "+(match==-1 ? "no function is called " : match==-2 ? "several functions are called " :
                      itself ? "a function cannot call itself: " : "calls inside calls are 64 deep at ")+n.target);
            out.valid=fired[i]=false;break;
          }
          auto& callee=receiver->behaviors[match];
          if (inlineCall) {
            std::fill(callee.time.begin(),callee.time.end(),0.f);
            std::fill(callee.values.begin(),callee.values.end(),BoardValue{});
            for (auto id:receiver->asset.logic.behaviors[match].privateVariables)
              for (size_t v=0;v<receiver->variables.size();++v) {
                auto& init=receiver->asset.logic.variables[v];
                if (init.id!=id) continue;
                receiver->lists[v].clear();
                receiver->variables[v]={init.initial.pose,init.initial.number,
                  init.type!=Port::ActorRef && init.type!=Port::ComponentRef};
              }
          }
          ++nesting;++receiver->invocations;
          BoardValue result{};
          RunBehaviors(*receiver,Operation::Entry,dt,context,log,match,-1,0,&message,&result);
          --nesting;
          out=result;
          break;
        }
        case Operation::SelfActor:
        case Operation::FindActor: {
          out.actorIndex=-1;
          out.valid=n.op==Operation::SelfActor && actor.asset.kind==ActorKind::Player && context.hasPlayer;
          if (!out.valid && context.actors) for (int j=0;j<int(context.actors->size());++j) {
            auto& other=(*context.actors)[j];
            if (!other.alive || (n.op==Operation::SelfActor ? &other!=&actor : other.name!=n.findName)) continue;
            if (out.valid) {out.valid=false;break;}
            out.valid=true;out.actorIndex=j;
          }
          break;
        }
        case Operation::SpawnActor: {
          auto* asset=context.classes?FindActorAsset(*context.classes,n.targetAsset):nullptr;
          out.actorIndex=asset && context.world?context.world->QueueSpawn(*asset,a.pose,context):-1;
          fired[i]=out.valid=out.actorIndex>=0;
          if (!asset) AppendLog(log,actor.name+" cannot spawn "+(n.targetAsset.empty() ? "anything: no actor is chosen" : n.targetAsset+": there is no such actor"));
          break;
        }
        case Operation::DestroyActor:
          fired[i]=context.world && context.world->QueueDestroy(a.actorIndex);
          if (!fired[i]) AppendLog(log,"Destroy requires a live movable actor");
          break;
        case Operation::GetVariable:
          out=actor.variables[pins.variable];
          break;
        case Operation::SetVariable: {
          auto& slot=actor.variables[pins.variable];
          if (n.type==Port::ActorRef && n.excludeMatch) slot={};
          else if (n.type==Port::Vector || n.type==Port::Pose)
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
        case Operation::TeleportPlayer:
        case Operation::LaunchPlayer:
        case Operation::SetCheckpoint:
        case Operation::RespawnPlayer:
        case Operation::DamagePlayer:
        case Operation::RestartLevel: {
          auto* orders=context.orders;
          if (!orders) {fired[i]=false;break;}
          const Transform self=actor.asset.kind==ActorKind::Player ? context.playerBody : actor.Pose();
          if (n.op==Operation::RespawnPlayer) orders->respawn=true;
          else if (n.op==Operation::RestartLevel) orders->restart=true;
          else if (n.op==Operation::DamagePlayer) orders->damage+=std::isfinite(input) ? input : 0.f;
          else if (n.op==Operation::LaunchPlayer)
            orders->launch=n.binding=="World" ? a.pose.position : LaunchVelocity(actor,context,a.pose.position);
          else if (n.op==Operation::SetCheckpoint) {
            if (n.binding=="Position") orders->checkpoint={a.pose.position,std::nullopt};
            else if (n.binding=="Player") orders->checkpoint={context.playerPosition,context.playerBody.rotationDeg.y};
            else orders->checkpoint={self.position,YawOf(self)};
          } else if (n.binding=="Actor") {
            if (a.actorIndex<0 || !LiveSlot(context,a.actorIndex)) {fired[i]=false;break;}
            const auto there=(*context.actors)[a.actorIndex].Pose();
            orders->teleport={there.position,YawOf(there)};
          } else orders->teleport={a.pose.position,std::nullopt};
          break;
        }
        case Operation::PlayerActor: out.actorIndex=-1;out.valid=context.hasPlayer;break;
        case Operation::ActorVelocity: {
          const int slot=pins.wire[0]<0 ? SlotOf(actor,context) : a.actorIndex;
          if (slot==-1) out.pose.position=context.playerVelocity;
          else if (LiveSlot(context,slot)) {
            const auto& other=(*context.actors)[slot];
            out.pose.position=other.dynamicBody ? other.velocity : other.moved;
          } else out.valid=false;
          break;
        }
        case Operation::HasTag: {
          const auto* other=ResolveActor(context,a.actorIndex);
          out.number=a.actorIndex==-1 ? n.target=="Player" || (other && other->HasTag(n.target)) : other && other->HasTag(n.target);
          break;
        }
        case Operation::CountTagged:
          out.number=0;
          if (context.actors) for (auto& other:*context.actors) out.number+=other.alive && other.HasTag(n.target);
          break;
        case Operation::NearestTagged: {
          float best=n.value>0 ? n.value : 1e30f;
          out.valid=false;
          if (context.actors) for (int j=0;j<int(context.actors->size());++j) {
            const auto& other=(*context.actors)[j];
            if (!other.alive || &other==&actor || !other.HasTag(n.target)) continue;
            const float far=glm::distance(other.stepPose.position,position);
            if (far>best || (far==best && out.valid)) continue;
            best=far;
            out.valid=true;
            out.actorIndex=j;
          }
          break;
        }
        case Operation::Random: out.number=glm::mix(input,second.number,NextRandom(actor.random));break;
        case Operation::Repeat:
        case Operation::ForEach: {
          // The list may change while it is read. The loop goes over what was there at its start.
          const auto items=n.op==Operation::ForEach ? actor.lists[pins.variable] : std::vector<BoardValue>{};
          const int count=n.op==Operation::ForEach ? int(items.size()) : int(std::clamp(input,0.f,float(LogicBoard::maxPasses)));
          auto forget=[&] {for (int j:pins.body) fired[j]=0,signals[j]=0;};
          for (int pass=0;pass<count;++pass) {
            if (actor.passes>=LogicBoard::maxPasses) {
              if (actor.passes==LogicBoard::maxPasses) {
                ++actor.passes;
                AppendLog(log,actor.name+": stopped after "+std::to_string(LogicBoard::maxPasses)+" loop passes in one step");
              }
              break;
            }
            ++actor.passes;
            if (n.op==Operation::ForEach) out=items[pass];
            else out.number=float(pass);
            run.time[i]=float(pass);
            forget();
            signals[i]=1;
            self(self,pins.body);
            if (returned) return;
          }
          forget();
          signals[i]=2;
          run.time[i]=float(count);
          if (n.op==Operation::Repeat) out.number=float(count);
          // What is worked out for the nodes after the loop must see what the loop did.
          self(self,pins.after);
          break;
        }
        case Operation::ListAdd:
        case Operation::ListSet:
        case Operation::ListRemove:
        case Operation::ListClear:
        case Operation::ListTagged:
        case Operation::ListGet:
        case Operation::ListFind:
        case Operation::ListCount: {
          auto& list=actor.lists[pins.variable];
          const float place=std::floor(n.op==Operation::ListSet ? second.number : input);
          const int at=place>=0 && place<float(list.size()) ? int(place) : -1;
          if (n.op==Operation::ListAdd) {
            if (list.size()<LogicBoard::maxItems) list.push_back(a);
            else {
              fired[i]=false;
              const auto full=actor.name+": the list "+actor.asset.logic.variables[pins.variable].name+" is full with "+
                              std::to_string(LogicBoard::maxItems)+" items";
              if (log.empty() || log.back()!=full) AppendLog(log,full);
            }
          } else if (n.op==Operation::ListClear) list.clear();
          else if (n.op==Operation::ListCount) out.number=float(list.size());
          else if (n.op==Operation::ListFind) {
            out.number=-1;
            for (int j=0;j<int(list.size()) && out.number<0;++j) if (SameItem(n.type,list[j],a)) out.number=float(j);
          } else if (n.op==Operation::ListTagged) {
            list.clear();
            BoardValue item;
            item.valid=true;
            if (context.actors) for (int j=0;j<int(context.actors->size());++j)
              if ((*context.actors)[j].alive && (*context.actors)[j].HasTag(n.findName)) {item.actorIndex=j;list.push_back(item);}
          } else if (at<0) {fired[i]=false;out.valid=false;}
          else if (n.op==Operation::ListGet) out=list[at];
          else if (n.op==Operation::ListSet) list[at]=a;
          else list.erase(list.begin()+at);
          break;
        }
        case Operation::ActorPosition:
          if (a.actorIndex<0) out.pose.position=context.playerPosition;
          else if (context.actors && a.actorIndex<int(context.actors->size()) && (*context.actors)[a.actorIndex].alive)
            out.pose.position=(*context.actors)[a.actorIndex].stepPose.position;
          else out.valid=false;
          break;
        case Operation::Reference:
          out.component=pins.component;
          out.actorIndex=pins.actorIndex;
          if (n.targetAsset.empty() && context.actors) for (int k=0;k<int(context.actors->size());++k)
            if (&(*context.actors)[k]==&actor) out.actorIndex=k;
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
          auto& receiver=external<0 ? (pins.wire[1]>=0 && context.playerState?*context.playerState:actor) : (*context.targets)[external];
          const bool write = n.op == Operation::WriteField;
          const auto& field = *pins.field;
          if (index < 0 || index >= int(receiver.asset.components.size()) ||
              field.owner != ComponentType(receiver.asset.components[index])) {
            fired[i] = out.valid = false;
            break;
          }
          if (write && std::holds_alternative<MeshPart>(receiver.asset.components[index]) &&
              PartMobility(receiver.asset.components,index,receiver.mobility)!=Mobility::Movable) {
            fired[i]=out.valid=false;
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
          fn.apply({a,second,third,out,pose,inputMask});
          if (fn.output == Port::None) {
            if (fn.world) actor.SetWorldPose(pose);
            else actor.local=pose;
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
              if (object.id == n.instanceId) {
                out.pose=context.world ? context.world->Motion().World({LevelKind::Object,object.id},object.transform) : object.transform;
                out.missing=false;
                break;
              }
          } else if (context.actors) {
            for (const auto& other : *context.actors)
              if (other.alive && other.instance == n.instanceId && other.asset.name == n.binding) {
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
        case Operation::WaterDepth: out.number = context.water && !a.missing ? std::max(context.water(a.pose.position),0.f) : 0; break;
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
    } };
    visit(visit,run.order);
    if (returned) return;
  }
}

// The nodes a loop runs again in each pass, and those worked out again once it is done.
static void FindLoopNodes(const Behavior& graph,BehaviorRuntime& run)
{
  const int count=int(graph.nodes.size());
  for (int loop=0;loop<count;++loop) {
    if (!IsLoop(graph.nodes[loop].op)) continue;
    for (int side=0;side<2;++side) {
      std::vector<char> in(count);
      // White wires forward, in order, so that one walk is enough.
      for (int i:run.order) for (int p=0;p<BehaviorNode::pinCount;++p) {
        const int wire=run.inputs[i].wire[p];
        if (wire<0 || InputPort(graph.nodes[i],p)!=Port::Exec) continue;
        const auto& w=graph.wires[wire];
        if (w.from==loop ? w.signal==side : in[w.from]) in[i]=true;
      }
      const auto follows=in;
      for (auto it=run.order.rbegin();it!=run.order.rend();++it) if (in[*it]) for (int p=0;p<BehaviorNode::pinCount;++p) {
        const int wire=run.inputs[*it].wire[p];
        if (wire<0 || InputPort(graph.nodes[*it],p)==Port::Exec) continue;
        const int from=graph.wires[wire].from;
        if (!HasExecution(graph.nodes[from]) && !IsEvent(graph.nodes[from].op)) in[from]=true;
      }
      auto& list=side==0 ? run.inputs[loop].body : run.inputs[loop].after;
      for (int i:run.order) if (in[i] && (side==0 || !follows[i])) list.push_back(i);
    }
  }
}

static void Initialize(ActorState& state,const ActorAsset& source,const ActorBindings& links,
                       const BindingScope& scope,std::vector<std::string>& log)
{
  state.asset=source;
  for (const auto& part:source.components)
    if (auto* box=std::get_if<MeshPart>(&part);box && box->collisionBox) {
      state.simulating=box->simulatePhysics;
      break;
    }
  std::vector<bool> blocked(source.logic.behaviors.size());
  const auto issues=ResolveBindings(state.asset,state.instance,links,scope,&blocked);
  for (auto& issue:issues) AppendLog(log,issue.Text());
  state.going={};
  state.watchesGround=state.inWater=state.playerInWater=false;
  for (auto& part:state.asset.components) if (auto* m=std::get_if<MeshPart>(&part)) {
    m->body.reset();
    m->run={};
    m->pose.solved.reset();
    m->wiredSpeed=m->animSpeed!=0 || SpeedIsWired(source,m->componentId);
  }
  for (const auto& graph:source.logic.behaviors) for (const auto& node:graph.nodes)
    state.watchesGround|=node.op==Operation::ReadField &&
      (node.binding=="MeshPart.onGround" || node.binding=="MeshPart.falling" || node.binding=="MeshPart.airSeconds" || node.binding=="MeshPart.landed");
  const auto& asset=state.asset;
  state.local = {};
  state.behaviors.clear();
  state.variables.clear();
  state.lists.assign(asset.logic.variables.size(),{});
  for (const auto& v:asset.logic.variables) {
    auto& slot=state.variables.emplace_back();
    slot.valid=v.type!=Port::ActorRef && v.type!=Port::ComponentRef;
    slot.pose=v.initial.pose;
    slot.number=v.initial.number;
  }
  for (const auto& graph : asset.logic.behaviors) {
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
      if (input.op==Operation::LineTrace || input.op==Operation::Hit) run.hits.push_back({int(i)});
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
    FindLoopNodes(graph,run);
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
        if (node.op==Operation::PlayMove) pins.events|=EventBit(node.op);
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
  state.rules.resize(asset.logic.rules.size());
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
  for (const ActorInstance& placed : instances) {
    if (!placed.enabled) continue;
    const ActorAsset* asset = placed.enabled ? FindActorAsset(assets, placed.asset) : nullptr;
    if (!asset || asset->kind != ActorKind::Object) {
      if (placed.enabled) AppendLog(log_,ActorIssue{placed.id,placed.asset,"","Missing actor class"}.Text());
      continue;
    }
    ActorState state;
    state.instance = placed.id;
    state.random = placed.id*2654435761u ^ randomSeed_;
    state.tags = placed.tags;
    state.mobility = placed.mobility;
    state.castShadows = placed.castShadows;
    state.affectsGI=placed.affectsGI;
    state.visibleInReflectionProbes=placed.visibleInReflectionProbes;
    state.name = placed.name;
    state.base = placed.transform;
    Initialize(state,*asset,placed.bindings,{instances,assets,context.objects},log_);
    state.stepPose = state.Pose();
    actors_.push_back(std::move(state));
  }
  auto start = context;
  start.classes=&assets;
  start.placements=&instances;
  start.world=this;
  start.actors = &actors_;
  start.targets = &actors_;
  InstallParents(start);
  ResolveParents(start);
  for (auto& actor:actors_) {
    actor.stepPose=actor.Pose();
    BindVariableDefaults(actor,start);
  }
  for (auto& actor : actors_) RunBehaviors(actor,Operation::BeginPlay,0,start,log_);
  ResolveParents(start);
}

void ActorWorld::End()
{
  log_.clear();
  LogicContext finish;
  finish.actors=finish.targets=&actors_;
  for (auto& actor : actors_) if (actor.alive) RunBehaviors(actor,Operation::EndPlay,0,finish,log_);
  motion_={};
  actors_.clear();pending_.clear();retiring_.clear();retired_.clear();free_.clear();
  appended_=0;lastStep_=0;
  nextId_=0xffffffffu;
  running_ = false;
}

static bool HitFires(const LogicEventNode& event,ActorState& actor,const LogicContext& context)
{
  float speed=-1;
  for (const auto& hit:actor.hits) {
    const bool player=hit.other==ActorHit::player;
    const bool match=event.who=="Anything" || (player ? event.who=="Player" : hit.other>=0 && LiveSlot(context,hit.other) &&
                                                (*context.actors)[hit.other].HasTag(event.who));
    if (match && hit.speed>=event.speed) speed=std::max(speed,hit.speed);
  }
  if (speed<0) return false;
  actor.hitSpeed=speed;
  return true;
}

static void Fire(ActorState& actor, const LogicRule& rule, const LogicContext& context, std::vector<std::string>& log)
{
  auto* orders=context.orders;
  for (const LogicActionNode& action : rule.actions) {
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
    case LogicActionType::Teleport: if (actor.mobility==Mobility::Movable) actor.base.position = actor.parented ? Relative(actor.parentFrame,Transform{action.vector}).position : action.vector; break;
    case LogicActionType::Translate: if (actor.mobility==Mobility::Movable) actor.base.position += actor.parented ? SafeDivide(glm::transpose(RotationMatrix(actor.parentFrame.rotationDeg))*action.vector,actor.parentFrame.scale) : action.vector; break;
    case LogicActionType::Log: AppendLog(log, actor.name + ": " + action.text); break;
    case LogicActionType::SetPlayerLight:
    case LogicActionType::TogglePlayerLight:
      for (size_t c = 0; c < actor.lights.size(); ++c) {
        const auto* lamp = std::get_if<LightComponent>(&actor.asset.components[c]);
        if (!lamp || (action.componentId ? lamp->componentId != action.componentId : (!action.target.empty() && lamp->name != action.target))) continue;
        actor.lights[c] = action.type == LogicActionType::SetPlayerLight ? action.flag : !actor.lights[c];
      }
      break;
    case LogicActionType::TeleportPlayer: if (orders) orders->teleport={action.vector,std::nullopt}; break;
    case LogicActionType::LaunchPlayer: if (orders) orders->launch=LaunchVelocity(actor,context,action.vector); break;
    case LogicActionType::SetCheckpoint:
      if (!orders) break;
      if (actor.asset.kind==ActorKind::Player) orders->checkpoint={context.playerPosition,context.playerBody.rotationDeg.y};
      else orders->checkpoint={actor.Pose().position,YawOf(actor.Pose())};
      break;
    case LogicActionType::RespawnPlayer: if (orders) orders->respawn=true; break;
    case LogicActionType::DamagePlayer: if (orders) orders->damage+=action.number*(action.flag ? actor.hitSpeed : 1.f); break;
    case LogicActionType::RestartLevel: if (orders) orders->restart=true; break;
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
    for (const auto& a : rule.actions) {
      if ((a.type == LogicActionType::TogglePlayerLight || a.type == LogicActionType::SetPlayerLight) &&
          (a.componentId ? a.componentId == lamp.componentId : a.target.empty() || a.target == lamp.name)) return true;
    }
  }
  for (const auto& graph : actor.asset.logic.behaviors) {
    const auto& nodes = graph.nodes;
    if (std::any_of(nodes.begin(), nodes.end(), [&](auto& n) { return n.op == Operation::InputAction && n.binding == lamp.toggleAction.name; }) &&
        std::any_of(nodes.begin(), nodes.end(), [&](auto& n) {
          return n.op == Operation::WriteField && n.binding.ends_with(".startEnabled") && n.componentId == lamp.componentId;
        })) return true;
  }
  return false;
}

// The key action whose name is this value, in capital letters or not.
static const std::string* ActionLike(const InputMap& map,const std::string& value)
{
  for (const auto& [action,_]:map.bindings)
    if (action.size()==value.size() && std::equal(value.begin(),value.end(),action.begin(),[](unsigned char a,unsigned char b){
          return std::tolower(a)==std::tolower(b);})) return &action;
  return nullptr;
}

static void Advance(ActorState& actor, float dt, const LogicContext& context, std::vector<std::string>& log)
{
  dt = std::clamp(dt,0.f,ActorWorld::kMaxStep);
  const auto& asset = actor.asset;
  // Everybody knows how they move, before any board asks.
  const auto tell=[&go=actor.going](auto& part) {
    part.groundSpeed=go.speed;
    part.verticalSpeed=go.rise;
    part.airSeconds=go.airSeconds;
    part.onGround=go.ground;
    part.falling=go.Falling();
    part.landed=go.landed;
  };
  for (auto& part:actor.asset.components) {
    if (auto* m=std::get_if<MeshPart>(&part)) tell(*m);
    if (auto* c=std::get_if<CharacterMovement>(&part)) {
      tell(*c);
      c->swimming=actor.going.swims;
      c->waterDepth=actor.going.water;
    }
  }
  for (auto& message:actor.delivery)
    RunBehaviors(actor,Operation::Listen,dt,context,log,-1,-1,0,&message);
  actor.delivery.clear();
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
      const bool begin=op==Operation::OverlapBegin;
      const auto changed=begin ? sensor.current.slots : sensor.previous.slots;
      const auto& other=begin ? sensor.previous : sensor.current;
      for (int slot:changed) if (!other[slot]) RunBehaviors(actor,op,dt,context,log,b,i,slot);
    }
  }
  if (!actor.hits.empty()) for (int b=0;b<int(actor.behaviors.size());++b) {
    auto& run=actor.behaviors[b];
    if (!(run.subscriptions & EventBit(Operation::Hit))) continue;
    for (int i:run.order) {
      const auto& n=actor.asset.logic.behaviors[b].nodes[i];
      if (n.op!=Operation::Hit) continue;
      for (int k=0;k<int(actor.hits.size());++k)
        if (actor.hits[k].speed>=n.value) RunBehaviors(actor,Operation::Hit,dt,context,log,b,i,k);
    }
  }
  if (context.respawned) RunBehaviors(actor,Operation::PlayerRespawned,dt,context,log);
  if (context.water && std::any_of(actor.behaviors.begin(),actor.behaviors.end(),[](auto& run){return (run.subscriptions & EventBit(Operation::EnterWater))!=0;})) {
    const auto look=[&](bool& in,float depth,int who) {
      const bool now=depth>(in?0.f:.1f);
      if (now==in) return;
      in=now;
      RunBehaviors(actor,now?Operation::EnterWater:Operation::LeaveWater,dt,context,log,-1,-1,who);
    };
    const bool player=asset.kind==ActorKind::Player;
    look(actor.inWater,std::max(actor.going.water,context.water(player?context.playerPosition:position)),0);
    if (context.hasPlayer && !player) look(actor.playerInWater,context.water(context.playerPosition),1);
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
    actor.hitSpeed=1;
    const bool fires=rule.event.type==LogicEventType::Hit ? HitFires(rule.event,actor,context) :
                     EventFires(rule.event,actor.rules[r],dt,asset,position,context);
    if (fires) Fire(actor,rule,context,log);
  }
  for (auto& c:actor.asset.components) if (auto* m=std::get_if<MeshPart>(&c);m && !m->model.empty()) {
    auto& pose=m->pose;
    const auto* asset=context.scene?FindModel(*context.scene,m->model):nullptr;
    if (!asset || !asset->Geometry() || !asset->Geometry()->skin) continue;
    const auto& rig=*asset->Geometry()->skin;
    const auto* board=BoardFor(*asset,pose);
    auto& run=m->run;
    const float alpha=board && board->smooth>0 ? std::min(1.f,dt/board->smooth):1.f;
    const auto follow=[&](float& value,float wanted) {value=glm::mix(value,glm::clamp(wanted,-1000.f,1000.f),alpha);};
    if (!m->wiredSpeed) m->animSpeed=m->groundSpeed;
    follow(m->filteredSpeed,std::max(0.f,m->animSpeed));
    follow(m->going[0],m->moving.x);
    follow(m->going[1],m->moving.y);
    run.Set("speed",m->filteredSpeed);
    run.Set("side",m->going[0]);
    run.Set("forward",m->going[1]);
    run.Set("falling",m->falling);
    run.Set("rise",m->verticalSpeed);
    run.Set("ground",m->onGround);
    run.Set("turn",m->turning);
    if (actor.asset.kind==ActorKind::Player) {
      run.Set("crouch",actor.going.crouch);
      run.Set("hard",actor.going.hard);
      run.Set("swim",actor.going.swims);
      run.Set("water",actor.going.water);
    }
    // States that know nothing of water: the moves for it lie over them.
    if (const auto& go=actor.going;board && actor.asset.kind==ActorKind::Player && (go.swims || go.floats) && !Asks(*board,"swim")) {
      const int now=!go.swims?0:go.speed>.35f?2:1;
      if (now!=go.floats) {
        if (now) run.Play(now==2?"swim":"swim_idle","",.3f,1,true);
        else run.Stop("",.3f);
      }
      actor.going.floats=now;
    }
    run.Set("signal",m->stateSignal);
    run.Set("layer",glm::clamp(m->layerWeight,0.f,1.f));
    // A key of the same name needs no wiring: "Attack" sends the signal attack, "Block" holds the switch block.
    if (board) for (const auto& v:board->values) if (v.kind!="number") {
      const auto* action=ActionLike(actor.asset.input,v.name);
      if (!action) continue;
      if (v.kind=="signal") {if (context.pressed && context.pressed(actor.asset,*action)) run.Send(v.name);}
      else if (context.down) run.Set(v.name,context.down(actor.asset,*action));
    }
    pose.aim=glm::clamp(m->aimPitch,-180.f,180.f);
    pose.ikTarget=m->ikTarget;
    pose.ikWeight=glm::clamp(m->ikWeight,0.f,1.f);
    pose.stream=m->componentId ^ (uint64_t(actor.instance)*0x9e3779b97f4a7c15ull);
    // Going sideways or backwards, and crouching: states that ask for it have moves for it. For all others the hips turn
    // to where the body goes, a walk runs backwards, and the knees bend.
    const auto& go=actor.going;
    const bool sides=board && Asks(*board,"side"),low=board && Asks(*board,"crouch");
    float warp=0;
    bool back=false;
    if (go.directed && !sides && !go.Falling()) {
      const float way=std::hypot(m->going[0],m->going[1]),to=glm::degrees(std::atan2(m->going[0],m->going[1]));
      back=way>.12f?std::abs(to)>(pose.backwards?80.f:100.f):pose.backwards;
      warp=way>.12f?back?std::remainder(to-180,360.f):to:pose.warp;
    }
    if (back!=pose.backwards) {++pose.changes;pose.fadeSeconds=.22f;pose.backwards=back;pose.warp=warp;}
    pose.warp+=std::remainder(warp-pose.warp,360.f)*(1-std::exp(-dt/.07f));
    pose.sink=low?0:go.crouch*.42f/std::max(std::abs(actor.Pose().scale.y*m->scale.y),.01f);
    run.restart|=std::exchange(m->restart,false);
    StateRun::Step step{m->paused?0.f:dt,m->playRate,std::abs(actor.Pose().scale.y*m->scale.y),m->filteredSpeed};
    step.backwards=back;
    run.Advance(rig,board,pose,step);
    m->markerReached=std::any_of(run.marks.begin(),run.marks.end(),[](auto& mark){return mark.name=="marker";});
    m->rootDelta={};
    if (!pose.solved) m->socketPose=glm::mat4(1);
    if (board && !board->socket.empty() && !pose.solved) {
      std::vector<glm::mat4> palette;
      if (!rig.Pose(pose,palette,0,&m->socketPose,board->socket)) m->socketPose=glm::mat4(1);
    }
    if (board && board->driveRoot && !pose.mix.empty()) {
      // Unroll end-to-start discontinuities before blending displacement.
      auto delta=[&](const MovePlay& play)->glm::vec3 {
        const auto* clip=rig.FindClip(play.clip);
        if (!clip || clip->duration<=0) return {};
        if (clip->motion.overrideBoard && !clip->motion.enable) return {};
        int motionNode=rig.MotionNode(*clip,pose.lockedRoot);
        for (auto& t:clip->tracks) if (t.path==Skeleton::Track::Translation &&
            int(t.node)==motionNode) {
          auto pos=[&](float time)->glm::vec3 {
            if (!play.loop) return glm::vec3(t.Sample(glm::clamp(time,0.f,clip->duration)));
            const float round=std::floor(time/clip->duration);
            return glm::vec3(t.Sample(time-round*clip->duration)+round*(t.Sample(clip->duration)-t.Sample(0)));
          };
          glm::vec3 motion=pos(play.time)-pos(play.time-play.step);
          for (int parent=rig.nodes[t.node].parent;parent>=0;parent=rig.nodes[parent].parent)
            motion=glm::mat3(rig.nodes[parent].local)*motion;
          return motion*rig.scale;
        }
        return {};
      };
      glm::vec3 d(0);
      for (const auto& play:pose.mix[0].plays) d+=play.weight*delta(play);
      m->rootDelta=RotationMatrix(m->rotationDeg)*(d*m->scale);
    }
  }
  // What the moves of this step passed goes to the boards, each mark and each end once.
  std::vector<std::pair<uint64_t,FiredMark>> marks;
  std::vector<std::pair<uint64_t,int>> ended;
  for (const auto& c:actor.asset.components) if (const auto* m=std::get_if<MeshPart>(&c)) {
    for (const auto& mark:m->run.marks) marks.push_back({m->componentId,mark});
    for (int ticket:m->run.finished) ended.push_back({m->componentId,ticket});
  }
  if (!marks.empty() || !ended.empty()) for (int b=0;b<int(actor.behaviors.size());++b) {
    auto& run=actor.behaviors[b];
    if (!(run.subscriptions & (EventBit(Operation::PlayMove)|EventBit(Operation::OnMark)))) continue;
    for (int i:run.order) {
      const auto& n=actor.asset.logic.behaviors[b].nodes[i];
      if (n.op!=Operation::PlayMove && n.op!=Operation::OnMark) continue;
      const auto* body=MovingBody(actor.asset,n);
      if (!body) continue;
      const int ticket=run.inputs[i].ticket;
      for (const auto& [id,mark]:marks) if (id==body->componentId) {
        if (n.op==Operation::OnMark) {
          if (n.target.empty() || n.target==mark.name) RunBehaviors(actor,n.op,dt,context,log,b,i);
        } else if (ticket && mark.ticket==ticket) {
          for (int k=0;k+2<=LastSignal(n);++k) if (n.marks[k].name==mark.name) {RunBehaviors(actor,n.op,dt,context,log,b,i,k+2);break;}
        }
      }
      if (n.op==Operation::PlayMove && ticket)
        for (const auto& [id,done]:ended) if (id==body->componentId && done==ticket) RunBehaviors(actor,n.op,dt,context,log,b,i,1);
    }
  }
  for (auto& mover : actor.movers)
    if (mover.moving) mover.time += dt*actor.speed*actor.direction;
}

void ActorWorld::Report(std::string line) { AppendLog(log_,std::move(line)); }

int ActorWorld::QueueSpawn(const ActorAsset& asset,const Transform& pose,const LogicContext& context)
{
  if (!running_) return -1;
  auto refuse=[&](const char* why) {
    Report("Cannot spawn "+asset.name+": "+why);
    return -1;
  };
  if (asset.kind!=ActorKind::Object) return refuse("it is a player");
  for (auto v:{pose.position,pose.scale,pose.rotationDeg})
    if (!glm::all(glm::lessThan(glm::abs(v),glm::vec3(1e6f)))) return refuse("the place is more than 1000 km away, or no number");
  if (glm::any(glm::lessThanEqual(glm::abs(pose.scale),glm::vec3(.00001f)))) return refuse("its scale is zero");
  while (std::any_of(actors_.begin(),actors_.end(),[&](auto& a){return a.instance==nextId_;})) --nextId_;
  ActorState state;
  state.instance=nextId_--;
  state.random=state.instance*2654435761u ^ randomSeed_;
  state.base=state.stepPose=pose;
  state.name=asset.name+"_"+std::to_string(state.instance);
  static const std::vector<ActorInstance> empty;
  static const std::vector<ActorAsset> none;
  Initialize(state,asset,{}, {context.placements?*context.placements:empty,
    context.classes?*context.classes:none,context.objects},log_);
  int slot;
  if (free_.empty()) slot=int(actors_.size())+appended_++;
  else {slot=free_.back();free_.pop_back();}
  pending_.push_back({slot,std::move(state)});
  return slot;
}

bool ActorWorld::QueueDestroy(int slot)
{
  if (!running_ || slot<0) return false;
  const bool coming=std::any_of(pending_.begin(),pending_.end(),[&](auto& p){return p.slot==slot;});
  if (!coming && (slot>=int(actors_.size()) || !actors_[slot].alive || actors_[slot].mobility!=Mobility::Movable)) return false;
  if (std::find(retiring_.begin(),retiring_.end(),slot)==retiring_.end()) retiring_.push_back(slot);
  return true;
}

// Boards know actors by slot. Before a slot serves another actor, every memory of the one that is gone is wiped, so
// that a board finds its reference invalid and never a stranger behind it. Two steps go by first: the triggers it stood
// in still tell that it left. Done for many at a time, because it looks at everything that is remembered.
void ActorWorld::ForgetRetired(ActorState* player)
{
  constexpr size_t batch=64;
  const auto ready=std::partition(retired_.begin(),retired_.end(),[](auto& r){return r.steps<2;});
  if (size_t(retired_.end()-ready)<batch) return;
  std::vector<char> gone(actors_.size());
  for (auto it=ready;it!=retired_.end();++it) gone[it->slot]=true;
  auto stale=[&](int slot){return slot>=0 && slot<int(gone.size()) && gone[slot];};
  auto wipe=[&](BoardValue& v) {
    if (!stale(v.actorIndex)) return;
    v.actorIndex=v.component=-1;
    v.valid=false;
  };
  auto clean=[&](ActorState& a) {
    for (auto& v:a.variables) wipe(v);
    for (auto& list:a.lists) std::erase_if(list,[&](auto& v){return stale(v.actorIndex);});
    for (auto* mail:{&a.inbox,&a.delivery}) for (auto& note:*mail) {
      wipe(note.payload);
      for (auto& arg:note.arguments) wipe(arg.value);
    }
    for (auto* hits:{&a.newHits,&a.hits}) std::erase_if(*hits,[&](auto& h){return stale(h.other);});
    if (stale(a.holder)) {a.holder=-2;a.parentComponent=-1;}
    for (auto& run:a.behaviors) {
      for (auto& v:run.values) wipe(v);
      for (auto& h:run.hits) wipe(h.component);
      for (auto& in:run.inputs) if (stale(in.actorIndex)) in.actorIndex=in.component=-1;
      for (auto& s:run.sensors) for (auto* who:{&s.current,&s.previous})
        std::erase_if(who->slots,[&](int slot){return stale(slot-1);});
    }
  };
  for (auto& a:actors_) if (a.alive) clean(a);
  if (player) clean(*player);
  for (auto it=ready;it!=retired_.end();++it) {
    free_.push_back(it->slot);
    motion_.nodes.erase(it->key);  // its children were let go when it went
  }
  motion_.Sort();
  retired_.erase(ready,retired_.end());
}

void ActorWorld::Deliver(const std::vector<BodyHit>& hits,ActorState* player)
{
  auto slot=[&](int64_t id) {
    if (id==BodyHit::kPlayer) return ActorHit::player;
    if (id>=0) for (int i=0;i<int(actors_.size());++i) if (actors_[i].alive && int64_t(actors_[i].instance)==id) return i;
    return ActorHit::world;
  };
  for (const auto& hit:hits) {
    const int a=slot(hit.a),b=slot(hit.b);
    auto tell=[&](int who,int other,glm::vec3 normal) {
      ActorState* self=who==ActorHit::player ? player : who>=0 ? &actors_[who] : nullptr;
      if (self) self->newHits.push_back({other,hit.speed,hit.point,normal});
    };
    tell(a,b,hit.normal);
    tell(b,a,-hit.normal);
  }
}

void ActorWorld::Welcome(ActorState& actor,const LogicContext& context)
{
  BindVariableDefaults(actor,context);
  RunBehaviors(actor,Operation::BeginPlay,0,context,log_);
}

void ActorWorld::Step(float dt, const LogicContext& context)
{
  if (!running_) return;
  auto step = context;
  step.world=this;
  step.actors = &actors_;
  step.targets = &actors_;
  for (auto& actor : actors_) {
    const auto pose=actor.Pose();
    if (lastStep_>0) actor.moved=(pose.position-actor.stepPose.position)/lastStep_;
    actor.stepPose=pose;
    actor.invocations=actor.passes=0;
    actor.inbox.swap(actor.delivery);
    actor.hits.swap(actor.newHits);
    actor.newHits.clear();
  }
  lastStep_=dt;
  std::vector<Participant> bodies;
  for (auto& actor:actors_) if (actor.alive) SnapshotOverlaps(actor,step,bodies);
  for (auto& actor : actors_) if (actor.alive) Advance(actor,dt,step,log_);
  for (auto& actor:actors_) if (actor.alive && actor.holder!=-2)
    UpdateAttachment(actor,step);
  // Publish one batch. New BeginPlay work waits until the next boundary.
  auto retire=std::move(retiring_);
  retiring_.clear();
  std::vector<int> arrived;
  actors_.resize(actors_.size()+appended_);
  appended_=0;
  for (auto& p:pending_) {
    actors_[p.slot]=std::move(p.actor);
    arrived.push_back(p.slot);
  }
  pending_.clear();
  for (auto& r:retired_) ++r.steps;
  for (int slot:retire) {
    if (std::find(arrived.begin(),arrived.end(),slot)==arrived.end()) RunBehaviors(actors_[slot],Operation::EndPlay,0,step,log_);
    retired_.push_back({slot,0,ActorKey(actors_[slot])});
    actors_[slot]=ActorState{};
    actors_[slot].alive=actors_[slot].visible=false;
  }
  std::sort(arrived.begin(),arrived.end());
  for (int slot:arrived) if (actors_[slot].alive) {
    PublishActor(slot);
    Welcome(actors_[slot],step);
  }
  if (!arrived.empty()) motion_.Sort();
  ResolveParents(step);
  ForgetRetired(context.playerState);
}

void ActorWorld::CollectBoxes(std::vector<MovingBox>& out) const
{
  out.clear();
  motion_.AppendBoxes(out);
  for (const auto& actor:actors_) {
    if (!actor.alive || actor.dynamicBody || !actor.collisionEnabled || (actor.holder!=-2 && actor.parentComponent<0)) continue;
    const auto& parts=actor.asset.components;
    for (int i=0;i<int(parts.size());++i) {
      auto* mesh=std::get_if<MeshPart>(&parts[i]);
      if (!mesh || !mesh->collisionBox) continue;
      out.push_back({ActorKey(actor),uint64_t(i),ToMatrix(actor.Pose())*PartTransform(parts,i),SolidShape(*mesh)});
    }
  }
}

void ActorWorld::Collect(std::vector<ActorDraw>& out) const
{
  for (const ActorState& actor : actors_)
    if (actor.visible) AppendActorDraws(actor.asset, ToMatrix(actor.Pose()), actor.instance, out, actor.mobility, actor.castShadows,
                                       nullptr,actor.affectsGI,actor.visibleInReflectionProbes);
}

void PlayerLogic::Begin(const ActorAsset& player,const LogicContext& context)
{
  End();
  state_.name = player.name;
  state_.random = 1;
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
      state_.rules.size() != player.logic.rules.size()) Begin(player,context);
  std::vector<Participant> bodies;
  // Player::Update has taken down the real way. Without it, in tests and previews, the context says how she moves.
  if (!context.playerFrames) {
    state_.going.speed=context.groundSpeed;
    state_.going.rise=context.rise;
    state_.going.ground=!context.falling;
    state_.going.airSeconds=context.falling?1.f:0.f;
  }
  for (auto& c:state_.asset.components) if (auto* movement=std::get_if<CharacterMovement>(&c)) {
    movement->velocity=context.playerVelocity;
    movement->currentHealth=context.playerHealth;
  }
  state_.invocations=state_.passes=0;
  state_.hits.swap(state_.newHits);
  state_.newHits.clear();
  state_.delivery.swap(state_.inbox);
  SnapshotOverlaps(state_,context,bodies);
  Advance(state_,dt,context,log_);
}
}  // namespace cave
