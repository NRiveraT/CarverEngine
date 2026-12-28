// Docked single-asset preview. Reuse the actor palette evaluator and
// resident material previews without allocating another GPU viewport.
struct MeshPreview {
  std::string revision;
  JointPose pose;
  float time=0,zoom=1;
  glm::vec2 orbit{-12,24};
  bool playing=false;
  BodyMotion body;  // changes of move look as in Play

  void Draw(const ModelAsset& asset,const MeshData& mesh,MaterialLibrary& library,const JointPose* board=nullptr,Gpu* gpu=nullptr) {
    if (revision!=asset.revision) {
      *this=MeshPreview{};
      revision=asset.revision;
      if (mesh.skin) pose.clip=mesh.skin->clips.empty()?FirstMove(*mesh.skin):mesh.skin->clips.back().name;
    }
    if (board) pose=*board;
    else if (mesh.skin && !FirstMove(*mesh.skin).empty()) {
      if (ImGui::BeginCombo("Animation",pose.clip.empty()?"Rest pose":pose.clip.c_str())) {
        if (ImGui::Selectable("Rest pose",pose.clip.empty())) {pose.clip.clear();time=0;playing=false;}
        for (const auto& name:MovesOf(*mesh.skin))
          if (ImGui::Selectable(name.c_str(),pose.clip==name)) {
            pose.clip=name;
            time=0;
            playing=true;
          }
        ImGui::EndCombo();
      }
      if (auto* clip=mesh.skin->FindClip(pose.clip);clip && clip->duration>0) {
        if (ImGui::Button(playing?"Pause":"Play")) playing=!playing;
        if (playing) time=std::fmod(time+ImGui::GetIO().DeltaTime,clip->duration);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##time",&time,0,clip->duration,"%.3f s")) playing=false;
      }
    }
    ImVec2 p=ImGui::GetCursorScreenPos();
    float w=std::max(40.f,ImGui::GetContentRegionAvail().x);
    float h=std::clamp(ImGui::GetContentRegionAvail().y*.62f,160.f,620.f);
    ImGui::InvisibleButton("##orbit",{w,h});
    const auto& io=ImGui::GetIO();
    if (ImGui::IsItemActive()) {
      orbit.y+=io.MouseDelta.x*.5f;
      orbit.x=std::clamp(orbit.x+io.MouseDelta.y*.5f,-90.f,90.f);
    }
    if (ImGui::IsItemHovered()) {
      zoom=std::clamp(zoom*std::pow(1.15f,io.MouseWheel),.2f,8.f);
      if (ImGui::IsMouseDoubleClicked(0)) {zoom=1;orbit={-12,24};}
    }
    auto* dl=ImGui::GetWindowDrawList();
    ImVec2 end(p.x+w,p.y+h);
    dl->AddRectFilled(p,end,IM_COL32(19,26,34,255),5);
    if (!ImGui::IsItemVisible()) return;
    dl->PushClipRect(p,end,true);
    std::vector<glm::mat4> palette;
    if (!board) pose.loop=playing;
    if (board) body.Begin({glm::mat4(1),{},playing?ImGui::GetIO().DeltaTime:0.f});
    bool skin=mesh.skin && mesh.skin->Pose(pose,palette,time,nullptr,{},board && playing?&body:nullptr);
    glm::vec3 lo(1e10f),hi(-1e10f);
    for (auto& slot:asset.slots) {lo=glm::min(lo,slot.lo);hi=glm::max(hi,slot.hi);}
    auto rot=RotationMatrix({orbit.x,0,0})*RotationMatrix({0,orbit.y,0});
    float scale=.87f*zoom*std::min(w,h)/std::max(.001f,glm::length(hi-lo));
    if (gpu && skin && !asset.slots.empty()) {
      glm::mat4 vp(rot);
      vp[3]=glm::vec4(-rot*((lo+hi)*.5f),1);
      auto factors=glm::vec4(2*scale/w,2*scale/h,-.02f,1);
      for(int i=0;i<4;++i) vp[i]*=factors;
      vp[3].z+=.5f;
      if (auto* texture=gpu->PosePreview(ImGui::GetFrameCount(),asset,palette,vp,glm::mat4(rot),glm::vec4(.68f,.73f,.8f,1))) {
        dl->AddImage((ImTextureID)(intptr_t)texture,p,end);
        dl->PopClipRect();
        ImGui::TextDisabled("Drag to orbit    Wheel to zoom    Double-click to reset");
        return;
      }
    }
    struct Face { ImVec2 p[3]; float z; ImU32 color; };
    std::vector<Face> faces;
    size_t stride=3*((mesh.indices.size()+35999)/36000),offset=0;
    faces.reserve(12064);
    auto pages=library.Pages();
    for (auto& slot:asset.slots) {
      auto mat=library.Resolve(slot.material,glm::vec3(.65f),Projection::Authored,0,glm::mat4(1),*pages);
      for (size_t i=offset;i<offset+slot.count;i+=stride) {
        Face f{};
        glm::vec3 n(0);
        glm::vec2 uv(0);
        for (unsigned k=0;k<3;++k) {
          auto j=mesh.indices[i+k];
          Vertex v;
          if (!skin || !mesh.skin->Deform(j,palette,v)) v=mesh.vertices[j];
          auto q=rot*(v.position-(lo+hi)*.5f);
          n+=rot*v.normal;
          uv+=glm::unpackHalf2x16(v.texcoord);
          f.z+=q.z;
          f.p[k]={p.x+w*.5f+q.x*scale,p.y+h*.5f-q.y*scale};
        }
        float shade=.22f+.78f*std::max(0.f,glm::dot(n,glm::vec3(-.4f,.6f,.68f))/std::max(.001f,glm::length(n)));
        auto color=glm::vec3(mat.params.tint)*pages->Sample(mat.params.layers.x,uv/3.f);
        color=glm::sqrt(glm::clamp(color*shade,glm::vec3(.012f),glm::vec3(1)));
        f.color=ImGui::GetColorU32(ImVec4(color.x,color.y,color.z,1));
        faces.push_back(f);
      }
      offset+=slot.count;
    }
    std::sort(faces.begin(),faces.end(),[](auto& a,auto& b){return a.z<b.z;});
    auto flags=dl->Flags;
    dl->Flags&=~ImDrawListFlags_AntiAliasedFill;
    for (auto& f:faces) dl->AddTriangleFilled(f.p[0],f.p[1],f.p[2],f.color);
    dl->Flags=flags;
    dl->PopClipRect();
    ImGui::TextDisabled("Drag to orbit    Wheel to zoom    Double-click to reset");
  }
};
