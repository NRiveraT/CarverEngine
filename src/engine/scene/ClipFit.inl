// A move that was written for one body, put onto another one with the same bone names: every bone takes the turn it made
// in the space of the whole body, the way is sized by the length of the legs, and the ankles are put where the feet of
// the other body were, so that a planted foot stays planted.
struct RestPose {
  std::vector<glm::mat4> world;
  std::vector<glm::quat> turn;
  explicit RestPose(const Skeleton& rig) {
    for (const auto& n:rig.nodes) {
      const auto m=n.parent<0?n.local:world[n.parent]*n.local;
      world.push_back(m);
      turn.push_back(Turn(m));
    }
  }
  static glm::quat Turn(const glm::mat4& m) {
    glm::mat3 r(m);
    for (int k=0;k<3;++k) r[k]=glm::normalize(r[k]);
    return glm::normalize(glm::quat_cast(r));
  }
  glm::vec3 At(int node) const { return glm::vec3(world[node][3]); }
};

struct ClipFit {
  const Skeleton& from;
  const Skeleton& to;
  RestPose a{from},b{to};
  std::vector<int> source;            // for every node of `to`, the node of `from` with its name, or -1
  std::vector<glm::quat> align;
  Skeleton::Leg la[2],lb[2];
  int hipsA=-1,hipsB=-1;
  float ratio=1,lift=0;
  bool usable=false,same=true;

  ClipFit(const Skeleton& theirs,const Skeleton& ours):from(theirs),to(ours),source(ours.nodes.size(),-1),align(ours.nodes.size(),glm::quat(1,0,0,0)) {
    if (!from.Legs(la) || !to.Legs(lb)) return;
    int found=0;
    for (size_t i=0;i<to.nodes.size();++i) for (size_t j=0;j<from.nodes.size();++j)
      if (to.nodes[i].name==from.nodes[j].name) {source[i]=int(j);++found;break;}
    hipsA=from.nodes[la[0].thigh].parent;
    hipsB=to.nodes[lb[0].thigh].parent;
    if (hipsA<0 || hipsB<0 || source[hipsB]<0) return;
    hipsA=source[hipsB];  // the legs of a 3ds Max biped hang on the lowest bone of the back, not on the hips
    for (int s=0;s<2;++s)
      if (source[lb[s].thigh]!=la[s].thigh || source[lb[s].calf]!=la[s].calf || source[lb[s].foot]!=la[s].foot) return;
    // The free top node of our exports is called root in small letters.
    const int top=to.nodes[hipsB].parent,theirTop=from.nodes[hipsA].parent;
    if (top>=0 && theirTop>=0 && source[top]<0) source[top]=theirTop;
    const auto leg=[](const RestPose& p,const Skeleton::Leg& l) {
      return glm::distance(p.At(l.thigh),p.At(l.calf))+glm::distance(p.At(l.calf),p.At(l.foot));
    };
    const float ours2=leg(b,lb[0])+leg(b,lb[1]),theirs2=leg(a,la[0])+leg(a,la[1]);
    if (!(ours2>1e-4f && theirs2>1e-4f)) return;
    ratio=ours2/theirs2;
    lift=.5f*(b.At(lb[0].foot).y+b.At(lb[1].foot).y)-ratio*.5f*(a.At(la[0].foot).y+a.At(la[1].foot).y);
    usable=true;
    for (size_t i=0;i<to.nodes.size();++i) if (source[i]>=0) {
      const auto d=b.turn[i]*glm::inverse(a.turn[source[i]]);
      same&=glm::distance(b.At(int(i)),a.At(source[i]))<.002f*ours2 && 2*std::acos(std::min(1.f,std::abs(d.w)))<.01f;
    }
    // Arms, legs and fingers point the way they pointed, also when this body was built in another stance.
    for (size_t i=0;i<to.nodes.size();++i) if (source[i]>=0) {
      const int child=Child(int(i));
      if (child<0) continue;
      const auto ours3=b.At(child)-b.At(int(i)),theirs3=a.At(source[child])-a.At(source[i]);
      if (glm::length(ours3)<1e-5f || glm::length(theirs3)<1e-5f) continue;
      align[i]=glm::rotation(glm::normalize(ours3),glm::normalize(theirs3));
    }
  }
  static bool Has(std::string name,std::initializer_list<const char*> words) {
    for (auto& c:name) c=char(std::tolower(static_cast<unsigned char>(c)));
    return std::any_of(words.begin(),words.end(),[&](auto* w){return name.find(w)!=std::string::npos;});
  }
  int Child(int bone) const {
    const auto& name=to.nodes[bone].name;
    if (!Has(name,{"arm","hand","thigh","calf","leg","thumb","index","middle","ring","pinky"}) || Has(name,{"twist","roll","ik"})) return -1;
    int first=-1;
    for (size_t i=bone+1;i<to.nodes.size();++i) if (to.nodes[i].parent==bone && source[i]>=0 && !Has(to.nodes[i].name,{"twist","roll","ik"})) {
      if (!Has(name,{"hand"})) return int(i);
      if (Has(to.nodes[i].name,{"middle"})) first=int(i);
    }
    return first;
  }

  Skeleton::Clip Put(const Skeleton::Clip& clip) const {
    constexpr int fps=30;
    const int count=std::max(2,int(std::lround(clip.duration*fps))+1);
    JointPose pose;
    pose.clip=clip.name;
    pose.loop=false;
    Skeleton::Clip out;
    out.name=clip.name;
    out.duration=clip.duration;
    const int top=to.nodes[hipsB].parent;
    std::vector<Track> turns(to.nodes.size());
    Track way,rise;
    std::vector<Skeleton::Bone> bones;
    std::vector<glm::mat4> theirs(from.nodes.size()),ours(to.nodes.size());
    const auto middle=[](const std::vector<glm::mat4>& w,const Skeleton::Leg* l) {
      return .5f*(glm::vec3(w[l[0].thigh][3])+glm::vec3(w[l[1].thigh][3]));
    };
    const auto hang=middle(b.world,lb)-b.At(hipsB);
    std::vector<glm::vec3> size(to.nodes.size());
    for (size_t i=0;i<size.size();++i) for (int k=0;k<3;++k) size[i][k]=glm::length(glm::vec3(b.world[i][k]));
    for (int f=0;f<count;++f) {
      const float time=std::min(f/float(fps),clip.duration);
      from.Sample(pose,time,bones);
      for (size_t i=0;i<theirs.size();++i) {
        auto m=from.nodes[i].local;
        if (bones[i].changed) {
          m=glm::mat4_cast(AsQuat(bones[i].v[1]));
          for (int k=0;k<3;++k) m[k]*=bones[i].v[2][k];
          m[3]=glm::vec4(glm::vec3(bones[i].v[0]),1);
        }
        theirs[i]=from.nodes[i].parent<0?m:theirs[from.nodes[i].parent]*m;
      }
      const auto spun=[&](int node){return RestPose::Turn(theirs[node])*glm::inverse(a.turn[node]);};
      const auto lifted=[&](glm::vec3 p){return p*ratio+glm::vec3(0,lift,0);};
      const auto put=[&](size_t i,glm::quat q,glm::vec3 at) {
        ours[i]=glm::mat4_cast(q);
        for (int k=0;k<3;++k) ours[i][k]*=size[i][k];
        ours[i][3]=glm::vec4(at,1);
      };
      for (size_t i=0;i<ours.size();++i) {
        const auto& n=to.nodes[i];
        auto plain=n.parent<0?n.local:ours[n.parent]*n.local;
        if (source[i]<0) {ours[i]=plain;continue;}
        const auto q=glm::normalize(spun(source[i])*align[i]*b.turn[i]);
        glm::vec3 at(plain[3]);
        if (int(i)==hipsB) at=lifted(middle(theirs,la))-spun(source[i])*hang;
        else if (int(i)==top) at=b.At(top)+ratio*(glm::vec3(theirs[source[i]][3])-a.At(source[i]));
        put(i,q,at);
        for (int s=0;s<2;++s) if (int(i)==lb[s].calf) {
          // Thigh and calf are known: bend them until the ankle is where it was on the other body.
          const auto& leg=lb[s];
          const glm::vec3 hip(ours[leg.thigh][3]),knee(ours[leg.calf][3]);
          const glm::vec3 ankle(ours[leg.calf]*glm::vec4(to.nodes[leg.foot].translation,1));
          const auto upper=knee-hip,lower=ankle-knee;
          const float u=glm::length(upper),l=glm::length(lower);
          auto line=lifted(glm::vec3(theirs[la[s].foot][3]))-hip;
          const float far=glm::length(line);
          if (far<1e-5f || u<1e-5f || l<1e-5f) continue;
          line/=far;
          const float reach=std::clamp(far,std::abs(u-l)+1e-4f*(u+l),(u+l)*.9995f);
          auto bend=upper-line*glm::dot(upper,line);
          if (glm::length(bend)<1e-4f*u) continue;
          bend=glm::normalize(bend);
          const float c=std::clamp((u*u+reach*reach-l*l)/(2*u*reach),-1.f,1.f);
          const auto k2=line*(u*c)+bend*(u*std::sqrt(1-c*c));
          const auto q1=glm::rotation(upper/u,glm::normalize(k2));
          const auto q2=glm::rotation(lower/l,glm::normalize(line*reach-k2));
          const auto t=RestPose::Turn(ours[leg.thigh]),k=RestPose::Turn(ours[leg.calf]);
          put(leg.thigh,glm::normalize(q1*t),hip);
          put(leg.calf,glm::normalize(q2*k),hip+k2);
          // What hangs between them follows.
          for (int between=leg.thigh+1;between<leg.calf;++between) if (to.nodes[between].parent==leg.thigh && source[between]<0)
            ours[between]=ours[leg.thigh]*to.nodes[between].local;
        }
      }
      for (size_t i=0;i<ours.size();++i) if (source[i]>=0) {
        const int up=to.nodes[i].parent;
        const auto m=up<0?ours[i]:glm::inverse(ours[up])*ours[i];
        auto q=RestPose::Turn(m);
        auto& t=turns[i];
        if (!t.values.empty() && glm::dot(t.values.back(),glm::vec4(q.x,q.y,q.z,q.w))<0) q=-q;
        t.times.push_back(time);
        t.values.push_back({q.x,q.y,q.z,q.w});
        if (int(i)==hipsB || int(i)==top) {
          auto& moved=int(i)==top?way:rise;
          moved.times.push_back(time);
          moved.values.push_back(glm::vec4(glm::vec3(m[3]),0));
        }
      }
      if (time>=clip.duration) break;
    }
    const auto keep=[&](Track t,size_t node,uint32_t path) {
      if (t.times.size()<2) return;
      t.node=uint32_t(node);
      t.path=path;
      out.tracks.push_back(std::move(t));
    };
    for (size_t i=0;i<turns.size();++i) keep(std::move(turns[i]),i,Track::Rotation);
    keep(std::move(rise),hipsB,Track::Translation);
    if (top>=0) keep(std::move(way),top,Track::Translation);
    return out;
  }
};
