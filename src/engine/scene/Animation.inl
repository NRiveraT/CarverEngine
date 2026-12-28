// Animation channels are expressed in joint-local glTF coordinates.
static glm::quat AsQuat(glm::vec4 q) { return glm::normalize(glm::quat(q.w,q.x,q.y,q.z)); }
static glm::vec4 MixChannel(glm::vec4 a,glm::vec4 b,float t,bool rotation)
{
  if (!rotation) return glm::mix(a,b,t);
  const auto q=glm::slerp(AsQuat(a),AsQuat(b),t);
  return {q.x,q.y,q.z,q.w};
}

bool Skeleton::Track::Valid(size_t nodeCount) const
{
  if (node>=nodeCount || path>Scale || mode>Cubic || times.empty() ||
      values.size()!=times.size()*(mode==Cubic ? 3 : 1)) return false;
  for (size_t i=0;i<times.size();++i) {
    if (!(times[i]>=0 && times[i]<=86400) || (i && times[i]<=times[i-1])) return false;
    if (path==Rotation && glm::length(values[mode==Cubic?3*i+1:i])<1e-7f) return false;
  }
  for (auto v:values) if (!glm::all(glm::lessThan(glm::abs(v),glm::vec4(1e8f)))) return false;
  return true;
}

glm::vec4 Skeleton::Track::Sample(float time) const
{
  const size_t right=std::upper_bound(times.begin(),times.end(),time)-times.begin();
  const size_t left=right ? right-1 : 0;
  const auto a=values[mode==Cubic ? 3*left+1 : left];
  if (!right || right==times.size() || mode==Step) return a;
  const float dt=times[right]-times[left],t=(time-times[left])/dt;
  if (mode==Linear) return MixChannel(a,values[right],t,path==Rotation);
  const float u=1-t;
  auto v=(1+2*t)*u*u*a+t*u*u*dt*values[3*left+2]+
         (1+2*u)*t*t*values[3*right+1]-t*t*u*dt*values[3*right];
  if (path!=Rotation) return v;
  return glm::length(v)>1e-7f ? glm::normalize(v) : a;
}

const Skeleton::Clip* Skeleton::OwnClip(const std::string& name) const
{
  for (const auto& clip:clips) if (clip.name==name) return &clip;
  return nullptr;
}

const Skeleton::Clip* Skeleton::FindClip(const std::string& name) const
{
  if (name.empty()) return nullptr;
  if (const auto* own=clips.empty()?nullptr:OwnClip(name[0]=='='?name.substr(1):name)) return own;
  return MoveFor(*this,name);
}

bool Skeleton::MotionFile(const std::string& id,bool save) const
{
  if (id.empty() || id.size()>32 || id.find_first_not_of("0123456789")!=std::string::npos) return false;
  auto path=ProjectRoot()/"assets"/"animation"/(id+".motion.json");
  try {
    if (save) {
      json j=json::object();
      for (auto& clip:clips) if (clip.motion.overrideBoard) j[clip.name]=clip.motion;
      auto data=j.dump(2);
      std::filesystem::create_directories(path.parent_path());
      return data.size()<=131072 && WriteFileAtomic(path.string(),data);
    }
    std::error_code ec;
    if (std::filesystem::file_size(path,ec)>131072 || ec) return false;
    auto j=json::parse(std::ifstream(path));
    for (auto& clip:clips) if (j.contains(clip.name)) clip.motion=j.at(clip.name).get<MotionSettings>();
    return true;
  } catch (const std::exception&) {return false;}
}

int Skeleton::MotionNode(const Clip& clip,const std::string& fallback) const
{
  auto& name=clip.motion.overrideBoard?clip.motion.bone:fallback;
  if (!name.empty()) for (int i=0;i<int(nodes.size());++i) if (nodes[i].name==name) return i;
  if (clip.automatic!=-2) return clip.automatic;
  // Prefer a travelling ancestor of the deforming skeleton. Exclude animated extremities.
  int best=-1;
  float score=-1;
  for (auto& t:clip.tracks) if (t.path==Track::Translation && t.node<nodes.size()) {
    int covered=0;
    for (auto& j:joints) for (int n=int(j.node);n>=0;n=nodes[n].parent)
      if (n==int(t.node)) {++covered;break;}
    if (!covered || covered*2<int(joints.size())) continue;
    float travel=glm::length(t.Sample(clip.duration)-t.Sample(0));
    float rank=travel+.00001f*covered;
    if (rank>score) {score=rank;best=int(t.node);}
  }
  return clip.automatic=best;
}

// A pose without a mix names one or two clips and perhaps a layer. They all play at the same second.
static std::vector<PoseLayer> LayersOf(const JointPose& pose,float seconds)
{
  std::vector<PoseLayer> out(1);
  const float blend=pose.blendClip.empty()?0.f:glm::clamp(pose.blend,0.f,1.f);
  out[0].plays.push_back({pose.clip,seconds,0,1-blend,pose.loop});
  if (blend>0) out[0].plays.push_back({pose.blendClip,seconds,0,blend,pose.loop});
  if (!pose.layerClip.empty() && !pose.layerBone.empty() && pose.layerWeight>0)
    out.push_back({{{pose.layerClip,seconds,0,1,pose.loop}},pose.layerBone,glm::clamp(pose.layerWeight,0.f,1.f)});
  return out;
}

void Skeleton::Sample(const JointPose& pose,float seconds,std::vector<Bone>& out) const
{
  std::vector<PoseLayer> made;
  if (pose.mix.empty()) made=LayersOf(pose,seconds);
  const auto& layers=pose.mix.empty()?made:pose.mix;
  std::vector<Bone> rest;
  rest.reserve(nodes.size());
  for (const auto& n:nodes)
    rest.push_back({{glm::vec4(n.translation,0),n.rotation,glm::vec4(n.scale,0)}});
  out=rest;
  auto sample=[&](const Clip* clip,bool loop,float clock,std::vector<Bone>& dst) {
    float t=glm::clamp(clock,0.f,clip->duration);
    if (loop && clip->duration>0) t=std::fmod(std::max(clock,0.f),clip->duration);
    const auto& settings=clip->motion;
    bool lock=settings.overrideBoard ? settings.force || settings.enable : !pose.lockedRoot.empty();
    int root=lock ? MotionNode(*clip,pose.lockedRoot) : -1;
    for (const auto& track:clip->tracks) {
      auto value=track.Sample(t);
      if (int(track.node)==root && track.path!=Track::Scale &&
          (track.path==Track::Translation || !settings.overrideBoard || settings.rotation)) {
        auto locked=track.Sample(0);
        if (settings.overrideBoard && settings.origin==1) locked=track.path==Track::Translation?
          glm::vec4(nodes[root].translation,0):nodes[root].rotation;
        if (settings.overrideBoard && settings.origin==2) locked=glm::vec4(0,0,0,track.path==Track::Rotation?1:0);
        if (settings.overrideBoard && settings.vertical && track.path==Track::Translation) {
          glm::mat3 basis(1);
          for (int n=nodes[root].parent;n>=0;n=nodes[n].parent) basis=glm::mat3(nodes[n].local)*basis;
          if (std::abs(glm::determinant(basis))>1e-9f) {
            float height=(basis*glm::vec3(value-locked)).y;
            locked+=glm::vec4(glm::inverse(basis)*glm::vec3(0,height,0),0);
          }
        }
        value=locked;
      }
      dst[track.node].v[track.path]=value;
      dst[track.node].changed=true;
    }
  };
  std::vector<Bone> sum,one,start;
  for (size_t l=0;l<layers.size();++l) {
    const auto& layer=layers[l];
    if (l && layer.weight<=0) continue;
    sum=rest;
    float weight=0;
    for (const auto& play:layer.plays) {
      const auto* clip=FindClip(play.clip);
      // Without a name it is the resting body, which counts in the mix as well.
      if (play.weight<=0 || (!clip && (!play.clip.empty() || layer.add))) continue;
      auto& into=weight>0?one:sum;
      if (weight>0) one=rest;
      if (clip) sample(clip,play.loop,play.time,into);
      if (layer.add) {
        // Only what the move does since its first moment.
        start=rest;
        sample(clip,false,0,start);
        for (size_t i=0;i<nodes.size();++i) if (into[i].changed) {
          auto* v=into[i].v;
          const auto q=glm::inverse(AsQuat(start[i].v[1]))*AsQuat(v[1]);
          v[0]-=start[i].v[0];
          v[1]={q.x,q.y,q.z,q.w};
          v[2]=glm::vec4(1);
        } else into[i]={{glm::vec4(0),glm::vec4(0,0,0,1),glm::vec4(1)}};
      }
      weight+=play.weight;
      if (&into==&sum) continue;
      const float t=play.weight/weight;
      for (size_t i=0;i<nodes.size();++i) if (sum[i].changed || one[i].changed) {
        sum[i].changed=true;
        for (int k=0;k<3;++k) sum[i].v[k]=MixChannel(sum[i].v[k],one[i].v[k],t,k==Track::Rotation);
      }
    }
    if (weight<=0) continue;
    if (!l) {out=sum;continue;}
    const auto& mask=MaskOf(*this,layer.mask);
    for (size_t i=0;i<nodes.size();++i) {
      const float w=glm::clamp(layer.weight,0.f,1.f)*mask[i];
      if (!sum[i].changed || w<=0) continue;
      auto* v=out[i].v;
      const auto* n=sum[i].v;
      out[i].changed=true;
      if (layer.add) {
        const auto q=glm::normalize(AsQuat(v[1])*glm::slerp(glm::quat(1,0,0,0),AsQuat(n[1]),w));
        v[0]+=n[0]*w;
        v[1]={q.x,q.y,q.z,q.w};
      } else for (int k=0;k<3;++k) v[k]=MixChannel(v[k],n[k],w,k==Track::Rotation);
    }
  }
}

bool Skeleton::Pose(const JointPose& pose,std::vector<glm::mat4>& out,float seconds,glm::mat4* socket,std::string_view socketName,
                    BodyMotion* body) const
{
  if (!std::isfinite(seconds) || !std::isfinite(pose.blend)) return false;
  std::vector<Bone> bones;
  Sample(pose,seconds,bones);
  if (body) {
    // A new move goes on from what was shown, with the speed every bone had.
    std::vector<Bone> earlier;
    if (body->Changed(pose)) {
      auto before=pose;
      for (auto& layer:before.mix) for (auto& play:layer.plays) play.time-=play.step;
      Sample(before,seconds-body->Frame().dt,earlier);
    }
    body->Blend(pose,bones,earlier);
  }
  std::vector<glm::mat4> local;
  local.reserve(nodes.size());
  bool found=false;
  for (size_t i=0;i<nodes.size();++i) {
    auto m=nodes[i].local;
    if (bones[i].changed) {
      const auto* v=bones[i].v;
      m=glm::mat4_cast(AsQuat(v[1]));
      for (int k=0;k<3;++k) m[k]*=v[2][k];
      m[3]=glm::vec4(glm::vec3(v[0]),1);
    }
    if (!pose.joint.empty() && pose.joint==nodes[i].name) {
      found=true;
      m*=glm::mat4(RotationMatrix(pose.rotationDeg));
    }
    if (!pose.aimBone.empty() && nodes[i].name==pose.aimBone)
      m*=glm::mat4(RotationMatrix({pose.aim,0,0}));
    local.push_back(m);
  }
  if (std::abs(pose.warp)>.05f || pose.sink>1e-4f) Warp(pose.warp,pose.sink,local);
  std::vector<glm::mat4> world(nodes.size());
  auto update=[&] {
    for (size_t i=0;i<nodes.size();++i)
      world[i]=nodes[i].parent<0?local[i]:world[nodes[i].parent]*local[i];
  };
  if (body) {
    update();
    body->Live(*this,local,world);
    body->Plant(*this,FeetDown(pose,seconds),local,world);
  }
  if (socket || (pose.ikWeight>0 && !pose.ikTip.empty())) {
    update();
    // Two-link CCD in parent coordinates. Preserve translations and bone lengths.
    if (pose.ikWeight>0 && !pose.ikTip.empty() && scale>0) {
      for (size_t tip=0;tip<nodes.size();++tip) if (nodes[tip].name==pose.ikTip) {
        const glm::vec3 goal=glm::mix(glm::vec3(world[tip][3]),pose.ikTarget/scale,glm::clamp(pose.ikWeight,0.f,1.f));
        for (int pass=0;pass<5;++pass) {
          int j=nodes[tip].parent;
          for (int k=0;k<2 && j>=0;++k,j=nodes[j].parent) {
            int parent=nodes[j].parent;
            glm::mat3 frame=parent<0?glm::mat3(1):glm::mat3(world[parent]);
            if (std::abs(glm::determinant(frame))<1e-9f) continue;
            auto inv=glm::inverse(frame);
            glm::vec3 pivot(world[j][3]);
            auto from=inv*(glm::vec3(world[tip][3])-pivot),to=inv*(goal-pivot);
            if (glm::length(from)<1e-6f || glm::length(to)<1e-6f) continue;
            auto axis=glm::cross(glm::normalize(from),glm::normalize(to));
            float len=glm::length(axis);
            if (len<1e-6f) continue;
            auto rot=glm::mat4_cast(glm::angleAxis(std::atan2(len,glm::dot(glm::normalize(from),glm::normalize(to))),axis/len));
            for (int col=0;col<3;++col) local[j][col]=rot*local[j][col];
            update();
          }
        }
        break;
      }
    }
    if (socket) for (size_t i=0;i<nodes.size();++i) if (nodes[i].name==socketName) {
      auto transform=world[i];
      for (int k=0;k<3;++k) {
        if (glm::length(glm::vec3(transform[k]))<1e-8f) return false;
        transform[k]=glm::vec4(glm::normalize(glm::vec3(transform[k])),0);
      }
      transform[3]=glm::vec4(scale*glm::vec3(transform[3]),1);
      *socket=transform;
      break;
    }
  }
  return (found || !pose.mix.empty() || FindClip(pose.clip) || FindClip(pose.blendClip)) && Palette(local,out);
}

int Skeleton::SideOf(std::string n)
{
  for (auto& c:n) c=char(std::tolower(static_cast<unsigned char>(c)));
  auto ends=[&](const char* s){return n.ends_with(s);};
  if (n.find("left")!=std::string::npos || ends("_l") || ends(".l") || ends("-l") || n.find(" l ")!=std::string::npos) return 0;
  if (n.find("right")!=std::string::npos || ends("_r") || ends(".r") || ends("-r") || n.find(" r ")!=std::string::npos) return 1;
  return -1;
}

int Skeleton::HeadJoint() const
{
  for (size_t j=0;j<joints.size();++j) {
    auto n=nodes[joints[j].node].name;
    for (auto& c:n) c=char(std::tolower(static_cast<unsigned char>(c)));
    if (n=="head" || n.ends_with(":head") || n.ends_with("_head") || n.ends_with(" head")) return int(j);
  }
  return -1;
}

void Skeleton::Warp(float degrees,float sink,std::vector<glm::mat4>& local) const
{
  Leg legs[2];
  if (!Legs(legs)) return;
  const int hips=nodes[legs[0].thigh].parent;
  if (hips<0 || hips!=nodes[legs[1].thigh].parent) return;
  std::vector<glm::mat4> world(nodes.size());
  const auto update=[&]{
    for (size_t i=0;i<nodes.size();++i) world[i]=nodes[i].parent<0?local[i]:world[nodes[i].parent]*local[i];
  };
  update();
  glm::vec3 ankles[2];
  glm::mat4 feet[2];
  for (int s=0;s<2;++s) {feet[s]=world[legs[s].foot];ankles[s]=glm::vec3(feet[s][3]);}
  // The world axis upwards is +Y in the space of the model. Turning is about the middle of the hips.
  const auto turn=[&](int node,float angle,float down) {
    auto m=world[node];
    const auto r=glm::mat3(glm::rotate(glm::mat4(1),angle,glm::vec3(0,1,0)));
    const auto at=glm::vec3(m[3]);
    m=glm::mat4(r*glm::mat3(m));
    m[3]=glm::vec4(at-glm::vec3(0,down,0),1);
    const int parent=nodes[node].parent;
    local[node]=parent<0?m:glm::inverse(world[parent])*m;
    update();
  };
  if (std::abs(degrees)>.05f) {
    // The model looks along +Z, so its right is -X.
    const float a=-glm::radians(degrees);
    turn(hips,a,0);
    // The way up the back: at every joint the child that carries the most.
    std::vector<int> weight(nodes.size(),1);
    for (int i=int(nodes.size())-1;i>0;--i) if (nodes[i].parent>=0) weight[nodes[i].parent]+=weight[i];
    std::vector<int> back;
    for (int at=hips;back.size()<4;) {
      int best=-1,children=0;
      for (int i=at+1;i<int(nodes.size());++i) if (nodes[i].parent==at && i!=legs[0].thigh && i!=legs[1].thigh) {
        children+=weight[i]>3;
        if (weight[i]>3 && (best<0 || weight[i]>weight[best])) best=i;
      }
      if (best<0 || (at!=hips && children>1)) break;  // the shoulders begin
      back.push_back(at=best);
    }
    for (int node:back) turn(node,-a/float(back.size()),0);
  }
  if (sink>1e-4f && scale>0) {
    // Without a crouching move: the hips go down, the knees bend, the back leans forward a little.
    for (int s=0;s<2;++s) {feet[s]=world[legs[s].foot];ankles[s]=glm::vec3(feet[s][3]);}
    turn(hips,0,sink/scale);
    for (int s=0;s<2;++s) {
      const auto& leg=legs[s];
      const auto hip=glm::vec3(world[leg.thigh][3]),knee=glm::vec3(world[leg.calf][3]),ankle=glm::vec3(world[leg.foot][3]);
      const float l1=glm::distance(hip,knee),l2=glm::distance(knee,ankle);
      auto way=ankles[s]-hip;
      const float d=glm::clamp(glm::length(way),std::abs(l1-l2)+.02f*l1,(l1+l2)*.9995f);
      if (l1<1e-5f || l2<1e-5f || glm::length(way)<1e-5f) continue;
      way=glm::normalize(way);
      // Knees bend to where the toes point.
      auto toe=glm::vec3(world[leg.ball][3])-ankle;
      toe.y=0;
      if (glm::length(toe)<1e-5f) toe=glm::vec3(0,0,1);
      auto bend=toe-way*glm::dot(toe,way);
      if (glm::length(bend)<1e-5f) continue;
      bend=glm::normalize(bend);
      const float x=(l1*l1-l2*l2+d*d)/(2*d),h=std::sqrt(std::max(0.f,l1*l1-x*x));
      const auto knee2=hip+way*x+bend*h,ankle2=hip+way*d;
      const auto arc=[](glm::vec3 a,glm::vec3 b) {
        a=glm::normalize(a);b=glm::normalize(b);
        const auto c=glm::cross(a,b);
        const float n=glm::length(c);
        return n<1e-6f?glm::mat3(1):glm::mat3(glm::rotate(glm::mat4(1),std::atan2(n,glm::dot(a,b)),c/n));
      };
      const auto set=[&](int node,glm::mat3 r,glm::vec3 at) {
        auto m=glm::mat4(r);
        m[3]=glm::vec4(at,1);
        local[node]=glm::inverse(world[nodes[node].parent])*m;
        update();
      };
      set(leg.thigh,arc(knee-hip,knee2-hip)*glm::mat3(world[leg.thigh]),hip);
      set(leg.calf,arc(glm::vec3(world[leg.foot][3])-glm::vec3(world[leg.calf][3]),ankle2-knee2)*glm::mat3(world[leg.calf]),glm::vec3(world[leg.calf][3]));
      set(leg.foot,glm::mat3(feet[s]),glm::vec3(world[leg.foot][3]));
    }
  }
}

bool Skeleton::Legs(Leg out[2]) const
{
  auto has=[&](int node,std::initializer_list<const char*> words) {
    auto n=nodes[node].name;
    for (auto& c:n) c=char(std::tolower(static_cast<unsigned char>(c)));
    return std::any_of(words.begin(),words.end(),[&](auto* w){return n.find(w)!=std::string::npos;});
  };
  Leg legs[2];
  for (int i=0;i<int(nodes.size());++i) {
    if (!has(i,{"foot","ankle"}) || has(i,{"ik","twist","roll"})) continue;
    const int s=SideOf(nodes[i].name),calf=nodes[i].parent,thigh=calf<0?-1:nodes[calf].parent;
    if (s<0 || thigh<0 || nodes[thigh].parent<0 || legs[s].foot>=0) continue;
    legs[s]={thigh,calf,i,i};
    for (int k=i+1;k<int(nodes.size());++k)
      if (nodes[k].parent==i && has(k,{"ball","toe"})) {legs[s].ball=k;break;}
  }
  if (legs[0].foot<0 || legs[1].foot<0) return false;
  out[0]=legs[0];
  out[1]=legs[1];
  return true;
}

const Skeleton::Gait& Skeleton::GaitOf(const Clip& clip) const
{
  if (clip.gait) return *clip.gait;
  auto gait=std::make_shared<Gait>();
  // Set first: sampling below asks for it again only for poses with `stride`.
  clip.gait=gait;
  Leg legs[2];
  if (!Legs(legs) || !(clip.duration>0)) return *gait;
  gait->feet=true;
  const int count=std::clamp(int(std::ceil(clip.duration*60)),2,3600);
  const float dt=clip.duration/count;
  JointPose pose;
  pose.clip="="+clip.name;
  pose.loop=false;
  std::vector<glm::vec3> ball[2],heel[2];
  std::vector<Bone> bones;
  std::vector<glm::mat4> world(nodes.size());
  auto solve=[&](bool rest) {
    for (size_t i=0;i<nodes.size();++i) {
      auto m=nodes[i].local;
      if (!rest && bones[i].changed) {
        m=glm::mat4_cast(AsQuat(bones[i].v[1]));
        for (int k=0;k<3;++k) m[k]*=bones[i].v[2][k];
        m[3]=glm::vec4(glm::vec3(bones[i].v[0]),1);
      }
      world[i]=nodes[i].parent<0?m:world[nodes[i].parent]*m;
    }
  };
  float floor[2],ankle[2];
  solve(true);
  for (int s=0;s<2;++s) {
    floor[s]=scale*world[legs[s].ball][3].y;
    ankle[s]=scale*world[legs[s].foot][3].y;
  }
  const auto motion=clip.motion;
  clip.motion={};  // the feet are read with the travel of the clip in them
  for (int i=0;i<=count;++i) {
    Sample(pose,i*dt,bones);
    solve(false);
    for (int s=0;s<2;++s) {
      ball[s].push_back(scale*glm::vec3(world[legs[s].ball][3]));
      heel[s].push_back(scale*glm::vec3(world[legs[s].foot][3]));
    }
  }
  clip.motion=motion;
  auto level=[](glm::vec3 v){v.y=0;return v;};
  // Travel: both feet end one or more steps further, at the same place of the step.
  auto speed=level(ball[0].back()-ball[0].front()+ball[1].back()-ball[1].front())/(2*clip.duration);
  glm::vec3 run(0);
  if (glm::length(speed)>.2f) {gait->speed=glm::length(speed);gait->way=speed;}
  else {
    // On the spot: the lowest foot is pulled back under the body as fast as the body would travel.
    glm::vec3 sum(0);
    int n=0;
    for (int i=0;i<count;++i) {
      const int s=ball[0][i].y+heel[0][i].y<ball[1][i].y+heel[1][i].y?0:1;
      if (ball[s][i].y>floor[s]+.04f) continue;
      sum+=level(ball[s][i+1]-ball[s][i]);
      ++n;
    }
    if (n>count/4) run=-sum/(n*dt);
    if (glm::length(run)<.3f) run=glm::vec3(0);
    gait->speed=glm::length(run);
    gait->way=run;
  }
  const float slow=std::max(.35f,.25f*gait->speed);
  gait->down.assign(count,0);
  for (int s=0;s<2;++s) {
    std::vector<bool> down(count);
    for (int i=0;i<count;++i) {
      const auto moved=[&](const std::vector<glm::vec3>& p){return glm::length(level(p[i+1]-p[i])/dt+run);};
      down[i]=ball[s][i].y<floor[s]+.035f && heel[s][i].y<ankle[s]+.12f && moved(ball[s])<slow;
    }
    // One wrong moment is no step: short gaps are closed, short touches dropped. The ends of a move belong together.
    for (bool value:{true,false}) for (int i=0;i<count;++i) {
      if (down[i]==value || down[(i+count-1)%count]!=value) continue;
      int n=1;
      while (n<count && down[(i+n)%count]!=value) ++n;
      if (n*dt<(value?.05f:.07f)) for (int k=0;k<n;++k) down[(i+k)%count]=value;
    }
    for (int i=0;i<count;++i) if (down[i]) gait->down[i]|=uint8_t(1<<s);
  }
  return *gait;
}

float Skeleton::NearestStride(const JointPose& walk,const std::vector<glm::mat4>& shown,float otherwise) const
{
  Leg legs[2];
  if (!Legs(legs) || shown.size()!=joints.size()) return otherwise;
  int at[6];
  const int nodesOf[6]={legs[0].thigh,legs[1].thigh,legs[0].foot,legs[1].foot,legs[0].ball,legs[1].ball};
  for (int k=0;k<6;++k) {
    at[k]=-1;
    for (size_t j=0;j<joints.size();++j) if (int(joints[j].node)==nodesOf[k]) at[k]=int(j);
    if (at[k]<0) return otherwise;
  }
  auto feet=[&](const std::vector<glm::mat4>& palette) {
    glm::vec3 p[6];
    for (int k=0;k<6;++k) p[k]=glm::vec3(palette[at[k]]*glm::inverse(joints[at[k]].inverseBind)[3]);
    const auto hips=(p[0]+p[1])*.5f;
    return std::array<glm::vec3,4>{p[2]-hips,p[3]-hips,p[4]-hips,p[5]-hips};
  };
  const auto now=feet(shown);
  std::vector<glm::mat4> palette;
  float best=otherwise,least=1e30f;
  auto moment=walk;
  constexpr int count=32;
  for (int i=0;i<count;++i) {
    const float cycle=float(i)/count;
    for (auto& layer:moment.mix) for (auto& play:layer.plays) if (play.walks)
      if (const auto* clip=FindClip(play.clip)) play.time=(cycle+play.shift)*clip->duration;
    if (!Pose(moment,palette)) return otherwise;
    const auto then=feet(palette);
    float off=0;
    for (int k=0;k<4;++k) {const auto d=then[k]-now[k];off+=glm::dot(d,d);}
    if (off<least) {least=off;best=cycle;}
  }
  return best;
}

int Skeleton::FeetDown(const JointPose& pose,float seconds) const
{
  const auto made=pose.mix.empty()?LayersOf(pose,seconds):std::vector<PoseLayer>{};
  const auto& layers=pose.mix.empty()?made:pose.mix;
  if (layers.empty()) return 0;
  // Every step of a slow start counts, so a walking clip decides as soon as it is mixed in.
  const MovePlay* best=nullptr;
  float most=0,moving=0;
  auto moves=[&](const MovePlay& p){const auto* clip=FindClip(p.clip);return clip && GaitOf(*clip).Moves();};
  for (const auto& p:layers[0].plays) if (moves(p)) moving+=p.weight;
  for (const auto& p:layers[0].plays)
    if (p.weight>most && FindClip(p.clip) && (moving<=.05f || moves(p))) {best=&p;most=p.weight;}
  if (!best) return 0;
  const auto* clip=FindClip(best->clip);
  const auto& gait=GaitOf(*clip);
  if (gait.down.empty()) return 0;
  const int n=int(gait.down.size());
  int i=int(best->time/clip->duration*n);
  i=best->loop?((i%n)+n)%n:std::clamp(i,0,n-1);
  return gait.down[i];
}
