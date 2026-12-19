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
  ImGui::SetItemTooltip("Fraction of the box width on each edge.");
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
      ImGui::SetItemTooltip("Rise above the base where density halves.");
    }
    FogDistance("Fog distance for sky pixels",r.fogSkyDistance,0,5000);
    ImGui::SetItemTooltip("At zero, clear sky in basic mode or shaft range in volumetric mode.");
  }
  ImGui::SeparatorText("Light shafts and volumes");
  if (ImGui::Checkbox("Volumetric fog",&r.volumetricFog) && r.volumetricFog &&
      !enabled && r.fogZones.empty()) {
    r.fogDensity=halfLog/25;
    r.fogFalloff=0;
    r.fogStart=0;
  }
  if (r.volumetricFog) {
    ImGui::TextUnformatted("Volumetric lighting preview");
    ImGui::SetNextItemWidth(-1);
    ImGui::Combo("##fogView",&app.renderer.fogView,"Final lighting\0Fog opacity\0Sun scattering only\0Local scattering only\0Sun visibility through fog\0Compare sun shadows (left off / right on)\0Compare compute and mesh depth\0");
    ImGui::SetItemTooltip("Lit view. Visibility shows sunlit fog in green and shadowed fog in red. Clear air is black.");
    if (ImGui::Button("Uniform volume preset")) {
      r.fogDensity=halfLog/15; r.fogFalloff=0; r.fogStart=0;
      r.fogColor.rgb={.24f,.30f,.37f};
      r.fogReach=60; r.sunShafts=.6f; r.localShafts=.5f; r.flashlightShafts=.5f;
    }
    if (app.renderer.fogView==6) {
      FogDistance("Air sample distance",app.renderer.fogCheckDistance,.1f,150.f);
      ImGui::TextWrapped("Raw depth on mesh pixels. Magenta = disagreement, green = lit, red = blocked, amber = clear depth, blue = outside map or sun disabled. Sky is black.");
    }
    if (app.renderer.fogView==5)
      ImGui::TextWrapped("Left half ignores sun blockers in fog. Right half samples the shadow map. Surface shadows stay on both sides.");
    if (app.renderer.fogDispatched)
      ImGui::TextWrapped("Volume pass active. Sun shadows %s. %d local volumes, %d shadowed lamps.",app.renderer.fogSunActive?"active":"off",app.renderer.fogZoneCount,app.renderer.fogLampCount);
    else ImGui::TextWrapped("Volume pass inactive. Check Lit view and fog density.");
    if (r.fogFalloff>0 && (app.camera.position.y-r.fogBaseHeight)*r.fogFalloff>3)
      ImGui::TextWrapped("Camera above the mist. Disable Thin with height for uniform haze.");
    if (r.fogDensity<=0 && r.fogZones.empty()) ImGui::TextWrapped("Choose Cave haze or add a volume to see shafts.");
    if (app.renderer.FogUnsupported()) ImGui::TextWrapped("Volume format unavailable. Basic haze only.");
    ImGui::Checkbox("Screen-space scattering (High)",&r.screenSpaceFog);
    ImGui::SetItemTooltip("Half-resolution rays, temporal filtering and depth-aware edges. Turn off for the lighter 64-slice volume.");
    if (r.screenSpaceFog) {
      if (ImGui::Button("GameEngine High settings")) {
        r.fogSteps=8; r.fogHistoryWeight=.75f; r.adaptiveFog=true;
        r.fogReach=128; r.normalizedFog=true; r.nearSunShadows=true;
        r.sunShafts=r.localShafts=r.flashlightShafts=1.f;
        r.fogSunAnisotropy=.6f; r.fogLampAnisotropy=.3f;
      }
      ImGui::SetItemTooltip("Use GameEngine's integration defaults. Preserves level density, tint, and light intensities.");
      ImGui::SliderInt("Samples per ray",&r.fogSteps,4,64);
      ImGui::SetItemTooltip("8 for laptops. More samples reduce noise but increase GPU work.");
    }
    ImGui::Checkbox("Refine shaft edges and bright lights",&r.adaptiveFog);
    ImGui::SetItemTooltip("Resolve sun visibility changes inside volume slices. High also adds up to eight transition probes per ray.");
    ImGui::SliderFloat("History weight",&r.fogHistoryWeight,0,.95f);
    ImGui::SetItemTooltip("Higher values smooth noise but can leave trails. Zero uses this frame only.");
    ImGui::Checkbox("Normalize scattered light",&r.normalizedFog);
    ImGui::SetItemTooltip("GameEngine phase normalization. Reduces direct scattering by a factor of 4 pi.");
    ImGui::Checkbox("Cascaded sun shadows",&r.nearSunShadows);
    ImGui::SetItemTooltip("Adds snapped near and middle maps when they improve on the scene map.");
    ImGui::Checkbox("Colored sunlight through glass",&r.coloredSun);
    ImGui::SetItemTooltip("Tint direct sun and fog behind the first pane. Up to 6 MiB for the two shadow tiles.");
    if (r.screenSpaceFog) ImGui::TextDisabled("%s",app.renderer.screenFogActive ?
      "High / depth-aware scattering" : "High inactive / check Lit mode, depth support and viewport size (max 1920 x 1080)");
    FogDistance("Volumetric render distance",r.fogReach,2,150);
    ImGui::SetItemTooltip("%s",r.screenSpaceFog ? "Shorter range concentrates the ray samples nearby." : "Shorter range concentrates the 64 logarithmic depth slices nearby.");
    ImGui::SliderFloat("Sun shafts",&r.sunShafts,0,5);
    ImGui::SliderFloat("Flashlight shafts",&r.flashlightShafts,0,5);
    ImGui::SliderFloat("Local light shafts",&r.localShafts,0,5);
    ImGui::SliderFloat("Sun forward scattering",&r.fogSunAnisotropy,0,.85f);
    ImGui::SetItemTooltip("Zero scatters evenly. Increase for a brighter glow looking toward the sun.");
    ImGui::SliderFloat("Lamp forward scattering",&r.fogLampAnisotropy,0,.85f);
    ImGui::SetItemTooltip("Higher values concentrate haze around lights facing you and dim beams pointing away.");
    ImGui::TextWrapped("Shafts need haze or a volume. Up to 12 lights per fog cell, player first. Lights with shadows disabled also scatter.");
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
