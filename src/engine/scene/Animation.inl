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

const Skeleton::Clip* Skeleton::FindClip(const std::string& name) const
{
  for (const auto& clip:clips) if (clip.name==name) return &clip;
  return nullptr;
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

bool Skeleton::Pose(const JointPose& pose,std::vector<glm::mat4>& out,float seconds,glm::mat4* socket,std::string_view socketName) const
{
  if (!std::isfinite(seconds) || !std::isfinite(pose.blend)) return false;
  const auto* first=FindClip(pose.clip);
  const auto* second=FindClip(pose.blendClip);
  const float blend=second ? glm::clamp(pose.blend,0.f,1.f) : 0.f;
  struct Channels {
    glm::vec4 v[3];
    bool changed=false;
  };
  std::vector<Channels> a,b;
  a.reserve(nodes.size());
  for (const auto& n:nodes)
    a.push_back({{glm::vec4(n.translation,0),n.rotation,glm::vec4(n.scale,0)}});
  if (blend>0) b=a;
  auto sample=[&](const Clip* clip,std::vector<Channels>& dst) {
    if (!clip) return;
    float clock=(&dst==&a && pose.previousCursor>=0)?pose.previousCursor+seconds:seconds;
    if (pose.stride && (clip==first || clip==second)) clock*=clip->duration;
    float t=glm::clamp(clock,0.f,clip->duration);
    if (pose.loop && clip->duration>0) t=std::fmod(std::max(clock,0.f),clip->duration);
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
  std::vector<Channels> layer;
  auto* overlay=FindClip(pose.layerClip);
  if (overlay && pose.layerWeight>0) {
    layer=a;
    sample(overlay,layer);
  }
  std::vector<bool> masked(nodes.size());
  sample(first,a);
  if (blend>0) sample(second,b);
  std::vector<glm::mat4> local;
  local.reserve(nodes.size());
  bool found=false;
  for (size_t i=0;i<nodes.size();++i) {
    auto m=nodes[i].local;
    masked[i]=!layer.empty() && ((!pose.layerBone.empty() && nodes[i].name==pose.layerBone) ||
              (nodes[i].parent>=0 && masked[nodes[i].parent]));
    if (a[i].changed || (blend>0 && b[i].changed) || masked[i]) {
      auto* v=a[i].v;
      if (blend>0) for (int k=0;k<3;++k)
        v[k]=MixChannel(v[k],b[i].v[k],blend,k==Track::Rotation);
      if (masked[i] && layer[i].changed) for (int k=0;k<3;++k)
        v[k]=MixChannel(v[k],layer[i].v[k],glm::clamp(pose.layerWeight,0.f,1.f),k==Track::Rotation);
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
  if (socket || (pose.ikWeight>0 && !pose.ikTip.empty())) {
    std::vector<glm::mat4> world(nodes.size());
    auto update=[&] {
      for (size_t i=0;i<nodes.size();++i)
        world[i]=nodes[i].parent<0?local[i]:world[nodes[i].parent]*local[i];
    };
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
  return (found || first || second) && Palette(local,out);
}
