#include "LiveEditor.h"
#include <game/Gameplay.h>
#include <carver_ui/CarverEditor.h>
#include <engine/scene/BlockResize.h>

#include <engine/scene/Picking.h>
#include <engine/scene/ModelUse.h>
#include <engine/scene/ActorPick.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/Inspector.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>
#include <utility>
#include <future>
#include <engine/scene/Content.h>
#include <string>

namespace cave {
namespace {

// Read the immutable bake directly. No readback or preview texture allocation.
void InspectCapture(const ReflectionField& field,const RenderSettings& settings)
{
  if(!field.Valid()) return;
  static int selected=0, mip=0;
  selected=std::clamp(selected,0,int(field.count)-1);
  auto label=[&](int i) {
    const auto p=field.data[4*i];
    std::string name=p.w>0 ? "Standalone" : "Automatic";
    if(p.w>0) {
      for(const auto& probe:settings.reflectionProbes)
        if(probe.id==field.probeId[i]) {name=probe.name;break;}
    }
    return std::to_string(i+1)+"  "+name;
  };
  if(ImGui::BeginCombo("Probe",label(selected).c_str())) {
    for(int i=0;i<int(field.count);++i)
      if(ImGui::Selectable(label(i).c_str(),selected==i)) selected=i;
    ImGui::EndCombo();
  }
  if(field.excludedOwner[selected])
    ImGui::TextWrapped("Enclosing prop #%u omitted from this capture.",field.excludedOwner[selected]);
  const auto origin=field.data[4*selected];
  ImGui::Text("Origin  %.2f  %.2f  %.2f",origin.x,origin.y,origin.z);
  ImGui::SliderInt("Mip",&mip,0,5);
  ImGui::Text("Roughness %.2f",mip/5.f);
  unsigned hits=0,litHits=0;
  const auto* cube=field.data.data()+ReflectionField::header+selected*ReflectionField::stride;
  for(unsigned face=0;face<6;++face) for(unsigned i=0;i<ReflectionField::side*ReflectionField::side;++i) {
    const auto& tap=cube[face*ReflectionField::faceSize+i];
    if(tap.w>=60000.f) continue;
    ++hits;
    if(tap.x+tap.y+tap.z>1e-5f) ++litHits;
  }
  ImGui::Text("Geometry %.1f%%   Sky %.1f%%",100.f*hits/6144,100.f*(6144-hits)/6144);
  ImGui::Text("Carver hits  %u / 6144",field.carverHits[selected]);
  ImGui::Text("Lit geometry  %u / %u hits",litHits,hits);
  if(!hits) ImGui::TextDisabled("Sky only");
  else if(!litHits) ImGui::TextDisabled("Geometry captured without measurable light");
  const int side=ReflectionField::side>>mip;
  const unsigned offset=ReflectionField::header+selected*ReflectionField::stride+
                        (ReflectionField::side*ReflectionField::side-side*side)*4/3;
  auto display=[&](float value) {
    float x=value*std::clamp(settings.exposure,0.f,64.f);
    float y=(x*(2.51f*x+.03f))/(x*(2.43f*x+.59f)+.14f);
    return int(255*std::pow(std::clamp(y,0.f,1.f),1.f/2.2f)+.5f);
  };
  ImGui::TextDisabled("%d x %d per face. Hover for linear RGB.",side,side);
  const char* labels[]={"+X","-X","+Y","-Y","+Z","-Z"};
  if(ImGui::BeginTable("Faces",2)) {
    for(int face=0;face<6;++face) {
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(labels[face]);
      const float size=std::clamp(ImGui::GetContentRegionAvail().x,1.f,256.f);
      const auto start=ImGui::GetCursorScreenPos();
      ImGui::Dummy({size,size});
      if(!ImGui::IsItemVisible()) continue;
      auto* draw=ImGui::GetWindowDrawList();
      const auto* pixels=field.data.data()+offset+face*ReflectionField::faceSize;
      const float step=size/side;
      for(int y=0;y<side;++y) for(int x=0;x<side;++x) {
        const auto c=pixels[y*side+x];
        draw->AddRectFilled({start.x+x*step,start.y+y*step},
                            {start.x+(x+1)*step,start.y+(y+1)*step},
                            IM_COL32(display(c.x),display(c.y),display(c.z),255));
      }
      if(ImGui::IsItemHovered()) {
        const auto mouse=ImGui::GetMousePos();
        int x=std::clamp(int((mouse.x-start.x)/step),0,side-1);
        int y=std::clamp(int((mouse.y-start.y)/step),0,side-1);
        const auto c=pixels[y*side+x];
        ImGui::SetTooltip("%s [%d, %d]\nHDR  %.4f  %.4f  %.4f",labels[face],x,y,c.x,c.y,c.z);
      }
    }
    ImGui::EndTable();
  }
}

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }


// Projects a world point to pixels; false when behind the camera.
bool ToScreen(const App& app, const glm::vec3& p, ImVec2& out)
{
  glm::vec2 px;
  if (!app.WorldToPixels(p, px)) return false;
  const float scale = ImGui::GetIO().DisplayFramebufferScale.x > 0 ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
  out = ImVec2(px.x / scale, px.y / scale);
  return true;
}

// SDL's log, kept for the Output Log panel (and still passed on to SDL's
// own output). Worker threads may log too.
struct LogSink {
  std::mutex mutex;
  std::deque<std::pair<SDL_LogPriority, std::string>> lines;
  SDL_LogOutputFunction previous = nullptr;
  void* previousData = nullptr;
  bool installed = false;
  size_t added = 0;  // lines ever added (to scroll on new ones)
};
LogSink& Log()
{
  static LogSink sink;
  return sink;
}
void SDLCALL LogOutput(void*, int category, SDL_LogPriority priority, const char* message)
{
  LogSink& log = Log();
  {
    std::lock_guard<std::mutex> lock(log.mutex);
    log.lines.emplace_back(priority, message);
    if (log.lines.size() > 4000) log.lines.pop_front();
    ++log.added;
  }
  if (log.previous) log.previous(log.previousData, category, priority, message);
}

constexpr const char* kDockId = "CaveEditorDock";
// Bumped when the default layout gains panels: an older imgui.ini gets the new default once.
constexpr int kLayoutVersion = 3;

}  // namespace

static void UpdateContent(App&,CarverEditor&,std::string&,bool&);
static void StopContent();
struct MaterialBrowser {
  std::string selected,status;
  bool changed=false,open=false,visible=false,focusName=false;
  ImGuiTextFilter filter;
};
static MaterialBrowser& Surfaces() {
  static MaterialBrowser editor;
  return editor;
}
static void DrawMaterialEditor(App& app);
LiveEditor::~LiveEditor()
{
  StopContent();
  LogSink& log = Log();
  if (log.installed) SDL_SetLogOutputFunction(log.previous, log.previousData);
  log.installed = false;
}

void LiveEditor::SetupImGui(App& app)
{
  ui::ApplyStyle();
  // Lucide icons merged into the UI font (live/Icons.h), from bin/fonts.
  if (const char* base = SDL_GetBasePath()) {
    const std::string path = std::string(base) + "fonts/lucide.ttf";
    ImGuiIO& io = ImGui::GetIO();
    if (std::filesystem::exists(path) && !io.Fonts->Fonts.empty()) {
      ImFontConfig cfg;
      cfg.MergeMode = true;
      cfg.PixelSnapH = true;
      cfg.GlyphMinAdvanceX = 16.0f;  // icons line up in columns
      cfg.GlyphOffset = ImVec2(0.0f, 2.0f);
      io.Fonts->AddFontFromFileTTF(path.c_str(), 15.0f, &cfg);
    } else {
      SDL_Log("Icon font missing: %s (icons show as '?')", path.c_str());
    }
  }
  RegisterViewSettings(app);
  LogSink& log = Log();
  if (!log.installed) {
    SDL_GetLogOutputFunction(&log.previous, &log.previousData);
    SDL_SetLogOutputFunction(LogOutput, nullptr);
    log.installed = true;
  }
}

// The editor's frame, before any tool's panels (they dock into it).
void LiveEditor::BeginFrame(App& app)
{
  if (app.CurrentMode() != Mode::Edit) return;
  MenuBar(app);
  SceneDialog(app);
  Toolbar(app);
  StatusBar(app);
  DockSpace(app);
  const auto& io = ImGui::GetIO();
  if (!io.WantTextInput && !io.WantCaptureKeyboard && !io.KeyCtrl && !io.KeyAlt && !io.KeyShift &&
      !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(0) && fileAction_ == FileAction::None &&
      ImGui::IsKeyPressed(ImGuiKey_G, false))
    app.gameView = !app.gameView;
  if (app.gameView || viewCovered_) {
    drag_ = {};
    Arm(app, {});
    return;
  }
  if (!flying_ && !ImGui::GetIO().WantCaptureKeyboard && !ImGui::IsMouseDown(1) &&
      (ImGui::IsKeyPressed(ImGuiKey_Q) || ImGui::IsKeyPressed(ImGuiKey_W) ||
       ImGui::IsKeyPressed(ImGuiKey_E) || ImGui::IsKeyPressed(ImGuiKey_R))) Arm(app, {});
  if (!app.pointerMode || !app.placing.empty()) {
    drag_ = {};

  } else if (!flying_ && fileAction_ == FileAction::None) {
    auto* draw = ImGui::GetForegroundDrawList();
    const auto& view = viewRectPoints_;
    draw->PushClipRect({view.x, view.y}, {view.x + view.z, view.y + view.w});
    BlockTool(app);
    draw->PopClipRect();
  }
}

// ---------------------------------------------------------------------------
void LiveEditor::Update(App& app, float dt)
{
  if (!initialized_) {
    history_.Reset(json(app.scene));
    recordedScene_ = app.scene;
  lastCommitted_ = json(app.scene);
    savedScene_ = app.scene;
    savedState_ = lastCommitted_.dump();
    initialized_ = true;

    if (!app.strayLevels.empty())
      SDL_Log("Warning: %s holds levels saved by a run from the build folder; they are not loaded. "
              "This session uses %s.", app.strayLevels.c_str(), app.options.scenePath.c_str());
    for (const Object& o : app.scene.objects)
      if (o.name == app.options.selectName) selection_ = {Kind::Object, o.id};
    for (const Light& l : app.scene.lights)
      if (l.name == app.options.selectName) selection_ = {Kind::Light, l.id};
    if (app.options.carverDebug.find("sungizmo") != std::string::npos) sunGizmo_ = true;  // automated captures
  }

  if (app.CurrentMode() == Mode::Play) {
    ImGui::SetNextWindowPos(ImVec2(10, 10));
    ImGui::SetNextWindowBgAlpha(0.35f);
    ImGui::Begin("##playhint", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                            ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("PLAY  |  F1 edit  |  %.1f ms (%.0f fps)  |  %s", app.frameMs, 1000.0f / std::max(app.frameMs, 0.001f),
                app.physics.CharacterOnGround() ? "on ground" : "in air");
    ImGui::End();
    return;
  }

  FlyCamera(app, dt);
  UpdateContent(app,carver_,importStatus_,dragging_);
  ScenePanel(app);
  InspectorPanel(app);
  SettingsPanel(app);
  if (showLog_) LogPanel();
  if (showPerformance_) PerformancePanel(app);
  if (showAssets_) AssetsPanel(app);
  DrawMaterialEditor(app);
  PlacePanel(app);
  if (viewCovered_) {
    CommitIfSettled(app);
    return;
  }
  ViewportToolbar(app);
  if (app.gameView) {
    Shortcuts(app);
    CommitIfSettled(app);
    return;
  }
  ToolPalette(app);
  if(const auto* d=DiagnosticFor(app.view.mode)) {
    const bool faces=d->mode==ViewMode::CapturedFaces;
    bool open=true;
    ImGui::SetNextWindowPos({viewRectPoints_.x+paletteWidth_+12,viewRectPoints_.y+toolbarHeight_+70},ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({340,faces?670.f:0.f},ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints({220,60},{400,std::max(100.f,viewRectPoints_.w-120.f)});
    if(ImGui::Begin(faces?"Captured Faces###CaptureInspector":"View guide###ViewGuide",&open,
                    ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoResize)) {
      ImGui::TextWrapped("%s",d->hint);
      auto& renderer=app.renderer;
      if(d->fog && !renderer.fogDispatched) ImGui::TextWrapped("Volume pass inactive. Check volumetric fog and density.");
      if(d->mode==ViewMode::FogDepth) {
        ImGui::SliderFloat("Distance",&renderer.fogCheckDistance,.1f,150.f,"%.2f m",ImGuiSliderFlags_Logarithmic);
        ImGui::TextWrapped("Green = lit, red = blocked, amber = clear depth, blue = outside map or sun disabled.");
      }
      if(d->mode==ViewMode::ReflectionHits) ImGui::TextWrapped("%s",renderer.ssrStatus);
      else if(d->reflection && d->mode!=ViewMode::MaterialResponse) {
        if(app.scene.render.hybridLighting) ImGui::TextWrapped("%s",carver_.BakeStatus().c_str());
        if(auto* f=renderer.Captures()) {
          ImGui::Text("%u / 12 captures %s",f->count,renderer.ProbesResident()?"resident":"awaiting GPU upload");
          ImGui::Text("%u updated, %u reused",f->count-f->reused,f->reused);
          if(d->mode==ViewMode::ReflectionCoverage || faces)
            ImGui::TextWrapped("Cyan markers show automatic captures. Gold boxes show placed probes.");
          if(f->relocated) ImGui::TextWrapped("%u capture origins moved out of solid geometry.",f->relocated);
          if(!renderer.ProbesResident())
            ImGui::TextWrapped("Sky fallback while waiting for upload and memory headroom.");
          if(faces) InspectCapture(*f,app.scene.render);
        } else ImGui::TextWrapped("%s",app.scene.render.hybridLighting?"No captures available. Check placement and bake progress.":"Hybrid lighting is disabled.");
      }
    }
    ImGui::End();
    if(!open) app.view.mode=ViewMode::Lit;
  }
  if (app.view.mode == ViewMode::SurfelLighting || app.view.mode == ViewMode::ProbeLighting) DrawIndirectView(app);
  if (app.view.mode == ViewMode::Surfels) DrawSurfels(app);
  if (app.view.mode == ViewMode::LightingProbes) LightingProbes(app);
  if (app.view.show.stats) ViewportOverlay(app);
  if (showDemo_) ImGui::ShowDemoWindow(&showDemo_);
  AddMenu(app);
  PlacementInput(app);
  SunGizmo(app);
  if (!carver_.painting || !app.placing.empty()) Viewport(app);
  Shortcuts(app);
  CommitIfSettled(app);
}

// ---------------------------------------------------------------------------
// Camera: hold the right mouse button to look; WASD move, Q/E down/up,
// Shift faster, wheel changes speed.
void LiveEditor::FlyCamera(App& app, float dt)
{
  const bool rmb = SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_RMASK;
  const bool overUi = ImGui::GetIO().WantCaptureMouse;
  if (rmb && !flying_ && !overUi && !viewCovered_) {
    flying_ = true;
    SDL_SetWindowRelativeMouseMode(app.window, true);
  } else if ((!rmb || viewCovered_) && flying_) {
    flying_ = false;
    SDL_SetWindowRelativeMouseMode(app.window, false);
  }
  if (!flying_) return;

  Camera& cam = app.camera;
  const PlayerCamera* pc = Find<PlayerCamera>(app.playerAsset);
  const float sens = pc ? pc->mouseSensitivity : 0.12f;
  cam.yawDeg -= app.input.mouseDelta.x * sens;
  cam.pitchDeg = glm::clamp(cam.pitchDeg - app.input.mouseDelta.y * sens, -89.0f, 89.0f);
  if (app.input.wheel != 0.0f) app.view.flySpeed = glm::clamp(app.view.flySpeed * std::pow(1.2f, app.input.wheel), 0.5f, 200.0f);

  glm::vec3 move(0.0f);
  const FrameInput& in = app.input;
  if (in.KeyDown(SDL_SCANCODE_W)) move += cam.Forward();
  if (in.KeyDown(SDL_SCANCODE_S)) move -= cam.Forward();
  if (in.KeyDown(SDL_SCANCODE_D)) move += cam.Right();
  if (in.KeyDown(SDL_SCANCODE_A)) move -= cam.Right();
  if (in.KeyDown(SDL_SCANCODE_E)) move.y += 1.0f;
  if (in.KeyDown(SDL_SCANCODE_Q)) move.y -= 1.0f;
  const float speed = app.view.flySpeed * (in.KeyDown(SDL_SCANCODE_LSHIFT) ? 4.0f : 1.0f);
  if (glm::length(move) > 1e-4f) cam.position += glm::normalize(move) * speed * dt;
}

// ---------------------------------------------------------------------------
void LiveEditor::MenuBar(App& app)
{
  if (!ImGui::BeginMainMenuBar()) return;
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("New scene...", "Ctrl+N")) fileAction_ = FileAction::New;
    if (ImGui::MenuItem("Open scene...", "Ctrl+O")) fileAction_ = FileAction::Open;
    if (ImGui::MenuItem("Save scene as...", "Ctrl+Shift+S")) fileAction_ = FileAction::SaveAs;
    if (ImGui::MenuItem(ICON_LC_SAVE "  Save all", "Ctrl+S")) app.Request(App::kCmdSave);
    ImGui::Separator();
    app.Tools()->FileMenuItems(app);  // the cave file (Carver)
    ImGui::Separator();
    if (ImGui::MenuItem("Revert scene to saved")) ApplyState(app, json::parse(savedState_));
    if (ImGui::MenuItem("Reset to default scene")) ApplyState(app, json(MakeDefaultScene()));
    ImGui::SetItemTooltip("Lights, objects and World Settings back to the defaults (undoable)");
    ImGui::Separator();
    if (ImGui::MenuItem("Quit")) app.quit = true;
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Edit")) {
    const UndoOrder::Step* undo = app.undo.NextUndo();
    const UndoOrder::Step* redo = app.undo.NextRedo();
    if (ImGui::MenuItem(undo ? ("Undo " + undo->label).c_str() : "Undo", "Ctrl+Z", false, undo != nullptr)) app.Request(App::kCmdUndo);
    if (ImGui::MenuItem(redo ? ("Redo " + redo->label).c_str() : "Redo", "Ctrl+Y", false, redo != nullptr)) app.Request(App::kCmdRedo);
    ImGui::Separator();
    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, selection_.kind != Kind::None)) DuplicateSelection(app);
    if (ImGui::MenuItem("Delete", "Del", false, selection_.kind != Kind::None)) DeleteSelection(app);
    if (ImGui::MenuItem("Focus", "F", false, selection_.kind != Kind::None)) FocusSelection(app);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Add")) {
    if (ImGui::MenuItem("Point light")) AddLight(app, LightType::Point);
    if (ImGui::MenuItem("Reflection probe",nullptr,false,app.scene.render.reflectionProbes.size()<ReflectionProbe::limit)) AddReflection(app);
    if (ImGui::MenuItem("Fog volume",nullptr,false,app.scene.render.fogZones.size()<FogZone::limit)) AddFog(app);
    if (ImGui::MenuItem("Spot light")) AddLight(app, LightType::Spot);
    ImGui::Separator();
    if (ImGui::MenuItem("Box")) AddObject(app, PrimitiveShape::Box);
    if (ImGui::MenuItem("Sphere")) AddObject(app, PrimitiveShape::Sphere);
    if (ImGui::MenuItem("Cylinder")) AddObject(app, PrimitiveShape::Cylinder);
    if (ImGui::MenuItem("Plane")) AddObject(app, PrimitiveShape::Plane);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Window")) {
    app.Tools()->WindowMenuItems(app);  // the Player window
    ImGui::MenuItem("Content Browser", nullptr, &showAssets_);
    ImGui::MenuItem("Material Editor", nullptr, &Surfaces().visible);
    ImGui::MenuItem("Performance", nullptr, &showPerformance_);
    ImGui::MenuItem("Output Log", nullptr, &showLog_);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("View")) {
    ImGui::MenuItem("1 m grid / 10 m markers", nullptr, &app.view.show.grid);
    ImGui::MenuItem("Stats in the viewport", nullptr, &app.view.show.stats);
    ImGui::Separator();
    if (ImGui::MenuItem("Reset layout")) resetLayout_ = true;
    ImGui::MenuItem("ImGui demo", nullptr, &showDemo_);
    ImGui::EndMenu();
  }
  ImGui::EndMainMenuBar();
}

void LiveEditor::Toolbar(App& app)
{
  const ImGuiStyle& style = ImGui::GetStyle();
  const float height = ImGui::GetFrameHeight() + style.WindowPadding.y * 2.0f + 4.0f;
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.10f, 0.10f, 0.10f, 1.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, style.WindowPadding.y + 2.0f));
  if (ImGui::BeginViewportSideBar("##Toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, height, flags)) {
    ImGui::PopStyleVar();

    if (ImGui::Button("Save")) app.Request(App::kCmdSave);
    ImGui::SetItemTooltip("Save the scene and the cave layout (Ctrl+S)");
    ImGui::SameLine();
    const UndoOrder::Step* undo = app.undo.NextUndo();
    const UndoOrder::Step* redo = app.undo.NextRedo();
    ImGui::BeginDisabled(!undo);
    if (ImGui::Button("Undo")) app.Request(App::kCmdUndo);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Undo %s (Ctrl+Z)", undo ? undo->label.c_str() : "");
    ImGui::SameLine();
    ImGui::BeginDisabled(!redo);
    if (ImGui::Button("Redo")) app.Request(App::kCmdRedo);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Redo %s (Ctrl+Y)", redo ? redo->label.c_str() : "");
    ImGui::SameLine(0.0f, 16.0f);
    ImGui::TextDisabled("|");
    ImGui::SameLine(0.0f, 16.0f);
    // Play: a green triangle, as in Unreal's toolbar.
    const float h = ImGui::GetFrameHeight();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.16f, 0.16f, 1.0f));
    if (ImGui::Button("      Play", ImVec2(0.0f, h))) app.Request(App::kCmdPlay);
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("Walk the cave with the player capsule (F1; Esc or F1 returns)");
    const float t = h * 0.30f, cx = at.x + style.FramePadding.x + t, cy = at.y + h * 0.5f;
    ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - t * 0.8f, cy - t), ImVec2(cx - t * 0.8f, cy + t), ImVec2(cx + t, cy),
                                                  IM_COL32(90, 200, 80, 255));
    const char* hint = "RMB + WASD/QE fly   Q select/resize   W/E/R move/rotate/scale   Ctrl snap   F focus";
    const float hintW = ImGui::CalcTextSize(hint).x;
    const float right = ImGui::GetWindowContentRegionMax().x;
    if (right - hintW > ImGui::GetCursorPosX() + 200.0f) {
      ImGui::SameLine(right - hintW);
      ImGui::AlignTextToFramePadding();
      ImGui::TextDisabled("%s", hint);
    }
  } else {
    ImGui::PopStyleVar();
  }
  ImGui::End();
  ImGui::PopStyleColor();
}

void LiveEditor::StatusBar(App& app)
{
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
  if (ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, ImGui::GetFrameHeight(), flags)) {
    if (ImGui::BeginMenuBar()) {
      const bool dirty = !inspect::Same(app.scene, savedScene_);
      ImGui::TextDisabled("%s%s", app.options.scenePath.c_str(), dirty ? " (unsaved)" : "");
      if (!status_.empty()) {
        ImGui::SameLine(0.0f, 24.0f);
        ImGui::TextDisabled("%s", status_.c_str());
      }
      const std::string toolStatus = app.Tools()->Status(app);
      if (!toolStatus.empty()) {
        ImGui::SameLine(0.0f, 24.0f);
        ImGui::TextColored(ui::kWarning, "%s", toolStatus.c_str());
      }
      if (!app.strayLevels.empty()) {
        ImGui::SameLine(0.0f, 24.0f);
        ImGui::TextColored(ui::kWarning, "Stray levels in the build folder (not loaded)");
        ImGui::SetItemTooltip("%s\nholds levels saved by a run started from the build folder.\n"
                              "This session loads and saves %s.\nCopy what you need over, then delete the stray folder.",
                              app.strayLevels.c_str(), app.options.scenePath.c_str());
      }
      char fps[64];
      std::snprintf(fps, sizeof(fps), "%.1f ms  %.0f fps", app.frameMs, 1000.0f / std::max(app.frameMs, 0.001f));
      const float fpsX = ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(fps).x;
      if (fpsX > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 16.0f) {  // only where it fits
        ImGui::SameLine(fpsX);
        ImGui::TextDisabled("%s", fps);
      }
      ImGui::EndMenuBar();
    }
  }
  ImGui::End();
}

void LiveEditor::BuildDefaultLayout(unsigned int dockId)
{
  ImGui::DockBuilderRemoveNode(dockId);
  ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockId, ImGui::GetMainViewport()->WorkSize);
  ImGuiID center = dockId;
  const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.27f, nullptr, &center);
  const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.24f, nullptr, &center);
  const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.20f, nullptr, &center);
  ImGuiID details = 0;
  const ImGuiID outliner = ImGui::DockBuilderSplitNode(right, ImGuiDir_Up, 0.45f, nullptr, &details);
  ImGui::DockBuilderDockWindow("Place", left);
  ImGui::DockBuilderDockWindow("Outliner", outliner);
  ImGui::DockBuilderDockWindow("Details", details);
  ImGui::DockBuilderDockWindow("World Settings", details);
  ImGui::DockBuilderDockWindow("Output Log", bottom);
  ImGui::DockBuilderDockWindow("Content Browser", bottom);
  ImGui::DockBuilderDockWindow("Checks", bottom);
  ImGui::DockBuilderDockWindow("Cave Stats", bottom);
  ImGui::DockBuilderFinish(dockId);
}

void LiveEditor::DockSpace(App& app)
{
  const ImGuiID id = ImGui::GetID(kDockId);
  if (app.view.layoutVersion != kLayoutVersion) {
    resetLayout_ = true;
    app.view.layoutVersion = kLayoutVersion;
  }
  if (resetLayout_ || !ImGui::DockBuilderGetNode(id)) {
    BuildDefaultLayout(id);
    showLog_ = true;
    resetLayout_ = false;
  }
  ImGui::DockSpaceOverViewport(id, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
  // The 3D view goes in the central (empty) node.
  const ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(id);
  viewCovered_ = central && !central->Windows.empty();
  if (!central || central->Size.x < 8.0f || central->Size.y < 8.0f) {
    app.SetViewRect(glm::vec4(0.0f));  // the whole window
    viewRectPoints_ = glm::vec4(0.0f, 0.0f, ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
    return;
  }
  const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
  const float sx = scale.x > 0.0f ? scale.x : 1.0f, sy = scale.y > 0.0f ? scale.y : 1.0f;
  viewRectPoints_ = glm::vec4(central->Pos.x, central->Pos.y, central->Size.x, central->Size.y);
  app.SetViewRect(glm::vec4(central->Pos.x * sx, central->Pos.y * sy, central->Size.x * sx, central->Size.y * sy));
}

// Unreal-style stats in the viewport's corner.
void LiveEditor::ViewportOverlay(App& app)
{
  ImGui::SetNextWindowPos(ImVec2(viewRectPoints_.x + paletteWidth_ + 12.0f, viewRectPoints_.y + toolbarHeight_ + 10.0f));
  ImGui::SetNextWindowBgAlpha(0.45f);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking |
                                 ImGuiWindowFlags_NoInputs;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  if (ImGui::Begin("##viewstats", nullptr, flags)) {
    const RenderStats& rs = app.renderer.Stats();
    ImGui::TextColored(ui::kGood, "%.1f ms  %.0f fps", app.frameMs, 1000.0f / std::max(app.frameMs, 0.001f));
    ImGui::TextDisabled("%u draws  %.1fk tris  %u culled", rs.drawCalls, rs.triangles / 1000.0f, rs.culled);
    if (app.scene.render.volumetricFog) {
      if (app.renderer.fogDispatched)
        ImGui::Text("Volumetric fog   Sun shadows %s   %d lamps",
                    app.renderer.fogSunActive?"on":"off",app.renderer.fogLampCount);
      else ImGui::TextColored(ui::kWarning,"%s",app.renderer.FogUnsupported() ?
        "Distance fog fallback - volume format unavailable" : "Volume inactive - check Lit mode and density");
    } else if (app.scene.render.fogDensity>0) ImGui::TextDisabled("Distance fog only");
    ImGui::TextDisabled("camera %.1f %.1f %.1f  fly %.1f m/s", app.camera.position.x, app.camera.position.y, app.camera.position.z,
                        app.view.flySpeed);
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
}

void LiveEditor::PerformancePanel(App& app)
{
  ImGui::SetNextWindowSize({460, 530}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Performance", &showPerformance_)) {
    bool sync = !app.options.noVsync;
    if (ImGui::Checkbox("VSync", &sync) && app.gpu.SetVSync(sync)) app.options.noVsync = !sync;
    ImGui::SliderInt("FPS limit", &app.fpsLimit, 0, 240, app.fpsLimit ? "%d" : "Unlimited", ImGuiSliderFlags_AlwaysClamp);
    auto& q=app.renderer.quality;
    auto& path=app.renderer.driven;
    auto& options=path.options;
    auto& metrics=path.stats;
    if (ImGui::CollapsingHeader("Local lights and isolation",ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::Text("%u active   %u point   %u spot",metrics.lamps,metrics.points,metrics.spots);
      const auto& lights=app.renderer.Stats();
      ImGui::Checkbox("Conservative PCSS depth bounds",&options.useBounds);
      ImGui::SetItemTooltip("Skip only uniform footprints. Toggle off for the reference filter.");
      if(options.useBounds && !lights.boundsActive) ImGui::TextDisabled("Depth bounds inactive");
      options.showTiles=ImGui::TreeNode("Shadow atlas and fog cells");
      if(options.showTiles) {
        auto* draw=ImGui::GetWindowDrawList();
        auto origin=ImGui::GetCursorScreenPos();
        for(int i=0;i<LocalShadows::Capacity;++i) {
          const int n=i<4?i:i-4;
          float size=i<4?40.f:20.f;
          float x=origin.x+size*(i<4?n:n%8);
          float y=origin.y+(i<4?0:40+n/8*20);
          auto state=lights.tileState[i];
          draw->AddRectFilled({x,y},{x+size-1,y+size-1},
            state==2?IM_COL32(255,158,60,255):state==1?IM_COL32(48,185,158,255):IM_COL32(55,59,71,255));
        }
        ImGui::Dummy({160,160});
        ImGui::TextDisabled("Grey free / teal reused / orange redrawn");
        static int slice=8;
        ImGui::SliderInt("Fog Z cell",&slice,0,15,"%d",ImGuiSliderFlags_AlwaysClamp);
        origin=ImGui::GetCursorScreenPos();
        for(int i=0;i<256;++i) {
          float x=origin.x+10*(i%16), y=origin.y+10*(15-i/16);
          int n=lights.fogCounts[slice*256+i];
          draw->AddRectFilled({x,y},{x+9,y+9},IM_COL32(30+18*n,45+8*n,65,255));
          if(ImGui::IsMouseHoveringRect({x,y},{x+9,y+9})) ImGui::SetTooltip("%d / 12 lights",n);
        }
        ImGui::Dummy({160,160});
        ImGui::TextDisabled("Fog XY / orange at 12 lights / hover for count");
        ImGui::TreePop();
      }
      ImGui::Checkbox("Compact local PCSS (13 search, 8 or 16 filter)",&options.fastPCSS);
      ImGui::SetItemTooltip("Keeps receiver-plane correction. May lose fine contact detail. Save in Device quality.");
      ImGui::TextDisabled("Temporary exclusions. Baked lighting remains visible.");
      ImGui::Checkbox("Mute all runtime local lights",&options.isolateLocal);
      ImGui::Checkbox("Skip direct local shading",&options.skipDirect);
      ImGui::Checkbox("Skip local bounce",&options.skipBounce);
      ImGui::Checkbox("Skip local fog scattering",&options.isolateFog);
      ImGui::Checkbox("Bypass direct shadow filtering only",&options.skipFilter);
      ImGui::Checkbox("Disable local shadow maps and sampling",&options.skipMaps);
      ImGui::Checkbox("Disable sun shadows",&options.isolateSun);
      if (ImGui::Button("Clear exclusions")) {
        options.isolateFog=options.isolateLocal=options.isolateSun=false;
        options.skipDirect=options.skipBounce=options.skipMaps=options.skipFilter=false;
      }
    }
    if (ImGui::CollapsingHeader("GPU submission")) {
      ImGui::Checkbox("Indirect opaque geometry and GPU frustum",&options.camera);
      ImGui::Checkbox("Current-frame depth hierarchy",&options.hiz);
      ImGui::SetItemTooltip("Requires indirect geometry and a sampleable depth buffer at up to 1080p.");
      ImGui::Checkbox("Carver cluster LOD",&options.lod);
      ImGui::SetItemTooltip("Save on this device and reopen the level to build alternate indices. Requires indirect geometry.");
      ImGui::SliderFloat("LOD error (pixels)",&options.error,.25f,3.f,"%.2f");
      ImGui::Checkbox("GPU shadow caster selection",&options.shadows);
      ImGui::Checkbox("GPU forward light grid",&options.lights);
      if(ImGui::Button("CPU reference")) options.camera=options.hiz=options.shadows=options.lights=options.lod=false;
      ImGui::SameLine();
      if(ImGui::Button("GPU defaults")) options.camera=options.hiz=options.shadows=options.lights=options.lod=true;
      ImGui::TextWrapped("%s",metrics.status);
      ImGui::Text("Records %u   Updated %u   Clusters %u   LODs %u",metrics.records,metrics.changed,metrics.clusters,metrics.alternates);
      ImGui::Text("Indirect slots %u   Groups %u   Shadow slots %u",metrics.commands,metrics.groups,metrics.shadowCommands);
      ImGui::TextDisabled("Light grid activates above two submitted lights.");
      ImGui::Text("Depth hierarchy %s   GPU grid %s",metrics.hiz?"on":"off",metrics.lights?"on":"off");
      ImGui::TextWrapped("Counts describe submitted work. Visibility results remain on the GPU.");
    }
    if (ImGui::CollapsingHeader("Device quality",ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::TextDisabled("Local overrides only. Scene assets stay unchanged.");
      if (ImGui::Button("Scene")) { q=RenderQuality{}; options.fastPCSS=false; }
      ImGui::SameLine();
      if (ImGui::Button("Balanced")) { q=RenderQuality::Balanced(); options.fastPCSS=false; }
      ImGui::SameLine();
      if (ImGui::Button("Laptop")) { q=RenderQuality::Laptop(); options.fastPCSS=false; }
      ImGui::SameLine();
      ImGui::TextDisabled("%s",q==RenderQuality{} ? "Scene" :
          q==RenderQuality::Balanced() ? "Balanced" : q==RenderQuality::Laptop() ? "Laptop" : "Custom");
      int scale=q.divisor-2;
      const char* scales[]={"1/2  (960 x 540 at 1080p)","1/3  (640 x 360 at 1080p)","1/4  (480 x 270 at 1080p)"};
      if (ImGui::Combo("High fog scale",&scale,scales,3)) q.divisor=scale+2;
      ImGui::SliderInt("High fog step limit",&q.maxSteps,4,64,"%d",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Caps ray steps including bright-light refinement. Sun visibility taps are separate.");
      ImGui::Checkbox("Limit extra fog pass to glass bounds",&q.croppedGlass);
      ImGui::SetItemTooltip("Includes filter padding. A pane crossing the camera plane uses the full grid.");
      ImGui::Checkbox("Allow near sun cascades",&q.nearSun);
      ImGui::Checkbox("Allow colored sunlight through glass",&q.coloredSun);
      ImGui::Checkbox("Cull fully hidden geometry",&q.occlusion);
      ImGui::SetItemTooltip("Uses solid front faces only. Shadow casters remain active.");
      ImGui::Checkbox("Stream detailed textures",&q.detail);
      ImGui::SetItemTooltip("Off uses resident 128 px pages. Previously allocated detail storage stays reusable.");
      if (q.detail) {
        ImGui::SliderInt("Detail page budget",&q.detailPages,1,22,"%d",ImGuiSliderFlags_AlwaysClamp);
        ImGui::TextDisabled("Requested BC3 payload %.2f MiB",q.detailPages*TextureDetail::bytes/1048576.0);
        const auto allocated=app.renderer.Stats().detailAllocated;
        if (allocated && allocated!=unsigned(q.detailPages))
          ImGui::TextWrapped("Save and restart to resize the allocated array. Lower limits apply immediately.");
      }
      static const char* saveStatus="";
      if (ImGui::Button("Save on this device"))
        saveStatus=app.renderer.SaveQuality() ? "Saved" : "Could not save device settings";
      else if (ImGui::IsAnyItemActive()) saveStatus="";
      ImGui::SameLine();
      ImGui::TextDisabled("%s",saveStatus);
      const auto& stats=app.renderer.Stats();
      ImGui::Text("High fog rays %d x %d   Glass grid %d x %d",
                  stats.screenRays.x,stats.screenRays.y,stats.paneCells.x,stats.paneCells.y);
    }
    auto graph = [&](const char* name, const auto& samples) {
      ImGui::PlotLines(name, samples.data(), int(samples.size()), app.historyIndex, nullptr, 0, FLT_MAX, {-1, 60});
    };
    ImGui::Text("Frame %.2f ms   Tools %.2f   CSG sync %.2f   Render %.2f", app.frameMs, app.toolsMs, app.brushMs, app.renderMs);
    graph("##frame", app.frameHistory);
    const auto& memory = app.gpu.memory;
    ImGui::Text("GPU buffers   %u live   %llu created", memory.liveBuffers,
                static_cast<unsigned long long>(memory.buffersCreated));
    if (memory.Available()) {
      auto segment = [&](const char* label, MemoryBudget::Segment info, const auto& history) {
        ImGui::Text("%s   %.1f / %.1f MiB", label, double(info.used) / MemoryBudget::MiB,
                    double(info.budget) / MemoryBudget::MiB);
        ImGui::PushID(label);
        ImGui::PlotLines("##usage", history.data(), int(history.size()), memory.cursor, nullptr, 0, FLT_MAX, {-1, 48});
        ImGui::PopID();
      };
      segment("Local GPU memory", memory.local, memory.localHistory);
      if (memory.shared.budget) segment("Shared GPU memory", memory.shared, memory.sharedHistory);
    } else ImGui::TextDisabled("DXGI budget unavailable for this device");
    const auto& r = app.renderer;
    ImGui::Text("Visibility   %u outside view   %u hidden   %u blockers",
                r.Stats().culled,r.Stats().occluded,r.Stats().blockers);
    ImGui::Text("Texture residency   %u previews   %u / %u details   %u requested",
                r.Stats().texturePreviews,r.Stats().textureDetails,r.Stats().detailCapacity,r.Stats().detailWanted);
    ImGui::Text("Unused faces %d   Static restores %d   Cache fills %d",
                r.Stats().unusedFaces,r.Stats().staticHits,r.Stats().staticFills);
    ImGui::Text("Local shadow views %d   Reused %d   Lights over budget %d", r.Stats().localViews,r.Stats().reusedViews, r.Stats().skippedShadows);
    const auto& batches=r.Stats().batches;
    ImGui::Text("Opaque ranges %u  ->  %u draws per pass",batches.visible,
                batches.visible-batches.merged-batches.instances);
    ImGui::Text("Instance groups %u   Saved %u draws   Merged ranges %u",
                batches.groups,batches.instances,batches.merged);
    ImGui::Text("Shadow draws %u   Saved by batching %u",r.Stats().shadowDrawCalls,batches.shadowSaved);
    ImGui::TextDisabled("Batch breaks by primary cause");
    ImGui::Text("Geometry / gap %u   State %u   Depth band %u",batches.geometry,batches.state,batches.bucket);
    ImGui::Text("Full groups %u   Masked singles %u",batches.full,batches.masks);
    ImGui::Text("Fog path   %s",!r.fogDispatched ? "No volume" :
                r.screenFogActive ? "High / screen space" : "Froxel grid");
    ImGui::TextDisabled("CPU command recording time (excludes GPU execution)");
    const char* stages[]={"Setup and uploads","Visibility and scene","Sun maps","Local maps","Depth and culling","Fog"};
    for(int i=0;i<6;++i) ImGui::Text("%s  %.3f ms",stages[i],r.stageMs[i]);
    const char* names[] = {"Pre-color total", "Scene", "Overlay"};
    for (int i = 0; i < 3; ++i) {
      ImGui::Text("%-9s CPU %.3f ms", names[i], r.cpuPassMs[i]);
    }
    if (auto g = app.scene.geometry)
      ImGui::Text("CSG groups rebuilt on last edit  %zu / %zu", g->rebuilt, g->islands.size());
  }
  ImGui::End();
}

void LiveEditor::LogPanel()
{
  if (!ImGui::Begin("Output Log", &showLog_)) {
    ImGui::End();
    return;
  }
  LogSink& log = Log();
  if (ImGui::Button("Clear")) {
    std::lock_guard<std::mutex> lock(log.mutex);
    log.lines.clear();
  }
  ImGui::SameLine();
  logFilter_.Draw("##filter", ImGui::GetContentRegionAvail().x);
  if (ImGui::IsItemHovered() && !logFilter_.IsActive()) ImGui::SetTooltip("Filter (\"word\", \"-word\" excludes)");
  ImGui::Separator();
  if (ImGui::BeginChild("##lines", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
    static size_t seen = 0;
    const bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f;
    std::lock_guard<std::mutex> lock(log.mutex);
    for (const auto& [priority, text] : log.lines) {
      if (!logFilter_.PassFilter(text.c_str())) continue;
      const bool bad = priority >= SDL_LOG_PRIORITY_ERROR || text.find("fail") != std::string::npos;
      const bool warn = priority == SDL_LOG_PRIORITY_WARN || text.rfind("  [", 0) == 0;
      if (bad) ImGui::TextColored(ui::kError, "%s", text.c_str());
      else if (warn) ImGui::TextColored(ui::kWarning, "%s", text.c_str());
      else ImGui::TextUnformatted(text.c_str());
    }
    if (log.added != seen && atBottom) ImGui::SetScrollHereY(1.0f);
    seen = log.added;
  }
  ImGui::EndChild();
  ImGui::End();
}

namespace {

// The Outliner tree: a two-column table (name, type) with folders as tree nodes.
class TreeOutliner : public OutlinerBuilder {
public:
  explicit TreeOutliner(const ImGuiTextFilter& filter) : filter_(filter) {}
  bool BeginFolder(const char* icon, const char* name, int count) override
  {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if (filter_.IsActive()) ImGui::SetNextItemOpen(true);
    char label[128];
    std::snprintf(label, sizeof(label), "%s  %s###%s", icon, name, name);
    const bool open = ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_DefaultOpen);
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%d", count);
    return open;
  }
  void EndFolder() override { ImGui::TreePop(); }
  bool Row(const char* icon, const std::string& name, const char* type, bool selected, bool dim, uint32_t objectId) override
  {
    if (!filter_.PassFilter(name.c_str()) && !filter_.PassFilter(type)) return false;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushID(++id_);
    if (dim) ImGui::PushStyleColor(ImGuiCol_Text, ui::kTextDim);
    const std::string label = std::string(icon) + "  " + name;
    ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAllColumns |
                                         (selected ? ImGuiTreeNodeFlags_Selected : 0));
    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left) || (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter));
    if (objectId) ReorderTarget(objectId, name);
    if (selected && scrollTo_) ImGui::SetScrollHereY(0.5f);
    if (dim) ImGui::PopStyleColor();
    ImGui::PopID();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", type);
    return clicked;
  }
  void ReorderTarget(uint32_t id, const std::string& name)
  {
    if (ImGui::BeginDragDropSource()) {
      ImGui::SetDragDropPayload("WORLD_BRUSH", &id, sizeof(id));
      ImGui::TextUnformatted(name.c_str());
      ImGui::EndDragDropSource();
    }
    if (!ImGui::BeginDragDropTarget()) return;
    const auto flags = ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
    if (const auto* payload = ImGui::AcceptDragDropPayload("WORLD_BRUSH", flags)) {
      const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
      const bool after = ImGui::GetMousePos().y > (a.y + b.y) * .5f;
      const float y = after ? b.y : a.y;
      ImGui::GetWindowDrawList()->AddLine({a.x, y}, {b.x, y}, IM_COL32(80, 190, 255, 255), 2);
      if (payload->IsDelivery()) {
        source_ = *static_cast<const uint32_t*>(payload->Data);
        target_ = id;
        after_ = after;
      }
    }
    ImGui::EndDragDropTarget();
  }
  uint32_t source_ = 0, target_ = 0;
  bool after_ = false;
  bool scrollTo_ = false;

private:
  const ImGuiTextFilter& filter_;
  int id_ = 0;
};

}  // namespace

// Everything in the level, by kind: each tool layer adds its folders (the
// cave from Carver; lights and objects here).
void LiveEditor::ScenePanel(App& app)
{
  if (!ImGui::Begin("Outliner")) {
    ImGui::End();
    return;
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  outlinerFilter_.Draw("##search");
  if (!outlinerFilter_.IsActive()) {  // placeholder text
    const ImVec2 r = ImGui::GetItemRectMin();
    ImGui::GetWindowDrawList()->AddText(ImVec2(r.x + ImGui::GetStyle().FramePadding.x, r.y + ImGui::GetStyle().FramePadding.y),
                                        ImGui::GetColorU32(ImGuiCol_TextDisabled), "Search...");
  }
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersOuterH |
                                ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp;
  if (ImGui::BeginTable("outliner", 2, flags)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Item Label", ImGuiTableColumnFlags_WidthStretch, 0.68f);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.32f);
    ImGui::TableHeadersRow();
    ui::PushSelectionColors();
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, 10.0f);
    TreeOutliner tree(outlinerFilter_);
    app.Tools()->OutlinerItems(app, tree);
    if (tree.source_) app.scene.MoveObject(tree.source_, tree.target_, tree.after_);
    ImGui::PopStyleVar();
    ui::PopSelectionColors();
    ImGui::EndTable();
  }
  ImGui::End();
}

void LiveEditor::OutlinerItems(App& app, OutlinerBuilder& out)
{
  const bool focused = app.focusOwner == this;
  if (out.BeginFolder(ICON_LC_LIGHTBULB, "Lights", static_cast<int>(app.scene.lights.size()))) {
    for (const Light& l : app.scene.lights) {
      const bool selected = focused && selection_.kind == Kind::Light && selection_.id == l.id;
      if (out.Row(l.type == LightType::Spot ? ICON_LC_CONE : ICON_LC_LIGHTBULB, l.name,
                  l.type == LightType::Spot ? "Spot Light" : "Point Light", selected, !l.enabled)) {
        selection_ = {Kind::Light, l.id};
        app.focusOwner = this;
      }
    }
    out.EndFolder();
  }
  auto& probes=app.scene.render.reflectionProbes;
  if(!probes.empty() && out.BeginFolder(ICON_LC_BOX,"Reflection probes",int(probes.size()))) {
    for(auto& z:probes)
      if(out.Row(ICON_LC_APERTURE,z.name,"Reflection",focused && SelectedReflection(app)==&z,!z.enabled,z.id)) {
        selection_={Kind::Reflection,z.id};
        app.focusOwner=this;
      }
    out.EndFolder();
  }
  auto& zones=app.scene.render.fogZones;
  if (!zones.empty() && out.BeginFolder(ICON_LC_CLOUD_FOG,"Fog volumes",int(zones.size()))) {
    for (auto& z:zones)
      if (out.Row(ICON_LC_CLOUD_FOG,z.name,"Mist",focused && SelectedFog(app)==&z,!z.enabled,z.id)) {
        selection_={Kind::Fog,z.id};
        app.focusOwner=this;
      }
    out.EndFolder();
  }
  if (out.BeginFolder(ICON_LC_BOX, "Objects", static_cast<int>(app.scene.objects.size()))) {
    for (const Object& o : app.scene.objects) {
      const char* type = boost::describe::enum_to_string(o.brushType, "?");
      const bool selected = focused && selection_.kind == Kind::Object && selection_.id == o.id;
      if (out.Row(ICON_LC_BOX, o.name, type, selected, false, o.id)) {
        selection_ = {Kind::Object, o.id};
        app.focusOwner = this;
      }
    }
    out.EndFolder();
  }
}

// Keep the editor independent of the Content Browser's visibility and dock.
static SurfaceMaterial& NewMaterial(MaterialLibrary& library,std::string name={})
{
  auto& editor=Surfaces();
  if (name.empty()) name="Material";
  const auto base=name;
  for (int n=2;std::any_of(library.entries.begin(),library.entries.end(),
       [&](auto& m){return m.name==name;});++n) name=base+" "+std::to_string(n);
  auto& m=library.entries.emplace_back();
  m.name=name;
  m.assetId=NewContentId();
  editor.filter.Clear();
  editor.selected=name;
  editor.open=true;
  editor.focusName=true;
  editor.status="New level material. Save to project to reuse it in other levels.";
  return m;
}

void MaterialPicker(const char* label,std::string& slot,MaterialLibrary& library,bool inherit,bool actor)
{
  const char* fallback=inherit ? "Inherit" : "Use base color";
  auto assign=[&](const SurfaceMaterial& m) {
    slot=actor && !m.assetId.empty() ? "asset://"+m.assetId : m.name;
  };
  auto matches=[&](const SurfaceMaterial& m) {
    return slot==m.name || (!m.assetId.empty() && slot=="asset://"+m.assetId);
  };
  auto active=std::find_if(library.entries.begin(),library.entries.end(),matches);
  const char* preview=slot.empty() ? fallback :
    active!=library.entries.end() ? active->name.c_str() : slot.c_str();
  ImGui::PushID(label);
  ImGui::SetNextWindowSizeConstraints({280,0},{640,430});
  if (!ImGui::BeginCombo(label,preview,ImGuiComboFlags_HeightLarge)) {
    if (ImGui::BeginDragDropTarget()) {
      if (auto* p=ImGui::AcceptDragDropPayload("CARVER_SURFACE");p && p->DataSize>1) {
        const std::string value=static_cast<const char*>(p->Data);
        if (value.starts_with("project://")) {
          std::string status;
          auto id=value.substr(10);
          if (UseSurface(library,id,status))
            for (auto& m:library.entries) if (m.assetId==id) {assign(m);break;}
          Surfaces().status=status;
        } else for (auto& m:library.entries) if (m.name==value) {assign(m);break;}
      }
      ImGui::EndDragDropTarget();
    }
    ImGui::PopID();
    return;
  }
  // Only one combo can own this popup. Read project metadata once on open.
  struct Choice {std::string name,id;};
  static std::vector<Choice> project;
  static ImGuiTextFilter search;
  static std::string error;
  if (ImGui::IsWindowAppearing()) {
    project.clear(); search.Clear(); error.clear();
    for (auto& id:ContentIndex(true)) {
      if (std::any_of(library.entries.begin(),library.entries.end(),[&](auto& m){return m.assetId==id;})) continue;
      try {project.push_back({ReadSurface(id).name,id});}
      catch(const std::exception& e) {error=e.what();}
    }
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(-1);
  bool enter=ImGui::InputTextWithHint("##search","Search level and project...",search.InputBuf,
    sizeof(search.InputBuf),ImGuiInputTextFlags_EnterReturnsTrue);
  if (ImGui::IsItemEdited() || enter) search.Build();
  if (ImGui::Button("+ Create and assign")) {
    assign(NewMaterial(library,search.InputBuf));
    ImGui::CloseCurrentPopup();
    ImGui::EndCombo();
    ImGui::PopID();
    return;
  }
  if (active!=library.entries.end()) {
    ImGui::SameLine();
    if (ImGui::Button("Edit current")) {
      auto& editor=Surfaces();
      editor.selected=active->name; editor.open=true; editor.filter.Clear();
      ImGui::CloseCurrentPopup();
    }
  }
  if (!error.empty()) ImGui::TextWrapped("%s",error.c_str());
  if (!search.IsActive() && ImGui::Selectable(fallback,slot.empty())) slot.clear();
  int count=0;
  for (auto& m:library.entries) {
    if (m.name.empty() || !search.PassFilter(m.name.c_str())) continue;
    ImGui::PushID(&m);
    auto c=library.Effective(m).baseColor.rgb;
    ImGui::ColorButton("##color",{c.x,c.y,c.z,1},ImGuiColorEditFlags_NoTooltip,{15,15});
    ImGui::SameLine();
    if (ImGui::Selectable(m.name.c_str(),matches(m)) || (enter && count==0)) {
      assign(m); ImGui::CloseCurrentPopup();
    }
    ++count;
    ImGui::PopID();
  }
  bool heading=false;
  for (auto& m:project) {
    if (!search.PassFilter(m.name.c_str())) continue;
    if (!heading) {ImGui::SeparatorText("Project");heading=true;}
    ImGui::PushID(m.id.c_str());
    if (ImGui::Selectable(m.name.c_str(),false,ImGuiSelectableFlags_NoAutoClosePopups) || (enter && count==0)) {
      if (UseSurface(library,m.id,error)) {
        assign(library.entries.back()); ImGui::CloseCurrentPopup();
      }
    }
    ImGui::PopID();
    ++count;
  }
  if (!count) ImGui::TextDisabled("No matches. Create a material above.");
  ImGui::EndCombo();
  ImGui::PopID();
}

static bool RenameLevelMaterial(Scene& scene,SurfaceMaterial& m,const std::string& name) {
  if (name.empty() || std::any_of(scene.materials.entries.begin(),scene.materials.entries.end(),
      [&](auto& e){return &m!=&e && e.name==name;})) return false;
  auto rename=[&](std::string& ref){if(ref==m.name) ref=name;};
  rename(scene.materials.rock);
  for(auto& asset:scene.models) for(auto& slot:asset.slots) rename(slot.material);
  for(auto& o:scene.objects) {
    rename(o.material);
    for(auto& slot:o.overrides) rename(slot.material);
    for(int f=0;f<6;f++) rename(o.faceMaterials.At(f));
  }
  m.name=name;
  return true;
}
static void MapInput(const char* label,std::string& value) {
  ImGui::InputText(label,&value);
  if (ImGui::BeginDragDropTarget()) {
    if(auto* data=ImGui::AcceptDragDropPayload("CARVER_MAP")) value=static_cast<const char*>(data->Data);
    ImGui::EndDragDropTarget();
  }
}
#include "MaterialEditor.inl"
static void MaterialPanel(Scene& scene,MaterialBrowser& browser)
{
  auto& library=scene.materials;
  ImGui::PushID("surfaceLibrary");

  if (ImGui::Button("+ Material")) NewMaterial(library);
  ImGui::SameLine();
  auto parent=std::find_if(library.entries.begin(),library.entries.end(),
    [&](auto& candidate){return candidate.name==browser.selected;});
  ImGui::BeginDisabled(parent==library.entries.end());
  if (ImGui::Button("+ Instance") && parent!=library.entries.end()) CreateInstance(library,*parent);
  ImGui::EndDisabled();
  ImGui::SameLine();
  const bool slate=ImGui::Button("Add Slate");
  if (slate) {
    int i=1;
    std::string name;
    do { name=(slate ? "Slate " : "Material ")+std::to_string(i++); }
    while (std::any_of(library.entries.begin(),library.entries.end(),[&](const auto& m){return m.name==name;}));
    auto& entry=library.entries.emplace_back();
    entry.name=name;
    entry.assetId=NewContentId();
    browser.selected=name;
    browser.filter.Clear();
    if (slate) {
      entry.baseMap="slate_base.png";
      entry.normalMap="slate_normal.png";
      entry.ormMap="slate_orm.png";
      entry.tilesPerMeter=.5f;
      entry.normalStrength=.75f;
      entry.roughness=1.f;
      entry.dampTint.rgb={.55f,.64f,.72f};
      entry.floorTint.rgb={1.f,.92f,.82f};
      entry.macroVariation=.14f;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Reload maps")) library.cached.reset();
  ImGui::TextWrapped("PNG / JPEG under assets/textures. ORM channels are occlusion, roughness and metallic. Opacity below 1 enables sorted translucent rendering.");
  if (library.cached) {
    ImGui::Text("%d / %u resident previews (128 px)",int(library.cached->names.size()),TexturePages::limit);
    if (!library.cached->errors.empty()) ImGui::TextColored(ui::kWarning,"%s",library.cached->errors.c_str());
  }
  if (browser.selected.empty() && !library.entries.empty()) browser.selected=library.entries.front().name;
  if (ImGui::BeginChild("Materials list",{ImGui::GetContentRegionAvail().x*.32f,0},ImGuiChildFlags_Borders|ImGuiChildFlags_ResizeX)) {
    if (library.cached && ImGui::TreeNode("Drag maps to inputs")) {
      auto& pages=*library.cached;
      for (int i=0;i<int(pages.names.size());i++) {
        auto path=pages.names[i].substr(2);
        ImGui::PushID(i);
        auto c=pages.Sample(i,{.5f,.5f});
        ImGui::ColorButton("##swatch",{c.r,c.g,c.b,1});
        ImGui::SameLine();
        auto file=std::filesystem::path(path).filename().string();
        ImGui::Selectable(file.c_str());
        if(ImGui::BeginDragDropSource()) {
          ImGui::SetDragDropPayload("CARVER_MAP",path.c_str(),path.size()+1);
          ImGui::TextUnformatted(file.c_str());
          ImGui::EndDragDropSource();
        }
        ImGui::PopID();
      }
      ImGui::TreePop();
    }
    browser.filter.Draw("##Search",-1);
    ImGui::SetItemTooltip("Filter materials by name");
    for (auto& m:library.entries) {
      if (!browser.filter.PassFilter(m.name.c_str())) continue;
      ImGui::PushID(&m);
      auto c=library.Effective(m).baseColor.rgb;
      ImGui::ColorButton("Tint",{c.x,c.y,c.z,1},ImGuiColorEditFlags_NoTooltip);
      ImGui::SameLine();
      if (ImGui::Selectable(m.name.c_str(),browser.selected==m.name)) browser.selected=m.name;
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("Surface")) {
    auto it=std::find_if(library.entries.begin(),library.entries.end(),[&](auto& m){return m.name==browser.selected;});
    if (it==library.entries.end()) ImGui::TextWrapped("Choose a material or create one above.");
    else {
      auto& m=*it;
      ImGui::PushID(int(it-library.entries.begin()));
      std::string name=m.name;
      if (browser.focusName) {ImGui::SetKeyboardFocusHere();browser.focusName=false;}
      if (ImGui::InputText("Name",&name,ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll)) {
        if (!RenameLevelMaterial(scene,m,name)) ImGui::OpenPopup("Name unavailable");
        else browser.selected=name;
      }
      ImGui::SetItemTooltip("Press Enter to rename in this scene.");
      if (ImGui::BeginPopup("Name unavailable")) {
        ImGui::TextUnformatted("Choose a unique, non-empty name.");
        ImGui::EndPopup();
      }
      const bool imported=m.assetId.find('/')!=std::string::npos;
      if (ImGui::Button(imported?"Save independent copy":"Save to project"))
        browser.changed=SaveSurface(m,browser.status);
      if (!browser.status.empty()) ImGui::TextWrapped("%s",browser.status.c_str());
      MaterialFields(library,m);
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  ImGui::PopID();
}

namespace {
struct ImportDialogState {
  std::mutex mutex;
  bool open=false;
  std::string picked;
};
ImportDialogState picker;
void SDLCALL PickedModel(void*,const char* const* files,int) {
  std::lock_guard lock(picker.mutex);
  if (files && files[0]) picker.picked=files[0];
  picker.open=false;
}
}
#include "FogEditor.inl"
ReflectionProbe* LiveEditor::SelectedReflection(App& app) {
  if(selection_.kind==Kind::Reflection)
    for(auto& z:app.scene.render.reflectionProbes) if(z.id==selection_.id) return &z;
  return nullptr;
}

void LiveEditor::AddReflection(App& app,bool duplicate) {
  auto& r=app.scene.render;
  if(r.reflectionProbes.size()>=ReflectionProbe::limit) return;
  ReflectionProbe probe;
  if(auto* old=SelectedReflection(app);duplicate && old) {
    probe=*old;
    probe.transform.position.x+=1;
  } else probe.transform.position=SpawnPoint(app)+glm::vec3(0,1,0);
  probe.id=app.scene.NewId();
  probe.name="Reflection "+std::to_string(probe.id);
  r.reflectionProbes.push_back(probe);
  selection_={Kind::Reflection,probe.id};
  app.focusOwner=this;
}
#include "ContentBrowser.inl"
static void StopContent() {
  auto& c=Content();
  c.progress.cancel=true;
  if (c.task.valid()) c.task.wait();
}

static void DrawMaterialEditor(App& app)
{
  auto& editor=Surfaces();
  if (editor.open) {
    editor.open=false;
    editor.visible=true;
    ImGui::SetNextWindowFocus();
  }
  if (!editor.visible) return;
  ImGui::SetNextWindowSize({840,620},ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Material Editor",&editor.visible)) {
    ui::ResetColumn resets;
    MaterialPanel(app.scene,editor);
  }
  ImGui::End();
}

void LiveEditor::AssetsPanel(App& app)
{
  auto& browser=Surfaces();
  ImGui::SetNextWindowSize({830,590},ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Content Browser",&showAssets_)) { ImGui::End(); return; }
  ui::ResetColumn resets;
  if (ImGui::BeginTabBar("Library")) {
    auto& content=Content();
    if (ImGui::BeginTabItem("Project")) {
      if (browser.changed) {content.initialized=false;browser.changed=false;}
      bool level=false;
      content.Draw(app,importStatus_,browser,*this,dragging_,level);
      if (level) fileAction_=FileAction::Open;
      ImGui::EndTabItem();
    }
    auto meshFlags=content.meshTab?ImGuiTabItemFlags_SetSelected:ImGuiTabItemFlags_None;
    content.meshTab=false;
    if (ImGui::BeginTabItem("Level meshes",nullptr,meshFlags)) {
      auto& scene=app.scene;
      ImGui::TextWrapped("Click Place, then click in the viewport or drag the button there. Esc cancels.");
      if (!importStatus_.empty()) ImGui::TextWrapped("%s",importStatus_.c_str());
      if (scene.models.empty()) ImGui::TextDisabled("Add a project asset to this level first.");
      for (auto& asset:scene.models) {
        ImGui::PushID(&asset);
        if (asset.name==content.focusMesh) {
          ImGui::SetScrollHereY(.1f);
          ImGui::SetNextItemOpen(true);
          content.focusMesh.clear();
        }
        if (ImGui::TreeNodeEx("model",ImGuiTreeNodeFlags_DefaultOpen,"%s",asset.name.c_str())) {
          ImGui::TextWrapped("%s",asset.source.c_str());
          const std::string place="scene.model."+asset.name;
          if (ImGui::Button("Place static mesh")) app.placing=place;
          if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("CAVE_PLACE",place.c_str(),place.size()+1);
            ImGui::TextUnformatted(asset.name.c_str());
            ImGui::EndDragDropSource();
            app.placing=place;
            dragging_=true;
          }
          if (asset.assetId.empty()) {
            ImGui::SameLine();
            if (ImGui::Button("Reimport legacy model")) {
              if (ImportModel(scene,asset.source,asset.name,asset.scale,importStatus_)) {
                app.MarkCollisionDirty();
                importStatus_="Legacy model updated.";
              }
            }
          }
          if (!asset.Geometry()) ImGui::TextColored(ui::kWarning,"Missing mesh cache. Reimport the source.");
          for (auto& slot:asset.slots) {
            ImGui::PushID(&slot);
            ImGui::BeginDisabled(slot.material.empty());
            if (ImGui::SmallButton("Edit")) {
              browser.selected=slot.material;
              browser.filter.Clear();
              browser.open=true;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            MaterialPicker(slot.key.c_str(),slot.material,scene.materials);
            ImGui::PopID();
          }
          ImGui::TreePop();
        }
        ImGui::PopID();
      }
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }
  ImGui::End();
}

void LiveEditor::InspectorPanel(App& app)
{
  if (!ImGui::Begin("Details")) {
    ImGui::End();
    return;
  }
  ui::ResetColumn resets;
  if (!app.Tools()->DetailsPanel(app))
    ImGui::TextDisabled("Select something in the viewport or the Outliner to see its details.");
  ImGui::End();
}

static void BindingDetails(App& app,const ActorAsset& asset,ActorBindings& links)
{
  if (asset.logic.slots.empty() && links.empty()) return;
  ImGui::SeparatorText("Bindings");
  for (auto& slot:asset.logic.slots) {
    ImGui::PushID(std::to_string(slot.id).c_str());
    ImGui::TextUnformatted(slot.name.c_str());
    auto match=[&](const ActorBinding& b){ return b.slot==slot.id; };
    auto it=std::find_if(links.begin(),links.end(),match);
    ActorBinding current=it==links.end() ? ActorBinding{} : *it;
    bool changed=false;
    std::string label=current.instance ? "Missing target #"+std::to_string(current.instance) : "Unassigned";
    auto choices=[&](bool menu) {
      auto option=[&](uint32_t id,const std::string& name,const std::string& type,uint64_t part) {
        bool selected=current.instance==id && current.asset==type && current.component==part;
        auto text=name+" #"+std::to_string(id);
        if (selected) label=text;
        if (menu && ImGui::Selectable((text+"##"+std::to_string(part)).c_str(),selected)) {
          current={slot.id,id,type,part};
          changed=true;
        }
      };
      if (slot.kind==SlotKind::Object) {
        for (auto& obj:app.scene.objects) option(obj.id,obj.name,"",0);
        return;
      }
      for (auto& p:app.scene.actors) if (p.enabled) {
        auto* source=FindActorAsset(app.actorAssets,p.asset);
        if (!source) continue;
        if (slot.kind==SlotKind::Actor) option(p.id,p.name,p.asset,0);
        else for (size_t i=0;i<source->components.size();++i) {
          auto& c=source->components[i];
          if (SlotAccepts(slot,c)) option(p.id,p.name+" / "+ComponentName(c)+" ["+std::to_string(i+1)+"]",p.asset,ComponentId(c));
        }
      }
    };
    choices(false);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##assignment",label.c_str())) {
      if (ImGui::Selectable("Clear assignment")) {current={};changed=true;}
      choices(true);
      ImGui::EndCombo();
    }
    if (changed) {
      std::erase_if(links,match);
      if (current.instance) links.push_back(current);
    }
    ImGui::PopID();
  }
  auto orphan=[&](const ActorBinding& b){return !FindSlot(asset,b.slot);};
  if (std::any_of(links.begin(),links.end(),orphan) && ImGui::Button("Clear removed inputs"))
    std::erase_if(links,orphan);
}

bool LiveEditor::DetailsPanel(App& app)
{
  if (app.focusOwner != this && app.focusOwner != nullptr) return false;
  if(auto* z=SelectedReflection(app)) {
    inspect::Inspect("name",z->name);
    ImGui::Checkbox("Enabled",&z->enabled);
    inspect::Inspect("transform",z->transform);
    z->transform.scale=glm::clamp(z->transform.scale,glm::vec3(.1f),glm::vec3(20000));
    ImGui::TextWrapped("Place the center in open air. Scale is the full influence box in metres. Captured after the hybrid bake.");
    if(!app.scene.render.hybridLighting) ImGui::Checkbox("Enable hybrid lighting",&app.scene.render.hybridLighting);
    return true;
  }
  if (auto* z=SelectedFog(app)) {
    if (!app.scene.render.volumetricFog) ImGui::Checkbox("Enable volumetric fog",&app.scene.render.volumetricFog);
    MistDetails(*z);
    return true;
  }
  if (auto* actor=SelectedActor(app)) {
    if (ImGui::BeginCombo("Actor asset",actor->asset.c_str())) {
      for (const auto& asset:app.actorAssets)
        if (asset.kind==ActorKind::Object && ImGui::Selectable(asset.name.c_str(),actor->asset==asset.name))
          if (actor->asset!=asset.name) { actor->bindings.clear(); actor->asset=asset.name; }
      ImGui::EndCombo();
    }
    if (ImGui::Button("Edit actor asset")) openActor=actor->id;
    if (auto* source=FindActorAsset(app.actorAssets,actor->asset)) BindingDetails(app,*source,actor->bindings);
    inspect::Inspect("name",actor->name);
    inspect::Inspect("enabled",actor->enabled);
    inspect::Inspect("transform",actor->transform);
    actor->transform.scale=glm::max(actor->transform.scale,glm::vec3(kMinBrushSize));
    return true;
  }
  if (Object* o = SelectedObject(app)) {
    ImGui::TextUnformatted(ICON_LC_BOX);
    ImGui::SameLine();
    ImGui::TextUnformatted(o->name.c_str());
    ImGui::Separator();
    // Material slots use the library pickers below.
    inspect::Inspect("name",o->name);
    if (o->model.empty()) {
      inspect::Inspect("brushType",o->brushType,BrushType::Additive);
      inspect::Inspect("shape",o->shape,PrimitiveShape::Box);
    } else ImGui::Text("Imported model   %s",o->model.c_str());
    inspect::Inspect("transform",o->transform);
    if (o->material.empty()) inspect::Inspect("albedo",o->albedo);
    inspect::Inspect("collides",o->collides);
    MaterialPicker("Surface",o->material,app.scene.materials,!o->model.empty());
    if (!o->model.empty() && ImGui::TreeNode("Instance slots")) {
      if (auto* asset=FindModel(app.scene,o->model)) for(auto& slot:asset->slots) {
        auto current=o->SlotName(slot.key,slot.material);
        auto value=current;
        MaterialPicker(slot.key.c_str(),value,app.scene.materials,true);
        if (value!=current) o->AssignSlot(slot.key,value);
      }
      ImGui::TreePop();
    }
    if (o->brushType!=BrushType::Standalone && ImGui::TreeNode("Face overrides")) {
      const char* faces[]={"+X","-X","+Y","-Y","+Z","-Z"};
      for(int f=0;f<6;++f) MaterialPicker(faces[f],o->faceMaterials.At(f),app.scene.materials,true);
      ImGui::TreePop();
    }
    o->transform.scale = glm::max(o->transform.scale, glm::vec3(kMinBrushSize));
    ImGui::TextWrapped(o->brushType == BrushType::Standalone ? "Independent static mesh." :
                       "Evaluated top to bottom. Drag rows in Objects to reorder.");
    return true;
  }
  if (Light* l = SelectedLight(app)) {
    ImGui::TextUnformatted(l->type == LightType::Spot ? ICON_LC_CONE : ICON_LC_LIGHTBULB);
    ImGui::SameLine();
    ImGui::TextUnformatted(l->name.c_str());
    ImGui::Separator();
    inspect::Members(*l);
    return true;
  }
  return false;
}

void LiveEditor::SettingsPanel(App& app)
{
  if (frame_ == 5 && app.options.carverDebug.find("worldsettings") != std::string::npos) ImGui::SetNextWindowFocus();  // captures
  if (!ImGui::Begin("World Settings")) {
    ImGui::End();
    return;
  }
  ui::ResetColumn resets;
  RenderSettings& r = app.scene.render;
  const RenderSettings& d = inspect::Defaults<RenderSettings>();
  BindingDetails(app,app.playerAsset,app.scene.playerBindings);
  MaterialPicker("Carver rock",app.scene.materials.rock,app.scene.materials);
  ImGui::Checkbox("Paint Carver surfaces",&carver_.painting);
  if (carver_.painting) {
    auto& brush=carver_.brush;
    MaterialPicker("Brush material",brush.materialId,app.scene.materials);
    ImGui::SliderFloat("Brush radius",&brush.radius,.1f,4.f,"%.2f m");
    ImGui::Checkbox("Erase selected material",&brush.erase);
    ImGui::TextWrapped("Choose a material and click rock to stamp. Esc exits. Larger brushes cover more triangle centers.");
    ImGui::Text("%zu stamps / %zu painted triangles",app.scene.rockPaint.size(),carver_.paintedTriangles);
    if (!app.scene.rockPaint.empty() && ImGui::Button("Remove last stamp")) app.scene.rockPaint.pop_back();
  }
  if (ImGui::Button("Content Browser")) showAssets_=true;
  ImGui::PushTextWrapPos(0.0f);
  if (ImGui::CollapsingHeader(ICON_LC_SUN "  Sun & Sky", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PushID("sun");
    ImGui::SliderFloat(ui::Label("Azimuth"), &r.sun.azimuthDeg, -180.0f, 180.0f, "%.1f deg");
    inspect::Reset(r.sun.azimuthDeg, d.sun.azimuthDeg);
    ImGui::SliderFloat(ui::Label("Elevation"), &r.sun.elevationDeg, -10.0f, 90.0f, "%.1f deg");
    inspect::Reset(r.sun.elevationDeg, d.sun.elevationDeg);
    ImGui::Checkbox(ui::Label("Sun arrow in the view"), &sunGizmo_);
    ImGui::SetItemTooltip("An arrow along the sunlight in front of the camera; turn it with its rotate handles.");
    inspect::Inspect("sunColor", r.sun.sunColor, d.sun.sunColor);
    inspect::Inspect("sunIntensity", r.sun.sunIntensity, d.sun.sunIntensity);
    inspect::Inspect("skyTop", r.sun.skyTop, d.sun.skyTop);
    inspect::Inspect("skyHorizon", r.sun.skyHorizon, d.sun.skyHorizon);
    inspect::Inspect("ground", r.sun.ground, d.sun.ground);
    ImGui::PopID();
  }
  if (ImGui::CollapsingHeader(ICON_LC_CLOUD_SUN "  Ambient & Sky Light", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::TextWrapped("%s",carver_.BakeStatus().c_str());
    if (r.hybridLighting && app.surfelPreview) {
      if (!ValidSurfaceVolume(*app.surfelPreview)) ImGui::TextWrapped("Surface atlas rejected by dimension or memory limits.");
      else ImGui::TextWrapped("%s",app.renderer.SurfaceReady()?"Surface atlas bound":"Surface atlas waiting for upload");
    }
    if (ImGui::Button("Rebuild world lighting")) carver_.RestartBake();
    ImGui::SetItemTooltip("Ignore cached probes and trace the static world again. Surface passes require hybrid lighting.");
    ImGui::PushID("ambient");
    inspect::Inspect("ambient", r.ambient, d.ambient);
    ImGui::SetItemTooltip("Sky light from every direction (sky top above, ground colour below), times how much sky a point sees.");
    inspect::Inspect("hybridLighting", r.hybridLighting, d.hybridLighting);
    ImGui::SetItemTooltip("Use solved surface bounce where available. Disable for legacy volume lighting.");
    if (r.hybridLighting) {
      ImGui::TextUnformatted("Surface storage");
      ImGui::RadioButton("Dense (4A)", &r.surfaceLayout, 0);
      ImGui::RadioButton("Sparse bricks", &r.surfaceLayout, 1);
      ImGui::RadioButton("Virtual surface lightmaps", &r.surfaceLayout, 2);
      ImGui::RadioButton("Continuous sparse (4C)", &r.surfaceLayout, 3);
      if (r.surfaceLayout == 3) {
        ImGui::Checkbox("Adaptive lighting (10D)",&r.adaptiveLighting);
        ImGui::SetItemTooltip("Use spare pages for high contrast. At 32 rays or more, refine sampling after the preview.");
      }
      ImGui::Combo("GI target", &r.refinementLevel, "16 rays (preview)\0" "32 rays\0" "64 rays\0" "128 rays\0");
      ImGui::SetItemTooltip("Additional 16-ray passes run while the editor is idle. The previous result stays visible.");
      if (auto* solved = carver_.Surfels())
        ImGui::Text("GI accumulated: up to %u rays per surfel", solved->completedPasses * 16);
      ImGui::SliderFloat("Bounce smoothing", &r.bounceSmoothing, 0.f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Filter indirect light only. Zero shows raw bounces.");
      ImGui::SliderFloat("Surfel spacing", &r.surfelSpacing, 0.05f, 0.5f, "%.3f m", ImGuiSliderFlags_AlwaysClamp);
      inspect::Reset(r.surfelSpacing, d.surfelSpacing);
      ImGui::SetItemTooltip("Target world spacing. The sample cap and page budget can increase actual spacing.");
      auto gain = [](const char* name, float& value, float fallback) {
        ImGui::SliderFloat(ui::Label(name), &value, 0.f, 4.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        inspect::Reset(value, fallback);
      };
      gain("indirectIntensity", r.indirectIntensity, d.indirectIntensity);
      gain("firstBounce", r.firstBounce, d.firstBounce);
      gain("secondBounce", r.secondBounce, d.secondBounce);
      if (app.surfelPreview) {
        const auto& v = *app.surfelPreview;
        ImGui::TextDisabled("%.3f m cells   %.2f MiB   %u pages",v.cell,
                            double(v.texels.size())/1048576.0,v.pageCount);
        if (auto* set = carver_.Surfels())
          ImGui::TextDisabled("%zu surfels%s",set->count,set->limited ? " (density capped)" : "");
      }
      else if (!carver_.SurfelError().empty()) ImGui::TextWrapped("%s", carver_.SurfelError().c_str());
      else ImGui::TextDisabled("Using probe fallback until surface data is ready.");
    }
    inspect::Inspect("skyOcclusion", r.skyOcclusion, d.skyOcclusion);
    ImGui::SetItemTooltip("In caves, ambient only where the sky is seen (through openings), and no sun where rock seals it off.");
    if (r.skyOcclusion) {
      ImGui::SliderFloat(ui::Label("skyAmbientFloor"), &r.skyAmbientFloor, 0.0f, 1.0f, "%.3f");
      inspect::Reset(r.skyAmbientFloor, d.skyAmbientFloor);
      ImGui::SetItemTooltip("The least ambient kept where no sky is seen (0: pitch dark away from openings).");
      ImGui::SliderFloat(ui::Label("skyBounce"), &r.skyBounce, 0.0f, 4.0f, "%.2f");
      inspect::Reset(r.skyBounce, d.skyBounce);
      ImGui::SetItemTooltip("Reflected sunlight in legacy lighting and probe fallback areas.");
      if (app.skyVolume)
        ImGui::TextDisabled("Sky volume: %d x %d x %d cells, %.5g m per cell (target 0.5 m)", app.skyVolume->dims.x, app.skyVolume->dims.y,
                            app.skyVolume->dims.z, app.skyVolume->cell);
      else
        ImGui::TextDisabled("No sky volume yet (it is baked from the cave).");
    }
    ImGui::PopID();
  }
  if(ImGui::CollapsingHeader(ICON_LC_APERTURE "  Reflections")) {
    ImGui::Checkbox("Automatic placement",&r.autoReflections);
    ImGui::Checkbox("Screen-space reflections",&r.screenReflections);
    ImGui::SetItemTooltip("Smooth surfaces only. Previous-frame history capped at 960 x 540. Misses fall back to local captures.");
    if(!r.hybridLighting) ImGui::Checkbox("Enable hybrid lighting",&r.hybridLighting);
    ImGui::BeginDisabled(r.reflectionProbes.size()>=ReflectionProbe::limit);
    if(ImGui::Button("+ Add reflection probe")) AddReflection(app);
    ImGui::EndDisabled();
  }
  FogControls(app);
  if (ImGui::CollapsingHeader(ICON_LC_APERTURE "  Exposure & Camera")) {
    ImGui::PushID("exposure");
    ImGui::TextDisabled("%s scene color / SDR display",app.renderer.SceneFormat());
    ImGui::SliderFloat("Exposure multiplier",&r.exposure,0.f,8.f,"%.3f");
    auto& grade=r.grade;
    ImGui::SliderFloat("Contrast",&grade.contrast,.5f,2.f);
    ImGui::SliderFloat("Saturation",&grade.saturation,0.f,2.f);
    ImGui::SliderFloat("Warmth",&grade.warmth,-1.f,1.f);
    ImGui::Checkbox("Bloom",&grade.bloom);
    if(grade.bloom) {
      ImGui::SliderFloat("Highlight threshold",&grade.threshold,0.f,8.f);
      ImGui::SetItemTooltip("Brightness after exposure, before tone mapping.");
      ImGui::SliderFloat("Bloom strength",&grade.strength,0.f,1.f);
      ImGui::SliderFloat("Bloom radius",&grade.radius,.25f,3.f);
    }
    if(ImGui::Button("Reset color and bloom")) {grade={};r.exposure=d.exposure;}
    inspect::Inspect("fovDeg", r.fovDeg, d.fovDeg);
    ImGui::PopID();
  }
  if (ImGui::CollapsingHeader(ICON_LC_SUN_MOON "  Shadows")) {
    ImGui::Checkbox("Buried sun containment",&r.sunContainment);
    ImGui::SetItemTooltip("Exclude direct sun outside possible terrain openings. Raw shadow views bypass this check.");
    ImGui::PushID("shadows");
    inspect::Inspect("sunShadows", r.sunShadows, d.sunShadows);
    inspect::Inspect("sunAngularDiameter", r.sunAngularDiameter, d.sunAngularDiameter);
    ImGui::SetItemTooltip("Sun diameter in degrees (0 to 5). Larger values soften distant shadows. Zero skips blocker search.");
    if (ImGui::TreeNode("Advanced")) {
      inspect::Inspect("shadowBias", r.shadowBias, d.shadowBias);
      ImGui::SetItemTooltip("Depth bias in metres. Capped at half a texel or 1 cm, whichever is smaller.");
      inspect::Inspect("shadowNormalBias", r.shadowNormalBias, d.shadowNormalBias);
      ImGui::SetItemTooltip("Receiver normal offset in shadow texels, capped at 0.5.");
      inspect::Inspect("shadowPush", r.shadowPush, d.shadowPush);
      ImGui::SetItemTooltip("Cave depth offset in shadow texels. Capped at one texel or 2 cm. Keeps the silhouette fixed.");
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
  if (ImGui::CollapsingHeader(ICON_LC_PERSON_STANDING "  Player Start")) {
    ui::DragVec3("Player start", app.scene.playerStart, 0.05f);
    if (ImGui::Button("Player start = camera", ImVec2(-FLT_MIN, 0.0f)))
      app.scene.playerStart = app.camera.position - glm::vec3(0, app.Dims().eyeHeight, 0);
    if (ImGui::Button(ICON_LC_PERSON_STANDING "  Edit the player...", ImVec2(-FLT_MIN, 0.0f))) app.showWindow = "Player";
    ImGui::SetItemTooltip("The player (movement, camera, keys, lights) is shared by every level: Window > Player.");
  }
  ImGui::PopTextWrapPos();
  app.Tools()->WorldSettings(app);  // the cave's generation and exterior (Carver)
  ImGui::End();
}

// Unreal's directional light arrow: in front of the camera, along the
// sunlight; its rotate handles turn the sun.
void LiveEditor::SunGizmo(App& app)
{
  if (!sunGizmo_) return;
  SunSky& sun = app.scene.render.sun;
  const glm::vec3 toSun = SunDirection(sun);
  const glm::vec3 anchor = app.camera.position + app.camera.Forward() * 6.0f;
  const glm::vec3 helper = std::abs(toSun.y) < 0.95f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
  const glm::vec3 x = glm::normalize(glm::cross(helper, toSun));
  glm::mat3 rot(x, glm::cross(toSun, x), toSun);
  Im3d::PushColor(Im3d::Color(1.0f, 0.85f, 0.3f, 1.0f));
  Im3d::PushSize(Px(3.0f));
  Im3d::DrawArrow(I3(anchor + toSun * 2.0f), I3(anchor));  // the way the light travels
  Im3d::PopSize();
  Im3d::PopColor();
  Im3d::BeginPoints();
  Im3d::Vertex(I3(anchor + toSun * 2.0f), Px(16.0f), Im3d::Color(1.0f, 0.85f, 0.3f, 1.0f));
  Im3d::End();
  glm::mat4 at(1.0f);
  at[3] = glm::vec4(anchor, 1.0f);
  Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&at));
  if (!app.pointerMode && Im3d::GizmoRotation("sun", &rot[0][0])) {
    const glm::vec3 d = glm::normalize(rot[2]);
    sun.elevationDeg = glm::degrees(std::asin(std::clamp(d.y, -1.0f, 1.0f)));
    sun.azimuthDeg = glm::degrees(std::atan2(d.x, d.z));
  }
  Im3d::PopMatrix();
}

// ---------------------------------------------------------------------------
// In the 3D view: light icons, selection outline, gizmo, click-to-select.
void LiveEditor::Viewport(App& app)
{
  auto drawVolume=[&](const Transform& transform,bool selected,bool reflection) {
    Im3d::Color color(reflection?.98f:.32f,reflection?.65f:.85f,reflection?.26f:.96f,selected?1.f:.35f);
    Im3d::BeginPoints();
    Im3d::Vertex(I3(transform.position),Px(12.f),color);
    Im3d::End();
    auto matrix=ToMatrix(transform);
    auto corner=[&](int k){return I3(glm::vec3(matrix*glm::vec4(k&1?.5f:-.5f,k&2?.5f:-.5f,k&4?.5f:-.5f,1)));};
    Im3d::BeginLines();
    for (int k=0;k<8;k++)
      for (int bit:{1,2,4}) if (!(k&bit)) {
        Im3d::Vertex(corner(k),Px(1.f),color);
        Im3d::Vertex(corner(k|bit),Px(1.f),color);
      }
    Im3d::End();
  };
  for(auto& z:app.scene.render.fogZones) drawVolume(FogTransform(z.transform),SelectedFog(app)==&z,false);
  for(auto& z:app.scene.render.reflectionProbes) drawVolume(z.transform,SelectedReflection(app)==&z,true);
  if(app.view.mode==ViewMode::ReflectionCoverage || app.view.mode==ViewMode::CapturedFaces) {
    if(auto* f=app.renderer.Captures()) {
      Im3d::BeginPoints();
      for(unsigned i=0;i<f->count;++i) {
        auto p=f->data[4*i];
        if(p.w==0) Im3d::Vertex(I3(glm::vec3(p)),Px(12.f),Im3d::Color(.15f,.92f,1.f,1.f));
      }
      Im3d::End();
    }
  }
  ImDrawList* fg = ImGui::GetBackgroundDrawList();

  const ViewportShow& show = app.view.show;
  for (const Light& l : app.scene.lights) {
    const bool selected = selection_.kind == Kind::Light && selection_.id == l.id;
    const glm::vec3 c = glm::clamp(l.color.rgb, 0.0f, 1.0f);
    if (show.lightIcons || selected) {
      Im3d::BeginPoints();
      Im3d::Vertex(I3(l.position), selected ? Px(18.0f) : Px(12.0f), Im3d::Color(c.r, c.g, c.b, l.enabled ? 1.0f : 0.4f));
      Im3d::End();
    }
    if (selected || show.lightRanges) {
      Im3d::PushColor(Im3d::Color(c.r, c.g, c.b, selected ? 0.5f : 0.25f));
      Im3d::PushSize(Px(1.5f));
      if (l.type == LightType::Spot) {
        const glm::vec3 dir = RotationMatrix(l.rotationDeg) * glm::vec3(0, 0, -1);
        const float len = std::min(l.range, 4.0f);
        const float radius = len * std::tan(glm::radians(l.spotAngleDeg * 0.5f));
        Im3d::DrawArrow(I3(l.position), I3(l.position + dir * len));
        Im3d::DrawCircle(I3(l.position + dir * len), I3(-dir), radius);
      } else {
        Im3d::DrawSphere(I3(l.position), l.range);
      }
      Im3d::PopSize();
      Im3d::PopColor();
    }
    ImVec2 sp;
    if ((show.lightLabels || selected) && ToScreen(app, l.position, sp))
      fg->AddText(ImVec2(sp.x + 10, sp.y - 6), IM_COL32(255, 255, 255, 200), l.name.c_str());
  }

  // Where the game's player starts: the player capsule (not while the camera is inside it).
  const PlayerDims ps = app.Dims();
  const glm::vec3 feet = app.scene.playerStart;
  const glm::vec2 away(app.camera.position.x - feet.x, app.camera.position.z - feet.z);
  if (show.playerStart && glm::length(away) > ps.radius + 0.3f) {
    const float r = ps.radius;
    Im3d::PushColor(Im3d::Color(0.45f, 1.0f, 0.45f, 0.8f));
    Im3d::PushSize(Px(1.5f));
    Im3d::DrawCapsule(I3(feet + glm::vec3(0, r, 0)), I3(feet + glm::vec3(0, std::max(ps.height - r, r), 0)), r);
    Im3d::PopSize();
    Im3d::PopColor();
    ImVec2 sp;
    if (ToScreen(app, feet + glm::vec3(0, ps.height, 0), sp))
      fg->AddText(ImVec2(sp.x + 8, sp.y - 8), IM_COL32(140, 255, 140, 220), "Player start");
  }

  for (const auto& p:app.scene.actors) {
    const bool selected=ActiveActor(app)==p.id;
    if (!selected && !p.enabled) continue;
    const auto* asset=FindActorAsset(app.actorAssets,p.asset);
    if (asset) {
      const auto& parts=asset->components;
      for (int i=0;i<int(parts.size());++i) {
        const auto* m=std::get_if<MeshPart>(&parts[i]);
        if (!m || (!m->triggerBox && !(selected && (m->collisionBox || m->overlapBox)))) continue;
        auto world=ToMatrix(p.transform)*PartTransform(parts,i);
        auto corner=[&](int k) { return I3(glm::vec3(world*glm::vec4((k&1)-.5f,((k>>1)&1)-.5f,((k>>2)&1)-.5f,1))); };
        auto color=m->triggerBox ? Im3d::Color(.1f,.95f,.78f,1) : Im3d::Color(1,.65f,.1f,1);
        Im3d::BeginLines();
        for (int k=0;k<8;++k) for (int bit:{1,2,4}) if (!(k&bit)) {
          Im3d::Vertex(corner(k),Px(1.f),color);
          Im3d::Vertex(corner(k|bit),Px(1.f),color);
        }
        Im3d::End();
      }
    }
    if (!selected && asset && Find<MeshPart>(*asset)) continue;
    Im3d::BeginPoints();
    Im3d::Vertex(I3(p.transform.position),selected ? Px(14.f) : Px(9.f),Im3d::Color(1.f,.79f,.25f,1.f));
    Im3d::End();
  }
  auto* object=SelectedObject(app);
  auto* actor=SelectedActor(app);
  // Gizmo on the selection, while this editor has the focus.
  if (app.pointerMode || app.focusOwner != this || !app.placing.empty()) {
  } else if (auto* probe=SelectedReflection(app)) {
    auto& tr=probe->transform;
    auto axes=RotationMatrix(tr.rotationDeg);
    if(Im3d::Gizmo("selection",&tr.position.x,&axes[0][0],&tr.scale.x)) {
      tr.rotationDeg=RotationDegFromMatrix(axes);
      tr.scale=glm::clamp(tr.scale,glm::vec3(.1f),glm::vec3(20000));
    }
  } else if (auto* z=SelectedFog(app)) {
    auto& tr=z->transform;
    auto axes=RotationMatrix(tr.rotationDeg);
    if (Im3d::Gizmo("selection",&tr.position.x,&axes[0][0],&tr.scale.x)) {
      tr.rotationDeg=RotationDegFromMatrix(axes);
      tr=FogTransform(tr);
    }
  } else if (object || actor) {
    auto& tr = actor ? actor->transform : object->transform;
    auto axes = RotationMatrix(tr.rotationDeg);
    if (Im3d::Gizmo("selection", &tr.position.x, &axes[0][0], &tr.scale.x)) {
      tr.rotationDeg = RotationDegFromMatrix(axes);
      tr.scale = glm::max(tr.scale, glm::vec3(kMinBrushSize));
    }
  } else if (Light* l = SelectedLight(app)) {
    if (l->type == LightType::Spot) {
      glm::mat3 rot = RotationMatrix(l->rotationDeg);
      if (Im3d::Gizmo("selection", &l->position.x, &rot[0][0], nullptr)) l->rotationDeg = RotationDegFromMatrix(rot);
    } else {
      Im3d::GizmoTranslation("selection", &l->position.x);
    }
  }

  // Click to select (not on UI, not on a gizmo, not while flying).
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().WantCaptureMouse && !flying_ && !app.clickConsumed &&
      app.placing.empty() && Im3d::GetHotId() == Im3d::Id_Invalid && Im3d::GetActiveId() == Im3d::Id_Invalid) {
    glm::vec3 ro, rd;
    app.CursorRay(ro, rd);
    float best = 1e30f, t = 0.0f;
    Selection picked;
    for(auto& z:app.scene.render.reflectionProbes)
      if(RayHitsSphere(z.transform.position,kLightPickRadius,ro,rd,t) && t<best) {
        best=t;
        picked={Kind::Reflection,z.id};
      }
    for (auto& z:app.scene.render.fogZones)
      if (RayHitsSphere(z.transform.position,kLightPickRadius,ro,rd,t) && t<best) {
        best=t;
        picked={Kind::Fog,z.id};
      }
    for (const Light& l : app.scene.lights)
      if (RayHitsSphere(l.position, kLightPickRadius, ro, rd, t) && t < best) {
        best = t;
        picked = {Kind::Light, l.id};
      }

    uint32_t objectId;
    if (RaycastObjects(app.scene, ro, rd, t, objectId) && t < best) {
      picked={Kind::Object,objectId};
      best=t;
    }
    if (PickActor(app.scene,app.actorAssets,ro,rd,best,objectId)) {
      picked={Kind::Actor,objectId};
      if (ImGui::IsMouseDoubleClicked(0)) openActor=objectId;
    }
    selection_ = picked;
    if (picked.kind != Kind::None) app.focusOwner = this;
  }
  // Selecting from the panels also takes the focus.
  if (selection_.kind != Kind::None && (selection_.kind != lastSelection_.kind || selection_.id != lastSelection_.id))
    app.focusOwner = this;
  lastSelection_ = selection_;
}

void LiveEditor::Shortcuts(App& app)
{
  // Toolbar and menu commands.
  if (app.Requested(App::kCmdSave)) Save(app);

  const ImGuiIO& io = ImGui::GetIO();
  if (io.WantTextInput || flying_) return;
  if (app.actorEditorFocused) return;
  if (!app.gameView && ImGui::IsKeyPressed(ImGuiKey_B, false)) {
    Arm(app, "scene.box");
    app.pointerMode = true;
  }

  const bool ctrl = io.KeyCtrl;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_N, false)) fileAction_ = FileAction::New;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) fileAction_ = FileAction::Open;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
    if (io.KeyShift) fileAction_ = FileAction::SaveAs;
    else app.Request(App::kCmdSave);
  }  // every tool saves its file
  // Undo/redo: the most recent step in any tool (App::undo), whatever has the focus.
  if (ctrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, true)) app.Request(App::kCmdUndo);
  if (ctrl && (ImGui::IsKeyPressed(ImGuiKey_Y, true) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, true))))
    app.Request(App::kCmdRedo);
  if (app.gameView) return;
  // The rest acts on this editor's selection: only while it has the focus.
  if (app.focusOwner != this && app.focusOwner != nullptr) return;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) DuplicateSelection(app);
  if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) DeleteSelection(app);
  if (!ctrl && !io.WantCaptureKeyboard && ImGui::IsKeyPressed(ImGuiKey_F, false)) FocusSelection(app);
}

// Records an undo step once an edit settles: no widget active, no gizmo held.
void LiveEditor::CommitIfSettled(App& app)
{
  if (drag_.axis >= 0 || ImGui::IsAnyItemActive() || Im3d::GetActiveId() != Im3d::Id_Invalid) return;
  if (!inspect::Same(app.scene, recordedScene_)) Record(app, json(app.scene));
}

// A new undo step if the scene changed since the last one; it joins the
// shared undo order, named by what changed.
void LiveEditor::Record(App& app, const json& state)
{
  if (!history_.Commit(state)) return;
  const bool world = state["lights"] == lastCommitted_["lights"] && state["objects"] == lastCommitted_["objects"];
  app.undo.Record(this, world ? "World Settings" : "Scene edit");
  recordedScene_ = app.scene;
  lastCommitted_ = state;
  app.MarkCollisionDirty();
}

void LiveEditor::ApplyState(App& app, const json& state)
{
  Scene s;
  state.get_to(s);
  app.scene = std::move(s);
  Record(app, state);  // reverts and resets are steps; undo/redo states are already the current one
  app.MarkCollisionDirty();
  if (!SelectedObject(app) && !SelectedLight(app) && !SelectedActor(app) && !SelectedFog(app) && !SelectedReflection(app)) selection_ = {};
}

bool LiveEditor::Undo(App& app)
{
  if (!history_.CanUndo()) return false;
  ApplyState(app, history_.Undo());
  recordedScene_ = app.scene;
  lastCommitted_ = json(app.scene);
  return true;
}

bool LiveEditor::Redo(App& app)
{
  if (!history_.CanRedo()) return false;
  ApplyState(app, history_.Redo());
  recordedScene_ = app.scene;
  lastCommitted_ = json(app.scene);
  return true;
}

// ---------------------------------------------------------------------------
void LiveEditor::Save(App& app)
{
  std::string error;
  if (SaveScene(app.options.scenePath, app.scene, &error)) {
    savedScene_ = app.scene;
    savedState_ = json(app.scene).dump();
    status_ = "Saved";
  } else {
    status_ = "Save failed: " + error;
  }
}

glm::vec3 LiveEditor::SpawnPoint(const App& app) const
{
  return app.camera.position + app.camera.Forward() * 4.0f;
}

void LiveEditor::AddLight(App& app, LightType type)
{
  Light l;
  l.id = app.scene.NewId();
  l.type = type;
  l.name = type == LightType::Spot ? "Spot" : "Light";
  l.position = SpawnPoint(app);
  app.scene.lights.push_back(l);
  selection_ = {Kind::Light, l.id};
}

void LiveEditor::AddObject(App& app, PrimitiveShape shape)
{
  Object o;
  o.id = app.scene.NewId();
  o.shape = shape;
  o.name = boost::describe::enum_to_string(shape, "Object");
  o.transform.position = SpawnPoint(app);
  app.scene.objects.push_back(o);
  selection_ = {Kind::Object, o.id};
}

void LiveEditor::DeleteSelection(App& app)
{
  auto& objs = app.scene.objects;
  auto& lights = app.scene.lights;
  if(selection_.kind==Kind::Reflection)
    std::erase_if(app.scene.render.reflectionProbes,[&](const auto& z){return z.id==selection_.id;});
  if (selection_.kind==Kind::Fog)
    std::erase_if(app.scene.render.fogZones,[&](const FogZone& z){return z.id==selection_.id;});
  if (selection_.kind==Kind::Actor)
    std::erase_if(app.scene.actors,[&](const ActorInstance& a){ return a.id==selection_.id; });
  if (selection_.kind == Kind::Object)
    objs.erase(std::remove_if(objs.begin(), objs.end(), [&](const Object& o) { return o.id == selection_.id; }), objs.end());
  if (selection_.kind == Kind::Light)
    lights.erase(std::remove_if(lights.begin(), lights.end(), [&](const Light& l) { return l.id == selection_.id; }), lights.end());
  selection_ = {};
}

void LiveEditor::DuplicateSelection(App& app)
{
  if(SelectedReflection(app)) return AddReflection(app,true);
  if (SelectedFog(app)) return AddFog(app,true);
  if (auto* a=SelectedActor(app)) {
    if (app.scene.actors.size()>=ActorWorld::kMaxActors) return;
    auto copy=*a;
    copy.id=app.scene.NewId();
    copy.name+=" copy";
    copy.transform.position.x+=1;
    app.scene.actors.push_back(copy);
    SelectPlaced(app,copy.id);
    return;
  }
  if (Object* o = SelectedObject(app)) {
    if (!o->model.empty() && !ModelPlacementsFit(app.scene,nullptr,o)) {
      importStatus_="Duplicate would exceed static model budget.";
      showAssets_=true;
      return;
    }
    Object copy = *o;
    copy.id = app.scene.NewId();
    copy.transform.position.x += 1.0f;
    app.scene.objects.push_back(copy);
    selection_ = {Kind::Object, copy.id};
  } else if (Light* l = SelectedLight(app)) {
    Light copy = *l;
    copy.id = app.scene.NewId();
    copy.position.x += 1.0f;
    app.scene.lights.push_back(copy);
    selection_ = {Kind::Light, copy.id};
  }
}

void LiveEditor::FocusSelection(App& app)
{
  glm::vec3 target;
  float radius = 1.0f;
  if(auto* p=SelectedReflection(app)) {
    target=p->transform.position;
    radius=glm::length(p->transform.scale)*.5f;
  } else if (auto* z=SelectedFog(app)) {
    target=z->transform.position;
    radius=glm::length(z->transform.scale)*.5f;
  } else if (auto* a=SelectedActor(app)) {
    target=a->transform.position;
    radius=glm::length(a->transform.scale)*.5f;
  } else if (Object* o = SelectedObject(app)) {
    target = o->transform.position;
    radius = glm::length(o->transform.scale) * 0.5f;
  } else if (Light* l = SelectedLight(app)) {
    target = l->position;
  } else {
    return;
  }
  app.camera.position = target - app.camera.Forward() * std::max(radius * 2.5f, 2.0f);
}

ActorInstance* LiveEditor::SelectedActor(App& app)
{
  if (selection_.kind==Kind::Actor)
    for (auto& a:app.scene.actors) if (a.id==selection_.id) return &a;
  return nullptr;
}

Object* LiveEditor::SelectedObject(App& app)
{
  if (selection_.kind != Kind::Object) return nullptr;
  for (Object& o : app.scene.objects)
    if (o.id == selection_.id) return &o;
  return nullptr;
}

Light* LiveEditor::SelectedLight(App& app)
{
  if (selection_.kind != Kind::Light) return nullptr;
  for (Light& l : app.scene.lights)
    if (l.id == selection_.id) return &l;
  return nullptr;
}

}  // namespace cave
