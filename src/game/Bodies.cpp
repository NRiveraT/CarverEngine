// The bodies of moving persons: how fast they go over the ground, and the final pose of every skeletal part
// after everything has moved. The state machines run before that, in Gameplay.cpp.
#include "Gameplay.h"
#include "Person.h"

#include <engine/scene/AnimBoard.h>
#include <engine/scene/Motion.h>
#include <engine/scene/Scene.h>

#include <algorithm>
#include <cmath>

namespace cave {

bool SpeedIsWired(const ActorAsset& asset,uint64_t mesh)
{
  for (const auto& graph:asset.logic.behaviors) for (const auto& node:graph.nodes)
    if (node.op==Operation::WriteField && node.binding=="MeshPart.animSpeed" && node.componentId==mesh) return true;
  return false;
}

void Walk(ActorState& actor,glm::vec3 feet,bool ground,float dt)
{
  auto& go=actor.going;
  const auto way=feet-go.at;
  if (go.known && dt>0) {
    const float speed=glm::length(glm::vec2(way.x,way.z))/dt,rise=way.y/dt;
    if (speed>.01f) go.way=glm::vec3(way.x,0,way.z)/(speed*dt);
    const bool put=speed>100 || std::abs(rise)>100;  // set down somewhere else
    go.speed=go.forward=put?0:speed;
    go.rise=put?0:rise;
  }
  go.landed=ground && go.falling && !go.swims;
  go.top=ground || go.ground?feet.y:std::max(go.top,feet.y);
  go.ground=ground;
  go.airSeconds=ground || go.swims?0:go.airSeconds+dt;
  go.falling=!ground && !go.swims && (go.falling || go.rise>.6f || (go.airSeconds>.09f && go.top-feet.y>.12f));
  go.at=feet;
  go.known=true;
}

FloorBelow FloorFor(const LogicContext& context,const ActorState* self)
{
  return [&context,self](glm::vec3 at,float up,float down,float& height,glm::vec3& normal) {
    const auto hit=TraceScene(context,at+glm::vec3(0,up,0),at-glm::vec3(0,down,0),3,self);
    if (!hit.hit || hit.distance<=0) return false;
    if (hit.actor>=0 && context.actors && IsPerson((*context.actors)[hit.actor])) return false;
    height=hit.point.y;
    normal=hit.normal.y>.5f?hit.normal:glm::vec3(0,1,0);
    return true;
  };
}

bool IsPerson(const ActorState& actor)
{
  for (const auto& c:actor.asset.components) if (const auto* m=std::get_if<MeshPart>(&c)) if (PersonWith(m->modelId)) return true;
  return false;
}

void PoseBodies(ActorState& actor,const Scene& scene,const glm::mat4& root,const glm::mat4* body,glm::vec3 carry,float dt,const Surroundings& around)
{
  auto& parts=actor.asset.components;
  for (int i=0;i<int(parts.size());++i) {
    auto* m=std::get_if<MeshPart>(&parts[i]);
    if (!m || m->model.empty() || m->pose.cursor<0) continue;
    const auto* model=FindModel(scene,m->model);
    if (!model || !model->Geometry() || !model->Geometry()->skin) continue;
    const auto& rig=*model->Geometry()->skin;
    auto& pose=m->pose;
    if (!m->body) m->body=std::make_shared<BodyMotion>();
    BodyMotion::Now now;
    now.place=(body && UsesBodyRoot(parts,i)?*body:root)*PartTransform(parts,i);
    if (!(std::abs(glm::determinant(glm::mat3(now.place)))>1e-12f)) continue;
    now.dt=m->paused?0:dt;
    now.carry=carry;
    // Only what is moved by its own steps holds on to the ground. A figure turning on a display does not.
    now.ground=actor.going.ground && !m->paused;
    now.standing=actor.going.speed<.08f && !m->paused;
    const auto person=PersonWith(m->modelId);
    if (person) now.life=&person->life;
    now.floor=&around.floor;
    now.looks=around.look!=nullptr;
    if (around.look) now.look=*around.look;
    now.effort=around.effort;
    m->body->Begin(now);
    if (dt>0 && !m->paused) {
      // A model looks along +Z, its right hand is at -X.
      const auto ahead=glm::normalize(glm::vec3(now.place[2])),right=-glm::normalize(glm::vec3(now.place[0]));
      const auto go=actor.going.way*actor.going.speed;
      m->moving={glm::dot(go,right),glm::dot(go,ahead)};
      const float yaw=glm::degrees(std::atan2(ahead.x,ahead.z));
      m->turning=m->yaw>1e8f?0:std::remainder(m->yaw-yaw,360.f)/dt;
      m->yaw=yaw;
    }
    pose.solved.reset();
    const auto* set=BoardFor(*model,pose);
    const bool socket=set && !set->socket.empty();
    auto bones=std::make_shared<std::vector<glm::mat4>>();
    auto grip=glm::mat4(1);
    if (!rig.Pose(pose,*bones,0,socket?&grip:nullptr,socket?set->socket:std::string(),m->body.get())) continue;
    m->run.landed|=m->body->Landed();
    if (socket) m->socketPose=grip;
    pose.solved=std::move(bones);
  }
}

void ActorWorld::PoseBodies(const LogicContext& context,float dt)
{
  if (!running_ || !context.scene) return;
  auto step=context;
  step.world=this;
  step.actors=&actors_;
  for (auto& actor:actors_) if (actor.alive) {
    const auto pose=actor.Pose();
    bool skeletal=false;
    for (const auto& c:actor.asset.components) if (auto* m=std::get_if<MeshPart>(&c)) {
      const auto* model=m->model.empty()?nullptr:FindModel(*context.scene,m->model);
      skeletal|=model && model->Geometry() && model->Geometry()->skin;
    }
    bool ground=true;
    glm::vec3 carry(0);
    if (skeletal || actor.watchesGround) {
      const auto hit=TraceScene(step,pose.position+glm::vec3(0,.35f,0),pose.position-glm::vec3(0,.2f,0),3,&actor);
      ground=hit.hit;
    }
    if (actor.parented && actor.going.known && dt>0) carry=pose.position-actor.going.at;
    const auto before=actor.going.at;
    Walk(actor,pose.position,ground,dt);
    // What rides on something else does not walk.
    if (actor.parented && glm::distance(before,actor.going.at)>0) actor.going.speed=0;
    if (!skeletal) continue;
    Surroundings around;
    glm::vec3 look(0);
    std::shared_ptr<const PersonFile> person;
    for (const auto& c:actor.asset.components) if (const auto* m=std::get_if<MeshPart>(&c)) if (auto p=PersonWith(m->modelId)) person=p;
    // Far away nobody sees where the feet are.
    if (person && glm::distance(context.eye,pose.position)<30) around.floor=FloorFor(step,&actor);
    if (actor.looking.way==ActorState::Looking::Place) {look=actor.looking.at;around.look=&look;}
    else if (person && actor.looking.way==ActorState::Looking::Usual && person->life.look && context.hasPlayer) {
      look=context.playerPosition+glm::vec3(0,context.height*.92f,0);
      if (glm::distance(context.playerPosition,pose.position)<person->life.lookDistance) around.look=&look;
    }
    around.effort=std::clamp((actor.going.speed-1.8f)/3,0.f,1.f);
    cave::PoseBodies(actor,*context.scene,ToMatrix(pose),nullptr,carry,dt,around);
  }
}

} // namespace cave
