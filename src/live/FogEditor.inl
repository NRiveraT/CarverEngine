// Distances are easier to author than extinction coefficients.
namespace {
constexpr float halfLog=.69314718f;
bool FogDistance(const char* label,float& metres,float lo,float hi)
{
  ImGui::TextUnformatted(label);
  ImGui::SetNextItemWidth(-1);
  return ImGui::SliderFloat((std::string("##")+label).c_str(),&metres,lo,hi,"%.2f m",
      ImGuiSliderFlags_Logarithmic|ImGuiSliderFlags_AlwaysClamp);
}

void FogContrast(float& density,float start,glm::vec3 tint)
{
  float half=halfLog/std::max(density,.00001f);
  if (FogDistance("Distance to 50% contrast",half,.05f,2000.f)) density=halfLog/half;
  ImGui::SetItemTooltip("Distance through fog until contrast halves. Shorter means thicker.");
  auto p=ImGui::GetCursorScreenPos();
  auto* dl=ImGui::GetWindowDrawList();
  float width=ImGui::GetContentRegionAvail().x;
  float end=start+half*4;
  for (int i=0;i<80;i++) {
    float a=std::exp(-density*std::max(0.f,end*(i+.5f)/80-start));
    for (int row=0;row<2;row++) {
      glm::vec3 c=glm::mix(tint,glm::vec3(float(row)),a);
      dl->AddRectFilled({p.x+width*i/80,p.y+10*row},{p.x+width*(i+1)/80+1,p.y+10*row+10},
        ImGui::GetColorU32(ImVec4(c.r,c.g,c.b,1)));
    }
  }
  ImGui::Dummy({width,20});
  ImGui::TextDisabled("0 to %.1f m   |   Base contrast",end);
}

void MistDetails(FogZone& z)
{
  ImGui::InputText("Name",&z.name);
  ImGui::Checkbox("Enabled",&z.enabled);
  inspect::Inspect("transform",z.transform);
  z.transform=FogTransform(z.transform);
  ImGui::TextWrapped("Scale sets box dimensions in metres. Keep the floor inside the box and the ceiling above it.");
  ImGui::SeparatorText("Mist");
  ImGui::ColorEdit3("Tint",&z.tint.rgb.x);
  FogContrast(z.density,0,z.tint.rgb);
  ImGui::SliderFloat("Edge fade",&z.feather,.001f,.5f,"%.2f");
  ImGui::SetItemTooltip("How far the mist fades at the edges.");
  ImGui::Checkbox("Follow floor",&z.followFloor);
  ImGui::SetItemTooltip("Hug the highest static surface in the box. Turn off to fill the entire volume.");
  float rise=z.height*halfLog;
  if (z.followFloor && FogDistance("Rise to half density",rise,.01f,100.f)) z.height=rise/halfLog;
  ImGui::SeparatorText("Motion");
  ImGui::SliderFloat("Noise strength",&z.noise,0,1);
  ImGui::SetItemTooltip("Zero gives even mist. Increase for patches that drift with the wind.");
  float size=1/std::max(.001f,z.frequency);
  if (FogDistance("Noise patch size",size,.05f,100.f)) z.frequency=1/size;
  ImGui::DragFloat3("Wind XYZ",&z.wind.x,.01f,-100,100,"%.2f m/s");
  if (ImGui::Button("Still air")) z.wind={0,0,0};
}
}

FogZone* LiveEditor::SelectedFog(App& app)
{
  if (selection_.kind==Kind::Fog)
    for (auto& z:app.scene.render.fogZones) if (z.id==selection_.id) return &z;
  return nullptr;
}

void LiveEditor::AddFog(App& app,bool duplicate)
{
  auto& r=app.scene.render;
  if (r.fogZones.size()>=FogZone::limit) return;
  FogZone z;
  if (auto* original=SelectedFog(app); original && duplicate) {
    z=*original;
    z.transform.position.x+=1;
  } else z.transform.position=SpawnPoint(app)+glm::vec3(0,1,0);
  z.id=app.scene.NewId();
  z.name="Mist "+std::to_string(z.id);
  r.volumetricFog=true;
  r.fogZones.push_back(z);
  selection_={Kind::Fog,z.id};
  app.focusOwner=this;
}

void LiveEditor::FogControls(App& app)
{
  if (!ImGui::CollapsingHeader(ICON_LC_CLOUD_FOG "  Fog")) return;
  auto& r=app.scene.render;
  ImGui::PushID("fog");
  if (ImGui::Button("Clear haze")) { if (r.fogDensity>0) savedDensity_=r.fogDensity; r.fogDensity=0; }
  ImGui::SameLine();
  if (ImGui::Button("Cave haze")) {
    r.fogDensity=halfLog/45; r.fogFalloff=0; r.fogStart=2;
    r.fogColor.rgb={.12f,.16f,.19f};
  }
  ImGui::SameLine();
  if (ImGui::Button("Low mist")) {
    r.fogDensity=halfLog/9; r.fogFalloff=halfLog/1.5f; r.fogStart=0;
    r.fogBaseHeight=app.camera.position.y-1.6f;
    r.fogColor.rgb={.38f,.45f,.52f};
  }
  bool enabled=r.fogDensity>0;
  if (ImGui::Checkbox("Global haze",&enabled)) {
    if (!enabled) savedDensity_=r.fogDensity;
    r.fogDensity=enabled?savedDensity_:0;
  }
  if (enabled) {
    ImGui::ColorEdit3("Air tint",&r.fogColor.rgb.x);
    FogDistance("Fog starts from camera",r.fogStart,0,500);
    ImGui::SetItemTooltip("Distance from camera before global haze begins. Local volumes stay visible.");
    FogContrast(r.fogDensity,r.fogStart,r.fogColor.rgb);
    bool layered=r.fogFalloff>0;
    if (ImGui::Checkbox("Thin with height",&layered)) r.fogFalloff=layered?halfLog/3:0;
    if (layered) {
      ImGui::DragFloat("Base elevation",&r.fogBaseHeight,.05f,-100000,100000,"%.2f m");
      float rise=halfLog/r.fogFalloff;
      if (FogDistance("Rise to half density",rise,.07f,500)) r.fogFalloff=halfLog/rise;
      ImGui::SetItemTooltip("Height above the base where fog is half as thick.");
    }
    FogDistance("Fog distance for sky pixels",r.fogSkyDistance,0,5000);
    ImGui::SetItemTooltip("Zero keeps the sky clear unless volumetric fog is on.");
  }
  ImGui::SeparatorText("Light shafts and volumes");
  if (ImGui::Checkbox("Volumetric fog",&r.volumetricFog) && r.volumetricFog &&
      !enabled && r.fogZones.empty()) {
    r.fogDensity=halfLog/25;
    r.fogFalloff=0;
    r.fogStart=0;
  }
  if (r.volumetricFog) {
    if (ImGui::Button("Uniform volume preset")) {
      r.fogDensity=halfLog/15; r.fogFalloff=0; r.fogStart=0;
      r.fogColor.rgb={.24f,.30f,.37f};
      r.fogReach=60; r.sunShafts=.6f; r.localShafts=.5f; r.flashlightShafts=.5f;
    }
    if (!app.renderer.quality.volumetricFog)
      ImGui::TextWrapped("Volumetric fog is off in Render Settings.");
    else if (!app.renderer.fogDispatched && app.renderer.Stats().screenFogWarning)
      ImGui::TextWrapped("%s",app.renderer.Stats().screenFogWarning);
    else if (app.renderer.fogDispatched)
      ImGui::TextWrapped("Volume pass active. Sun shadows %s. %d local volumes, %d lights in fog.",app.renderer.fogSunActive?"active":"off",app.renderer.fogZoneCount,app.renderer.fogLampCount);
    else ImGui::TextWrapped("Volume pass inactive. Check Lit view and fog density.");
    if (r.fogFalloff>0 && (app.camera.position.y-r.fogBaseHeight)*r.fogFalloff>3)
      ImGui::TextWrapped("Camera above the mist. Disable Thin with height for uniform haze.");
    if (r.fogDensity<=0 && r.fogZones.empty()) ImGui::TextWrapped("Choose Cave haze or add a volume to see shafts.");
    if (app.renderer.FogUnsupported()) ImGui::TextWrapped("Volume format unavailable. Basic haze only.");
    ImGui::Checkbox("Screen-space scattering (High)",&r.screenSpaceFog);
    ImGui::SetItemTooltip("Improve light shafts at a higher rendering cost.");
    if (r.screenSpaceFog) {
      if (ImGui::Button("Reset high quality fog")) {
        r.fogSteps=8; r.fogHistoryWeight=.75f; r.adaptiveFog=true;
        r.fogReach=128; r.normalizedFog=true; r.nearSunShadows=true;
        r.sunShafts=r.localShafts=r.flashlightShafts=1.f;
        r.fogSunAnisotropy=.6f; r.fogLampAnisotropy=.3f;
      }
      ImGui::SetItemTooltip("Restore high quality defaults. Keep fog density, color and light brightness.");
      ImGui::SliderInt("Samples per ray",&r.fogSteps,4,64);
      ImGui::SetItemTooltip("More samples reduce noise and take longer to draw.");
    }
    ImGui::Checkbox("Refine shaft edges and bright lights",&r.adaptiveFog);
    ImGui::SetItemTooltip("Smooth jagged edges around light shafts.");
    ImGui::SliderFloat("History weight",&r.fogHistoryWeight,0,.95f);
    ImGui::SetItemTooltip("Higher values smooth noise but can leave trails. Zero uses this frame only.");
    ImGui::Checkbox("Normalize scattered light",&r.normalizedFog);
    ImGui::SetItemTooltip("Dim the glow around bright lights.");
    ImGui::Checkbox("Cascaded sun shadows",&r.nearSunShadows);
    ImGui::SetItemTooltip("Add detail to nearby sun shadows.");
    ImGui::Checkbox("Colored sunlight through glass",&r.coloredSun);
    ImGui::SetItemTooltip("Tint sunlight and fog behind glass.");
    if (r.screenSpaceFog && app.renderer.fogDispatched) {
      const auto rays=app.renderer.Stats().screenRays;
      if (app.renderer.screenFogActive) ImGui::TextDisabled("Screen-space fog   %d x %d rays",rays.x,rays.y);
      else if (auto warning=app.renderer.Stats().screenFogWarning) ImGui::TextWrapped("Using the fog grid. %s",warning);
      else ImGui::TextWrapped("Using the fog grid. Screen-space fog needs depth sampling and a compatible view.");
    }
    FogDistance("Volumetric render distance",r.fogReach,2,150);
    ImGui::SetItemTooltip("Shorter distances give nearby fog more detail.");
    ImGui::SliderFloat("Sun shafts",&r.sunShafts,0,5);
    ImGui::SliderFloat("Flashlight shafts",&r.flashlightShafts,0,5);
    ImGui::SliderFloat("Local light shafts",&r.localShafts,0,5);
    ImGui::SliderFloat("Sun forward scattering",&r.fogSunAnisotropy,0,.85f);
    ImGui::SetItemTooltip("Zero scatters evenly. Increase for a brighter glow looking toward the sun.");
    ImGui::SliderFloat("Lamp forward scattering",&r.fogLampAnisotropy,0,.85f);
    ImGui::SetItemTooltip("Increase to brighten lights pointing toward you.");
    ImGui::TextWrapped("Shafts need haze or a volume. Lights can illuminate fog even with shadows off.");
  }
  ImGui::BeginDisabled(r.fogZones.size()>=FogZone::limit);
  if (ImGui::Button("+ Add fog volume")) AddFog(app);
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::TextDisabled("%d / 4",int(r.fogZones.size()));
  for (auto& z:r.fogZones) {
    ImGui::PushID(int(z.id));
    if (ImGui::Selectable(z.name.c_str(),SelectedFog(app)==&z)) {
      selection_={Kind::Fog,z.id};
      app.focusOwner=this;
    }
    ImGui::PopID();
  }
  ImGui::PopID();
}
