// Inside modelio. One palette entry per skin binding, with shared ancestors.
struct RigBuilder {
  std::shared_ptr<Skeleton> rig=std::make_shared<Skeleton>();
  std::map<const cgltf_node*,int> indices;
  std::map<const cgltf_skin*,size_t> offsets;
  std::map<int,std::vector<Skeleton::Influence>> groups;
  bool person=false;

  int Node(const cgltf_node* node,unsigned depth=0) {
    Require(node && depth<128,"Joint hierarchy exceeds 128 levels");
    if (indices.contains(node)) return indices.at(node);
    int parent=node->parent ? Node(node->parent,depth+1) : -1;
    Require(rig->nodes.size()<Skeleton::maxNodes,"The model has more than 8192 bones and nodes");
    int index=int(rig->nodes.size());
    Skeleton::Node n;
    n.parent=parent;
    if (node->name) Require(std::strlen(node->name)<=128,"Joint name too long");
    n.name=node->name && *node->name ? node->name : "Node "+std::to_string(index);
    const auto base=n.name;
    for (int suffix=1;std::any_of(rig->nodes.begin(),rig->nodes.end(),
         [&](const auto& other){return other.name==n.name;});++suffix)
      n.name=base+"#"+std::to_string(suffix);
    cgltf_node_transform_local(node,glm::value_ptr(n.local));
    n.translation=glm::make_vec3(node->translation);
    n.rotation=glm::make_vec4(node->rotation);
    n.scale=glm::make_vec3(node->scale);
    indices[node]=index;
    rig->nodes.push_back(n);
    return index;
  }

  size_t Bind(const cgltf_skin* skin) {
    if (offsets.contains(skin)) return offsets.at(skin);
    size_t start=rig->joints.size();
    Require(skin->joints_count && skin->joints_count<=Skeleton::maxJoints-start,"The model has more than 4096 bones");
    auto* ib=skin->inverse_bind_matrices;
    Require(!ib || (ib->type==cgltf_type_mat4 && ib->component_type==cgltf_component_type_r_32f &&
            ib->count==skin->joints_count),"Invalid inverse bind matrices");
    for (size_t i=0;i<skin->joints_count;++i) {
      Skeleton::Joint j{uint32_t(Node(skin->joints[i]))};
      Require(!ib || cgltf_accessor_read_float(ib,i,glm::value_ptr(j.inverseBind),16),"Invalid joint binding");
      rig->joints.push_back(j);
    }
    return offsets[skin]=start;
  }

  void Weights(const cgltf_skin* skin,const cgltf_primitive& prim,int group,size_t base,size_t count) {
    // Some programs write eight bones a vertex, in two sets. The four strongest count.
    const cgltf_accessor *joints[4]{},*weights[4]{};
    int sets=0;
    for (;sets<4;++sets) {
      joints[sets]=cgltf_find_accessor(&prim,cgltf_attribute_type_joints,sets);
      weights[sets]=cgltf_find_accessor(&prim,cgltf_attribute_type_weights,sets);
      if (!joints[sets] || !weights[sets]) break;
    }
    Require(sets>0,"Invalid JOINTS_0 or WEIGHTS_0");
    auto integer=[](auto t){return t==cgltf_component_type_r_8u || t==cgltf_component_type_r_16u;};
    for (int s=0;s<sets;++s) {
      const auto *j=joints[s],*w=weights[s];
      Require(j->count==count && w->count==count && j->type==cgltf_type_vec4 &&
            w->type==cgltf_type_vec4 && integer(j->component_type) && !j->normalized &&
            ((integer(w->component_type) && w->normalized) ||
             (w->component_type==cgltf_component_type_r_32f && !w->normalized)),"Invalid JOINTS_0 or WEIGHTS_0");
    }
    const auto first=Bind(skin);
    auto& stream=groups[group];
    stream.resize(base+count);
    for (size_t i=0;i<count;++i) {
      cgltf_uint joint[4]{};
      float weight[4]{};
      for (int s=0;s<sets;++s) {
        cgltf_uint nextJoint[4]{};
        float nextWeight[4]{};
        Require(cgltf_accessor_read_uint(joints[s],i,nextJoint,4) && cgltf_accessor_read_float(weights[s],i,nextWeight,4),"Unreadable skin stream");
        for (int k=0;k<4;++k) {
          if (!s) {joint[k]=nextJoint[k];weight[k]=nextWeight[k];continue;}
          const int least=int(std::min_element(weight,weight+4)-weight);
          if (nextWeight[k]>weight[least]) {weight[least]=nextWeight[k];joint[least]=nextJoint[k];}
        }
      }
      float sum=0;
      for (int k=0;k<4;++k) {
        Require(joint[k]<skin->joints_count && weight[k]>=0 && weight[k]<=1,"Invalid joint or weight");
        sum+=weight[k];
      }
      if (sum<=1e-8f && person) continue; // a person: it gets the bone that is nearest
      Require(sum>1e-8f,"Vertex has no skin weights");
      for (int k=0;k<4;++k) {
        stream[base+i].joint[k]=uint16_t(first+joint[k]);
        stream[base+i].weight[k]=uint16_t(std::round(weight[k]/sum*65535.f));
      }
    }
  }
};

#include "ClipImport.inl"
constexpr uint32_t skinMagic=0x324d5643;
void WriteRig(Bytes& bytes,const Skeleton& rig) {
  auto put=[&](const auto& v) {
    auto* p=reinterpret_cast<const uint8_t*>(&v);
    bytes.insert(bytes.end(),p,p+sizeof(v));
  };
  put(rig.scale);
  put(uint32_t(rig.nodes.size()));
  put(uint32_t(rig.joints.size()));
  for (auto& n:rig.nodes) {
    put(n.parent); put(n.local); put(uint32_t(n.name.size()));
    bytes.insert(bytes.end(),n.name.begin(),n.name.end());
  }
  for (auto& j:rig.joints) { put(j.node); put(j.inverseBind); }
  for (auto& v:rig.influences) put(v);
  WriteClips(rig,put,bytes);
}

void AttachRig(MeshData& mesh,std::shared_ptr<Skeleton> rig) {
  rig->source=std::move(mesh.vertices);
  std::vector<glm::mat4> palette;
  Require(rig->Palette({},palette) && rig->Apply(palette,mesh.vertices),"Invalid skeletal pose");
  mesh.skin=std::move(rig);
}

void ReadRig(MeshData& mesh,const Bytes& bytes,size_t at) {
  auto get=[&](auto& value) {
    Require(sizeof(value)<=bytes.size()-at,"Truncated rig");
    std::memcpy(&value,bytes.data()+at,sizeof(value));
    at+=sizeof(value);
  };
  auto rig=std::make_shared<Skeleton>();
  uint32_t nodes,joints;
  get(rig->scale); get(nodes); get(joints);
  Require(rig->scale>0 && rig->scale<=10000 && nodes<=Skeleton::maxNodes &&
          joints<=Skeleton::maxJoints && mesh.vertices.size()<=Skeleton::maxVertices,"Invalid rig size");
  rig->nodes.resize(nodes);
  rig->joints.resize(joints);
  for (auto& n:rig->nodes) {
    uint32_t len;
    get(n.parent); get(n.local); get(len);
    Require(len && len<=160 && len<=bytes.size()-at,"Invalid bone name");
    n.name.assign(reinterpret_cast<const char*>(bytes.data()+at),len);
    at+=len;
  }
  for (auto& j:rig->joints) { get(j.node); get(j.inverseBind); }
  rig->influences.resize(mesh.vertices.size());
  for (auto& v:rig->influences) get(v);
  ReadClips(*rig,get,bytes,at);
  Require(at==bytes.size(),"Unexpected rig data");
  AttachRig(mesh,rig);
}
