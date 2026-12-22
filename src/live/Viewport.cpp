// The viewport toolbar, in the style of Unreal's: a menu (camera, handles), the
// view mode, the Show flags on the left; transform tools, snapping and camera
// speed on the right. The settings (App::view) are kept in imgui.ini.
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
bool BeginToolbarPopup(const char* id)
{
  if (!ImGui::IsPopupOpen(id)) return false;
  ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 2.0f), ImGuiCond_Appearing);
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
    Arm(app,{});
    carver_.bevelMode_=false;
    carver_.painting=false;
    carver_.sculpt_.active=false;
    carver_.scatterPaint_=-1;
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
  ImGui::TextDisabled("Use the magnet menu to snap to geometry.");
}

void LiveEditor::ViewportToolbar(App& app)
{
  // Changed settings go to imgui.ini with the panel layout.
  std::string state = json(app.view).dump();
  if (state != viewState_) {
    if (!viewState_.empty()) ImGui::MarkIniSettingsDirty();
    viewState_ = std::move(state);
  }

  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking |
                                 ImGuiWindowFlags_NoBackground;
  const float pad = 6.0f;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 3.0f));
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.08f, 0.08f, 0.08f, 0.82f));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.6f));
  ViewportSettings& v = app.view;
  // Automated captures: --carver-debug menu:<show|viewmode|options|snap> opens one menu.
  auto debugOpen = [&](const char* name) {
    const std::string& d = app.options.carverDebug;
    const std::string word = std::string("menu:") + name;
    if (frame_ == 5 && d.find(word) != std::string::npos) ImGui::OpenPopup((std::string("##") + name).c_str());
  };
  ++frame_;

  // Narrow viewport: labels give way to icons so the two groups don't overlap
  // (widths from the last frame, measured with labels).
  const bool compact = toolbarWidths_.x + toolbarWidths_.y + 3.0f * pad > viewRectPoints_.z;

  // Left: menu, view mode, Show.
  ImGui::SetNextWindowPos(ImVec2(viewRectPoints_.x + pad, viewRectPoints_.y + pad));
  if (ImGui::Begin("##viewtools_left", nullptr, flags)) {
    if (ui::IconButton(ICON_LC_MENU, "Viewport options")) ImGui::OpenPopup("##options");
    debugOpen("options");
    if (BeginToolbarPopup("##options")) {
      ImGui::SeparatorText("Camera");
      ImGui::SetNextItemWidth(160.0f);
      ImGui::SliderFloat("Field of view", &app.scene.render.fovDeg, 30.0f, 120.0f, "%.0f\xc2\xb0");
      ImGui::SetNextItemWidth(160.0f);
      ImGui::SliderFloat("Fly speed", &v.flySpeed, 0.5f, 200.0f, "%.1f m/s", ImGuiSliderFlags_Logarithmic);
      ImGui::SeparatorText("Handles");
      ImGui::SetNextItemWidth(160.0f);
      ImGui::SliderFloat("Handle size", &app.handleSize, 0.5f, 3.0f, "%.2fx");
      ImGui::SetItemTooltip("Thickness of overlay lines, handle points and the gizmo");
      ImGui::Checkbox("Gizmo in local axes (L)", &v.gizmoLocal);
      const char* keys[] = {"Ctrl+B", "V", "Unbound"};
      ImGui::SetNextItemWidth(160.f);
      ImGui::Combo("Bevel shortcut", &v.bevelShortcut, keys, 3);
      ImGui::EndPopup();
    }
    ImGui::SameLine();

    const char* views[]={"Perspective","Top","Front","Side"};
    auto& camera=app.camera;
    char viewButton[72];
    std::snprintf(viewButton,sizeof(viewButton),"%s " ICON_LC_CHEVRON_DOWN "##projection",
      compact && !camera.Orthographic() ? "3D" : views[int(camera.projectionMode)]);
    if (ui::IconButton(viewButton, "Change view or cut a section", camera.Orthographic())) ImGui::OpenPopup("##projection");
    if (BeginToolbarPopup("##projection")) {
      int projection=int(camera.projectionMode);
      ImGui::SetNextItemWidth(155.f);
      if (ImGui::Combo("View",&projection,views,4)) app.SetCameraView(CameraView(projection));
      if (camera.Orthographic()) {
        ImGui::TextDisabled("Right-drag to pan. Scroll to zoom.");
        ImGui::Checkbox("Section",&camera.sectionEnabled);
        ImGui::SetItemTooltip("Hide surfaces in front of the cut plane.");
        if (camera.sectionEnabled) {
          const float limit=camera.farZ*.5f;
          ImGui::SetNextItemWidth(155.f);
          ImGui::DragFloat("Cut depth (m)",&camera.sectionOffset,.05f,-limit,limit,"%.3f",ImGuiSliderFlags_AlwaysClamp);
          ImGui::SetItemTooltip("Positive values move the cut farther into the scene.");
          if (ImGui::SmallButton("Center cut")) camera.sectionOffset=0;
        }
      }
      ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ui::IconButton(compact ? ICON_LC_GRID_3X3 "##precisionButton" : ICON_LC_GRID_3X3 " Precision##precisionButton",
                       "Workplanes and measurement", precision_.plane!=0 || precision_.tool!=PrecisionState::None))
      ImGui::OpenPopup("##precision");
    if (BeginToolbarPopup("##precision")) {
      PrecisionMenu(app);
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
    if (compact) std::snprintf(label, sizeof(label), "%s" ICON_LC_CHEVRON_DOWN "##mode", ModeIcon(v.mode));
    else std::snprintf(label, sizeof(label), "%s %s " ICON_LC_CHEVRON_DOWN "##mode", ModeIcon(v.mode), viewTitle(v.mode));
    if (ui::IconButton(label, viewTitle(v.mode))) ImGui::OpenPopup("##viewmode");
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

    if (ui::IconButton(compact ? ICON_LC_EYE ICON_LC_CHEVRON_DOWN "##showb" : ICON_LC_EYE " Show " ICON_LC_CHEVRON_DOWN "##showb",
                       "Show: what the viewport draws"))
      ImGui::OpenPopup("##show");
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
      ImGui::SeparatorText("Cave layout");
      ShowItem("Chambers", &s.chambers);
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
    if (!compact) toolbarWidths_.x = ImGui::GetWindowWidth();
  }
  ImGui::End();

  // Right: transform tools, axes, snapping, camera speed.
  ImGui::SetNextWindowPos(ImVec2(viewRectPoints_.x + viewRectPoints_.z - pad, viewRectPoints_.y + pad), ImGuiCond_Always,
                          ImVec2(1.0f, 0.0f));
  if (ImGui::Begin("##viewtools_right", nullptr, flags)) {
    Im3d::GizmoMode& mode = Im3d::GetContext().m_gizmoMode;
    if (ui::IconButton(ICON_LC_MOUSE_POINTER_2, "Select and resize faces (Q)", app.pointerMode && !carver_.bevelMode_)) {
      carver_.bevelMode_ = false;
      app.pointerMode = true;
      Arm(app, {});
    }
    auto transformButton = [&](const char* icon, const char* label, Im3d::GizmoMode tool) {
      ImGui::SameLine();
      if (ui::IconButton(icon, label, !carver_.bevelMode_ && !app.pointerMode && mode == tool)) {
        carver_.bevelMode_ = false;
        app.pointerMode = false;
        mode = tool;
        Arm(app, {});
      }
    };
    transformButton(ICON_LC_MOVE, "Move (W)", Im3d::GizmoMode_Translation);
    transformButton(ICON_LC_ROTATE_CW, "Rotate (E)", Im3d::GizmoMode_Rotation);
    transformButton(ICON_LC_SCALE_3D, "Scale (R)", Im3d::GizmoMode_Scale);
    ImGui::SameLine();
    ImGui::BeginDisabled(!CanBevel(app));
    const char* bevelHint = v.bevelShortcut == 0 ? "Bevel edges and corners (Ctrl+B)" :
                            v.bevelShortcut == 1 ? "Bevel edges and corners (V)" : "Bevel edges and corners";
    if (ui::IconButton(ICON_LC_SPLINE "##bevel", bevelHint, carver_.bevelMode_)) ToggleBevel(app);
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, 10.0f);
    if (ui::IconButton(v.gizmoLocal ? ICON_LC_BOX : ICON_LC_GLOBE, v.gizmoLocal ? "Local axes (L)" : "World axes (L)"))
      v.gizmoLocal = !v.gizmoLocal;
    ImGui::SameLine(0.0f, 10.0f);
    ui::IconToggle(ICON_LC_MAGNET, "Snap (Ctrl inverts while held)", &v.snap);
    ImGui::SameLine(0.0f, 1.0f);
    char label[64];
    const char* targets[]={"Grid","Vertex","Edge","Midpoint","Face center","Surface"};
    if (compact) std::snprintf(label,sizeof(label),ICON_LC_CHEVRON_DOWN "##snapb");
    else if (precision_.target==PrecisionState::Grid)
      std::snprintf(label,sizeof(label),"%g " ICON_LC_CHEVRON_DOWN "##snapb",v.snapMove);
    else std::snprintf(label,sizeof(label),"%s " ICON_LC_CHEVRON_DOWN "##snapb",targets[precision_.target]);
    if (ui::IconButton(label, "Snap target and steps")) ImGui::OpenPopup("##snap");
    debugOpen("snap");
    if (BeginToolbarPopup("##snap")) {
      ImGui::SetNextItemWidth(150.f);
      if (ImGui::Combo("Snap to",&precision_.target,targets,int(std::size(targets)))) v.snap=true;
      ImGui::SetItemTooltip("Snap to the visible face under the cursor. Hold Ctrl to invert snapping.");
      ImGui::TextDisabled("Geometry takes priority over the workplane.");
      ImGui::SeparatorText("Steps");
      ImGui::SetNextItemWidth(120.0f);
      ImGui::DragFloat("Move (m)", &v.snapMove, 0.01f, 0.01f, 10.0f, "%.2f");
      ImGui::SetNextItemWidth(120.0f);
      ImGui::DragFloat("Rotate (\xc2\xb0)", &v.snapRotateDeg, 0.5f, 1.0f, 90.0f, "%.0f");
      ImGui::SetNextItemWidth(120.0f);
      ImGui::DragFloat("Scale", &v.snapScale, 0.01f, 0.01f, 5.0f, "%.2f");
      for (float s : {0.1f, 0.25f, 0.5f, 1.0f}) {
        std::snprintf(label, sizeof(label), "%g m", s);
        if (ImGui::Button(label)) v.snapMove = s;
        ImGui::SameLine();
      }
      ImGui::NewLine();
      ImGui::EndPopup();
    }
    ImGui::SameLine(0.0f, 10.0f);
    std::snprintf(label, sizeof(label), compact ? ICON_LC_VIDEO "##speedb" : ICON_LC_VIDEO " %.1f##speedb", v.flySpeed);
    if (ui::IconButton(label, "Scroll while flying to change speed. Hold Shift to fly faster.")) ImGui::OpenPopup("##speed");
    if (BeginToolbarPopup("##speed")) {
      ImGui::SetNextItemWidth(160.0f);
      ImGui::SliderFloat("##flyspeed", &v.flySpeed, 0.5f, 200.0f, "%.1f m/s", ImGuiSliderFlags_Logarithmic);
      ImGui::EndPopup();
    }
    v.snapMove = std::max(v.snapMove, 0.01f);
    v.snapScale = std::max(v.snapScale, 0.01f);
    v.snapRotateDeg = std::max(v.snapRotateDeg, 1.0f);
    if (!compact) toolbarWidths_.y = ImGui::GetWindowWidth();
  }
  toolbarHeight_ = ImGui::GetFrameHeight() + pad;
  ImGui::End();
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(2);
}

}  // namespace cave
