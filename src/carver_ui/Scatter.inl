// Included by CarverEditor.cpp inside namespace cave.
void CarverEditor::DrawScatter(App& app,std::vector<DrawItem>& items)
{
  scatterDrawn_=scatterLimited_=0;
  const auto& rules=app.scene.scatter.rules;
  const auto sdf=mesher_.LastSdf();
  if (!sdf || rules.empty() || rules.size()>ScatterData::maxRules) return;
  scatterCache_.resize(rules.size());
  TerrainScatterDraw pass(app,items,scatterRanges_);
  bool refreshed=false;
  for (size_t i=0;i<rules.size();++i) {
    const auto& rule=rules[i];
    auto& cached=scatterCache_[i];
    if (!rule.enabled || !ValidScatter(rule)) continue;
    if (cached.surface.lock()!=sdf || cached.spawn!=app.scene.playerStart || cached.rule!=rule) {
      // Stagger regeneration across frames and never publish half a rule.
      if (refreshed || (app.CurrentMode()==Mode::Edit && (ImGui::IsAnyItemActive() || ImGui::IsMouseDown(0)))) continue;
      ScatterCache next;
      next.surface=sdf;
      next.spawn=app.scene.playerStart;
      next.rule=rule;
      next.error=carver::dressing::ScatterCells(rule,next.spawn,mesher_.Chunks(),builtLayout_.params.voxelSize,sdf->Land(),next.placements);
      cached=std::move(next);
      refreshed=true;
    }
    pass.Add(rule,cached.placements);
  }
  scatterDrawn_=pass.drawn;
  scatterLimited_=pass.limited;
}

void CarverEditor::ScatterControls(App& app)
{
  if (openScatter_) ImGui::SetNextItemOpen(true);
  const bool shown=ImGui::CollapsingHeader("Terrain scatter");
  if (std::exchange(openScatter_,false)) ImGui::SetScrollHereY(0);
  if (!shown) return;
  auto& rules=app.scene.scatter.rules;
  ImGui::TextWrapped("Decorative meshes follow the highest upward-facing surface within the altitude range. They have no collision.");
  ImGui::Text("%u visible    %u limited",scatterDrawn_,scatterLimited_);
  ImGui::BeginDisabled(rules.size()>=ScatterData::maxRules);
  if (ImGui::Button("Add scatter rule")) {
    auto& r=rules.emplace_back();
    const auto p=app.camera.Orthographic()?app.camera.orthoCenter:app.camera.position;
    r.center=glm::clamp(carver::dressing::ScatterXZ(p),-100000.f,100000.f);
    r.seed+=int(rules.size()-1)*97;
  }
  ImGui::EndDisabled();
  for (int i=0;i<int(rules.size());++i) {
    auto& r=rules[i];
    ImGui::PushID(i);
    ImGui::Checkbox("##enabled",&r.enabled);
    ImGui::SameLine();
    const bool open=ImGui::TreeNodeEx("scatter-rule",ImGuiTreeNodeFlags_DefaultOpen,
                                      "%d   %s",i+1,r.model.empty()?"Stone":r.model.c_str());
    if (!open) { ImGui::PopID(); continue; }
    if (ImGui::BeginCombo("Mesh",r.model.empty()?"Stone":r.model.c_str())) {
      if (ImGui::Selectable("Stone",r.model.empty())) {
        r.model.clear();
        r.modelId.clear();
        r.tint={.48f,.44f,.42f};
      }
      for (const auto& asset:app.scene.models) {
        if (!asset.Geometry() || asset.Geometry()->skin || asset.slots.empty() || asset.slots.size()>16 ||
            asset.Geometry()->indices.size()>ScatterData::maxIndices || asset.name.size()>256 || asset.assetId.size()>256) continue;
        ImGui::PushID(asset.revision.c_str());
        if (ImGui::Selectable(asset.name.c_str(),r.model==asset.name)) {
          r.model=asset.name;
          r.modelId=asset.assetId;
          r.tint=glm::vec3(1.f);
        }
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Choose a static mesh from this level with up to 16 material slots.");
    if (!r.model.empty() && !FindModel(app.scene,r.model)) ImGui::TextColored(ui::kWarning,"Missing mesh");
    MaterialPicker("Material",r.material,app.scene.materials,true);
    if (r.material.size()>256) { r.material.clear(); status_="Scatter material name is too long"; }
    ImGui::ColorEdit3("Tint",&r.tint.x,ImGuiColorEditFlags_NoInputs);
    ImGui::InputInt("Seed",&r.seed);
    auto number=[](const char* name,float& value,float step,float lo,float hi) {
      ImGui::DragFloat(name,&value,step,lo,hi,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    };
    ImGui::DragFloat2("Center XZ (m)",&r.center.x,.1f,-100000.f,100000.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::SmallButton("Center on camera"))
      r.center=glm::clamp(carver::dressing::ScatterXZ(app.camera.Orthographic()?app.camera.orthoCenter:app.camera.position),-100000.f,100000.f);
    number("Radius (m)",r.radius,.1f,.25f,512);
    number("Cell size (m)",r.spacing,.05f,.1f,64.f);
    ImGui::SetItemTooltip("One candidate per world cell. Centers stay at least half a cell apart.");
    ImGui::SliderFloat("Density",&r.density,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    auto range=[](const char* name,glm::vec2& limits,float step,float lo,float hi) {
      ImGui::DragFloatRange2(name,&limits.x,&limits.y,step,lo,hi,"%.2f","%.2f",ImGuiSliderFlags_AlwaysClamp);
    };
    range("Altitude (m)",r.altitude,.25f,-100000,100000);
    range("Slope (deg)",r.slope,.25f,0,90);
    range("Scale",r.scale,.01f,.01f,100);
    number("Height offset (m)",r.offset,.02f,-32.f,32.f);
    number("Path margin (m)",r.pathMargin,.1f,0,32);
    number("View distance (m)",r.distance,.25f,1,1024);
    ImGui::Checkbox("Follow surface normal",&r.align);
    ImGui::Checkbox("Only in painted areas",&r.paintedOnly);
    ImGui::SetItemTooltip("Start with an empty mask. Paint an area to enable it.");
    if (ImGui::Button(scatterPaint_==i?"Stop painting":"Paint mask")) {
      const bool stop=scatterPaint_==i;
      precisionEditor_->SetTool(app,stop?EditTool::Select:EditTool::Scatter);
      if (!stop) scatterPaint_=i;
    }
    if (scatterPaint_==i) {
      ImGui::SameLine();
      ImGui::Checkbox("Include",&scatterInclude_);
      number("Brush radius (m)",scatterRadius_,.1f,.1f,128);
      ImGui::SetItemTooltip("Press [ or ] to resize the brush.");
      ImGui::TextWrapped("Drag to paint. The last stroke wins. Esc ends it.");
    }
    if (!r.stamps.empty()) {
      ImGui::Text("Mask circles %zu / %zu",r.stamps.size(),ScatterData::maxStamps);
      if (ImGui::SmallButton("Remove last circle")) r.stamps.pop_back();
    }
    if (r.enabled && size_t(i)<scatterCache_.size() && !scatterCache_[i].error.empty()) ImGui::TextWrapped("%s",scatterCache_[i].error.c_str());
    if (!ValidScatter(r)) ImGui::TextColored(ui::kWarning,"Invalid size or range");
    const bool erase=ImGui::SmallButton("Remove rule");
    ImGui::TreePop();
    ImGui::PopID();
    if (erase) {
      scatterPaint_=-1;
      rules.erase(rules.begin()+i);
      break;
    }
  }
}

void CarverEditor::StartScatter(App& app)
{
  const auto& rules=app.scene.scatter.rules;
  scatterPaint_=0;
  for (int i=0;i<int(rules.size());++i) if (rules[i].enabled) { scatterPaint_=i; break; }
}

bool CarverEditor::PaintScatter(App& app)
{
  if (scatterPaint_<0) return false;
  auto& rules=app.scene.scatter.rules;
  if (!app.placing.empty() || painting || sculpt_.active) { scatterPaint_=-1; return false; }
  scatterPaint_=std::min(scatterPaint_,std::max(int(rules.size())-1,0));
  if (!app.CursorInView() || ImGui::GetIO().WantCaptureMouse || ImGui::IsMouseDown(1)) return true;
  if (app.LevelShortcuts()) ui::BrushResize(scatterRadius_,.1f,128.f);
  const auto sdf=mesher_.LastSdf();
  if (!sdf) return true;
  glm::vec3 origin,ray;
  app.CursorRay(origin,ray);
  float distance=0;
  if (!sdf->Raycast(origin,ray,app.camera.Orthographic()?app.camera.farZ:500.f,distance)) return true;
  const auto p=origin+ray*distance;
  if (!glm::all(glm::lessThanEqual(glm::abs(p),glm::vec3(100000.f)))) return true;
  auto normal=-sdf->Gradient(p,.03f);
  if (!(glm::length(normal)>.0001f)) return true;
  normal=glm::normalize(normal);
  Im3d::PushColor(scatterInclude_?Im3d::Color(.1f,1.f,.45f,1.f):Im3d::Color(1.f,.35f,.3f,1.f));
  Im3d::DrawCircle(I3(p+normal*.02f),I3(normal),scatterRadius_,48);
  Im3d::PopColor();
  if (!ImGui::IsMouseDown(0) || precisionEditor_->cancelled_) return true;
  app.clickConsumed=true;
  const auto ground=carver::dressing::ScatterXZ(p);
  const auto reaches=[&](const ScatterRule& r) { return glm::distance(r.center,ground)<=r.radius; };
  if (ImGui::IsMouseClicked(0) && (rules.empty() || !reaches(rules[scatterPaint_]))) {
    // A rule covers one circle of the level. The first stroke, and one outside that circle, go on in another rule for
    // the same thing (stones in a new level), which puts it only where you paint.
    ScatterRule next=rules.empty()?ScatterRule{}:rules[scatterPaint_];
    int found=-1;
    for (int i=0;i<int(rules.size());++i)
      if (rules[i].enabled && rules[i].paintedOnly && rules[i].model==next.model && rules[i].material==next.material && reaches(rules[i])) found=i;
    if (found<0) {
      if (rules.size()>=ScatterData::maxRules) {
        status_="This level has as many scatter rules as it can hold";
        return true;
      }
      next.stamps.clear();
      next.enabled=next.paintedOnly=true;
      next.center=ground;
      next.radius=30.f*next.spacing;  // what the limit of cells allows
      next.seed+=int(rules.size())*97;
      found=int(rules.size());
      rules.push_back(std::move(next));
    }
    scatterPaint_=found;
  }
  if (rules.empty()) return true;
  auto& rule=rules[scatterPaint_];
  if (rule.stamps.size()>=ScatterData::maxStamps) {status_="Scatter mask limit reached"; return true;}
  if (ImGui::IsMouseClicked(0) || rule.stamps.empty() ||
      glm::distance(rule.stamps.back().center,p)>scatterRadius_*.5f)
    rule.stamps.push_back({p,scatterRadius_,scatterInclude_});
  return true;
}
