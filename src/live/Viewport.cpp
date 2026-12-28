// The card at the top right of the level: camera, view mode, what is shown and
// snapping. The settings (App::view) are kept in imgui.ini.
#include "LiveEditor.h"
#include <carver_ui/CarverEditor.h>

#include <live/EditorUi.h>
#include <live/Icons.h>

#include <im3d.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace cave {

namespace {

const char* ModeName(ViewMode m)
{
  switch (m) {
  default: break;
  case ViewMode::Lit: return "Lit";
  case ViewMode::Unlit: return "Unlit";
  case ViewMode::Wireframe: return "Wireframe";
  case ViewMode::LitWireframe: return "Lit Wireframe";
  case ViewMode::ChunkColors: return "Chunk Colors";
  case ViewMode::SunContact: return "Sun Single Tap";
  case ViewMode::SunDepthGap: return "Sun Depth Gap";
  case ViewMode::FaceSides: return "Face Sides";
  case ViewMode::RawSunShadow: return "Sun PCSS";
  case ViewMode::BakedSun: return "Baked Sun";
  case ViewMode::SunVisibility: return "Sun Visibility";
  case ViewMode::SurfelLighting: return "Surfel Lighting";
  case ViewMode::ProbeLighting: return "Probe Lighting";
  case ViewMode::Surfels: return "Surfels";
  case ViewMode::LightingProbes: return "Lighting Probes";
  case ViewMode::SkyVisibility: return "Sky Visibility";
  }
  if(auto* d=DiagnosticFor(m)) return d->label;
  return "?";
}

const char* ModeIcon(ViewMode m)
{
  switch (m) {
  default: break;
  case ViewMode::Lit: return ICON_LC_SUN;
  case ViewMode::Unlit: return ICON_LC_CIRCLE_DOT;
  case ViewMode::Wireframe: return ICON_LC_GRID_3X3;
  case ViewMode::LitWireframe: return ICON_LC_LAYERS;
  case ViewMode::ChunkColors: return ICON_LC_BOX;
  case ViewMode::SunContact:
  case ViewMode::SunDepthGap:
  case ViewMode::FaceSides:
  case ViewMode::RawSunShadow:
  case ViewMode::BakedSun:
  case ViewMode::SunVisibility: return ICON_LC_SCAN_EYE;
  case ViewMode::SurfelLighting: return ICON_LC_LAYERS;
  case ViewMode::ProbeLighting: return ICON_LC_CLOUD_SUN;
  case ViewMode::Surfels: return ICON_LC_LAYERS;
  case ViewMode::LightingProbes: return ICON_LC_CIRCLE_DOT;
  case ViewMode::SkyVisibility: return ICON_LC_CLOUD_SUN;
  }
  return ICON_LC_SCAN_EYE;
}

// A checkbox menu row that keeps its popup open (several flags in a row).
void ShowItem(const char* label, bool* v, const char* tip = nullptr)
{
  ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
  ImGui::MenuItem(label, nullptr, v);
  ImGui::PopItemFlag();
  if (tip) ImGui::SetItemTooltip("%s", tip);
}

// A toolbar menu opens under its button (the last item), not at the mouse.
bool BeginToolbarPopup(const char* id, float width = 0)
{
  if (!ImGui::IsPopupOpen(id)) return false;
  ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + ImGui::GetFontSize() * 0.7f), ImGuiCond_Appearing);
  if (width > 0) ImGui::SetNextWindowSize(ImVec2(width, 0));
  return ImGui::BeginPopup(id);
}

// imgui.ini: one [CaveViewport][Settings] section with App::view as JSON.
void* SettingsOpen(ImGuiContext*, ImGuiSettingsHandler* h, const char* name)
{
  return std::strcmp(name, "Settings") == 0 ? h->UserData : nullptr;
}

void SettingsReadLine(ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line)
{
  if (std::strncmp(line, "Json=", 5) != 0) return;
  const json j = json::parse(line + 5, nullptr, false);
  if (!j.is_discarded()) j.get_to(static_cast<App*>(entry)->view);
}

void SettingsWriteAll(ImGuiContext*, ImGuiSettingsHandler* h, ImGuiTextBuffer* out)
{
  const App* app = static_cast<const App*>(h->UserData);
  out->appendf("[%s][Settings]\nJson=%s\n\n", h->TypeName, json(app->view).dump().c_str());
}

}  // namespace

void LiveEditor::RegisterViewSettings(App& app)
{
  ImGuiSettingsHandler h;
  h.TypeName = "CaveViewport";
  h.TypeHash = ImHashStr("CaveViewport");
  h.ReadOpenFn = SettingsOpen;
  h.ReadLineFn = SettingsReadLine;
  h.WriteAllFn = SettingsWriteAll;
  h.UserData = &app;
  ImGui::AddSettingsHandler(&h);
}

void LiveEditor::PrecisionMenu(App& app)
{
  auto& p=precision_;
  auto start=[&](PrecisionState::Tool tool) {
    SetTool(app,EditTool::Select);
    p.tool=tool;
    p.count=0;
  };
  ImGui::SeparatorText("Workplane");
  if (ImGui::MenuItem("Automatic",nullptr,p.plane==0)) {
    p.plane=0;
    p.origin={};
    p.axes=glm::mat3(1);
    p.tool=PrecisionState::None;
    p.count=0;
  }
  ImGui::SetItemTooltip("Place on surfaces in perspective or draw in the current orthographic view.");
  const char* labels[]={"XZ   Floor","XY   Front","YZ   Side"};
  for (int i=0;i<3;++i) {
    if (i) ImGui::SameLine();
    if (ImGui::SmallButton(labels[i])) {
      p.plane=i+1;
      p.tool=PrecisionState::None;
      p.count=0;
      const glm::vec3 x(1,0,0), y(0,1,0), z(0,0,1);
      p.axes=i==0 ? glm::mat3(1) : i==1 ? glm::mat3(x,z,-y) : glm::mat3(-z,x,-y);
    }
  }
  if (ImGui::MenuItem("Pick a face",nullptr,p.tool==PrecisionState::PickPlane)) start(PrecisionState::PickPlane);
  ImGui::SetItemTooltip("Click a face to set the origin and direction for new shapes.");
  if (p.plane) {
    ImGui::TextDisabled("%s", p.plane==4?"Picked face":labels[p.plane-1]);
    ImGui::SetNextItemWidth(236.f);
    auto origin=p.origin;
    if (ImGui::DragFloat3("Origin (m)",&origin.x,.01f,-100000.f,100000.f,"%.3f",ImGuiSliderFlags_AlwaysClamp)
        && glm::all(glm::lessThanEqual(glm::abs(origin),glm::vec3(100000.f)))) p.origin=origin;
    if (ImGui::SmallButton("Reset origin")) p.origin={};
  }
  ImGui::Checkbox("Show workplane grid",&p.showGrid);
  ImGui::SeparatorText("Measure");
  if (ImGui::MenuItem("Distance, height and slope")) start(PrecisionState::Distance);
  if (ImGui::MenuItem("Angle through three points")) start(PrecisionState::Angle);
  if (ImGui::MenuItem("Clear measurement",nullptr,false,p.count>0 || p.tool!=PrecisionState::None)) {
    p.tool=PrecisionState::None;
    p.count=0;
  }
  ImGui::TextDisabled("Snap to: corners, edges and faces, one menu up.");
}

void LiveEditor::ViewportToolbar(App& app)
{
  // Changed settings go to imgui.ini with the panel layout.
  std::string state = json(app.view).dump();
  if (state != viewState_) {
    if (!viewState_.empty()) ImGui::MarkIniSettingsDirty();
    viewState_ = std::move(state);
  }

  ViewportSettings& v = app.view;
  // Automated captures: --carver-debug menu:<show|viewmode|options|snap> opens one menu.
  auto debugOpen = [&](const char* name) {
    const std::string& d = app.options.carverDebug;
    const std::string word = std::string("menu:") + name;
    if (frame_ == 5 && d.find(word) != std::string::npos) ImGui::OpenPopup((std::string("##") + name).c_str());
  };
  ++frame_;

  const float unit = ImGui::GetFontSize(), edge = std::floor(unit * 0.9f);
  const bool names = viewRectPoints_.z >= unit * 62.0f;  // a narrow view shows icons only
  const auto button = [&](const char* name, const char* icon, const std::string& text, const char* tip, bool active = false) {
    const std::string words = text + "  " ICON_LC_CHEVRON_DOWN;
    const bool pressed = ui::BarButton({.name = name, .icon = names ? nullptr : icon, .text = names ? words.c_str() : nullptr, .tip = tip, .active = active});
    return pressed;
  };
  if (ui::BeginCard("##viewcard", ImVec2(viewRectPoints_.x + viewRectPoints_.z - edge, viewRectPoints_.y + edge), ImVec2(1, 0))) {
    const char* views[]={"Perspective","Top","Front","Side"};
    auto& camera=app.camera;
    if (button("View", ICON_LC_VIDEO, views[int(camera.projectionMode)], "Camera: view from the top or a side, field of view, speed", camera.Orthographic()))
      ImGui::OpenPopup("##options");
    debugOpen("options");
    if (BeginToolbarPopup("##options", unit * 20)) {
      int projection=int(camera.projectionMode);
      if (ImGui::Combo(ui::Label("View from"),&projection,views,4)) app.SetCameraView(CameraView(projection));
      if (camera.Orthographic()) {
        ImGui::TextDisabled("Right-drag to pan. Scroll to zoom.");
        ImGui::Checkbox("Section",&camera.sectionEnabled);
        ImGui::SetItemTooltip("Hide surfaces in front of the cut plane.");
        if (camera.sectionEnabled) {
          const float limit=camera.farZ*.5f;
          ImGui::DragFloat(ui::Label("Cut depth (m)"),&camera.sectionOffset,.05f,-limit,limit,"%.3f",ImGuiSliderFlags_AlwaysClamp);
          ImGui::SetItemTooltip("Positive values move the cut farther into the scene.");
          if (ImGui::SmallButton("Center cut")) camera.sectionOffset=0;
        }
      }
      ImGui::SliderFloat(ui::Label("Field of view"), &app.scene.render.fovDeg, 30.0f, 120.0f, "%.0f\xc2\xb0");
      ImGui::SliderFloat(ui::Label("Fly speed"), &v.flySpeed, 0.5f, 200.0f, "%.1f m/s", ImGuiSliderFlags_Logarithmic);
      ImGui::SetItemTooltip("The mouse wheel changes it while you fly. Shift is faster.");
      ImGui::EndPopup();
    }
    ImGui::SameLine();
    auto viewTitle=[&](ViewMode m) {
      if(app.scene.render.StaticProbes() && m==ViewMode::Surfels) return "Static Probe Placement";
      if(app.scene.render.StaticProbes() && m==ViewMode::LightingProbes) return "Sky Probe Placement";
      if(app.scene.render.StaticProbes() && m==ViewMode::BakeReconstruction) return "Static Probe Coverage";
      if(app.scene.render.StaticProbes() && m==ViewMode::SurfelLighting) return "Static Probe Bounce";
      return ModeName(m);
    };
    char label[96];
    if (button("Shading", ModeIcon(v.mode), viewTitle(v.mode), "How the level is drawn: lit, unlit, wireframe, checks", v.mode != ViewMode::Lit)) ImGui::OpenPopup("##viewmode");
    debugOpen("viewmode");
    if (BeginToolbarPopup("##viewmode")) {
      auto item=[&](ViewMode m) {
        const char* title=viewTitle(m);
        std::snprintf(label, sizeof(label), "%s  %s", ModeIcon(m), title);
        if (ImGui::MenuItem(label, nullptr, v.mode == m)) v.mode = m;
        if(app.scene.render.StaticProbes() && m==ViewMode::Surfels)
          ImGui::SetItemTooltip("Inspect static GI probes in 3D, including rejected locations.");
        if(app.scene.render.StaticProbes() && m==ViewMode::SurfelLighting)
          ImGui::SetItemTooltip("Show indirect light from the static probes alone.");
        if (m == ViewMode::ChunkColors) ImGui::SetItemTooltip("Show terrain sections in different colors.");
        if (m == ViewMode::SunContact) ImGui::SetItemTooltip("Check unfiltered sunlight. White is lit, black is blocked.\nAmber is rejected, blue faces away, magenta has no data.");
        if (m == ViewMode::SunDepthGap) ImGui::SetItemTooltip("Red shows a blocker. Cyan shows a surface behind it.\nAmber is empty. Magenta has no data.");
        if (m == ViewMode::FaceSides) ImGui::SetItemTooltip("Teal = front, orange = back. Brightness is reduced on sealed rock.");
        if (m == ViewMode::RawSunShadow) ImGui::SetItemTooltip("Show sun shadows alone. Magenta means no data.");
        if (m == ViewMode::BakedSun) ImGui::SetItemTooltip("Sun visibility from the baked probes.");
        if (m == ViewMode::SunVisibility) ImGui::SetItemTooltip("Show how much sunlight reaches each surface.");
        if (m == ViewMode::SkyVisibility) ImGui::SetItemTooltip("Show how much sky each surface can see.");
      };
      for(auto m:{ViewMode::Lit,ViewMode::Unlit,ViewMode::Wireframe,ViewMode::LitWireframe}) item(m);
      ImGui::SeparatorText("Diagnostics");
      auto category=[&](const char* name,std::initializer_list<ViewMode> modes) {
        if(!ImGui::BeginMenu(name)) return;
        for(auto m:modes) item(m);
        for(const auto& d:diagnosticViews) if(std::strcmp(d.category,name)==0) {
          if(app.scene.render.StaticProbes() && (d.mode==ViewMode::BakePrecision || d.mode==ViewMode::BakeLoss)) continue;
          item(d.mode);
          ImGui::SetItemTooltip("%s",app.scene.render.StaticProbes() && d.mode==ViewMode::BakeReconstruction ?
            "Green has support. Red has weak support. Pink has none." : d.hint);
        }
        ImGui::EndMenu();
      };
      category("Geometry",{ViewMode::ChunkColors,ViewMode::FaceSides});
      category("Shadows",{ViewMode::SunVisibility,ViewMode::RawSunShadow,ViewMode::SunContact,ViewMode::SunDepthGap,ViewMode::BakedSun});
      category("Indirect Lighting",{ViewMode::SkyVisibility,ViewMode::LightingProbes,ViewMode::ProbeLighting,ViewMode::Surfels,ViewMode::SurfelLighting});
      category("Materials",{});
      category("Reflections",{});
      category("Local Lights",{});
      category("Fog",{});
      ImGui::EndPopup();
    }
    ImGui::SameLine();

    if (button("Show", ICON_LC_EYE, "Show", "Which helpers are drawn over the level")) ImGui::OpenPopup("##show");
    debugOpen("show");
    if (BeginToolbarPopup("##show")) {
      ViewportShow& s = v.show;
      ImGui::MenuItem("Game View", "G", &app.gameView);
      ImGui::SeparatorText("General");
      ShowItem("Grid", &s.grid, "1 m lines and 10 m markers on every surface");
      ShowItem("Stats", &s.stats);
      ShowItem("Light icons", &s.lightIcons);
      ShowItem("Light names", &s.lightLabels);
      ShowItem("Light ranges", &s.lightRanges, "Every light's range (the selected light's is always drawn)");
      ShowItem("Player start", &s.playerStart);
      ShowItem("Collision", &s.collision, "What the player collides with, as lines");
      ShowItem("Moves in the editor", &v.peopleMove, "People and other things with bones move here too, not only in Play");
      ImGui::SeparatorText("Cave layout");
      ShowItem("Cave rooms", &s.chambers);
      ShowItem("Passages", &s.passages);
      ShowItem("Wall paths", &s.wallPaths);
      ShowItem("Passage wall paths", &s.passageWalls);
      ShowItem("Shapes", &s.shapes);
      ShowItem("Check markers", &s.checks);
      ImGui::TextDisabled("The selected element is always drawn.");
      ImGui::SeparatorText("Cave debug");
      ShowItem("Chunk bounds", &s.chunkBounds);
      ShowItem("Raw mesh (before simplify)", &s.rawWire);
      ShowItem("Locked border vertices", &s.lockedVertices);
      ShowItem("Bricks of the selected chunk", &s.bricks, "Select a chunk in Cave Stats");
      ImGui::EndPopup();
    }
    ImGui::SameLine();
    const float top = ImGui::GetCursorPosY();
    ui::BarDivider();
    ImGui::SameLine();
    ImGui::SetCursorPosY(top);
    const char* targets[]={"Grid","Vertex","Edge","Midpoint","Face center","Surface"};
    if (ui::BarButton({.name = "Snap", .icon = ICON_LC_MAGNET, .tip = v.snap ? "Snapping is on. Hold Ctrl to move freely." : "Snapping is off. Hold Ctrl to snap.", .active = v.snap}))
      v.snap = !v.snap;
    ImGui::SameLine();
    if (precision_.target == PrecisionState::Grid) std::snprintf(label, sizeof(label), "%g m  " ICON_LC_CHEVRON_DOWN, v.snapMove);
    else std::snprintf(label, sizeof(label), "%s  " ICON_LC_CHEVRON_DOWN, targets[precision_.target]);
    if (ui::BarButton({.name = "Snap settings", .text = label, .tip = "Steps, snapping to corners and edges, workplanes, measuring", .active = precision_.plane != 0}))
      ImGui::OpenPopup("##snap");
    debugOpen("snap");
    if (BeginToolbarPopup("##snap", unit * 20)) {
      if (ImGui::Combo(ui::Label("Snap to"),&precision_.target,targets,int(std::size(targets)))) v.snap=true;
      ImGui::SetItemTooltip("Snap to the visible face under the cursor. Hold Ctrl to invert snapping.");
      ImGui::TextDisabled("Geometry takes priority over the workplane.");
      ImGui::SeparatorText("Steps");
      for (float step : {0.1f, 0.25f, 0.5f, 1.0f}) {
        std::snprintf(label, sizeof(label), "%g m", step);
        if (step != 0.1f) ImGui::SameLine();
        if (ImGui::Button(label)) v.snapMove = step;
      }
      ImGui::DragFloat(ui::Label("Move (m)"), &v.snapMove, 0.01f, 0.01f, 10.0f, "%.2f");
      ImGui::DragFloat(ui::Label("Turn (\xc2\xb0)"), &v.snapRotateDeg, 0.5f, 1.0f, 90.0f, "%.0f");
      ImGui::DragFloat(ui::Label("Scale"), &v.snapScale, 0.01f, 0.01f, 5.0f, "%.2f");
      ImGui::SeparatorText("Handles");
      ImGui::Checkbox("Along the thing's own axes (L)", &v.gizmoLocal);
      ImGui::SliderFloat(ui::Label("Handle size"), &app.handleSize, 0.5f, 3.0f, "%.2fx");
      ImGui::SetItemTooltip("Thickness of overlay lines, handle points and the gizmo");
      const char* keys[] = {"Ctrl+B", "V", "Unbound"};
      ImGui::Combo(ui::Label("Bevel shortcut"), &v.bevelShortcut, keys, 3);
      ImGui::Separator();
      if (ImGui::BeginMenu("Workplane and measuring")) {
        PrecisionMenu(app);
        ImGui::EndMenu();
      }
      ImGui::EndPopup();
    }
    v.snapMove = std::max(v.snapMove, 0.01f);
    v.snapScale = std::max(v.snapScale, 0.01f);
    v.snapRotateDeg = std::max(v.snapRotateDeg, 1.0f);
    cardRight_ = ImGui::GetWindowWidth() + edge;
    toolbarHeight_ = ImGui::GetWindowHeight() + edge;
  }
  ui::EndCard();
}

}  // namespace cave
