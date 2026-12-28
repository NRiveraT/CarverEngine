#include "Motion.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>

namespace cave {
namespace {

glm::quat Quat(glm::vec4 q) { return glm::normalize(glm::quat(q.w,q.x,q.y,q.z)); }

// The turn as axis times angle, the short way round.
glm::vec3 Log(glm::quat q)
{
  if (q.w<0) q=-q;
  const glm::vec3 v(q.x,q.y,q.z);
  const float s=glm::length(v);
  return s<1e-7f ? 2.f*v : v/s*(2.f*std::atan2(s,q.w));
}
glm::quat Exp(glm::vec3 v)
{
  const float a=glm::length(v);
  return a<1e-7f ? glm::normalize(glm::quat(1,v.x*.5f,v.y*.5f,v.z*.5f)) : glm::angleAxis(a,v/a);
}
float Wrap(float a) { return std::remainder(a,6.2831853f); }
float Yaw(glm::vec3 v) { return std::atan2(v.x,v.z); }
glm::vec3 Level(glm::vec3 v) { v.y=0; return v; }
glm::quat Arc(glm::vec3 a,glm::vec3 b)
{
  const float la=glm::length(a),lb=glm::length(b);
  if (la<1e-6f || lb<1e-6f) return glm::quat(1,0,0,0);
  a/=la; b/=lb;
  const auto c=glm::cross(a,b);
  const float s=glm::length(c);
  return s<1e-7f ? glm::quat(1,0,0,0) : glm::angleAxis(std::atan2(s,glm::dot(a,b)),c/s);
}
// The heel lifts and the foot rolls over its ball until the leg reaches it: the turn of `heel` (ball to ankle)
// that brings the ankle within `reach` of `hip` (ball to hip), at most `most` radians.
glm::quat Roll(glm::vec3 heel,glm::vec3 hip,float reach,float most)
{
  const float r=glm::length(heel),d=glm::length(hip);
  if (r<1e-4f || d<1e-4f || glm::distance(heel,hip)<=reach) return glm::quat(1,0,0,0);
  const float now=std::acos(std::clamp(glm::dot(heel,hip)/(r*d),-1.f,1.f));
  const float wanted=std::acos(std::clamp((d*d+r*r-reach*reach)/(2*d*r),-1.f,1.f));
  const auto axis=glm::cross(heel,hip);
  if (glm::length(axis)<1e-6f || wanted>=now) return glm::quat(1,0,0,0);
  return glm::angleAxis(std::min(now-wanted,most),glm::normalize(axis));
}
// Turns a bone about a point of the world.
glm::mat4 Turned(const glm::mat4& m,glm::vec3 pivot,glm::quat q)
{
  auto r=glm::mat4(glm::mat3_cast(q)*glm::mat3(m));
  r[3]=glm::vec4(pivot+q*(glm::vec3(m[3])-pivot),1);
  return r;
}

} // namespace

void Decay::Step(float halflife,float dt)
{
  const float y=2*.69314718f/std::max(halflife,1e-4f);
  const auto j=v+x*y;
  const float e=std::exp(-y*dt);
  x=e*(x+j*dt);
  v=e*(v-j*y*dt);
}

void BodyMotion::Begin(const Now& now)
{
  now_=now;
  const glm::vec3 at(now.place[3]);
  // Set down somewhere else: nothing of the old place is kept.
  if (placed_ && glm::distance(at,body_+now.carry)>std::max(1.f,30.f*now.dt)) {
    for (auto& f:feet_) f=Foot{};
    sink_={};
  }
  body_=at;
  placed_=true;
}

void BodyMotion::Blend(const JointPose& pose,std::vector<Skeleton::Bone>& bones,const std::vector<Skeleton::Bone>& earlier)
{
  const float dt=now_.dt;
  if (shown_.size()!=bones.size()) {
    shown_=before_=bones;
    move_.assign(bones.size(),{});
    turn_.assign(bones.size(),{});
    changes_=pose.changes;
    beforeDt_=dt;
    blending_=false;
    return;
  }
  if (!(dt>0)) { bones=shown_; return; }
  if (Changed(pose) && earlier.size()==bones.size()) {
    changes_=pose.changes;
    blending_=pose.fadeSeconds>0;
    // The time of a change is the time until 19 of 20 parts are gone.
    halflife_=std::max(.01f,pose.fadeSeconds/3.4f);
    for (size_t i=0;blending_ && i<bones.size();++i) {
      const auto* s=shown_[i].v;
      const auto* p=before_[i].v;
      const auto* e=earlier[i].v;
      const auto* n=bones[i].v;
      move_[i].x=glm::vec3(s[0]-e[0]);
      turn_[i].x=Log(Quat(s[1])*glm::inverse(Quat(e[1])));
      const float bt=std::max(beforeDt_,1e-3f);
      move_[i].v=glm::vec3(s[0]-p[0])/bt-glm::vec3(n[0]-e[0])/dt;
      turn_[i].v=Log(Quat(s[1])*glm::inverse(Quat(p[1])))/bt-Log(Quat(n[1])*glm::inverse(Quat(e[1])))/dt;
    }
  }
  if (blending_) {
    float left=0;
    for (size_t i=0;i<bones.size();++i) {
      move_[i].Step(halflife_,dt);
      turn_[i].Step(halflife_,dt);
      auto* v=bones[i].v;
      v[0]+=glm::vec4(move_[i].x,0);
      const auto q=glm::normalize(Exp(turn_[i].x)*Quat(v[1]));
      v[1]={q.x,q.y,q.z,q.w};
      bones[i].changed=true;
      left=std::max({left,glm::length(turn_[i].x),glm::length(turn_[i].v)*.1f});
    }
    blending_=left>1e-4f;
  }
  before_=std::move(shown_);
  shown_=bones;
  beforeDt_=dt;
}

void BodyMotion::Plant(const Skeleton& rig,int down,std::vector<glm::mat4>& local,std::vector<glm::mat4>& world)
{
  Skeleton::Leg legs[2];
  landed_=0;
  if (!rig.Legs(legs)) return;
  const float dt=now_.dt;
  const auto place=now_.place*glm::scale(glm::mat4(1),glm::vec3(rig.scale));
  auto at=[&](int node){return glm::vec3(place*world[node][3]);};
  struct Target { glm::vec3 hip,knee,ankle,ball,goal,stand; float turn=0,leg=0; } t[2];
  bool fresh[2]={};  // put down in this picture
  // Steps and slopes. The move was made for flat ground at the height of the body: each foot goes up or down with the
  // ground that is really below it. While it stands it keeps the height it was put down at, so an edge cannot shake it.
  const float base=place[3].y;
  const bool terrain=now_.floor && *now_.floor && now_.ground && now_.life && now_.life->feet;
  const float most=terrain?std::clamp(now_.life->feetReach,0.f,1.f):0;
  glm::quat tilt[2]={glm::quat(1,0,0,0),glm::quat(1,0,0,0)};
  float lowest=0;
  for (int s=0;s<2;++s) {
    auto& leg=legs[s];
    t[s]={at(leg.thigh),at(leg.calf),at(leg.foot),at(leg.ball)};
    t[s].leg=glm::distance(t[s].hip,t[s].knee)+glm::distance(t[s].knee,t[s].ankle);
  }
  for (int s=0;s<2;++s) {
    auto& f=feet_[s];
    const bool wants=now_.ground && (down>>s&1);
    if (!f.found) {f.ground={};f.ground.x.y=base;f.wanted={0,base,0};f.found=true;}
    f.ground.x.y+=now_.carry.y;
    f.wanted.y+=now_.carry.y;
    if (!terrain) f.wanted={0,base,0};
    else if (!(wants && f.wasDown && f.step<0) || std::abs(f.wanted.y-base)>most+.05f) {
      const auto probe=[&](glm::vec3 at) {
        float height=base;
        glm::vec3 normal(0,1,0);
        at.y=base;
        if (!(*now_.floor)(at,most+.02f,most,height,normal)) return glm::vec3(0,base,0);
        return glm::vec3(normal.x,height,normal.z);
      };
      const auto higher=[](glm::vec3 a,glm::vec3 b){return b.y>a.y+.03f?b:a;};
      const auto held=f.fix.x;
      auto found=probe(t[s].ball+held);
      if (wants) found=higher(found,probe(t[s].ankle+held));  // the heel hangs over no lower step
      else if (dt>0) {
        // On its way it already lifts over the step it comes to.
        const auto way=Level(t[s].ball+held-f.shown)/dt;
        if (glm::length(way)>.2f) found=higher(found,probe(t[s].ball+held+way*std::min(.1f,.25f/glm::length(way))));
      }
      f.wanted=found;
    }
    f.ground.Follow(f.wanted,wants?.03f:.04f,dt);
    const float rise=std::clamp(f.ground.x.y-base,-most-.05f,most+.05f);
    if (terrain || std::abs(rise)>1e-4f) {
      t[s].ball.y+=rise;
      t[s].ankle.y+=rise;
      lowest=std::min(lowest,rise);
      const auto normal=glm::normalize(glm::vec3(f.ground.x.x,std::sqrt(std::max(.25f,1-f.ground.x.x*f.ground.x.x-f.ground.x.z*f.ground.x.z)),f.ground.x.z));
      if (normal.y<.99999f) tilt[s]=Arc(glm::vec3(0,1,0),normal);
    }
    const auto toe=t[s].ball-t[s].ankle;
    const float yaw=Yaw(toe);
    f.at+=now_.carry;
    f.from+=now_.carry;
    f.shown+=now_.carry;
    const auto oldFix=f.fix.x;
    const float oldTurn=f.turn.x.y;
    if (!wants) { f.locked=false; f.step=-1; }
    else if (!f.locked && !f.wasDown) {
      f.locked=true;
      f.at=t[s].ball+Level(f.fix.x);
      f.atYaw=yaw+f.turn.x.y;
      f.slid=0;
      f.shown=t[s].ball+f.fix.x;
      if (dt>0) landed_|=1<<s;
    }
    f.wasDown=wants;
    float lift=0;
    if (f.locked) {
      auto fix=Level(f.at-t[s].ball);
      float turn=Wrap(f.atYaw-yaw);
      const float off=glm::length(fix);
      if (now_.standing && f.step<0 && feet_[1-s].step<0 && (off>.07f || std::abs(turn)>.45f)) {
        // The foot that is further away goes first.
        const auto& o=feet_[1-s];
        const float other=o.locked?glm::length(Level(o.at-t[1-s].ball)):0;
        if (off+.1f*std::abs(turn)>=other-.01f || other<.07f) {
          f.step=0;
          f.from=fix;
          f.fromTurn=turn;
        }
      }
      // The move is somewhere else by now. The foot is lifted there, it does not glide.
      if (f.step<0 && (off>.28f*t[s].leg || std::abs(turn)>.9f)) {
        f.step=0;
        f.from=fix;
        f.fromTurn=turn;
      }
      if (f.step>=0) {
        f.step+=dt/(now_.standing?.30f:.18f);
        const float k=std::min(f.step,1.f),ease=k*k*(3-2*k);
        fix=f.from*(1-ease);
        turn=f.fromTurn*(1-ease);
        lift=std::min(.07f,.03f+.12f*glm::length(f.from))*std::sin(3.14159265f*k);
        f.at=t[s].ball+fix;
        f.atYaw=yaw+turn;
        f.slid=0;
        if (f.step>=1) { f.step=-1; fresh[s]=true; landed_|=1<<s; }
      }
      f.fix.x=fix;
      f.turn.x={0,turn,0};
      if (dt>0) {
        f.fix.v=(fix-oldFix)/dt;
        f.turn.v={0,Wrap(turn-oldTurn)/dt,0};
        if (glm::length(f.fix.v)>2) f.fix.v*=2/glm::length(f.fix.v);
        f.turn.v.y=std::clamp(f.turn.v.y,-6.f,6.f);
      }
    } else {
      f.fix.Step(.05f,dt);
      f.turn.Step(.05f,dt);
    }
    t[s].turn=f.turn.x.y;
    const auto spin=glm::angleAxis(t[s].turn,glm::vec3(0,1,0));
    t[s].stand=t[s].ball+f.fix.x+glm::vec3(0,lift,0);
    t[s].goal=t[s].stand-tilt[s]*(spin*toe);
  }
  // The hips come down as far as the further foot needs. In a walk the heel lifts first.
  float sink=0;
  for (int s=0;s<2;++s) {
    const float reach=std::max(.985f*t[s].leg,std::min(.999f*t[s].leg,glm::distance(t[s].hip,t[s].ankle)));
    const auto heel=t[s].goal-t[s].stand;
    const auto lifted=t[s].stand+(now_.standing?heel:Roll(heel,t[s].hip-t[s].stand,reach,.6f)*heel);
    const auto d=t[s].hip-lifted;
    const float across=glm::length(Level(d));
    if (glm::length(d)>reach && d.y>0) sink=std::max(sink,d.y-std::sqrt(std::max(0.f,reach*reach-across*across)));
  }
  sink=std::min(sink,.15f*t[0].leg-lowest);
  // A spring towards the wanted depth, quicker down than up again.
  sink_.x.y-=sink;
  sink_.Step(sink_.x.y<0?.03f:.08f,dt);
  sink_.x.y=std::max(0.f,sink_.x.y+sink);
  sink=sink_.x.y;
  const auto back=glm::inverse(place);
  const int hips=rig.nodes[legs[0].thigh].parent;
  if (sink>1e-5f) {
    const auto down3=glm::vec3(back*glm::vec4(0,-sink,0,0));
    auto m=world[hips];
    m[3]+=glm::vec4(down3,0);
    const int parent=rig.nodes[hips].parent;
    local[hips]=parent<0?m:glm::inverse(world[parent])*m;
    for (size_t i=0;i<local.size();++i)
      world[i]=rig.nodes[i].parent<0?local[i]:world[rig.nodes[i].parent]*local[i];
  }
  for (int s=0;s<2;++s) {
    const auto& leg=legs[s];
    const auto hip=at(leg.thigh),knee=at(leg.calf),ankle=at(leg.foot);
    const float a=glm::distance(hip,knee),b=glm::distance(knee,ankle);
    if (a<1e-4f || b<1e-4f) continue;
    if (glm::distance(ankle,t[s].goal)>1e-5f || std::abs(t[s].turn)>1e-5f || tilt[s].w<.999999f) {
      const auto heel=t[s].goal-t[s].stand;
      const auto roll=Roll(heel,hip-t[s].stand,std::max(.997f*(a+b),std::min(.9995f*(a+b),glm::distance(hip,ankle))),1.1f);
      t[s].goal=t[s].stand+roll*heel;
      auto way=t[s].goal-hip;
      const float far=glm::length(way);
      if (far<1e-4f) continue;
      way/=far;
      const float d=std::clamp(far,std::abs(a-b)+.001f,(a+b)*.9995f);
      // The knee keeps the side it bends to.
      const auto old=glm::normalize(ankle-hip);
      auto bend=(knee-hip)-old*glm::dot(knee-hip,old);
      if (glm::length(bend)<1e-4f) bend=Level(t[s].ball-t[s].ankle);
      bend=Arc(old,way)*bend;
      bend-=way*glm::dot(bend,way);
      bend=glm::normalize(bend);
      const float x=(a*a-b*b+d*d)/(2*d),h=std::sqrt(std::max(0.f,a*a-x*x));
      const auto k2=hip+way*x+bend*h,a2=hip+way*d;
      const auto thigh=place*world[leg.thigh],calf=place*world[leg.calf],foot=place*world[leg.foot];
      const auto q1=Arc(knee-hip,k2-hip);
      const auto thigh2=Turned(thigh,hip,q1);
      auto calf2=Turned(calf,hip,q1);
      const auto shin=glm::vec3((Turned(foot,hip,q1))[3])-glm::vec3(calf2[3]);
      calf2=Turned(calf2,glm::vec3(calf2[3]),Arc(shin,a2-k2));
      const auto spin=tilt[s]*glm::angleAxis(t[s].turn,glm::vec3(0,1,0));
      auto foot2=Turned(foot,ankle,roll*spin);
      foot2[3]=glm::vec4(a2,1);
      // The toes stay flat while the heel is up.
      auto ball2=Turned(place*world[leg.ball],at(leg.ball),spin);
      ball2[3]=foot2*(glm::inverse(foot)*(place*world[leg.ball])[3]);
      const auto parent=place*world[rig.nodes[leg.thigh].parent];
      local[leg.thigh]=glm::inverse(parent)*thigh2;
      local[leg.calf]=glm::inverse(thigh2)*calf2;
      local[leg.foot]=glm::inverse(calf2)*foot2;
      if (leg.ball!=leg.foot) local[leg.ball]=glm::inverse(foot2)*ball2;
    }
  }
  for (size_t i=0;i<local.size();++i)
    world[i]=rig.nodes[i].parent<0?local[i]:world[rig.nodes[i].parent]*local[i];
  for (int s=0;s<2;++s) {
    auto& f=feet_[s];
    const auto shown=at(legs[s].ball);
    if (f.wasDown && f.step<0 && !fresh[s]) {
      f.slid+=glm::length(Level(shown-f.shown));
      slide_=std::max(slide_,f.slid);
    }
    f.shown=shown;
  }
}

} // namespace cave
