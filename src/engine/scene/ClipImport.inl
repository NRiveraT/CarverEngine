// Versioned extension after the skin stream. Legacy rig caches end before it.
using Track=Skeleton::Track;
constexpr uint32_t clipTag=0x314d4e41;
void CheckClips(const Skeleton& rig) {
  size_t keys=0,tracks=0;
  Require(rig.clips.size()<=Skeleton::maxClips,"Animation clip budget exceeded");
  for (const auto& clip:rig.clips) {
    tracks+=clip.tracks.size();
    for (const auto& t:clip.tracks) keys+=t.times.size();
  }
  Require(keys<=Skeleton::maxKeys && tracks<=Skeleton::maxTracks,"Animation key or track budget exceeded");
}

#include "ClipFit.inl"

void ImportClips(const cgltf_data& data,RigBuilder& builder,const std::string& file,bool external) {
  auto& rig=*builder.rig;
  // The body the clips were made for, as far as the file tells it.
  RigBuilder maker;
  std::unique_ptr<ClipFit> fit;
  if (external && data.nodes_count<=Skeleton::maxNodes) {
    for (size_t i=0;i<data.nodes_count;++i) if (!data.nodes[i].has_matrix) maker.Node(data.nodes+i);
    fit=std::make_unique<ClipFit>(*maker.rig,rig);
    if (!fit->usable || fit->same) fit.reset();
  }
  if (fit) builder.indices=maker.indices;
  else if (external) {
    std::map<std::string,int> names;
    for (int i=0;i<int(rig.nodes.size());++i) names[rig.nodes[i].name]=i;
    for (size_t i=0;i<data.nodes_count;++i) {
      auto* n=data.nodes+i;
      if (!n->name) continue;
      auto it=names.find(n->name);
      if (it!=names.end()) builder.indices[n]=it->second;
      else if (!n->parent && n->name==std::string("root") && !rig.nodes.empty() &&
               rig.nodes[0].parent<0 && !n->has_matrix &&
               glm::distance(glm::make_vec3(n->scale),rig.nodes[0].scale)<.001f)
        builder.indices[n]=0;
    }
  }
  size_t imported=0;
  for (size_t i=0;i<data.animations_count;++i) {
    const auto& animation=data.animations[i];
    Skeleton::Clip clip;
    std::string label=animation.name && *animation.name ? animation.name : "Clip "+std::to_string(i+1);
    clip.name=external ? (data.animations_count==1 ? file : file+" / "+label) : label;
    if (!external && rig.OwnClip(clip.name)) clip.name+=" #"+std::to_string(i+1);
    Require(!clip.name.empty() && clip.name.size()<=256,"Invalid clip name");
    std::set<std::pair<int,unsigned>> seen;
    size_t keys=0;
    for (size_t c=0;c<animation.channels_count;++c) {
      const auto& channel=animation.channels[c];
      auto it=builder.indices.find(channel.target_node);
      if (it==builder.indices.end() || channel.target_path==cgltf_animation_path_type_weights) continue;
      Require(channel.sampler && !channel.target_node->has_matrix,"Invalid animated joint");
      Track track;
      track.node=it->second;
      track.path=channel.target_path==cgltf_animation_path_type_rotation ? Track::Rotation :
                 channel.target_path==cgltf_animation_path_type_translation ? Track::Translation : Track::Scale;
      Require(seen.emplace(it->second,track.path).second,"Duplicate joint animation channel");
      auto& sampler=*channel.sampler;
      track.mode=uint32_t(sampler.interpolation);
      auto* input=sampler.input;
      auto* output=sampler.output;
      Require(input && output && input->type==cgltf_type_scalar && input->component_type==cgltf_component_type_r_32f &&
              input->count<=Skeleton::maxKeys-keys && output->count==input->count*(track.mode==Track::Cubic ? 3 : 1) &&
              output->type==(track.path==Track::Rotation ? cgltf_type_vec4 : cgltf_type_vec3),
              "Invalid animation stream or key budget exceeded");
      keys+=input->count;
      track.times.resize(input->count);
      track.values.resize(output->count,glm::vec4(0));
      for (size_t k=0;k<input->count;++k)
        Require(cgltf_accessor_read_float(input,k,&track.times[k],1),"Invalid animation time");
      for (size_t k=0;k<output->count;++k)
        Require(cgltf_accessor_read_float(output,k,glm::value_ptr(track.values[k]),4),"Invalid animation value");
      Require(track.Valid(fit?maker.rig->nodes.size():rig.nodes.size()),"Invalid animation keys");
      clip.duration=std::max(clip.duration,track.times.back());
      clip.tracks.push_back(std::move(track));
    }
    if (clip.tracks.empty()) continue;
    if (fit) {
      maker.rig->clips={clip};
      clip=fit->Put(clip);
    }
    if (external) {
      std::set<uint32_t> matched;
      for (const auto& t:clip.tracks) matched.insert(t.node);
      Require(matched.size()*2>=rig.joints.size(),"Clip does not match this skeleton");
      std::erase_if(rig.clips,[&](auto& old){return old.name==clip.name;});
    }
    rig.clips.push_back(std::move(clip));
    CheckClips(rig);
    ++imported;
  }
  Require(!external || imported,"No compatible skeletal animation channels");
}

template<class Put>
void WriteClips(const Skeleton& rig,Put put,Bytes& bytes) {
  put(clipTag);
  for (const auto& n:rig.nodes) { put(n.translation); put(n.rotation); put(n.scale); }
  put(uint32_t(rig.clips.size()));
  for (auto& c:rig.clips) {
    put(uint32_t(c.name.size()));
    bytes.insert(bytes.end(),c.name.begin(),c.name.end());
    put(uint32_t(c.tracks.size()));
    for (auto& t:c.tracks) {
      put(t.node); put(t.path); put(t.mode); put(uint32_t(t.times.size()));
      for (auto time:t.times) put(time);
      for (auto v:t.values) put(v);
    }
  }
}

template<class Get>
void ReadClips(Skeleton& rig,Get get,const Bytes& bytes,size_t& at) {
  if (at==bytes.size()) {
    for (auto& n:rig.nodes) {
      n.translation=glm::vec3(n.local[3]);
      glm::mat3 r(n.local);
      for (int k=0;k<3;++k) {
        n.scale[k]=glm::length(r[k]);
        if (n.scale[k]>0) r[k]/=n.scale[k];
      }
      if (glm::determinant(r)<0) { n.scale.x*=-1; r[0]*=-1.f; }
      auto q=glm::quat_cast(r);
      n.rotation={q.x,q.y,q.z,q.w};
    }
    return;
  }
  uint32_t tag,count;
  get(tag);
  Require(tag==clipTag,"Unknown animation cache");
  for (auto& n:rig.nodes) { get(n.translation); get(n.rotation); get(n.scale); }
  get(count);
  Require(count<=Skeleton::maxClips,"Invalid clip count");
  size_t tracks=0,keys=0;
  rig.clips.resize(count);
  for (auto& c:rig.clips) {
    uint32_t len,num;
    get(len);
    Require(len && len<=256 && len<=bytes.size()-at,"Invalid clip name");
    c.name.assign(reinterpret_cast<const char*>(bytes.data()+at),len);
    at+=len;
    get(num);
    Require(num && num<=Skeleton::maxTracks-tracks,"Invalid track count");
    tracks+=num;
    c.tracks.resize(num);
    for (auto& t:c.tracks) {
      get(t.node); get(t.path); get(t.mode); get(num);
      Require(num && num<=Skeleton::maxKeys-keys,"Invalid key count");
      keys+=num;
      t.times.resize(num);
      t.values.resize(num*(t.mode==Track::Cubic?3:1));
      for (auto& time:t.times) get(time);
      for (auto& v:t.values) get(v);
      Require(t.Valid(rig.nodes.size()),"Invalid cached animation");
      c.duration=std::max(c.duration,t.times.back());
    }
  }
}
