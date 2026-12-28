// Included by ImportModel.inl. The two steps between a file in assets/moves and a clip on a body.
void ReadMoveFile(const fs::path& path,Skeleton& out,const std::string& name) {
  auto bytes=Read(path,24*MiB);
  Budget budget;
  cgltf_options options{};
  options.memory={Budget::Allocate,Budget::Free,&budget};
  cgltf_data* raw=nullptr;
  Require(cgltf_parse(&options,bytes.data(),bytes.size(),&raw)==cgltf_result_success,"This is no GLB file");
  std::unique_ptr<cgltf_data,decltype(&cgltf_free)> data(raw,cgltf_free);
  for (size_t i=0;i<data->buffers_count;++i) Require(!data->buffers[i].uri,"Save the move as one GLB file, not as glTF with other files beside it");
  Require(cgltf_load_buffers(&options,data.get(),nullptr)==cgltf_result_success && cgltf_validate(data.get())==cgltf_result_success,"The GLB file is damaged");
  Require(data->animations_count>0,"There is no animation in this file");
  RigBuilder maker;
  for (size_t i=0;i<data->nodes_count;++i) if (!data->nodes[i].has_matrix) maker.Node(data->nodes+i);
  ImportClips(*data,maker,name,false);
  Require(!maker.rig->clips.empty(),"There is no skeletal animation in this file");
  out=std::move(*maker.rig);
}

// Empty when the move was made for something that is not built like this body.
Skeleton::Clip PutOn(const Skeleton& from,const Skeleton::Clip& clip,const Skeleton& to) {
  const ClipFit fit(from,to);
  if (fit.usable && !fit.same) {
    auto alone=from;
    alone.clips={clip};
    return ClipFit(alone,to).Put(clip);
  }
  // The same body, or one without two legs: the names of the bones decide.
  std::vector<int> index(from.nodes.size(),-1);
  size_t found=0;
  for (size_t i=0;i<from.nodes.size();++i) for (size_t j=0;j<to.nodes.size();++j)
    if (from.nodes[i].name==to.nodes[j].name) {index[i]=int(j);break;}
  Skeleton::Clip out;
  out.name=clip.name;
  out.duration=clip.duration;
  std::set<int> matched;
  for (const auto& t:clip.tracks) if (index[t.node]>=0) {
    out.tracks.push_back(t);
    out.tracks.back().node=uint32_t(index[t.node]);
    matched.insert(index[t.node]);
  }
  // A move file has bones and no mesh, so nothing there says which of them count as joints.
  for (const auto& j:to.joints) found+=matched.contains(int(j.node));
  if (to.joints.empty()) found=matched.size(); // a body of the library: bones without a mesh
  if (!found || found*3<to.joints.size()) out.tracks.clear();
  return out;
}

// Bones and one clip as a GLB, small enough for Git: single floats, linear keys.
Bytes MoveBytes(const Skeleton& rig) {
  const auto& clip=rig.clips.at(0);
  Bytes blob;
  json views=json::array(),access=json::array(),nodes=json::array(),samplers=json::array(),channels=json::array();
  const auto add=[&](const std::vector<float>& v,const char* type,int width) {
    views.push_back({{"buffer",0},{"byteOffset",blob.size()},{"byteLength",v.size()*4}});
    json a={{"bufferView",views.size()-1},{"componentType",5126},{"count",v.size()/width},{"type",type}};
    if (width==1) {a["min"]={v.front()};a["max"]={v.back()};}
    access.push_back(a);
    const auto* p=reinterpret_cast<const uint8_t*>(v.data());
    blob.insert(blob.end(),p,p+v.size()*4);
    return access.size()-1;
  };
  json top=json::array();
  for (size_t i=0;i<rig.nodes.size();++i) {
    const auto& n=rig.nodes[i];
    json node={{"name",n.name},{"translation",{n.translation.x,n.translation.y,n.translation.z}},
               {"rotation",{n.rotation.x,n.rotation.y,n.rotation.z,n.rotation.w}},{"scale",{n.scale.x,n.scale.y,n.scale.z}}};
    json children=json::array();
    for (size_t k=0;k<rig.nodes.size();++k) if (rig.nodes[k].parent==int(i)) children.push_back(k);
    if (!children.empty()) node["children"]=children;
    if (n.parent<0) top.push_back(i);
    nodes.push_back(node);
  }
  std::vector<float> clock;
  size_t clockAt=0;
  for (const auto& t:clip.tracks) {
    Require(t.mode==Track::Linear,"Only moves with linear keys can be written");
    if (t.times!=clock) {clock=t.times;clockAt=add(clock,"SCALAR",1);}
    const int width=t.path==Track::Rotation?4:3;
    std::vector<float> v;
    for (const auto& x:t.values) for (int k=0;k<width;++k) v.push_back(x[k]);
    const auto out=add(v,width==4?"VEC4":"VEC3",width);
    samplers.push_back({{"input",clockAt},{"output",out},{"interpolation","LINEAR"}});
    channels.push_back({{"sampler",samplers.size()-1},{"target",{{"node",t.node},
      {"path",t.path==Track::Rotation?"rotation":t.path==Track::Translation?"translation":"scale"}}}});
  }
  const json doc={{"asset",{{"version","2.0"},{"generator","Carver"}}},{"scene",0},{"scenes",json::array({json{{"nodes",top}}})},{"nodes",nodes},
    {"animations",json::array({json{{"name",clip.name},{"samplers",samplers},{"channels",channels}}})},
    {"accessors",access},{"bufferViews",views},{"buffers",json::array({json{{"byteLength",blob.size()}}})}};
  auto text=doc.dump();
  text.resize((text.size()+3)/4*4,' ');
  Bytes out;
  const auto put=[&](uint32_t v) {const auto* p=reinterpret_cast<const uint8_t*>(&v);out.insert(out.end(),p,p+4);};
  put(0x46546c67);put(2);put(uint32_t(28+text.size()+blob.size()));
  put(uint32_t(text.size()));put(0x4e4f534a);
  out.insert(out.end(),text.begin(),text.end());
  put(uint32_t(blob.size()));put(0x004e4942);
  out.insert(out.end(),blob.begin(),blob.end());
  return out;
}
