// The life of a body, laid over whatever move it plays: breathing, looking, blinking, shifts of weight.
#include "Motion.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace cave {
namespace {
// Seen along +Z, as every model stands: `yaw` to its left, `pitch` upwards.
glm::quat Turn(float from,float yaw,float pitch)
{
  const glm::vec3 up(0,1,0),left(1,0,0);
  return glm::angleAxis(from+yaw,up)*glm::angleAxis(-pitch,left)*glm::angleAxis(-from,up);
}
} // namespace

float BodyMotion::Dice()
{
  dice_=dice_*1664525u+1013904223u;
  return float(dice_>>8)/float(1u<<24);
}

void BodyMotion::Know(const Skeleton& rig)
{
  if (bones_.rig==&rig && bones_.count==rig.nodes.size()) return;
  bones_={};
  bones_.rig=&rig;
  bones_.count=rig.nodes.size();
  bones_.lids.assign(4,-1);
  bones_.rest.resize(rig.nodes.size());
  for (size_t i=0;i<rig.nodes.size();++i) bones_.rest[i]=rig.nodes[i].parent<0?rig.nodes[i].local:bones_.rest[rig.nodes[i].parent]*rig.nodes[i].local;
  Skeleton::Leg legs[2];
  if (rig.Legs(legs)) bones_.hips=rig.nodes[legs[0].thigh].parent;
  if (const int j=rig.HeadJoint();j>=0) bones_.head=int(rig.joints[j].node);
  if (bones_.head>=0) bones_.neck=rig.nodes[bones_.head].parent;
  if (bones_.neck==bones_.hips) bones_.neck=-1;
  // The back: everything between the hips and the neck.
  for (int n=bones_.neck<0?-1:rig.nodes[bones_.neck].parent;n>=0 && n!=bones_.hips;n=rig.nodes[n].parent) bones_.spine.push_back(n);
  std::reverse(bones_.spine.begin(),bones_.spine.end());
  for (int i=0;i<int(rig.nodes.size());++i) {
    auto n=rig.nodes[i].name;
    for (auto& c:n) c=char(std::tolower(static_cast<unsigned char>(c)));
    const auto has=[&](const char* word){return n.find(word)!=std::string::npos;};
    if (has("clavicle") || (has("shoulder") && !has("roll") && !has("twist"))) {
      if (const int s=Skeleton::SideOf(rig.nodes[i].name);s>=0 && bones_.shoulders[s]<0) bones_.shoulders[s]=i;
    }
    if (!has("eye") || has("brow")) continue;
    // On the left or on the right: where the bone is says it better than its name.
    const bool right=bones_.rest[i][3].x<0;
    if (has("blink") || has("lid")) bones_.lids[(has("bottom") || has("lower")?2:0)+right]=i;
    else if (!has("lash") && !has("corner") && bones_.eyes.size()<2) bones_.eyes.push_back(i);
  }
  dice_=unsigned(reinterpret_cast<uintptr_t>(this)>>4)*2654435761u;
  sway_=Dice()*20;
  breath_=Dice();
}

void BodyMotion::Live(const Skeleton& rig,std::vector<glm::mat4>& local,std::vector<glm::mat4>& world)
{
  if (!now_.life) return;
  Know(rig);
  const auto& life=*now_.life;
  const float dt=now_.dt,pi=3.14159265f;
  if (bones_.head<0 || bones_.hips<0) return;
  clock_+=dt;
  std::vector<glm::quat> turn(local.size(),glm::quat(1,0,0,0));
  std::vector<char> turned(local.size());
  const auto add=[&](int node,glm::quat q) {
    if (node<0) return;
    turn[node]=turned[node]?q*turn[node]:q;
    turned[node]=1;
  };

  // Breathing: the chest rises and falls, the shoulders with it.
  effort_=glm::mix(now_.effort,effort_,std::exp(-dt/3));
  breath_=std::fmod(breath_+dt*(.23f+.4f*effort_),1.f);
  const float deep=life.breathing*(1+1.2f*effort_);
  if (deep>0) {
    // In a little quicker than out.
    const float phase=breath_<.42f?breath_/.42f*.5f:.5f+(breath_-.42f)/.58f*.5f;
    const float in=.5f-.5f*std::cos(2*pi*phase);
    if (!bones_.spine.empty()) add(bones_.spine.back(),Turn(0,0,.022f*deep*in));
    add(bones_.neck,Turn(0,0,-.018f*deep*in));
    for (int s=0;s<2;++s) add(bones_.shoulders[s],glm::angleAxis((s?-1.f:1.f)*.03f*deep*in,glm::vec3(0,0,1)));
  }

  // Looking: the eyes are there first, then the head comes, for something far to the side the chest as well.
  const auto facing=glm::mat3(world[bones_.head])*glm::inverse(glm::mat3(bones_.rest[bones_.head]));
  const auto ahead=glm::normalize(facing*glm::vec3(0,0,1));
  const float yaw=std::atan2(ahead.x,ahead.z),pitch=std::asin(std::clamp(ahead.y,-1.f,1.f));
  const auto place=now_.place*glm::scale(glm::mat4(1),glm::vec3(rig.scale));
  auto between=glm::vec3(world[bones_.head][3])+glm::vec3(0,.07f/std::max(rig.scale,1e-4f),0);
  if (bones_.eyes.size()==2) between=(glm::vec3(world[bones_.eyes[0]][3])+glm::vec3(world[bones_.eyes[1]][3]))*.5f;
  eyes_=glm::vec3(place*glm::vec4(between,1));
  glm::vec3 chest(0),head(0),eye(0);
  const float side=glm::radians(std::clamp(life.lookHead,0.f,90.f));
  bool looks=false;
  if (now_.looks) {
    const auto to=glm::vec3(glm::inverse(place)*glm::vec4(now_.look,1))-between;
    if (glm::length(to)>1e-4f) {
      const auto d=glm::normalize(to);
      const float y=std::atan2(d.x,d.z),p=std::asin(std::clamp(d.y,-1.f,1.f));
      // What is behind the back is not looked at.
      if (std::abs(y)<side+glm::radians(50.f)) {
        looks=true;
        const float most=std::clamp(y,-side-.35f,side+.35f);
        chest.x=std::copysign(std::max(0.f,std::abs(most)-glm::radians(30.f)),most)*.5f;
        head.x=std::clamp(y,-side,side)-yaw-chest_.x.x;
        head.y=std::clamp(p,-.65f,.6f)*.8f-pitch;
        eye.x=std::clamp(y-yaw-chest_.x.x-head_.x.x,-.5f,.5f);
        eye.y=std::clamp(p-pitch-head_.x.y,-.35f,.35f);
      }
    }
  }
  // Eyes never rest on one spot.
  if ((nextGlance_-=dt)<=0) {
    const bool away=!looks && Dice()<.5f;
    glance_=glm::vec2(Dice()-.5f,(Dice()-.5f)*.5f)*(away?.35f:.05f);
    nextGlance_=away?.5f+1.2f*Dice():.8f+2.5f*Dice();
  }
  eye.x+=glance_.x;
  eye.y+=glance_.y;
  const float quick=1/std::clamp(life.lookSpeed,.1f,10.f);
  chest_.Follow(chest,.30f*quick,dt);
  head_.Follow(head,.13f*quick,dt);
  eye_.Follow(eye,.03f*quick,dt);
  float at=yaw;
  for (int n:bones_.spine) {
    const float part=chest_.x.x/float(bones_.spine.size());
    add(n,Turn(at,part,0));
    at+=part;
  }
  const float neck=bones_.neck<0?0.f:.4f;
  if (neck>0) add(bones_.neck,Turn(at,head_.x.x*neck,head_.x.y*neck));
  add(bones_.head,Turn(at+head_.x.x*neck,head_.x.x*(1-neck),head_.x.y*(1-neck)));
  at+=head_.x.x;
  for (int n:bones_.eyes) add(n,Turn(at,eye_.x.x,eye_.x.y));

  // Blinking: a tenth of a second down, a little longer up again.
  float shut=0;
  if (life.blink) {
    if (blink_<0 && (nextBlink_-=dt)<=0) {
      blink_=0;
      nextBlink_=std::max(.3f,life.blinkSeconds*(.5f+Dice()));
      if (Dice()<.12f) nextBlink_=.35f;  // sometimes twice
    }
    if (blink_>=0) {
      blink_+=dt;
      shut=blink_<.08f?blink_/.08f:1-(blink_-.08f)/.14f;
      if (shut<=0 && blink_>.08f) {shut=0;blink_=-1;}
      shut=std::clamp(shut,0.f,1.f);
    }
  }
  if (shut>0) for (int k=0;k<4;++k) add(bones_.lids[k],Turn(at,0,k<2?-shut*.42f:shut*.1f));

  // Weight from leg to leg. The feet stay, BodyMotion::Plant sees to that.
  sway_+=dt;
  const float calm=now_.standing && now_.ground?1.f:0.f;
  still_=glm::mix(calm,still_,std::exp(-dt/.4f));
  const float lean=life.shift*still_*(.014f*std::sin(.62f*sway_)+.006f*std::sin(1.37f*sway_+2));
  if (std::abs(lean)>1e-5f) add(bones_.hips,glm::angleAxis(-lean*1.2f,glm::vec3(0,0,1)));

  for (size_t i=0;i<local.size();++i) {
    const int parent=rig.nodes[i].parent;
    auto m=parent<0?local[i]:world[parent]*local[i];
    if (turned[i]) {
      const auto place3=m[3];
      m=glm::mat4(glm::mat3_cast(turn[i])*glm::mat3(m));
      m[3]=place3;
      if (int(i)==bones_.hips) m[3].x+=lean/std::max(rig.scale,1e-4f);
      local[i]=parent<0?m:glm::inverse(world[parent])*m;
    }
    world[i]=m;
  }
  // Lids made from the shapes of a face are one bone that a clip of one second moves.
  if (shut>0) if (const auto* clip=rig.OwnClip("face_blink")) for (const auto& track:clip->tracks) if (track.node<local.size()) {
    const auto v=track.Sample(shut*clip->duration);
    auto& m=local[track.node];
    if (track.path==Skeleton::Track::Translation) m[3]=glm::vec4(glm::vec3(v),1);
    else if (track.path==Skeleton::Track::Rotation) {
      const auto keep=m[3];
      m=glm::mat4_cast(glm::normalize(glm::quat(v.w,v.x,v.y,v.z)));
      m[3]=keep;
    }
    const int parent=rig.nodes[track.node].parent;
    world[track.node]=parent<0?m:world[parent]*m;
  }
}

} // namespace cave
