#include "MoveText.h"

#include <engine/core/Files.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace cave {
namespace {

using glm::quat;
using glm::vec3;

const char* kMove=".move.json";

const MoveWay* WayOf(const std::string& key)
{
  const auto dot=key.find('.');
  if (dot==std::string::npos) return nullptr;
  std::string part=key.substr(0,dot);
  const auto way=key.substr(dot+1);
  if (part=="l_arm" || part=="r_arm") part="arms";
  if (part=="l_leg" || part=="r_leg") part="legs";
  for (const auto& w:MoveWays()) if (part==w.part && way==w.way) return &w;
  return nullptr;
}

// The turn as axis times degrees, the short way round.
vec3 Log(quat q)
{
  if (q.w<0) q=-q;
  const vec3 v(q.x,q.y,q.z);
  const float s=glm::length(v);
  return glm::degrees(s<1e-7f ? 2.f*v : v/s*(2.f*std::atan2(s,q.w)));
}
quat Exp(vec3 deg)
{
  const auto v=glm::radians(deg);
  const float a=glm::length(v);
  return a<1e-7f ? quat(1,0,0,0) : glm::angleAxis(a,v/a);
}
quat Part(quat q,float share) { return Exp(Log(q)*share); }
quat AsQuat(glm::vec4 q) { return glm::normalize(quat(q.w,q.x,q.y,q.z)); }
quat TurnOf(const glm::mat4& m)
{
  glm::mat3 r(m);
  for (int k=0;k<3;++k) r[k]=glm::normalize(r[k]);
  return glm::normalize(glm::quat_cast(r));
}
float Angle(vec3 a,vec3 b) { return glm::degrees(std::acos(std::clamp(glm::dot(glm::normalize(a),glm::normalize(b)),-1.f,1.f))); }

// A tilt and then a turn about the own length: how a trunk, a thigh and an upper arm are described.
// x: tilt about the axis to the left, z: about the axis to the front, y: turn about the length.
vec3 TiltTurn(quat q)
{
  if (q.w<0) q=-q;
  quat twist(q.w,0,q.y,0);
  const float n=glm::length(twist);
  twist=n<1e-6f?quat(1,0,0,0):twist/n;
  const auto tilt=Log(q*glm::inverse(twist)),turn=Log(twist);
  return {tilt.x,turn.y,tilt.z};
}
quat FromTiltTurn(vec3 v) { return Exp({v.x,0,v.z})*Exp({0,v.y,0}); }

// The person looks along +Z, her left hand is at +X, up is +Y.
class Styler {
public:
  Styler(const Skeleton& base,bool round):rig(base),clip(base.clips.at(0)),loop(round)
  {
    for (const auto& n:rig.nodes) {
      const auto m=n.parent<0?n.local:rest.at(size_t(n.parent))*n.local;
      rest.push_back(m);
      restTurn.push_back(TurnOf(m));
    }
    if (!rig.Legs(leg)) throw std::runtime_error("a text move needs a body with two legs");
    hips=rig.nodes[leg[0].thigh].parent;
    top=rig.nodes[hips].parent;
    const char* spines[3]={"spine_01","spine_02","spine_03"};
    for (int k=0;k<3;++k) spine[k]=Find(spines[k]);
    neck=Find("neck_01");
    head=Find("head");
    for (int s=0;s<2;++s) {
      const std::string end=s?"_r":"_l";
      arm[s]={Find("clavicle"+end),Find("upperarm"+end),Find("lowerarm"+end),Find("hand"+end)};
    }
    seconds=clip.duration;
    count=std::clamp(int(std::lround(seconds*30)),1,3600);
    Read();
    // How far the person goes in one round, and where to.
    way=frames.back().rootAt-frames.front().rootAt;
    way.y=0;
    if (glm::length(way)<.2f*seconds) {
      way=vec3(0);
      const auto& gait=rig.GaitOf(clip);
      if (gait.speed>.2f) way=gait.way*seconds;
    }
  }

  void Mirror()
  {
    const auto flip=[](quat q){return quat(q.w,q.x,-q.y,-q.z);};
    const auto over=[](vec3 v){v.x=-v.x;return v;};
    std::vector<int> other(rig.nodes.size());
    for (size_t i=0;i<other.size();++i) {
      auto n=rig.nodes[i].name;
      if (n.ends_with("_l")) n.back()='r';
      else if (n.ends_with("_r")) n.back()='l';
      const int k=Find(n);
      other[i]=k<0?int(i):k;
    }
    for (auto& f:frames) {
      const auto old=f;
      for (size_t i=0;i<other.size();++i) f.turn[i]=glm::normalize(flip(old.turn[other[i]]*glm::inverse(restTurn[other[i]]))*restTurn[i]);
      f.at[hips]=over(old.at[hips]);
      f.rootTurn=flip(old.rootTurn);
      f.rootAt=over(old.rootAt);
      Places(f);
    }
    way=over(way);
  }

  void Tempo(std::optional<float> speed,std::optional<float> length)
  {
    if (length) seconds=*length;
    if (!speed || glm::length(way)<1e-3f) return;
    const float share=std::clamp(*speed*seconds/glm::length(way),.05f,4.f);
    if (std::abs(share-1)<1e-3f) return;
    // Shorter or longer steps: the feet land closer to the hips or further from them.
    const auto along=glm::normalize(way);
    auto goals=Feet();
    for (size_t k=0;k<frames.size();++k) for (int s=0;s<2;++s)
      goals[k].at[s]+=along*(glm::dot(goals[k].at[s]-frames[k].at[hips],along)*(share-1));
    const auto start=frames.front().rootAt;
    for (auto& f:frames) f.rootAt=start+(f.rootAt-start)*vec3(share,1,share);
    way*=share;
    Reach(goals);
  }

  void Lay(const MoveFix& e)
  {
    if (!e.on) return;
    weight.assign(frames.size(),1);
    if (!e.Always()) for (size_t k=0;k<frames.size();++k) {
      const float u=float(k)/count,fade=std::max(e.fade,1e-3f);
      const float w=std::clamp(std::min(e.from<=0?1.f:(u-e.from)/fade+1,e.to>=1?1.f:(e.to-u)/fade+1),0.f,1.f);
      weight[k]=w*w*(3-2*w);
    }
    fix=&e;
    Trunk();
    for (int s=0;s<2;++s) Arm(s);
    for (int s=0;s<2;++s) Leg(s);
    Bones();
  }

  Skeleton Out(const std::string& name) const
  {
    Skeleton out=rig;
    Skeleton::Clip c;
    c.name=name;
    c.duration=seconds;
    std::vector<float> clock;
    for (size_t k=0;k<frames.size();++k) clock.push_back(seconds*float(k)/count);
    for (size_t i=0;i<rig.nodes.size();++i) {
      const int up=rig.nodes[i].parent;
      Skeleton::Track t;
      t.node=uint32_t(i);
      t.path=Skeleton::Track::Rotation;
      t.times=clock;
      bool moves=false;
      for (const auto& f:frames) {
        quat q;
        if (int(i)==top) q=glm::inverse(up<0?quat(1,0,0,0):restTurn[up])*(f.rootTurn*restTurn[i]);
        else q=glm::inverse(up<0?quat(1,0,0,0):f.turn[up])*f.turn[i];
        q=glm::normalize(q);
        if (!t.values.empty() && glm::dot(t.values.back(),glm::vec4(q.x,q.y,q.z,q.w))<0) q=-q;
        t.values.push_back({q.x,q.y,q.z,q.w});
        moves|=std::abs(glm::dot(q,AsQuat(rig.nodes[i].rotation)))<1-1e-7f;
      }
      if (moves) c.tracks.push_back(std::move(t));
    }
    const auto places=[&](int node,const std::function<vec3(const Frame&)>& at) {
      Skeleton::Track t;
      t.node=uint32_t(node);
      t.path=Skeleton::Track::Translation;
      t.times=clock;
      const int up=rig.nodes[node].parent;
      const auto back=up<0?glm::mat4(1):glm::inverse(rest[up]);
      for (const auto& f:frames) t.values.push_back(glm::vec4(vec3(back*glm::vec4(at(f),1)),0));
      c.tracks.push_back(std::move(t));
    };
    places(hips,[&](const Frame& f){return f.at[hips];});
    if (top>=0) places(top,[&](const Frame& f){return f.rootTurn*vec3(rest[top][3])+f.rootAt;});
    out.clips={std::move(c)};
    out.bodyKey=0;
    return out;
  }

private:
  struct Frame {
    std::vector<quat> turn;   // of every bone, with the travel of the whole body taken out
    std::vector<vec3> at,offset;
    quat rootTurn{1,0,0,0};   // what the whole body does: p -> rootTurn*p+rootAt
    vec3 rootAt{};
  };
  struct Goal { vec3 at[2]; quat foot[2],ball[2]; };

  int Find(const std::string& name) const
  {
    for (size_t i=0;i<rig.nodes.size();++i) if (rig.nodes[i].name==name) return int(i);
    return -1;
  }
  void Read()
  {
    JointPose pose;
    pose.clip=clip.name;
    pose.loop=false;
    std::vector<Skeleton::Bone> bones;
    std::vector<glm::mat4> world(rig.nodes.size());
    for (int k=0;k<=count;++k) {
      rig.Sample(pose,std::min(seconds,seconds*float(k)/count),bones);
      Frame f;
      for (size_t i=0;i<world.size();++i) {
        auto m=rig.nodes[i].local;
        if (bones[i].changed) {
          m=glm::mat4_cast(AsQuat(bones[i].v[1]));
          for (int c=0;c<3;++c) m[c]*=bones[i].v[2][c];
          m[3]=glm::vec4(vec3(bones[i].v[0]),1);
        }
        world[i]=rig.nodes[i].parent<0?m:world[rig.nodes[i].parent]*m;
      }
      if (top>=0) {
        f.rootTurn=glm::normalize(TurnOf(world[top])*glm::inverse(restTurn[top]));
        f.rootAt=vec3(world[top][3])-f.rootTurn*vec3(rest[top][3]);
      }
      const auto back=glm::inverse(f.rootTurn);
      for (size_t i=0;i<world.size();++i) {
        const bool above=top>=0 && (int(i)==top || Above(int(i)));
        f.turn.push_back(above?restTurn[i]:glm::normalize(back*TurnOf(world[i])));
        f.at.push_back(above?vec3(rest[i][3]):back*(vec3(world[i][3])-f.rootAt));
        const int up=rig.nodes[i].parent;
        f.offset.push_back(up<0?f.at[i]:glm::inverse(f.turn[up])*(f.at[i]-f.at[up]));
      }
      frames.push_back(std::move(f));
    }
  }
  bool Above(int node) const {
    for (int n=top;n>=0;n=rig.nodes[n].parent) if (n==node) return true;
    return false;
  }
  // All places from the turns. The hips stay where they were put.
  void Places(Frame& f) const
  {
    for (size_t i=0;i<f.at.size();++i) if (const int up=rig.nodes[i].parent;up>=0 && int(i)!=hips && !Above(int(i)))
      f.at[i]=f.at[up]+f.turn[up]*f.offset[i];
  }
  // Turns a bone in the space of the body, and everything that hangs on it.
  void Turn(Frame& f,int bone,quat by) const
  {
    if (bone<0) return;
    std::vector<char> below(f.turn.size());
    below[bone]=1;
    for (size_t i=bone;i<f.turn.size();++i) {
      if (int(i)!=bone && rig.nodes[i].parent>=0) below[i]=below[rig.nodes[i].parent];
      if (below[i]) f.turn[i]=glm::normalize(by*f.turn[i]);
    }
  }
  quat Delta(const Frame& f,int bone) const { return bone<0?quat(1,0,0,0):glm::normalize(f.turn[bone]*glm::inverse(restTurn[bone])); }

  bool Says(const std::string& part,const char* way) const
  {
    const auto key=part+"."+way;
    return fix->add.contains(key) || fix->scale.contains(key) || fix->set.contains(key);
  }
  // The new values of one way over the whole move. `both` is the word for left and right together.
  void Change(std::vector<float>& v,const std::string& part,const std::string& both,const char* way) const
  {
    float mean=0;
    const size_t n=v.size()>1?v.size()-1:1; // first and last are the same moment of a loop
    for (size_t k=0;k<n;++k) mean+=v[k]/float(n);
    for (const auto& p:{both,part}) {
      if (p.empty()) continue;
      const auto key=p+"."+way;
      const auto a=fix->add.find(key),c=fix->scale.find(key),s=fix->set.find(key);
      for (size_t k=0;k<v.size();++k) {
        float to=v[k];
        if (c!=fix->scale.end()) to=mean+(to-mean)*c->second;
        if (s!=fix->set.end()) to=s->second;
        if (a!=fix->add.end()) to+=a->second;
        v[k]+=(to-v[k])*weight[k];
      }
    }
  }
  bool SaysSide(int s,const char* limb,std::initializer_list<const char*> ways) const
  {
    const auto one=std::string(s?"r_":"l_")+limb,both=std::string(limb)+"s";
    return std::any_of(ways.begin(),ways.end(),[&](auto* w){return Says(one,w) || Says(both,w);});
  }

  void Trunk()
  {
    std::vector<Goal> feet=Feet();
    const auto turns=[&](const char* part,std::initializer_list<const char*> ways) {
      return std::any_of(ways.begin(),ways.end(),[&](auto* w){return Says(part,w);});
    };
    // Head first: its angles are those against the chest, and the chest takes it along afterwards.
    if (neck>=0 && head>=0 && spine[2]>=0 && turns("head",{"bend","side","turn"})) {
      auto v=Values([&](const Frame& f){return TiltTurn(glm::inverse(Delta(f,spine[2]))*Delta(f,head));});
      const auto old=v;
      Change(v[0],"head","","bend");
      Change(v[1],"head","","turn");
      Opposite(v[2],"head","side");
      for (size_t k=0;k<frames.size();++k) {
        const auto chest=Delta(frames[k],spine[2]);
        const auto by=chest*FromTiltTurn(At(v,k))*glm::inverse(FromTiltTurn(At(old,k)))*glm::inverse(chest);
        const auto half=Part(by,.5f);
        Turn(frames[k],neck,half);
        Turn(frames[k],head,by*glm::inverse(half));
      }
    }
    if (spine[0]>=0 && spine[1]>=0 && spine[2]>=0 && turns("spine",{"bend","side","twist"})) {
      auto v=Values([&](const Frame& f){return TiltTurn(glm::inverse(Delta(f,hips))*Delta(f,spine[2]));});
      const auto old=v;
      Change(v[0],"spine","","bend");
      Change(v[1],"spine","","twist");
      Opposite(v[2],"spine","side");
      for (size_t k=0;k<frames.size();++k) {
        const auto low=Delta(frames[k],hips);
        const auto by=low*FromTiltTurn(At(v,k))*glm::inverse(FromTiltTurn(At(old,k)))*glm::inverse(low);
        const auto third=Part(by,1/3.f);
        for (int b:spine) Turn(frames[k],b,third);
      }
    }
    bool moved=false;
    if (turns("hips",{"lean","side","turn"})) {
      moved=true;
      auto v=Values([&](const Frame& f){return TiltTurn(Delta(f,hips));});
      const auto old=v;
      Change(v[0],"hips","","lean");
      Change(v[1],"hips","","turn");
      Opposite(v[2],"hips","side");
      for (size_t k=0;k<frames.size();++k) Turn(frames[k],hips,FromTiltTurn(At(v,k))*glm::inverse(FromTiltTurn(At(old,k))));
    }
    if (turns("hips",{"up","over","ahead"})) {
      moved=true;
      auto v=Values([&](const Frame& f){return f.at[hips]-vec3(rest[hips][3]);});
      Change(v[0],"hips","","over");
      Change(v[1],"hips","","up");
      Change(v[2],"hips","","ahead");
      for (size_t k=0;k<frames.size();++k) frames[k].at[hips]=vec3(rest[hips][3])+At(v,k);
    }
    const auto lift=fix->scale.find("legs.foot");
    if (lift!=fix->scale.end()) {
      moved=true;
      for (size_t k=0;k<frames.size();++k) for (int s=0;s<2;++s) {
        const float share=1+(lift->second-1)*weight[k];
        const float floor=rest[leg[s].foot][3].y;
        if (feet[k].at[s].y>floor) feet[k].at[s].y=floor+(feet[k].at[s].y-floor)*share;
        const auto flatter=[&](quat& q,int b){q=glm::normalize(Part(q*glm::inverse(restTurn[b]),share)*restTurn[b]);};
        flatter(feet[k].foot[s],leg[s].foot);
        flatter(feet[k].ball[s],leg[s].ball);
      }
    }
    if (fix->add.contains("legs.knee")) {
      // Both knees bend further and the feet stay: the hips come down by what the legs lose in length.
      moved=true;
      float least=180;
      for (const auto& f:frames) for (int s=0;s<2;++s) least=std::min(least,Knee(f,s));
      const float length=Length(0),more=fix->add.at("legs.knee");
      const float down=length*(std::cos(glm::radians(least/2))-std::cos(glm::radians(std::max(0.f,least+more)/2)));
      for (size_t k=0;k<frames.size();++k) frames[k].at[hips].y-=down*weight[k];
    }
    for (auto& f:frames) Places(f);
    if (moved) {
      // The turned hips took the feet along: they go back to the ground they stood on.
      Reach(feet);
    }
  }
  // Sideways is about the axis to the front, where to the left is the other way round.
  void Opposite(std::vector<float>& v,const char* part,const char* way) const
  {
    for (auto& x:v) x=-x;
    Change(v,part,"",way);
    for (auto& x:v) x=-x;
  }
  std::array<std::vector<float>,3> Values(const std::function<vec3(const Frame&)>& of) const
  {
    std::array<std::vector<float>,3> out;
    for (const auto& f:frames) {const auto v=of(f);for (int c=0;c<3;++c) out[c].push_back(v[c]);}
    return out;
  }
  static vec3 At(const std::array<std::vector<float>,3>& v,size_t k) { return {v[0][k],v[1][k],v[2][k]}; }

  // Two parts of a limb as forward, out, twist and bend. `knee` bends to the other side than an elbow.
  struct Limb { float forward,out,twist,bend; };
  static Limb LimbOf(vec3 upper,vec3 lower,float side,bool knee)
  {
    upper=glm::normalize(upper);
    lower=glm::normalize(lower);
    const auto tilt=Log(glm::rotation(vec3(0,-1,0),upper));
    const auto f=glm::inverse(Exp(tilt))*lower;
    const float bend=glm::degrees(std::acos(std::clamp(-f.y,-1.f,1.f)));
    const float twist=bend>.5f?glm::degrees(knee?std::atan2(-f.x,-f.z):std::atan2(f.x,f.z)):0;
    return {-tilt.x,tilt.z*side,knee?twist*side:-twist*side,bend};  // a knee turns out, an elbow in
  }
  static quat UpperTurn(const Limb& l,float side,bool knee) { return Exp({-l.forward,0,l.out*side})*Exp({0,l.twist*(knee?side:-side),0}); }
  static quat LowerTurn(const Limb& l,float side,bool knee) { return UpperTurn(l,side,knee)*Exp({knee?l.bend:-l.bend,0,0}); }

  void Arm(int s)
  {
    if (std::any_of(arm[s].begin(),arm[s].end(),[](int b){return b<0;}) || spine[2]<0) return;
    if (!SaysSide(s,"arm",{"forward","out","twist","elbow","hand","hand_side","hand_roll","shrug"})) return;
    const float side=s?-1.f:1.f;
    const std::string one=s?"r_arm":"l_arm",both="arms";
    std::vector<float> v[4];
    const auto limb=[&](const Frame& f) {
      const auto back=glm::inverse(Delta(f,spine[2]));
      return LimbOf(back*(f.at[arm[s][2]]-f.at[arm[s][1]]),back*(f.at[arm[s][3]]-f.at[arm[s][2]]),side,false);
    };
    // A straight arm at the start takes what the end of the loop says, or else the first bent moment.
    float last=0;
    const auto bent=[&](const Frame& f){return limb(f).bend>=8;};
    if (loop) {
      const auto k=std::find_if(frames.rbegin(),frames.rend(),bent);
      if (k!=frames.rend()) last=limb(*k).twist;
    } else {
      const auto k=std::find_if(frames.begin(),frames.end(),bent);
      if (k!=frames.end()) last=limb(*k).twist;
    }
    for (const auto& f:frames) {
      auto l=limb(f);
      // A straight arm does not say where its elbow points: it keeps what it had.
      if (l.bend<8) l.twist=last;
      l.twist=last+std::remainder(l.twist-last,360.f);
      last=l.twist;
      v[0].push_back(l.forward);v[1].push_back(l.out);v[2].push_back(l.twist);v[3].push_back(l.bend);
    }
    const std::vector<float> old[4]={v[0],v[1],v[2],v[3]};
    const char* ways[4]={"forward","out","twist","elbow"};
    for (int w=0;w<4;++w) Change(v[w],one,both,ways[w]);
    std::vector<float> hand[4];
    const char* small[4]={"hand","hand_side","hand_roll","shrug"};
    for (int w=0;w<4;++w) {hand[w].assign(frames.size(),0);Change(hand[w],one,both,small[w]);}
    for (size_t k=0;k<frames.size();++k) {
      auto& f=frames[k];
      const auto chest=Delta(f,spine[2]);
      const Limb a{old[0][k],old[1][k],old[2][k],old[3][k]},b{v[0][k],v[1][k],v[2][k],std::max(0.f,v[3][k])};
      const auto U0=UpperTurn(a,side,false),U1=UpperTurn(b,side,false),L0=LowerTurn(a,side,false),L1=LowerTurn(b,side,false);
      if (hand[3][k]!=0) Turn(f,arm[s][0],chest*Exp({0,0,side*hand[3][k]})*glm::inverse(chest));
      if (hand[3][k]!=0) Turn(f,arm[s][1],chest*Exp({0,0,-side*hand[3][k]})*glm::inverse(chest));
      const auto upper=chest*U1*glm::inverse(U0)*glm::inverse(chest),lower=chest*L1*glm::inverse(L0)*glm::inverse(chest);
      Turn(f,arm[s][1],upper);
      Turn(f,arm[s][2],lower*glm::inverse(upper));
      const auto H=Exp({-hand[0][k],0,side*hand[1][k]})*Exp({0,side*hand[2][k],0});
      const auto frame=chest*L1;
      Turn(f,arm[s][3],frame*H*glm::inverse(frame));
      Places(f);
    }
  }

  void Leg(int s)
  {
    const float side=s?-1.f:1.f;
    const std::string one=s?"r_leg":"l_leg";
    const char* ways[4]={"forward","out","toe_out","knee"};
    // Both knees and the lift of both feet were done with the hips.
    const bool foot=Says(one,"foot") || fix->add.contains("legs.foot") || fix->set.contains("legs.foot");
    const bool limb=SaysSide(s,"leg",{"forward","out","toe_out"}) || Says(one,"knee") || fix->set.contains("legs.knee") || fix->scale.contains("legs.knee");
    if (!limb && !foot) return;
    std::vector<float> v[4],pitch(frames.size(),0);
    for (const auto& f:frames) {
      const auto back=glm::inverse(Delta(f,hips));
      const auto l=LimbOf(back*(f.at[leg[s].calf]-f.at[leg[s].thigh]),back*(f.at[leg[s].foot]-f.at[leg[s].calf]),side,true);
      v[0].push_back(l.forward);v[1].push_back(l.out);v[2].push_back(l.bend<8?0:l.twist);v[3].push_back(l.bend);
    }
    const std::vector<float> old[4]={v[0],v[1],v[2],v[3]};
    const MoveFix* all=fix;
    MoveFix own=*fix;
    own.add.erase("legs.knee");
    own.scale.erase("legs.foot");
    fix=&own;
    for (int w=0;w<4;++w) Change(v[w],one,"legs",ways[w]);
    Change(pitch,one,"legs","foot");
    fix=all;
    for (size_t k=0;k<frames.size();++k) {
      auto& f=frames[k];
      const auto low=Delta(f,hips);
      const Limb a{old[0][k],old[1][k],old[2][k],old[3][k]},b{v[0][k],v[1][k],v[2][k],std::max(0.f,v[3][k])};
      const auto upper=low*UpperTurn(b,side,true)*glm::inverse(UpperTurn(a,side,true))*glm::inverse(low);
      const auto lower=low*LowerTurn(b,side,true)*glm::inverse(LowerTurn(a,side,true))*glm::inverse(low);
      Turn(f,leg[s].thigh,upper);
      Turn(f,leg[s].calf,lower*glm::inverse(upper));
      if (pitch[k]!=0) {
        const auto toes=Delta(f,leg[s].foot);
        Turn(f,leg[s].foot,toes*Exp({pitch[k],0,0})*glm::inverse(toes));
      }
      Places(f);
    }
  }

  void Bones()
  {
    if (fix->bones.empty() || (!fix->addTurn && !fix->setTurn && !fix->scaleTurn)) return;
    for (const auto& name:fix->bones) {
      const int bone=Find(name);
      if (bone<0) throw std::runtime_error("there is no bone called \""+name+"\"");
      const int up=std::max(0,rig.nodes[bone].parent);
      const auto own=[&](const Frame& f){return glm::normalize(glm::inverse(Delta(f,up))*Delta(f,bone));};
      // The middle of what the bone does by itself.
      quat mean=own(frames.front());
      for (int pass=0;pass<3;++pass) {
        vec3 sum(0);
        for (const auto& f:frames) sum+=Log(own(f)*glm::inverse(mean));
        mean=Exp(sum/float(frames.size()))*mean;
      }
      for (size_t k=0;k<frames.size();++k) {
        auto& f=frames[k];
        const auto now=own(f);
        auto to=now;
        if (fix->scaleTurn) to=Part(to*glm::inverse(mean),*fix->scaleTurn)*mean;
        if (fix->setTurn) to=Exp(*fix->setTurn);
        if (fix->addTurn) to=Exp(*fix->addTurn)*to;
        const auto base=Delta(f,up);
        Turn(f,bone,base*Part(to*glm::inverse(now),weight[k])*glm::inverse(base));
        Places(f);
      }
    }
  }

  float Length(int s) const
  {
    const auto& f=frames.front();
    return glm::distance(f.at[leg[s].thigh],f.at[leg[s].calf])+glm::distance(f.at[leg[s].calf],f.at[leg[s].foot]);
  }
  float Knee(const Frame& f,int s) const { return Angle(f.at[leg[s].calf]-f.at[leg[s].thigh],f.at[leg[s].foot]-f.at[leg[s].calf]); }
  std::vector<Goal> Feet() const
  {
    std::vector<Goal> out;
    for (const auto& f:frames) out.push_back({{f.at[leg[0].foot],f.at[leg[1].foot]},{f.turn[leg[0].foot],f.turn[leg[1].foot]},
                                           {f.turn[leg[0].ball],f.turn[leg[1].ball]}});
    return out;
  }
  // Legs to the feet. Hips that are too high for a foot come down, softly over the neighbouring moments.
  void Reach(const std::vector<Goal>& goals)
  {
    const int n=int(frames.size());
    std::vector<std::array<quat,4>> turns(n);
    std::vector<float> need(n,0);
    for (int k=0;k<n;++k) {
      auto& f=frames[k];
      for (int s=0;s<2;++s) {
        const float full=.9975f*Length(s);
        const auto d=f.at[leg[s].thigh]-goals[k].at[s];
        const float across=glm::length(glm::vec2(d.x,d.z));
        if (glm::length(d)>full && d.y>0) need[k]=std::max(need[k],d.y-std::sqrt(std::max(0.f,full*full-across*across)));
      }
    }
    if (*std::max_element(need.begin(),need.end())>.0005f) {
      const int r=std::max(1,int(std::lround(.08*count)));
      const int round=std::max(1,n-1);
      const auto at=[&](const std::vector<float>& v,int k){return v[size_t(loop?((k%round)+round)%round:std::clamp(k,0,n-1))];};
      std::vector<float> wide(n);
      for (int k=0;k<n;++k) for (int o=-r;o<=r;++o) wide[k]=std::max(wide[k],at(need,k+o));
      for (int k=0;k<n;++k) {
        float sum=0;
        for (int o=-r;o<=r;++o) sum+=at(wide,k+o);
        frames[k].at[hips].y-=sum/float(2*r+1);
      }
    }
    for (int k=0;k<n;++k) {
      auto& f=frames[k];
      Places(f);
      for (int s=0;s<2;++s) {
        const auto& l=leg[s];
        const auto foot=goals[k].foot[s],ball=goals[k].ball[s];
        const auto hip=f.at[l.thigh],knee=f.at[l.calf],ankle=f.at[l.foot];
        const float a=glm::distance(hip,knee),b=glm::distance(knee,ankle);
        auto line=goals[k].at[s]-hip;
        const float far=glm::length(line);
        if (far<1e-4f || a<1e-4f || b<1e-4f) continue;
        line/=far;
        const float d=std::clamp(far,std::abs(a-b)+1e-3f,(a+b)*.9998f);
        const auto old=glm::normalize(ankle-hip);
        auto bend=(knee-hip)-old*glm::dot(knee-hip,old);
        if (glm::length(bend)<1e-3f) bend=f.turn[hips]*glm::inverse(restTurn[hips])*vec3(0,0,1);
        bend=glm::rotation(old,line)*glm::normalize(bend);
        bend=glm::normalize(bend-line*glm::dot(bend,line));
        const float x=(a*a-b*b+d*d)/(2*d),h=std::sqrt(std::max(0.f,a*a-x*x));
        const auto k2=line*x+bend*h;
        const auto q1=glm::rotation(glm::normalize(knee-hip),glm::normalize(k2));
        const auto shin=q1*(ankle-knee);
        const auto q2=glm::rotation(glm::normalize(shin),glm::normalize(line*d-k2));
        Turn(f,l.thigh,q1);
        Turn(f,l.calf,q2);
        // The sole keeps its angle to the ground.
        Turn(f,l.foot,foot*glm::inverse(f.turn[l.foot]));
        if (l.ball!=l.foot) Turn(f,l.ball,ball*glm::inverse(f.turn[l.ball]));
        Places(f);
      }
    }
  }

  const Skeleton& rig;
  const Skeleton::Clip& clip;
  const bool loop;
  std::vector<glm::mat4> rest;
  std::vector<quat> restTurn;
  Skeleton::Leg leg[2];
  int hips=-1,top=-1,neck=-1,head=-1;
  std::array<int,3> spine{-1,-1,-1};
  std::array<int,4> arm[2];
  float seconds=0;
  int count=1;
  vec3 way{};
  std::vector<Frame> frames;
  std::vector<float> weight;
  const MoveFix* fix=nullptr;
};

[[noreturn]] void Wrong(const std::string& text) { throw std::runtime_error(text); }

float Number(const json& j,const std::string& what,float least,float most)
{
  if (!j.is_number()) Wrong(what+" must be a number");
  const float v=j.get<float>();
  if (!(v>=least && v<=most)) Wrong(what+" must be "+json(least).dump()+" to "+json(most).dump());
  return v;
}
void Known(const json& j,std::initializer_list<const char*> keys,const std::string& where)
{
  for (const auto& [key,_]:j.items()) if (std::none_of(keys.begin(),keys.end(),[&](auto* k){return key==k;}))
    Wrong(where+" has an unknown entry \""+key+"\"");
}

MoveFix FixOf(const json& j,size_t number)
{
  MoveFix e;
  if (!j.is_object()) Wrong("a correction must stand in { }");
  e.name=j.value("name","correction "+std::to_string(number+1));
  const auto where="\""+e.name+"\"";
  Known(j,{"name","by","at","on","from","to","fade","bones","add","scale","set"},where);
  e.by=j.value("by","");
  e.at=j.value("at","");
  e.on=j.value("on",true);
  if (j.contains("from")) e.from=Number(j["from"],where+" from",0,1);
  if (j.contains("to")) e.to=Number(j["to"],where+" to",0,1);
  if (j.contains("fade")) e.fade=Number(j["fade"],where+" fade",0,1);
  if (j.contains("bones")) e.bones=j["bones"].get<std::vector<std::string>>();
  const auto values=[&](const char* op,std::map<std::string,float>& out,std::optional<vec3>* turn) {
    if (!j.contains(op)) return;
    const auto& v=j[op];
    if (v.is_array() && turn) {
      if (v.size()!=3 || e.bones.empty()) Wrong(where+" "+op+": [x, y, z] needs \"bones\"");
      *turn=vec3(Number(v[0],where,-360,360),Number(v[1],where,-360,360),Number(v[2],where,-360,360));
      return;
    }
    if (v.is_number() && !turn) {
      if (e.bones.empty()) Wrong(where+" scale: a number alone needs \"bones\"");
      e.scaleTurn=Number(v,where+" scale",-4,4);
      return;
    }
    if (!v.is_object()) Wrong(where+" "+op+" must look like { \"head.bend\": 20 }");
    for (const auto& [key,x]:v.items()) {
      const auto* way=WayOf(key);
      if (!way) Wrong(where+": there is no \""+key+"\"");
      const bool scale=std::string(op)=="scale";
      out[key]=Number(x,where+" "+key,scale?-4.f:way->metres?-2.f:-360.f,scale?4.f:way->metres?2.f:360.f);
    }
  };
  values("add",e.add,&e.addTurn);
  values("set",e.set,&e.setTurn);
  values("scale",e.scale,nullptr);
  return e;
}

json Plain(float v) { return std::round(double(v)*10000)/10000; } // no 0.800000011920929 in a file people read

} // namespace

const std::vector<MoveWay>& MoveWays()
{
  static const std::vector<MoveWay> all={
    {"hips","lean","Hips lean forward",-60,60,false},{"hips","side","Hips tilt left",-40,40,false},{"hips","turn","Hips turn left",-90,90,false},
    {"hips","up","Hips up",-.6f,.4f,true},{"hips","over","Hips to the left",-.4f,.4f,true},{"hips","ahead","Hips ahead",-.4f,.4f,true},
    {"spine","bend","Back bends forward",-60,80,false},{"spine","side","Back bends left",-50,50,false},{"spine","twist","Back turns left",-70,70,false},
    {"head","bend","Head down",-50,60,false},{"head","side","Head tilts left",-45,45,false},{"head","turn","Head turns left",-80,80,false},
    {"arms","forward","Arm forward",-60,180,false},{"arms","out","Arm out to the side",-20,170,false},{"arms","twist","Upper arm turns in",-90,90,false},
    {"arms","elbow","Elbow bends",-20,145,false},{"arms","hand","Hand up",-70,70,false},{"arms","hand_side","Hand to the side",-40,40,false},
    {"arms","hand_roll","Hand rolls",-90,90,false},{"arms","shrug","Shoulder up",-15,30,false},
    {"legs","forward","Leg forward",-40,120,false},{"legs","out","Leg out",-20,80,false},{"legs","toe_out","Toes out",-45,60,false},
    {"legs","knee","Knee bends",-20,140,false},{"legs","foot","Toes down",-40,60,false}};
  return all;
}

bool ReadMoveText(const std::string& text,MoveText& out,std::string& error)
{
  error.clear();
  try {
    const auto j=json::parse(text);
    if (!j.is_object()) Wrong("a move must stand in { }");
    Known(j,{"base","group","speed","seconds","loop","mirror","marks","corrections"},"the move");
    MoveText m;
    m.base=j.value("base","");
    if (m.base.empty()) Wrong("\"base\" must name the move it starts from");
    m.group=j.value("group","");
    if (j.contains("speed")) m.speed=Number(j["speed"],"speed",0,15);
    if (j.contains("seconds")) m.seconds=Number(j["seconds"],"seconds",.05f,60);
    if (j.contains("loop")) m.loop=j["loop"].get<bool>();
    m.mirror=j.value("mirror",false);
    if (j.contains("marks")) for (const auto& x:j["marks"]) m.marks.push_back({x.value("name",""),Number(x.value("at",json(0)),"a mark",0,1)});
    if (j.contains("corrections")) for (const auto& x:j["corrections"]) m.corrections.push_back(FixOf(x,m.corrections.size()));
    out=std::move(m);
    return true;
  } catch (const std::exception& e) {
    error=e.what();
    return false;
  }
}

std::string WriteMoveText(const MoveText& move)
{
  nlohmann::ordered_json j;
  j["base"]=move.base;
  if (!move.group.empty()) j["group"]=move.group;
  if (move.speed) j["speed"]=Plain(*move.speed);
  if (move.seconds) j["seconds"]=Plain(*move.seconds);
  if (move.loop) j["loop"]=*move.loop;
  if (move.mirror) j["mirror"]=true;
  for (const auto& m:move.marks) j["marks"].push_back({{"name",m.name},{"at",Plain(m.at)}});
  j["corrections"]=nlohmann::ordered_json::array();
  for (const auto& e:move.corrections) {
    nlohmann::ordered_json c;
    c["name"]=e.name;
    if (!e.by.empty()) c["by"]=e.by;
    if (!e.at.empty()) c["at"]=e.at;
    if (!e.on) c["on"]=false;
    if (e.from>0) c["from"]=Plain(e.from);
    if (e.to<1) c["to"]=Plain(e.to);
    if (!e.Always()) c["fade"]=Plain(e.fade);
    if (!e.bones.empty()) c["bones"]=e.bones;
    const auto put=[&](const char* op,const std::map<std::string,float>& v){for (const auto& [key,x]:v) c[op][key]=Plain(x);};
    put("add",e.add);
    put("scale",e.scale);
    put("set",e.set);
    if (e.addTurn) c["add"]={Plain(e.addTurn->x),Plain(e.addTurn->y),Plain(e.addTurn->z)};
    if (e.setTurn) c["set"]={Plain(e.setTurn->x),Plain(e.setTurn->y),Plain(e.setTurn->z)};
    if (e.scaleTurn) c["scale"]=Plain(*e.scaleTurn);
    j["corrections"].push_back(c);
  }
  return j.dump(2)+"\n";
}

bool LoadMoveText(const std::string& name,MoveText& out,std::string& error)
{
  const auto text=ReadTextFile((MoveFolder()/(name+kMove)).string());
  if (!text) {error="There is no "+name+kMove+".";return false;}
  return ReadMoveText(*text,out,error);
}

std::string SaveMoveText(const std::string& name,const MoveText& move)
{
  const auto text=WriteMoveText(move);
  MoveText back;
  std::string error;
  if (!ReadMoveText(text,back,error)) return error;
  if (!WriteFileAtomic((MoveFolder()/(name+kMove)).string(),text)) return "Cannot write "+name+kMove+".";
  ReloadMoves();
  return {};
}

Skeleton StyleMove(const Skeleton& base,const MoveText& text,bool loop)
{
  Styler s(base,loop);
  if (text.mirror) s.Mirror();
  s.Tempo(text.speed,text.seconds);
  for (const auto& e:text.corrections) s.Lay(e);
  return s.Out(base.clips.at(0).name);
}

} // namespace cave
