// Carver in the live editor's panels: the cave in the Outliner (chambers,
// passages, shapes), the selection's Details, the cave's World Settings
// (generation, exterior) and its File menu items.
#include "CarverEditor.h"

#include <carver/Sdf.h>
#include <live/EditorUi.h>
#include <live/LiveEditor.h>
#include <live/Icons.h>
#include <live/Inspector.h>

#include <imgui.h>

#include <algorithm>

namespace cave {

using namespace carver;

void CarverEditor::OutlinerItems(App& app, OutlinerBuilder& out)
{
  const int count = static_cast<int>(layout_.chambers.size() + layout_.passages.size() + layout_.shapes.size());
  if (!out.BeginFolder(ICON_LC_MOUNTAIN, "Cave", count)) return;
  const bool focused = app.focusOwner == this;
  auto pick = [&](uint32_t id) {
    SelectElement(id);
    app.focusOwner = this;
  };
  if (out.BeginFolder(ICON_LC_FOLDER, "Chambers", static_cast<int>(layout_.chambers.size()))) {
    for (const Chamber& c : layout_.chambers)
      if (out.Row(ICON_LC_CIRCLE_DOT, c.name, "Chamber", focused && c.id == chamber_)) pick(c.id);
    out.EndFolder();
  }
  if (out.BeginFolder(ICON_LC_FOLDER, "Passages", static_cast<int>(layout_.passages.size()))) {
    for (const Passage& p : layout_.passages) {
      const bool branch = p.toAttach.kind == AttachKind::Passage || p.fromAttach.kind == AttachKind::Passage;
      if (out.Row(ICON_LC_SPLINE, p.name, branch ? "Branch" : "Passage", focused && p.id == passage_)) pick(p.id);
    }
    out.EndFolder();
  }
  if (out.BeginFolder(ICON_LC_FOLDER, "Shapes", static_cast<int>(layout_.shapes.size()))) {
    for (const Shape& s : layout_.shapes) {
      const char* type = s.terrain.kind==TerrainKind::Landmass ? "Landmass" :
                         s.terrain.kind==TerrainKind::SurfacePath ? "Surface Path" :
                         s.IsSmooth() ? "Smooth" : s.mode == ShapeMode::Fill ? "Additive" : "Subtractive";
      ImGui::BeginDisabled(!s.Editable());
      if (out.Row(ICON_LC_SHAPES, s.name, type, focused && s.id == shape_, s.mode == ShapeMode::Fill)) pick(s.id);
      ImGui::EndDisabled();
    }
    out.EndFolder();
  }
  out.EndFolder();
}

bool CarverEditor::DetailsPanel(App& app)
{
  if (app.focusOwner != this) return false;
  if (!SelectedChamber() && !SelectedPassage() && !SelectedShape()) return false;
  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
  ImGui::PushTextWrapPos(0.0f);
  OrderSection(app,layout_,shape_ ? LevelKey{LevelKind::Shape,shape_}:passage_ ? LevelKey{LevelKind::Passage,passage_}:LevelKey{LevelKind::Chamber,chamber_},status_);
  if (SelectedChamber()) ChamberSection(app);
  else if (SelectedPassage()) PassageSection(app);
  else ShapeSection(app);
  ImGui::PopTextWrapPos();
  ImGui::PopItemWidth();
  return true;
}

// One voxel size for all rock of the level. A click on a size only looks at it: what it costs is measured on this
// computer, on a sample of the level, before anything changes.
void CarverEditor::RockDensity(App& app)
{
  struct Choice { float size; const char* name; };
  static constexpr Choice choices[]={{1,"1 m"},{.5f,"50 cm"},{.25f,"25 cm"},{.125f,"12.5 cm"}};
  auto& now=layout_.params.voxelSize;
  auto& d=density_;
  if (d.wanted==now) d={};
  const auto name=[](float size) {
    char text[32];
    std::snprintf(text,sizeof text,size>=1 ? "%g m" : "%g cm",size>=1 ? size : size*100);
    return std::string(text);
  };
  ImGui::TextUnformatted("Density");
  ImGui::SetItemTooltip("The size of the voxels that all rock of this level is made of. Smaller shows finer breaks and costs more.");
  const float shown=d.wanted ? d.wanted : now;
  const float width=(ImGui::GetContentRegionAvail().x-3*ImGui::GetStyle().ItemInnerSpacing.x)/4;
  for (const auto& c:choices) {
    if (&c!=choices) ImGui::SameLine(0,ImGui::GetStyle().ItemInnerSpacing.x);
    const bool on=std::abs(shown-c.size)<1e-4f;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button,ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(c.name,{width,0})) { d={}; if (std::abs(now-c.size)>1e-4f) d.wanted=c.size; }
    if (on) ImGui::PopStyleColor();
  }
  if (coarser_>now)
    ImGui::TextColored(ui::kWarning,"At %s this level needs more than this computer allows. It is shown at %s. The level itself is unchanged.",
                       name(now).c_str(),name(coarser_).c_str());
  if (!d.wanted) {
    if (std::none_of(std::begin(choices),std::end(choices),[&](const Choice& c){return std::abs(now-c.size)<1e-4f;}))
      ImGui::TextDisabled("This level uses %s.",name(now).c_str());
    return;
  }
  const auto built=mesher_.Built();
  std::string stop=d.measured ? d.cost.error : "";
  if (d.measured && stop.empty() && app.gpu.memory.Available()) {
    // The old rock stays until the new one is there.
    const auto& card=app.gpu.memory.local;
    const uint64_t limit=card.budget-card.budget/10, left=card.used<limit ? limit-card.used : 0;
    if (d.cost.bytes+d.cost.bytes/4>left)
      stop="This rock needs "+std::to_string(d.cost.bytes>>20)+" MB of graphics memory and "+std::to_string(left>>20)+" MB are free. Choose a coarser density or make the rock smaller.";
  }
  const auto million=[](uint64_t n) {
    char text[32];
    if (n<10000) std::snprintf(text,sizeof text,"%llu",static_cast<unsigned long long>(n));
    else if (n<1000000) std::snprintf(text,sizeof text,"%.0f thousand",n*1e-3);
    else std::snprintf(text,sizeof text,"%.1f million",n*1e-6);
    return std::string(text);
  };
  const auto megabytes=[](size_t n) { char text[32]; std::snprintf(text,sizeof text,"%.1f MB",double(n)/(1<<20)); return std::string(text); };
  const auto time=[](double s) { char text[32]; std::snprintf(text,sizeof text,"%.1f s",s); return std::string(text); };
  if (ImGui::BeginTable("##Density forecast",3,ImGuiTableFlags_SizingStretchSame|ImGuiTableFlags_RowBg)) {
    const auto row=[&](const char* what,const std::string& a,const std::string& b,const char* help) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn(); ImGui::TextUnformatted(what);
      if (help) ImGui::SetItemTooltip("%s",help);
      ImGui::TableNextColumn(); ImGui::TextUnformatted(a.c_str());
      ImGui::TableNextColumn(); ImGui::TextUnformatted(b.c_str());
    };
    const bool has=d.measured && d.cost.triangles;
    const std::string wait=d.measured ? "-" : "measuring";
    row("","Now "+name(builtLayout_.params.voxelSize),"With "+name(d.wanted),nullptr);
    row("Triangles",million(built.triangles),has ? "about "+million(d.cost.triangles) : wait,"All rock of the level, near and far.");
    row("Memory",megabytes(built.bytes),has ? "about "+megabytes(d.cost.bytes) : wait,"The mesh of the rock. The graphics card holds a copy of it.");
    row("Build time",time(built.seconds),has ? "about "+time(d.cost.seconds) : wait,"All rock at once, on this computer. An edit only builds the part that it touches.");
    ImGui::EndTable();
  }
  if (!stop.empty()) ImGui::TextColored(ui::kWarning,"%s Nothing has changed.",stop.c_str());
  ImGui::BeginDisabled(!d.measured || !stop.empty());
  if (ImGui::Button("Apply density")) { now=d.wanted; coarser_=0; d={}; }
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("Builds all rock again. Ctrl+Z brings the old density back.");
  ImGui::SameLine();
  if (ImGui::Button("Cancel##density")) d={};
}

void CarverEditor::WorldSettings(App& app)
{
  LevelPlants(app);
  ScatterControls(app);
  if (ImGui::CollapsingHeader("Terrain materials")) {
    auto& library=app.scene.materials;
    auto& snow=library.snow;
    ImGui::PushID("Terrain materials");
    MaterialPicker("Rock",library.rock,library);
    ImGui::DragFloat("Material transition",&layout_.params.materialTransition,.025f,0.f,8.f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Soften the edges of terrain materials. Zero uses hard triangle edges.");
    ImGui::SliderFloat("Height contrast",&library.terrainContrast,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Raise stones through the blend and fill cracks first. Zero follows coverage alone.");
    if (layout_.params.materialTransition>0) {
      const auto& chunks=mesher_.Chunks();
      const auto hard=std::count_if(chunks.begin(),chunks.end(),[](const auto& entry){return entry.second.palette.overflow;});
      if (hard) ImGui::TextWrapped("%zu chunks use hard edges. Each chunk can blend two assigned materials over rock, cliff and snow.",size_t(hard));
    }
    auto& cliff=library.cliff;
    ImGui::Checkbox("Cliff faces",&cliff.enabled);
    ImGui::SetItemTooltip("Blend a second rock material onto steep faces. Painted or assigned surfaces keep their finish.");
    if (cliff.enabled) {
      ImGui::PushID("Cliff");
      MaterialPicker("Cliff",cliff.material,library);
      ImGui::TextWrapped("Leave the material empty to use layered stone. Choose a material to change the texture and scale.");
      ImGui::SliderFloat("Cliff slope",&cliff.slope,0,90,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("A cliff is steeper than this angle. Flat ground is zero degrees.");
      ImGui::SliderFloat("Slope transition",&cliff.slopeFade,1,90,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Widen the blend between ground and cliffs.");
      ImGui::SliderFloat("Weathering",&cliff.weathering,0,1,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Break up the boundary between rock, cliff and snow. Zero keeps a uniform boundary.");
      ImGui::PopID();
    }
    ImGui::Checkbox("Snow cover",&snow.enabled);
    ImGui::SetItemTooltip("Blend snow over unpainted rock. Painted areas and assigned surface materials keep their finish.");
    if (snow.enabled) {
      MaterialPicker("Snow",snow.material,library);
      ImGui::TextWrapped("Snow uses opaque triplanar projection. Leave the material empty for plain snow.");
      ImGui::DragFloat("Snow line",&snow.elevation,.25f,-100000.f,100000.f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("World height at the middle of the snow transition.");
      ImGui::DragFloat("Height transition",&snow.transition,.1f,.1f,5000.f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Vertical distance between bare ground and full cover.");
      ImGui::SliderFloat("Slope limit",&snow.slope,0,90,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Steeper surfaces collect less snow. A flat surface is zero degrees.");
      ImGui::SliderFloat("Slope transition",&snow.slopeFade,1,90,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Soften the change from snowy slopes to bare cliffs.");
    }
    ImGui::PopID();
  }
  if (ImGui::CollapsingHeader("Carver world",ImGuiTreeNodeFlags_DefaultOpen)) {
    RockDensity(app);
    if (ImGui::Button("Terrain Layers")) showLayers_ = true;
    int mode=int(layout_.background);
    const char* options[]={"Legacy (preserve layout)","Empty (finite solids)","Rock (solid)"};
    if (ImGui::Combo("Background",&mode,options,3)) {
      layout_.background=Background(mode);
      layout_.version=4;
      if (layout_.orderedShapes && layout_.background == Background::Legacy) {
        layout_.orderedShapes = false;
        layout_.EnableShapeOrder();
      }
    }
    if (mode==0) ImGui::TextWrapped("Changing the background can change the entire level.");
    if (mode==1) ImGui::TextWrapped("Build with landmasses and Additive brushes. Buried rooms cut existing rock. Exposed rooms add their own shell.");
    if (mode==2) ImGui::TextWrapped("Solid background. Subtractive brushes create rooms. Switch to Empty to see the outside of finite solids.");
    if (layout_.orderedShapes) {
      ImGui::TextWrapped("Carver brushes run in numbered Outliner order across folders.");
    } else {
      ImGui::TextWrapped("Legacy brush rules. Switching to Outliner order can change overlaps and floor blends.");
      if (ImGui::Button("Use Outliner order")) layout_.EnableShapeOrder();
    }
  }
  OldCutsSection(app,layout_);
  if (ImGui::CollapsingHeader("Cave Generation")) {
    ImGui::PushID("generation");
    auto& p=layout_.params;
    const auto& d=inspect::Defaults<CarverParams>();
    const auto row=[](const char* name,auto& value,const auto& usual) { ImGui::PushID(name); inspect::Inspect(name,value,usual); ImGui::PopID(); };
    row("blend",p.blend,d.blend);
    row("floorFillet",p.floorFillet,d.floorFillet);
    row("domeClearance",p.domeClearance,d.domeClearance);
    row("noiseAmp",p.noiseAmp,d.noiseAmp);
    row("noiseFreq",p.noiseFreq,d.noiseFreq);
    row("noiseOctaves",p.noiseOctaves,d.noiseOctaves);
    row("floorNoise",p.floorNoise,d.floorNoise);
    row("seed",p.seed,d.seed);
    row("simplify",p.simplify,d.simplify);
    if (p.simplify) {
      row("simplifyError",p.simplifyError,d.simplifyError);
      row("simplifyRegularize",p.simplifyRegularize,d.simplifyRegularize);
    }
    ImGui::PopID();
  }
  if (layout_.background!=Background::Empty && ImGui::CollapsingHeader("Cave Exterior")) ExteriorSettings();
}

void CarverEditor::FileMenuItems(App& app)
{
  if (ImGui::MenuItem(ICON_LC_FOLDER_OPEN "  Reload cave from file") && Load(app)) {
    chamber_ = passage_ = 0;
    footprintPoint_ = passagePoint_ = -1;
    SelectShape(0);
  }
  ImGui::SetItemTooltip("Back to the saved cave (clears the cave's undo steps)");
  if (ImGui::MenuItem(ICON_LC_ROTATE_CCW "  Reset cave to the spike layout")) layout_ = MakeSpikeLayout();
  ImGui::SetItemTooltip("Undoable");
}

// F: the camera looks at the selection from where it is, backing off to see
// it whole but staying in open space.
void CarverEditor::FocusSelection(App& app)
{
  glm::vec3 target;
  float size = 2.0f;
  if (const Chamber* c = SelectedChamber()) {
    target = c->pos + c->up * (0.4f * c->height);
    size = std::max(c->radius, c->height);
  } else if (const Passage* p = SelectedPassage()) {
    const auto& line = PathOf(*p).line;
    if (line.empty()) return;
    const CenterlineSample& mid = line[line.size() / 2];
    target = mid.p + mid.n * (0.5f * mid.height);
    size = std::max(mid.halfWidth * 2.0f, mid.height);
  } else if (const Shape* s = SelectedShape()) {
    auto it = shapeView_.find(s->id);
    if (it == shapeView_.end() || !it->second.valid) return;
    target = it->second.frame.origin;
    if (pathPoint_>=0 && pathPoint_<int(s->pathPoints.size())) target=PointWorld(*s,it->second.frame,pathPoint_);
    else if (s->IsTerrain()) {
      if (shapeSdf_ && shapeSdf_->Land()) if (auto* f=shapeSdf_->Land()->Find(s->id)) {
        target=.5f*(f->bounds.max+f->bounds.min);
        target.y=f->bounds.max.y;
        size=.5f*glm::length(f->bounds.max-f->bounds.min);
      }
    } else if (s->primitives.size()==1) target=it->second.frame.ToWorld(s->primitives[0].pos);
  } else {
    return;
  }
  if(app.camera.Orthographic()) {
    app.FrameOrtho(target-glm::vec3(size),target+glm::vec3(size));
    return;
  }
  glm::vec3 dir = target - app.camera.position;
  if (glm::length(dir) < 0.01f) dir = app.camera.Forward();
  dir = glm::normalize(dir);
  float back = std::clamp(size * 2.0f, 3.0f, std::max(25.0f, size * 1.2f));
  if (const auto sdf = mesher_.LastSdf()) {
    float t = 0.0f;
    if (sdf->Raycast(target, -dir, back, t)) back = std::max(t - 0.4f, 1.0f);
  }
  app.camera.position = target - dir * back;
  app.camera.pitchDeg = glm::degrees(std::asin(std::clamp(dir.y, -1.0f, 1.0f)));
  app.camera.yawDeg = glm::degrees(std::atan2(-dir.x, -dir.z));
}

}  // namespace cave
