// Included by LiveEditor.cpp. Preview uses the resident CPU pages and
// adds no render target, sampler or shader variant to the scene.
static void CreateInstance(MaterialLibrary& library,SurfaceMaterial& base)
{
  if (base.assetId.empty()) base.assetId=NewContentId();
  auto copy=library.Effective(base);
  copy.parentId=base.assetId;
  copy.overrides.clear();
  auto& instance=NewMaterial(library,base.name+" instance");
  copy.name=instance.name;
  copy.assetId=instance.assetId;
  instance=std::move(copy);
  Surfaces().status="Check a property to override it. Uncheck to follow the parent.";
}

static void SurfacePreview(MaterialLibrary& library,const SurfaceMaterial& m)
{
  if (!ImGui::CollapsingHeader("Preview",ImGuiTreeNodeFlags_DefaultOpen)) return;
  static bool flat=false;
  static float angle=-.7f;
  if (ImGui::RadioButton("Sphere",!flat)) flat=false;
  ImGui::SameLine();
  if (ImGui::RadioButton("Plane",flat)) flat=true;
  ImGui::SameLine();
  if (ImGui::SmallButton("Reset light")) angle=-.7f;
  auto pages=library.Pages();
  const auto material=library.Resolve(m.name,{1,1,1},Projection::Authored,0,glm::mat4(1),*pages);
  const auto& p=material.params;
  auto size=std::min(248.f,ImGui::GetContentRegionAvail().x);
  if (size<32) return;
  auto origin=ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##relight",{size,size});
  if (ImGui::IsItemActive()) angle+=ImGui::GetIO().MouseDelta.x*.02f;
  ImGui::SetItemTooltip("Drag to rotate the preview light.");
  constexpr int side=88;
  static ImU32 pixels[side*side];
  static std::string last;
  static std::weak_ptr<const TexturePages> previous;
  std::string key(reinterpret_cast<const char*>(&material),sizeof(material));
  key+=std::to_string(angle)+(flat ? "plane" : "ball");
  if (last!=key || previous.lock()!=pages) {
    last=key;
    previous=pages;
    const auto light=glm::normalize(glm::vec3(std::sin(angle),.75f,std::cos(angle)));
    const auto halfway=glm::normalize(light+glm::vec3(0,0,1));
    for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
      glm::vec2 q=((glm::vec2(x,y)+.5f)/float(side)-.5f)*2.24f;
      q.y=-q.y;
      glm::vec3 color(((x/8+y/8)%2) ? .105f : .065f);
      float r2=glm::dot(q,q);
      if (flat || r2<=1) {
        glm::vec3 n=flat ? glm::vec3(0,0,1) : glm::vec3(q,std::sqrt(1-r2));
        glm::vec2 uv=flat ? glm::vec2(x,y)/float(side) :
          glm::vec2(.5f+std::atan2(n.x,n.z)/6.283185f,.5f-std::asin(n.y)/3.141593f);
        auto response=material.Evaluate(*pages,flat ? glm::vec3(q,0) : n,n,uv);
        float c=std::cos(p.uv.y),s=std::sin(p.uv.y);
        uv=glm::mat2(c,s,-s,c)*uv*p.uv.x+glm::vec2(p.uv.z,p.uv.w);
        if (p.layers.y>=0) {
          auto detail=pages->Sample(p.layers.y,uv)*2.f-1.f;
          auto tangent=glm::normalize(glm::vec3(n.z,0,-n.x));
          n=glm::normalize(n+p.pbr.z*(detail.x*tangent+detail.y*glm::cross(n,tangent)));
        }
        auto orm=pages->Sample(p.layers.z,uv);
        float rough=std::clamp(p.pbr.x*orm.y,.045f,1.f);
        float metal=p.pbr.y*orm.z;
        float nl=std::max(0.f,glm::dot(n,light));
        float nh=std::max(0.f,glm::dot(n,halfway));
        float a=rough*rough;
        float d=nh*nh*(a*a-1)+1;
        float spec=a*a/std::max(.00001f,3.14159f*d*d);
        auto f0=glm::mix(glm::vec3(.04f),glm::vec3(p.tint)*pages->Sample(p.layers.x,uv),metal);
        auto lit=response.diffuse*(.22f+nl)+response.emission+f0*(.18f+.4f*spec*nl);
        float alpha=p.variation.w<0 ? p.tint.a*pages->SampleRGBA(p.layers.x,uv).a : p.tint.a;
        if (response.covered) color=glm::mix(color,lit,p.variation.w>=1 ? 1.f : alpha);
      }
      color=glm::pow(glm::max(color,glm::vec3(0))/(1.f+glm::max(color,glm::vec3(0))),glm::vec3(1.f/2.2f));
      pixels[y*side+x]=IM_COL32(int(color.r*255),int(color.g*255),int(color.b*255),255);
    }
  }
  if (!ImGui::IsItemVisible()) return;
  auto* draw=ImGui::GetWindowDrawList();
  float step=size/side;
  for (int y=0;y<side;++y) for (int x=0;x<side;++x)
    draw->AddRectFilled({origin.x+x*step,origin.y+y*step},
                        {origin.x+(x+1)*step,origin.y+(y+1)*step},pixels[y*side+x]);
}

static void MaterialFields(MaterialLibrary& library,SurfaceMaterial& m)
{
  std::string issue;
  auto effective=library.Effective(m,&issue);
  bool child=!m.parentId.empty();
  if (child) {
    auto* parent=library.Parent(m.parentId);
    if (ImGui::BeginCombo("Parent",parent ? parent->name.c_str() : "Missing parent")) {
      for (auto& candidate:library.entries) {
        if (candidate.assetId.empty() || candidate.assetId==m.assetId) continue;
        auto trial=m;
        trial.parentId=candidate.assetId;
        std::string invalid;
        library.Effective(trial,&invalid);
        if (invalid.empty() && ImGui::Selectable(candidate.name.c_str(),parent==&candidate)) {
          m.parentId=trial.parentId;
          effective=library.Effective(m,&issue);
        }
      }
      ImGui::EndCombo();
    }
    if (!issue.empty()) ImGui::TextColored(ui::kWarning,"%s",issue.c_str());
    if (ImGui::Button("Detach and keep values")) {
      m=effective;
      m.parentId.clear();
      m.overrides.clear();
      child=false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset overrides")) {
      m.overrides.clear();
      effective=library.Effective(m);
    }
  }
  SurfacePreview(library,m);
  if (child) ImGui::TextDisabled("Checked fields override the parent");
  auto field=[&](const char* key,auto member) {
    ImGui::PushID(key);
    bool local=!child || m.Overrides(key);
    if (child) {
      if (ImGui::Checkbox("##override",&local)) {
        if (local) m.*member=effective.*member;
        m.SetOverride(key,local);
        effective=library.Effective(m);
      }
      if (std::string_view(key)=="emissionStrength") ImGui::SetItemTooltip("Set brightness for this instance.");
      else ImGui::SetItemTooltip("Override %s on this instance",key);
      ImGui::SameLine();
    }
    ImGui::BeginDisabled(!local);
    auto& value=(local ? m : effective).*member;
    using T=std::decay_t<decltype(value)>;
    if constexpr (std::is_same_v<T,std::string>) MapInput(ui::Label(key),value);
    else if constexpr (std::is_same_v<T,float>) {
      std::string_view name=key;
      if (name=="alphaCutoff" || name=="opacity" || name=="roughness" || name=="metallic" || name=="macroVariation")
        ImGui::SliderFloat(ui::Label(key),&value,0,1);
      else if (name=="emissionStrength")
        ImGui::SliderFloat(ui::Label("Emissive strength"),&value,0.f,SurfaceMaterial::maxEmissionStrength,
                           "%.3fx",ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
      else if (name=="reliefCm")
        ImGui::SliderFloat(ui::Label("Relief depth"),&value,0,12,"%.1f cm",ImGuiSliderFlags_AlwaysClamp);
      else if (name=="occlusionStrength") {
        bool detect=value<0;
        if (ImGui::Checkbox("Detect unused red channel",&detect)) value=detect ? -1.f : 1.f;
        if (!detect) ImGui::SliderFloat("Occlusion",&value,0,1);
      } else inspect::Inspect(key,value);
    } else inspect::Inspect(key,value);
    ImGui::EndDisabled();
    ImGui::PopID();
  };
#define MATERIAL_FIELD(key) field(#key,&SurfaceMaterial::key)
  ImGui::SeparatorText("Terrain relief");
  MATERIAL_FIELD(displacement);
  ImGui::SetItemTooltip("Allow height displacement and parallax on opaque terrain. Turning this off keeps the depth and normal map.");
  MATERIAL_FIELD(reliefCm);
  ImGui::SetItemTooltip("Depth in centimetres. Zero keeps the surface flat.");
  if (effective.displacement) {
    if (!((effective.ormHeight && !effective.ormMap.empty()) ||
          (effective.geology!=Geology::Off && effective.ormMap.empty())))
      ImGui::TextWrapped("Relief needs a packed height map or generated stone under Texture maps.");
    else if (effective.alphaMask || effective.textureOpacity || effective.opacity<1 ||
             (effective.projection!=Projection::Auto && effective.projection!=Projection::Triplanar))
      ImGui::TextWrapped("Relief needs opaque terrain with Auto or Triplanar mapping.");
    else if (effective.reliefCm<=0) ImGui::TextDisabled("Set a depth above zero to see relief.");
  }
  ImGui::SeparatorText("Surface");
  MATERIAL_FIELD(baseColor);
  MATERIAL_FIELD(opacity);
  MATERIAL_FIELD(alphaMask);
  if (effective.alphaMask) { MATERIAL_FIELD(alphaCutoff); }
  else { MATERIAL_FIELD(textureOpacity); }
  MATERIAL_FIELD(roughness);
  MATERIAL_FIELD(metallic);
  MATERIAL_FIELD(emission);
  ImGui::SetItemTooltip("Black turns emission off. White keeps the colors of the emission map.");
  MATERIAL_FIELD(emissionStrength);
  ImGui::SetItemTooltip("Multiplies the emission color and map. Set to 0 to turn it off or 1 for the original brightness.");
  if (ImGui::CollapsingHeader("Texture maps",ImGuiTreeNodeFlags_DefaultOpen)) {
    MATERIAL_FIELD(geology);
    ImGui::SetItemTooltip("Generate rock color, normals, roughness and occlusion. Each map you supply replaces that channel.");
    if (effective.geology!=Geology::Off)
      ImGui::TextWrapped("Set the stone size under Projection and tiling. Macro variation breaks up repetition on triplanar rock.");
    MATERIAL_FIELD(baseMap);
    MATERIAL_FIELD(normalMap);
    MATERIAL_FIELD(normalStrength);
    MATERIAL_FIELD(ormMap);
    MATERIAL_FIELD(ormHeight);
    ImGui::SetItemTooltip("Use the packed map alpha for terrain height. White marks peaks and black marks cracks.");
    MATERIAL_FIELD(occlusionStrength);
    MATERIAL_FIELD(emissionMap);
  }
  if (ImGui::CollapsingHeader("Projection and tiling")) {
    MATERIAL_FIELD(projection);
    MATERIAL_FIELD(tilesPerMeter);
    MATERIAL_FIELD(offsetU);
    MATERIAL_FIELD(offsetV);
    MATERIAL_FIELD(rotationDeg);
  }
  if (ImGui::CollapsingHeader("Slope and dampness")) {
    MATERIAL_FIELD(floorTint);
    MATERIAL_FIELD(floorSlope);
    MATERIAL_FIELD(dampTint);
    MATERIAL_FIELD(dampHeight);
    MATERIAL_FIELD(dampFalloff);
    MATERIAL_FIELD(macroVariation);
  }
#undef MATERIAL_FIELD
}
