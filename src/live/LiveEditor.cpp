#include "LiveEditor.h"
#include <carver/LightTiles.h>
#include <carver/LandmassResize.h>
#include <carver/LandLook.h>
#include <carver/RegionCook.h>
#include "LevelCommands.h"
#include "WaterResize.h"
#include "ArrangeLevel.h"
#include "LinkedMembers.h"
#include <carver/SculptProjection.h>
#include <carver/SharedCuts.h>
#include <game/Fragments.h>
#include <game/Person.h>
#include <engine/scene/Motion.h>
#include <engine/scene/MoveLibrary.h>
#include "RootMotion.h"
#include "StatesEditor.h"
#include <fstream>
#include <glm/gtc/packing.hpp>
#include <engine/Paths.h>
#include <game/Gameplay.h>
#include <carver_ui/CarverEditor.h>
#include <engine/scene/BlockResize.h>

#include <engine/scene/Picking.h>
#include <engine/scene/ModelUse.h>
#include <engine/scene/ActorPick.h>
#include <live/EditorUi.h>
#include <live/TagField.h>
#include <live/Icons.h>
#include <live/Inspector.h>
#include <live/AssetDraft.h>
#include <live/LightEditor.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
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

void InspectPlacement(const ReflectionField& f,int& focus)
{
  using Space=ReflectionField::Space;
  if(focus>=int(f.count)) focus=-1;
  if(f.demand) {
    ImGui::Text("%u connected areas, %u possible locations",f.regions,f.candidates);
    ImGui::Text("%u locations failed clearance checks",f.rejected);
    ImGui::Text("%u of %u surface samples covered",f.covered,f.demand);
  }
  if(f.passageAttempted)
    ImGui::Text("Passage sites  %u covered, %u valid, %u checked",f.passageCovered,f.passageValid,f.passageAttempted);
  auto label=[&](int i) {
    if(i<0) return std::string("All probes");
    const auto& info=f.placement[i];
    const char* name=info.type==Space::Placed ? "Placed" : info.type==Space::Open ?
                     "Open air" : info.type==Space::Room ? "Room" : "Passage";
    auto text=std::to_string(i+1)+"  "+name;
    if(info.region) text+="  /  Area "+std::to_string(info.region);
    return text;
  };
  if(ImGui::BeginCombo("Show",label(focus).c_str())) {
    for(int k=-1;k<int(f.count);++k)
      if(ImGui::Selectable(label(k).c_str(),focus==k)) focus=k;
    ImGui::EndCombo();
  }
  if(focus<0) {
    ImGui::TextWrapped("Gold = placed, cyan = room, purple = passage, white = open air.");
  } else {
    const auto& info=f.placement[focus];
    const auto* r=f.data.data()+4*focus;
    ImGui::Text("Capture  %.2f  %.2f  %.2f m",r[0].x,r[0].y,r[0].z);
    if(r[0].w<0) ImGui::Text("Sphere radius  %.2f m",1.f/glm::length(glm::vec3(r[1])));
    else ImGui::Text("Box size  %.2f x %.2f x %.2f m",2.f/glm::length(glm::vec3(r[1])),
                2.f/glm::length(glm::vec3(r[2])),2.f/glm::length(glm::vec3(r[3])));
    if(f.demand) ImGui::TextWrapped("Added %u visible samples, including %u glossy samples.",info.added,info.glossy);
    ImGui::TextWrapped("Only the selected outline is shown. Surface colors still include all probes.");
  }
}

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


}  // namespace

static void UpdateContent(App&,CarverEditor&,std::string&,bool&);
static void StopContent();
struct MaterialBrowser {
  std::string selected,status;
  bool changed=false,open=false,visible=false,focusName=false;
  std::string editing;
  ImGuiTextFilter filter;
  void Edit(const std::string& name) {
    selected=name;
    open=true;
    focusName=false;
    filter.Clear();
    status.clear();
  }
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
    if (const char* bold = "C:/Windows/Fonts/seguisb.ttf"; std::filesystem::exists(bold)) ui::boldFont = io.Fonts->AddFontFromFileTTF(bold, 16.0f);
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
  // Retire drags even on frames where a docked tab or Play hides their owner.
  // The release event itself may have happened in a different tool.
  if (!ImGui::IsMouseDown(0)) {
    cancelled_ = false;
    dragSelection_ = selected_;
    dragPivot_ = customPivot_;
    levelDrag_ = {};
    if (!ImGui::IsMouseReleased(0)) {
      drag_ = {};
      carver_.face_ = {};
      marquee_ = false;
      if (dragging_) { dragging_ = false; Arm(app,{}); }
    }
  }
  if (app.CurrentMode() != Mode::Edit || app.Showing()) {
    if (app.Showing()) WorkDialogs(app);
    if (!playedWith_) playedWith_.emplace(ActiveTool(app), app.placing);
    carver_.viewportCovered_ = true;
    carver_.ClearPoint();
    carver_.bevelMode_ = false;
    bevel_ = {};
    levelDrag_ = {};
    flying_ = dragging_ = marquee_ = false;
    drag_ = {};
    Arm(app,{});
    if (ImGui::DockBuilderGetNode(ImGui::GetID(ui::kEditorDockName)))
      ImGui::DockSpace(ImGui::GetID(ui::kEditorDockName),ImVec2(0,0),ImGuiDockNodeFlags_KeepAliveOnly);
    return;
  }
  const bool popup = std::exchange(popupOpen_, ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
  if (playedWith_) {
    const auto [tool, item] = *std::exchange(playedWith_, std::nullopt);
    if (tool != EditTool::Bevel && tool != EditTool::Measure) SetTool(app, tool, item);
    ImGui::SetKeyOwner(ImGuiKey_Escape, ImGuiKeyOwner_Any, ImGuiInputFlags_LockUntilRelease);
  } else if (popup && !popupOpen_) {
    // Dear ImGui closed it before this runs. Without this memory the same press would also end the tool or the selection.
    ImGui::SetKeyOwner(ImGuiKey_Escape, ImGuiKeyOwner_Any, ImGuiInputFlags_LockUntilRelease);
  }
  MenuBar(app);
  if (app.Requested(App::kCmdSaveAs)) fileAction_ = FileAction::SaveAs;
  if (!WorkDialogs(app)) SceneDialog(app);
  StatusBar(app);
  DockSpace(app);
  PanelFrame(app);
  ToolKeys(app);
  carver_.precisionEditor_ = this;
  // Carver handles run before this editor's Update. Reserve the click here.
  carver_.viewportCovered_ = viewCovered_ || precision_.tool != PrecisionState::None;
  const auto& io = ImGui::GetIO();
  if (app.LevelShortcuts() && !io.KeySuper && !io.KeyCtrl && !io.KeyAlt && !io.KeyShift &&
      !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(0) && fileAction_ == FileAction::None &&
      ImGui::IsKeyPressed(ImGuiKey_G, false))
    app.gameView = !app.gameView;
  if (app.gameView || viewCovered_) {
    drag_ = {};
    levelDrag_ = {};
    dragging_ = marquee_ = false;
    Im3d::GetContext().resetId();
    Arm(app, {});
    return;
  }
  if (!flying_ && app.LevelShortcuts() && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper && !ImGui::IsMouseDown(1) &&
      (ImGui::IsKeyPressed(ImGuiKey_Q) || ImGui::IsKeyPressed(ImGuiKey_W) ||
       ImGui::IsKeyPressed(ImGuiKey_E) || ImGui::IsKeyPressed(ImGuiKey_R))) SetTool(app, EditTool::Select);
  if (carver_.scatterPaint_>=0 || carver_.painting || carver_.sculpt_.active || precision_.tool != PrecisionState::None || !app.pointerMode || carver_.bevelMode_ || !app.placing.empty()) {
    drag_ = {};

  } else if (!flying_ && fileAction_ == FileAction::None) {
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto& view = viewRectPoints_;
    draw->PushClipRect({view.x, view.y}, {view.x + view.z, view.y + view.w});
    if (auto* water=carver_.multi_ ? nullptr : SelectedWater(app)) {
      // What hangs on it goes with it when it is moved or raised, not when a side is pulled.
      const glm::vec3 prior=water->position;
      const bool whole=drag_.axis==1 || drag_.axis==FaceDrag::waterMove;
      WaterDots(app,*water);
      if (whole && water->position!=prior)
        LevelCommands{app.scene,carver_.layout_}.TransformSet(selected_,prior,water->position-prior,glm::mat3(1),glm::vec3(1),false,glm::mat3(1),selection_);
    } else if (!carver_.multi_) {
      auto* o=SelectedObject(app);
      Transform prior=o?o->transform:Transform{};
      BlockTool(app);
      if (o && (o->transform.position!=prior.position || o->transform.scale!=prior.scale)) {
        LevelCommands{app.scene,carver_.layout_}.TransformSet(selected_,prior.position,
          o->transform.position-prior.position,glm::mat3(1),o->transform.scale/glm::max(prior.scale,glm::vec3(.001f)),
          false,RotationMatrix(prior.rotationDeg),selection_);
      }
    }
    draw->PopClipRect();
  }
}

// ---------------------------------------------------------------------------
// What the camera's culling was given and what it left.
static void CullingCounts(const DrivenStats& stats)
{
  if (!ImGui::BeginTable("##culling",4,ImGuiTableFlags_SizingStretchProp)) return;
  for (const char* title:{"","Objects","Clusters","Triangles"}) ImGui::TableSetupColumn(title);
  ImGui::TableHeadersRow();
  const auto row=[&](const char* name,const DrawTotals& n,bool known) {
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(name);
    for (const unsigned value:{n.objects,n.clusters,n.triangles}) {
      ImGui::TableNextColumn();
      if (known) ImGui::Text("%u",value);
      else ImGui::TextDisabled("-");
    }
  };
  row("Sent",stats.sent,true);
  row("In view",stats.inView,stats.counted);
  row("Drawn",stats.kept,stats.counted);
  ImGui::EndTable();
  ImGui::SetItemTooltip("Sent is the whole level. The GPU counts the other two while it culls. They are two frames old.");
}

// These are SDR code values at the default gamma. Preview the same
// exponent change as the final scene pass while leaving the UI untouched.
static void DisplayCalibration(ViewportSettings& view,bool& open)
{
  ImGui::SetNextWindowSize({410,0},ImGuiCond_Appearing);
  if (ImGui::Begin("Display calibration",&open,ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoCollapse)) {
    auto& gamma=view.displayGamma;
    gamma=std::clamp(gamma,1.6f,2.8f);
    ImGui::TextWrapped("Adjust brightness until the first square is barely visible and the next two are distinct.");
    ImGui::Spacing();
    auto patches=[&](int base,int a,int b,int c) {
      const auto p=ImGui::GetCursorScreenPos();
      const float w=ImGui::GetContentRegionAvail().x;
      const float h=ImGui::GetFrameHeight()*3.f;
      auto color=[&](int code) {
        const int v=int(255*std::pow(code/255.f,2.2f/gamma)+.5f);
        return IM_COL32(v,v,v,255);
      };
      auto* draw=ImGui::GetWindowDrawList();
      draw->AddRectFilled(p,{p.x+w,p.y+h},color(base));
      int i=0;
      for (int code:{a,b,c}) {
        const float x=p.x+w*(1+2*i++)/6;
        const float d=std::min(w/8,h*.30f);
        draw->AddRectFilled({x-d,p.y+h*.5f-d},{x+d,p.y+h*.5f+d},color(code));
      }
      ImGui::Dummy({w,h});
    };
    patches(0,5,12,24);
    ImGui::TextWrapped("Check that the lighter squares stay visible against white.");
    patches(255,248,236,216);
    ImGui::Spacing();
    ImGui::SliderFloat("Brightness",&gamma,1.6f,2.8f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Higher gamma makes dark and mid tones brighter. Pure black and white stay fixed.");
    if (ImGui::Button("Reset to 2.20")) gamma=2.2f;
    ImGui::SameLine();
    if (ImGui::Button("Done")) open=false;
    ImGui::TextWrapped("Saved on this computer for Lit and Play. Adjust again if you switch displays.");
  }
  ImGui::End();
}

void LiveEditor::Update(App& app, float dt)
{
  if (!initialized_) {
    ResetLevelHistory(app);
    MarkLevelSaved(app);
    initialized_ = true;

    if (!app.strayLevels.empty())
      SDL_Log("Warning: %s holds levels saved by a run from the build folder; they are not loaded. "
              "This session uses %s.", app.strayLevels.c_str(), app.options.scenePath.c_str());
    for (const Object& o : app.scene.objects)
      if (o.name == app.options.selectName) selection_ = {Kind::Object, o.id};
    for (const Light& l : app.scene.lights)
      if (l.name == app.options.selectName) selection_ = {Kind::Light, l.id};
    // CarverEditor::SelectShape deliberately skips protected layers.
    if (!app.options.selectName.empty() && !selection_) {
      for (const auto& s:carver_.layout_.shapes)
        if (s.name==app.options.selectName && !s.Editable()) {
          InspectCarver(app,{Kind::Shape,s.id});
          break;
        }
      // Preserve existing shape/inspection precedence when names collide.
      if (!inspecting_ && app.focusOwner!=&carver_) {
        for (const auto& water:app.scene.render.water.bodies)
          if (water.name==app.options.selectName) {
            SelectLevel(app,{Kind::Water,water.id});
            break;
          }
      }
    }
    if (app.options.carverDebug.find("sungizmo") != std::string::npos) sunGizmo_ = true;  // automated captures
    if (app.options.offscreen) {
      if (app.options.carverDebug.find("rendersettings")!=std::string::npos) showRenderSettings_=true;
      if (app.options.carverDebug.find("levelmaterials")!=std::string::npos) app.view.contentOpen=true;
    }
  }

  if (app.CurrentMode() == Mode::Play) {
    ImGui::SetNextWindowPos(ImVec2(app.viewRect.x + 0.5f * app.viewRect.z, app.viewRect.y + 10.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.9f);  // readable on a bright sky
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
    // While the mouse turns the view it has no cursor: then a click must not press a button here.
    const bool cursor = !SDL_GetWindowRelativeMouseMode(app.window);
    ImGui::Begin("##playhint", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | (cursor ? 0 : ImGuiWindowFlags_NoInputs));
    ImGui::PopStyleVar();
    // Every part keeps its width, so the buttons stay where they are while words and numbers change.
    const float left = ImGui::GetCursorPosX(), word = ImGui::CalcTextSize("PAUSED").x + ImGui::GetStyle().ItemSpacing.x;
    ImGui::AlignTextToFramePadding();
    if (app.Paused()) ImGui::TextColored(ui::kWarning, "PAUSED");
    else ImGui::TextUnformatted("PLAY");
    ImGui::SameLine(left + word);
    const ImVec2 wide(ImGui::CalcTextSize("Continue  F6").x + 2.0f * ImGui::GetStyle().FramePadding.x, 0.0f);
    if (ImGui::Button(app.Paused() ? "Continue  F6###Pause" : "Pause  F6###Pause", wide)) app.PausePlay(!app.Paused());
    ImGui::SameLine();
    ImGui::BeginDisabled(!app.Paused());
    if (ImGui::Button("Step  F7###Step")) app.StepPlay();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Restart  F5###Restart")) app.RestartPlay();
    ImGui::SameLine();
    const bool stop = ImGui::Button("Stop  F1###Stop");
    ImGui::SameLine();
    const float numbers = ImGui::GetCursorPosX();
    ImGui::TextDisabled("%.1f ms (%.0f fps)  %s", app.frameMs, 1000.0f / std::max(app.frameMs, 0.001f),
                        app.ThePlayer().InWater().swims ? "swims" : app.physics.CharacterOnGround() ? "on ground" : "in air");
    ImGui::SameLine(numbers + ImGui::CalcTextSize("000.0 ms (0000 fps)  on ground").x);
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::End();
    BoardEditor().DrawLive(app);
    if (stop) app.EnterEdit();
    return;
  }

  FlyCamera(app, dt);
  UpdateContent(app,carver_,importStatus_,dragging_);
  if (carver_.reloaded_) {ResetLevelHistory(app);SelectLevel(app,{});savedLayout_=carver_.layout_;}
  SyncLevelSelection(app);
  ScenePanel(app);
  InspectorPanel(app);
  SettingsPanel(app);
  if (app.view.logOpen) LogPanel(app);
  if (app.view.performanceOpen) PerformancePanel(app);
  if (showRenderSettings_) RenderSettingsPanel(app);
  if (showCalibration_) DisplayCalibration(app.view,showCalibration_);
  if (app.view.contentOpen) AssetsPanel(app);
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
  ToolCard(app);
  ValueBar(app);
  HintLine(app);
  ToolCursor(app);
  if (PrecisionInput(app)) {
    marquee_=false;
    pickDirty_=true;
    CommitIfSettled(app);
    return;
  }
  if(const auto* d=DiagnosticFor(app.view.mode)) {
    const bool faces=d->mode==ViewMode::CapturedFaces;
    bool open=true;
    ImGui::SetNextWindowPos({viewRectPoints_.x+paletteWidth_+12,viewRectPoints_.y+toolbarHeight_+70},ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({340,faces?670.f:0.f},ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints({220,60},{400,std::max(100.f,viewRectPoints_.w-120.f)});
    if(ImGui::Begin(faces?"Captured Faces###CaptureInspector":"View guide###ViewGuide",&open,
                    ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoResize)) {
      const bool probeCoverage=app.scene.render.StaticProbes() && d->mode==ViewMode::BakeReconstruction;
      ImGui::TextWrapped("%s",probeCoverage ? "Green means strong coverage. Red is weak. Pink has none." : d->hint);
      ImGui::TextDisabled("Geometry picking. Alt+click includes helpers.");
      auto& renderer=app.renderer;
      if(probeCoverage) {
        ImGui::TextWrapped("Use Static Probe Placement to inspect the nearby samples.");
        ImGui::TextWrapped("%s",carver_.BakeStatus().c_str());
      } else if(d->bake) {
        if(!app.surfelPreview || app.surfelPreview->layout!=SurfaceLayout::BakedTiles)
          ImGui::TextWrapped("Load or bake path traced lighting to see this view.");
        auto guide=[](ImVec4 color,const char* label) {
          ImGui::TextColored(color,"%s",label);
        };
        if(d->mode==ViewMode::BakePrecision) {
          guide({.25f,.55f,1,1},"Blue     Below 0.00025");
          guide({.2f,1,.7f,1},"Cyan     Below 0.01");
          guide({1,.87f,.3f,1},"Gold     0.01 or more");
          ImGui::TextDisabled("Black    No stored bounce");
        } else if(d->mode==ViewMode::BakeLoss) {
          guide({.2f,1,.45f,1},"Green    At least 90% retained");
          guide({1,.78f,.16f,1},"Yellow   More than 10% lost");
          guide({1,.25f,.1f,1},"Red      All light lost");
          ImGui::TextDisabled("Black    No filtered bounce");
          ImGui::TextDisabled("Gray     No comparison data");
        } else {
          guide({.2f,1,.45f,1},"Green    Full surface sample");
          guide({.12f,.63f,1,1},"Blue     Mesh lighting");
          guide({.3f,.88f,1,1},"Cyan     Local detail");
          guide({.65f,.52f,1,1},"Violet   Nearby detail");
          guide({1,.78f,.16f,1},"Yellow   Partial surface sample");
          guide({1,.34f,.22f,1},"Red      Wrong surface depth");
        }
        guide({1,.25f,1,1},"Magenta  No matching sample");
        ImGui::TextDisabled("Gray     No baked surface");
      }
      if(d->mode==ViewMode::LightCandidates) {
        const auto& stats=renderer.driven.stats;
        ImGui::TextWrapped("The grid lists nearby lights to check. Direct Contributors shows which ones reach a surface before shadows.");
        ImGui::Text("Active %u   Beyond cutoff %u",stats.lamps,stats.distanceCulled);
        if (ImGui::SmallButton("Render Settings")) showRenderSettings_=true;
      }
      if(d->mode==ViewMode::HeightFieldShadows) {
        ImGui::Separator();
        ImGui::TextColored({1,.44f,.12f,1},"Orange   Detail blocks light");
        ImGui::TextColored({.1f,.85f,.78f,1},"Teal   Light reaches the grooves");
        ImGui::TextColored({.34f,.52f,1,1},"Blue   No enabled light reaches here");
        ImGui::TextColored({1,.82f,.22f,1},"Yellow   Height map is not resident");
        ImGui::TextDisabled("Gray   No active relief");
        ImGui::Separator();
        if (!renderer.quality.detail) ImGui::TextWrapped("Enable detailed textures in Render Settings.");
        else if (renderer.driven.options.skipFilter || renderer.driven.options.skipDirect ||
                 renderer.driven.options.isolateLocal)
          ImGui::TextWrapped("Restore local lighting and shadow filtering in Performance.");
        else ImGui::TextWrapped("Aim a light across a nearby wall. Relief fades between 4 and 12 metres.");
      }
      if(d->mode==ViewMode::AdaptiveDisplacement) {
        const auto& stats=renderer.Stats();
        ImGui::Separator();
        ImGui::Checkbox("Color by displacement",&renderer.adaptiveHeat);
        if(renderer.adaptiveHeat) {
          ImGui::TextColored({.26f,.73f,1,1},"Blue   Inward");
          ImGui::TextColored({1,.63f,.23f,1},"Orange   Outward");
          ImGui::TextDisabled("Gray   No displacement");
          ImGui::SliderFloat("Color range",&renderer.adaptiveRangeMm,.25f,30.f,"%.2f mm",ImGuiSliderFlags_Logarithmic);
          ImGui::SetItemTooltip("Full color at this distance in either direction. Only the display changes.");
        }
        if(renderer.TerrainWireAvailable()) {
          ImGui::Checkbox("Triangle edges",&renderer.adaptiveEdges);
          if(renderer.adaptiveEdges) {
            ImGui::TextColored({.63f,1,.82f,1},"Mint   Edges using new vertices");
            ImGui::TextDisabled("Dark   Original edges");
          }
        } else ImGui::TextWrapped("Wireframe unavailable on this device.");
        ImGui::Separator();
        ImGui::Text("%u refined chunks   +%u triangles",stats.refinedChunks,stats.extraTriangles);
        ImGui::SetItemTooltip("Counts the camera mesh before GPU culling.");
        if(stats.refinementHint) ImGui::TextWrapped("%s",stats.refinementHint);
      } else if(d->mode==ViewMode::ClusterLod) {
        auto& options=renderer.driven.options;
        const auto& stats=renderer.driven.stats;
        CullingCounts(stats);
        ImGui::Checkbox("Color individual clusters",&options.clusterColors);
        if(options.clusterColors) ImGui::TextWrapped("One color for each cluster of up to 128 triangles. Far away, each covers more ground.");
        else ImGui::TextWrapped("Green has all its triangles. Every step to the next color has about half as many.");
        ImGui::Text("Clusters of all levels %u   %.1f MiB",stats.clusters,double(stats.clusterBytes)/MemoryBudget::MiB);
        if (!options.camera) ImGui::TextWrapped("GPU camera disabled in Render Settings.");
        else if (!stats.cameraActive) ImGui::TextWrapped("%s",stats.status);
        else if (!options.lod) ImGui::TextWrapped("Simplifying is off in Render Settings.");
        if (options.lod && app.surfelPreview && !app.surfelPreview->terrain.empty())
          ImGui::TextWrapped("Rock with baked light keeps all its triangles.");
        if (!options.importedClusters) ImGui::TextWrapped("Models in clusters is off in Render Settings.");
        if (stats.whole) ImGui::TextWrapped("%u objects are drawn whole and stay gray.",stats.whole);
        ImGui::Checkbox("Freeze culling camera",&options.freezeClusters);
        ImGui::TextWrapped("Freeze, then fly around. What the frozen camera cannot see is missing, outside its view and behind other geometry.");
      }
      if(d->fog && !renderer.fogDispatched) ImGui::TextWrapped("Volume pass inactive. Check volumetric fog and density.");
      if(d->mode==ViewMode::FogDepth) {
        ImGui::SliderFloat("Distance",&renderer.fogCheckDistance,.1f,150.f,"%.2f m",ImGuiSliderFlags_Logarithmic);
        ImGui::TextWrapped("Green = lit, red = blocked, amber = clear depth, blue = outside map or sun disabled.");
      }
      if(d->mode==ViewMode::ReflectionHits) ImGui::TextWrapped("%s",renderer.ssrStatus);
      else if(d->mode==ViewMode::CliffCoverage && !app.scene.materials.cliff.enabled)
        ImGui::TextWrapped("Enable Cliff faces in World Settings under Terrain materials.");
      else if(d->mode==ViewMode::SnowCoverage && !app.scene.materials.snow.enabled)
        ImGui::TextWrapped("Enable Snow cover in World Settings under Terrain materials.");
      else if(d->reflection && d->reflection<=6 && d->mode!=ViewMode::MaterialResponse) {
        ImGui::TextWrapped("%s",carver_.BakeStatus().c_str());
        if(auto* f=renderer.Captures()) {
          ImGui::Text("%u / %u captures, %.2f MiB %s",f->count,ReflectionField::limit,
                      double(f->UploadBytes())/(1024*1024),renderer.ProbesResident()?"resident":"awaiting GPU upload");
          if(f->rockChunks) {
            ImGui::Text("Carver chunks reached  %u / %u",f->coveredChunks,f->rockChunks);
            ImGui::SetItemTooltip("Counts chunks with at least one visible capture. A wall can block other parts of the same chunk.");
          }
          if(f->gridCandidates)
            ImGui::Text("Grid  %.0f m spacing, %u placed from %u sites",ReflectionField::autoSpacing,f->gridPlaced,f->gridCandidates);
          if(f->count==ReflectionField::limit)
            ImGui::TextWrapped("Capture memory is full. Placed probes take priority.");
          ImGui::Text("%u updated, %u reused",f->count-f->reused,f->reused);
          if(d->mode==ViewMode::ReflectionCoverage || faces)
            ImGui::TextWrapped("Cyan markers show automatic captures. Gold boxes show placed probes.");
          if(f->relocated) ImGui::TextWrapped("%u capture origins moved out of solid geometry.",f->relocated);
          if(!renderer.ProbesResident())
            ImGui::TextWrapped("Sky fallback while waiting for upload and memory headroom.");
          if(d->mode==ViewMode::ReflectionPlacement) InspectPlacement(*f,placementFocus_);
          if(faces) InspectCapture(*f,app.scene.render);
        } else ImGui::TextWrapped("%s","No captures available. Check probe placement and bake progress.");
      }
    }
    ImGui::End();
    if(!open) app.view.mode=ViewMode::Lit;
  }
  if (app.view.mode == ViewMode::SurfelLighting || app.view.mode == ViewMode::ProbeLighting) DrawIndirectView(app);
  if (app.view.mode == ViewMode::Surfels) {
    if(app.scene.render.StaticProbes()) StaticProbePlacement(app);
    else DrawSurfels(app);
  }
  if (app.view.mode == ViewMode::LightingProbes) LightingProbes(app);
  if (app.view.show.stats && !app.view.performanceOverlay) ViewportOverlay(app);
  if (showDemo_) ImGui::ShowDemoWindow(&showDemo_);
  AddMenu(app);
  PlacementInput(app);
  SunGizmo(app);
  if ((!carver_.painting && !carver_.sculpt_.active && carver_.scatterPaint_<0) || !app.placing.empty()) Viewport(app);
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
  if (app.camera.Orthographic()) {
    if (flying_) {
      flying_=false;
      SDL_SetWindowRelativeMouseMode(app.window,false);
    }
    app.NavigateOrtho(!overUi && !viewCovered_ && app.CursorInView());
    return;
  }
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
  const float unit = ImGui::GetFontSize();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(unit * 0.5f, unit * 0.6f));
  const bool open = ImGui::BeginMainMenuBar();
  ImGui::PopStyleVar();
  if (!open) return;
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(unit * 0.9f, ImGui::GetStyle().ItemSpacing.y));
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("New level...", "Ctrl+N")) fileAction_ = FileAction::New;
    if (ImGui::MenuItem("Open level...", "Ctrl+O")) fileAction_ = FileAction::Open;
    if (ImGui::MenuItem("Save level as...", "Ctrl+Shift+S")) app.Request(App::kCmdSaveAs);
    if (ImGui::MenuItem(ICON_LC_SAVE "  Save all", "Ctrl+S")) app.RequestSave();
    if (ImGui::MenuItem("Cook terrain regions")) {
      const auto& mesher=carver_.mesher_;
      if (!LevelSaved(app) || !carver_.levelMessage_.empty())
        status_="Save the level before cooking terrain.";
      else if (mesher.Busy() || !mesher.LastSdf() || !mesher.Error().empty() ||
               carver_.requestedRevision_!=carver_.layoutRevision_ || carver_.observedPaint_!=app.scene.rockPaint ||
               !inspect::Same(carver_.observedLayout_,carver_.layout_))
        status_="Wait for a successful terrain build before cooking.";
      else {
        std::string report;
        const bool ok=carver::RegionCook::Cook(app.options.scenePath+".regions",carver_.layout_,
                                               app.scene.rockPaint,report,&app.scene,&mesher.Chunks(),mesher.LastSdf().get());
        status_=ok?"Terrain regions saved.":("Terrain cook failed. "+report);
        SDL_Log("%s",report.c_str());
      }
    }
    ImGui::SetItemTooltip("Save coarse terrain and nearby detail for standalone Play with --stream-regions.");
    ImGui::Separator();
    app.Tools()->FileMenuItems(app);  // the cave file (Carver)
    ImGui::Separator();
    if (ImGui::MenuItem("Revert scene to saved")) ApplyState(app, json(savedScene_));
    if (ImGui::MenuItem("Reset to default scene")) ApplyState(app, json(MakeDefaultScene()));
    ImGui::SetItemTooltip("Reset the level. Undo restores your changes.");
    ImGui::Separator();
    if (ImGui::MenuItem("Quit", "Alt+F4")) app.RequestQuit();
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
    if (ImGui::MenuItem("Focus", "F", false, selection_.kind != Kind::None || inspecting_)) FocusSelection(app);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("View")) {
    ImGui::MenuItem("1 m grid / 10 m markers", nullptr, &app.view.show.grid);
    ImGui::MenuItem("Stats in the viewport", nullptr, &app.view.show.stats);
    ImGui::MenuItem("Display calibration",nullptr,&showCalibration_);
    if (ImGui::MenuItem("Hide all helpers", nullptr, app.view.helpersHidden)) {
      if (app.view.helpersHidden) app.view.show = app.view.shownBefore;
      else {
        app.view.shownBefore = app.view.show;
        CleanView(app);
        app.view.show.lightIcons = app.view.show.playerStart = false;
      }
      app.view.helpersHidden = !app.view.helpersHidden;
    }
    ImGui::SetItemTooltip("No grid, dots or outlines but those of the thing you work on. G hides the tools as well.");
    ImGui::Separator();
    ImGui::MenuItem("ImGui demo", nullptr, &showDemo_);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Window")) {
    app.Tools()->WindowMenuItems(app);  // the Player window
    ImGui::MenuItem("Assets", "Ctrl+Space", &app.view.contentOpen);
    ImGui::MenuItem("Materials", nullptr, &Surfaces().visible);
    ImGui::MenuItem("Terrain Layers", nullptr, &carver_.showLayers_);
    if (ImGui::MenuItem("Sculpt terrain", nullptr, carver_.sculpt_.active && carver_.sculpt_.open)) {
      const bool open = !(carver_.sculpt_.active && carver_.sculpt_.open);
      if (open) SetTool(app, EditTool::Sculpt);
      carver_.sculpt_.open = open;
    }
    ImGui::MenuItem("Render Settings", nullptr, &showRenderSettings_);
    ImGui::MenuItem("Performance", nullptr, &app.view.performanceOpen);
    ImGui::MenuItem("Performance overlay", "F4", &app.view.performanceOverlay);
    ImGui::MenuItem("Output Log", nullptr, &app.view.logOpen);
    ImGui::MenuItem("Checks", nullptr, &app.view.checksOpen);
    ImGui::MenuItem("Cave Stats", nullptr, &app.view.caveStatsOpen);
    ImGui::MenuItem("Place", nullptr, &app.view.placeOpen);
    ImGui::SetItemTooltip("Everything that can be placed, as tiles to drag into the level.");
    if (ImGui::BeginMenu("States of a body")) {
      for (const auto& [id,set]:Boards().entries) {
        ImGui::PushID(id.c_str());
        if (ImGui::MenuItem(set.name.c_str())) BoardEditor().Open(app,id);
        ImGui::PopID();
      }
      ImGui::Separator();
      if (ImGui::MenuItem("Make new states")) BoardEditor().Open(app,{});
      ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Reset layout")) resetLayout_ = true;
    ImGui::SetItemTooltip("Put every panel back where the new screen has it.");
    const std::string old = app.PanelFile().empty() ? std::string() : app.PanelFile() + ".old";
    const bool kept = !old.empty() && std::filesystem::exists(old);
    if (ImGui::MenuItem("My old panels", nullptr, app.view.oldPanels, kept)) {
      if (app.view.oldPanels) resetLayout_ = true;
      else app.layoutToLoad = old;
    }
    ImGui::SetItemTooltip(kept ? "Your arrangement from before the new screen. Choose it again to return." :
                                 "There is no arrangement from before the new screen.");
    ImGui::EndMenu();
  }
  ImGui::PopStyleVar();
  TopBar(app);
  ImGui::EndMainMenuBar();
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
    if (const auto& gpu=app.renderer.driven.stats;gpu.counted)
      ImGui::TextDisabled("%u draws  %.1fk of %.1fk tris  %u culled",rs.drawCalls,gpu.kept.triangles/1000.f,gpu.sent.triangles/1000.f,rs.culled);
    else ImGui::TextDisabled("%u draws  %.1fk tris  %u culled", rs.drawCalls, rs.triangles / 1000.0f, rs.culled);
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

// Keep new windows clear of the floating camera tools and fit shorter displays.
// Once moved, resized or docked the saved layout takes precedence.
static void FirstPanelPlacement(float width,float height)
{
  const auto* viewport=ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->GetWorkCenter(),ImGuiCond_FirstUseEver,{.5f,.5f});
  ImGui::SetNextWindowSize({std::min(width,std::max(240.f,viewport->WorkSize.x-16)),
                            std::min(height,std::max(160.f,viewport->WorkSize.y-16))},ImGuiCond_FirstUseEver);
}

void LiveEditor::RenderSettingsPanel(App& app)
{
  FirstPanelPlacement(500,670);
  if (ui::BeginPanel("Render Settings",&showRenderSettings_)) {
    const auto before=app.CurrentRenderPreferences();
    auto& q=app.renderer.quality;
    auto& options=app.renderer.driven.options;
    auto& limits=app.renderer.lightDistances;
    ImGui::TextDisabled("Saved automatically on this device");
    if (app.renderPreferencesFailed) {
      ImGui::TextColored(ui::kWarning,"Could not save render settings.");
      ImGui::SameLine();
      if (ImGui::SmallButton("Retry")) app.renderPreferencesDirty=true;
    }
    ImGui::SeparatorText("Display");
    bool sync=app.gpu.VSync();
    if (ImGui::Checkbox("VSync",&sync)) {
      syncFailed_=!app.gpu.SetVSync(sync);
      if (!syncFailed_) {
        app.options.noVsync=!sync;
        app.preferredVSync=sync;
      }
    }
    ImGui::SetItemTooltip("Synchronize frames with the display refresh rate.");
    if (syncFailed_ || (app.gpu.VSync() && !app.preferredVSync))
      ImGui::TextWrapped("The display could not use the requested VSync mode.");
    ImGui::SliderInt("FPS limit",&app.fpsLimit,0,240,app.fpsLimit ? "%d" : "Unlimited",ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::SmallButton("Display calibration")) showCalibration_=true;
    ImGui::SameLine();
    ImGui::Checkbox("Performance overlay (F4)",&app.view.performanceOverlay);
    ImGui::SeparatorText("Scene resolution");
    auto& resolution=app.renderer.scale;
    const char* modes[]={"Native (100%)","FSR 1 Ultra Quality (77%)","FSR 1 Quality (67%)",
                         "FSR 1 Balanced (59%)","FSR 1 Performance (50%)","FSR 1 Custom"};
    if (ImGui::Combo("Upscaling",&resolution.mode,modes,IM_ARRAYSIZE(modes))) pendingRenderPercent_=0;
    ImGui::SetItemTooltip("Render the scene at a fixed resolution and upscale it with AMD FSR 1. Menus and tools stay sharp.");
    if (resolution.mode==RenderScale::Custom) {
      // Reallocate only on commit. A slider drag can span dozens of frames.
      if (!pendingRenderPercent_) pendingRenderPercent_=resolution.percent;
      const bool changed=ImGui::SliderInt("Render scale",&pendingRenderPercent_,50,99,"%d%%",ImGuiSliderFlags_AlwaysClamp);
      if (ImGui::IsItemDeactivatedAfterEdit() || (changed && !ImGui::IsItemActive())) resolution.percent=pendingRenderPercent_;
      if (!ImGui::IsItemActive()) pendingRenderPercent_=0;
      ImGui::SetItemTooltip("Release to apply. Lower values render fewer pixels and can soften fine detail.");
    }
    if (resolution.mode!=RenderScale::Native) {
      ImGui::SliderFloat("Sharpness",&resolution.sharpness,0,1,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Sharpen the upscaled image. Set to zero to turn sharpening off.");
    }
    ImGui::Combo("Antialiasing",&q.antialias,"Off\0SMAA 1x\0SMAA T2x\0Filmic SMAA\0");
    ImGui::SetItemTooltip("Smooth jagged edges before upscaling. Filmic and T2x also reduce shimmer by reusing earlier frames.");
    int aniso=q.anisotropy>=16 ? 4 : q.anisotropy>=8 ? 3 : q.anisotropy>=4 ? 2 : q.anisotropy>=2 ? 1 : 0;
    if (ImGui::Combo("Texture filtering",&aniso,"Trilinear\0Anisotropic 2x\0Anisotropic 4x\0Anisotropic 8x\0Anisotropic 16x\0")) q.anisotropy=1<<aniso;
    ImGui::SetItemTooltip("Keep textures sharp on floors and walls seen at an angle.");
    const auto& frame=app.renderer.Stats();
    if (frame.displaySize.x)
      ImGui::TextDisabled("Scene %d x %d    Display %d x %d",frame.renderSize.x,frame.renderSize.y,frame.displaySize.x,frame.displaySize.y);
    if (frame.antialiasWarning || frame.upscaleWarning || frame.screenFogWarning) {
      ImGui::PushStyleColor(ImGuiCol_Text,ui::kWarning);
      if (frame.antialiasWarning) ImGui::TextWrapped("%s",frame.antialiasWarning);
      if (frame.upscaleWarning) ImGui::TextWrapped("%s",frame.upscaleWarning);
      if (frame.screenFogWarning) ImGui::TextWrapped("%s",frame.screenFogWarning);
      ImGui::PopStyleColor();
    }
    ImGui::SeparatorText("Quality preset");
    if (ImGui::Button("Scene")) { q=RenderQuality{}; options.fastPCSS=false; }
    ImGui::SameLine();
    if (ImGui::Button("Balanced")) { q=RenderQuality::Balanced(); options.fastPCSS=false; }
    ImGui::SameLine();
    if (ImGui::Button("Laptop")) { q=RenderQuality::Laptop(); options.fastPCSS=false; }
    ImGui::SameLine();
    ImGui::TextDisabled("%s",q==RenderQuality{} ? "Scene" :
        q==RenderQuality::Balanced() ? "Balanced" : q==RenderQuality::Laptop() ? "Laptop" : "Custom");
    if (ImGui::CollapsingHeader("Local light distance",ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::TextWrapped("Distances are measured from the camera to each light. Zero keeps it active at any distance.");
      auto cutoff=[](const char* label,float& end) {
        ImGui::SliderFloat(label,&end,0,10000,"%.1f m",
                           ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_Logarithmic);
        ImGui::SetItemTooltip("Drag to set the cutoff or Ctrl-click to enter metres. Set to zero for unlimited range.");
      };
      cutoff("Light cutoff",limits.lightEnd);
      cutoff("Shadow cutoff",limits.shadowEnd);
      if (limits.lightEnd>0 || limits.shadowEnd>0) {
        ImGui::SliderFloat("Fade length",&limits.fade,.1f,10000.f,"%.1f m",
                           ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_Logarithmic);
        ImGui::SetItemTooltip("Start fading this many metres before each cutoff.");
        if (ImGui::SmallButton("Unlimited lights and shadows")) limits.lightEnd=limits.shadowEnd=0;
        if (limits.shadowEnd>0 && (limits.lightEnd<=0 || limits.shadowEnd<limits.lightEnd))
          ImGui::TextWrapped("Distant lights without shadows can shine through walls.");
      }
      const auto& stats=app.renderer.driven.stats;
      ImGui::TextDisabled("Culled   %u lights   %u shadows only",stats.distanceCulled,stats.shadowsCulled);
    }
    if (ImGui::CollapsingHeader("Plants",ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::SliderFloat("Grass and flowers",&q.plants,.1f,4,"%.2f",ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_Logarithmic);
      ImGui::SetItemTooltip("How many plants this computer draws and how far away. Less makes far blades wider first, so the ground stays covered.");
      const auto& plants=app.renderer.plants.stats;
      const auto& pace=app.renderer.plants.pace;
      if (plants.on) ImGui::TextDisabled("%u plants drawn, the last at %.0f m",plants.Drawn(),plants.reach);
      if (plants.on && pace.allowed>0) ImGui::TextDisabled("%.1f of %.1f ms on the graphics card%s",pace.spent,pace.allowed,pace.share<.99f ? ", thinned to keep 30 frames a second" : "");
      if (!plants.on) ImGui::TextDisabled("%s",plants.status);
    }
    if (ImGui::CollapsingHeader("Terrain and textures",ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::Checkbox("Displacement",&q.displacement);
      ImGui::SetItemTooltip("Allow terrain to use height maps for shape, parallax and fine shadows. Material depths stay saved.");
      ImGui::Checkbox("Adaptive tessellation",&q.tessellation);
      ImGui::SetItemTooltip("Add triangles close to the camera. Turn off to keep displacement on the original mesh.");
      if (!q.detail && q.displacement) ImGui::TextWrapped("Displacement needs detailed textures.");
      else if (!q.displacement && q.tessellation) ImGui::TextWrapped("Tessellation is idle while displacement is off.");
      ImGui::Checkbox("Stream detailed textures",&q.detail);
      ImGui::SetItemTooltip("Turn off to use lower resolution textures.");
      if (q.detail && app.renderer.Stats().textureTable) {
        const auto& stats=app.renderer.Stats();
        ImGui::SliderInt("Texture memory",&q.textureMemory,16,1024,"%d MiB",ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_Logarithmic);
        ImGui::SetItemTooltip("Room for detailed textures. With more of it a level keeps up to 2048 px per texture.");
        ImGui::TextDisabled("%u textures, up to %u px   %.0f MiB",stats.textureDetails,stats.detailSide,stats.textureBytes/1048576.0);
      } else if (q.detail) {
        ImGui::SliderInt("Detail page budget",&q.detailPages,1,22,"%d",ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("At 22, small sets of terrain textures can use 1024 px maps when memory allows.");
        const auto& pool=app.renderer.Stats();
        if (pool.detailAllocated) {
          ImGui::TextDisabled("%u pages at %u px   %.2f MiB",pool.detailAllocated,pool.detailSide,pool.textureBytes/1048576.0);
          if (pool.detailAllocated!=std::min(unsigned(q.detailPages),pool.texturePreviews))
            ImGui::TextWrapped("Restart to resize texture storage. Lower page limits apply immediately.");
        }
      }
    }
    if (ImGui::CollapsingHeader("Lighting and effects")) {
      ImGui::TextWrapped("These switches allow effects enabled by the level.");
      ImGui::Checkbox("Bloom",&q.bloom);
      ImGui::Checkbox("Specular antialiasing",&q.specularAA);
      ImGui::Combo("Ambient occlusion",&q.ambientOcclusion,"Off\0Half resolution\0Full resolution\0");
      ImGui::SetItemTooltip("Darken creases and contacts. Full resolution costs about four times as much.");
      ImGui::Checkbox("Contact shadows",&q.contactShadows);
      ImGui::SetItemTooltip("Close the gap between small objects and their shadow.");
      if (q.contactShadows) {
        ImGui::SliderInt("Lamps with contact shadows",&q.contactLamps,0,3,"%d",ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("The strongest shadow-casting lamps in view. Each costs about as much as the sun's.");
      }
      ImGui::Checkbox("Screen-space reflections",&q.screenReflections);
      ImGui::Combo("Water detail",&q.water,"Low\0Medium\0High\0");
      ImGui::SetItemTooltip("Finer shores, waves on the shores of up to 1, 2 or 3 waters at once, and longer reflections.");
      ImGui::Checkbox("Volumetric fog",&q.volumetricFog);
      ImGui::BeginDisabled(!q.volumetricFog);
      int scale=q.divisor-2;
      const char* scales[]={"Half","One third","Quarter"};
      if (ImGui::Combo("High fog scale",&scale,scales,3)) q.divisor=scale+2;
      ImGui::SetItemTooltip("Trace fog at this fraction of the scene resolution. Larger grids need more GPU memory.");
      if (app.renderer.fogDispatched && app.renderer.screenFogActive) {
        const auto rays=app.renderer.Stats().screenRays;
        ImGui::TextDisabled("Current grid   %d x %d rays",rays.x,rays.y);
      }
      ImGui::SliderInt("High fog step limit",&q.maxSteps,4,64,"%d",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Lower values speed up fog but can add noise.");
      ImGui::Checkbox("Limit extra fog pass to glass bounds",&q.croppedGlass);
      ImGui::SetItemTooltip("Limit extra fog calculations to areas with glass.");
      ImGui::EndDisabled();
      const auto texels=[](const char* label,int& value,std::span<const int> sizes) {
        if (!ImGui::BeginCombo(label,std::to_string(value).c_str())) return;
        for (int size:sizes)
          if (ImGui::Selectable(std::to_string(size).c_str(),size==value)) value=size;
        ImGui::EndCombo();
      };
      texels("Sun shadow detail",q.sunTexels,RenderQuality::sunSizes);
      ImGui::SetItemTooltip("Texels per side of each sun shadow map. Finer maps hold smaller shapes.\nA large level has six of them: 12, 27, 48, 108 or 192 MiB.");
      texels("Lamp shadow detail",q.lampTexels,RenderQuality::lampSizes);
      ImGui::SetItemTooltip("Most texels per side of the map all lamps share. It grows when the lamps in view need more.\nMemory: up to 20, 80 or 320 MiB.");
      ImGui::Checkbox("Colored sunlight through glass",&q.coloredSun);
      ImGui::Checkbox("Faster soft shadows",&options.fastPCSS);
      ImGui::SetItemTooltip("Half as many samples for the shadows of the sun and all lamps. Wide soft edges get grainier.");
    }
    if (ImGui::CollapsingHeader("Geometry and GPU submission")) {
      ImGui::Checkbox("Cull fully hidden geometry",&q.occlusion);
      ImGui::SetItemTooltip("Hidden objects can still cast shadows.");
      ImGui::Checkbox("GPU visibility and indirect draws",&options.camera);
      ImGui::Checkbox("Current-frame depth hierarchy",&options.hiz);
      ImGui::SetItemTooltip("Skip objects and clusters behind what is already in this frame's depth.");
      ImGui::Checkbox("Two-phase depth",&options.twoPhase);
      ImGui::SetItemTooltip("Draw depth only for geometry that can be seen. Resets on the next launch.");
      ImGui::Checkbox("Models in clusters",&options.importedClusters);
      ImGui::SetItemTooltip("Cull parts of imported static meshes. Turn off to draw the original material slots.");
      ImGui::Checkbox("Simplify far rock and models",&options.lod);
      ImGui::SetItemTooltip("Draw fewer triangles where nobody can tell. Turn off to draw all of them everywhere.");
      ImGui::SliderFloat("Allowed error (pixels)",&q.clusterError,.25f,4.f,"%.2f");
      ImGui::SetItemTooltip("How far the simpler shape may lie off the real one, on the screen and in shadow maps.\nHigher is faster. Scene and Balanced use 1, Laptop uses 2.");
      ImGui::Checkbox("GPU shadow caster selection",&options.shadows);
      ImGui::Checkbox("GPU forward light grid",&options.lights);
      if(ImGui::Button("CPU reference")) options.camera=options.hiz=options.shadows=options.lights=options.lod=false;
      ImGui::SameLine();
      if(ImGui::Button("GPU defaults")) options.camera=options.hiz=options.shadows=options.lights=options.lod=options.importedClusters=true;
    }
    if (before!=app.CurrentRenderPreferences()) app.renderPreferencesDirty=true;
  }
  ImGui::End();
}

void LiveEditor::PerformancePanel(App& app)
{
  ImGui::SetNextWindowSize({460, 530}, ImGuiCond_FirstUseEver);
  if (ui::BeginPanel("Performance", &app.view.performanceOpen)) {
    ImGui::Checkbox("Performance overlay (F4)",&app.view.performanceOverlay);
    ImGui::SetItemTooltip("Show measurements in Edit and Play. Shift+F4 resets the graph.");
    if (ImGui::Button("Render Settings")) {
      showRenderSettings_=true;
      ImGui::SetWindowFocus("Render Settings");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("VSync %s",app.gpu.VSync() ? "on" : "off");
    auto& path=app.renderer.driven;
    auto& options=path.options;
    auto& metrics=path.stats;
    if (ImGui::CollapsingHeader("Local lights and isolation",ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::Text("%u active   %u point   %u spot",metrics.lamps,metrics.points,metrics.spots);
      const auto& lights=app.renderer.Stats();
      if (app.renderer.fogDispatched && lights.droppedFogLights) {
        ImGui::TextColored(ui::kWarning,"Fog cells full. %u light entries skipped.",lights.droppedFogLights);
        ImGui::SetItemTooltip("Each fog cell holds 12 lights. Reduce light range or overlap. A light can be skipped in several cells.");
      }
      if (metrics.overBudget) {
        ImGui::TextColored(ui::kWarning,"Too many lights. %u weaker ones are off.",metrics.overBudget);
        ImGui::SetItemTooltip("One frame holds 256 lights. The brightest near the camera stay on.");
      }
      ImGui::Text("Culled   %u lights   %u shadows only",metrics.distanceCulled,metrics.shadowsCulled);
      ImGui::Checkbox("Group lights by view slice",&options.viewSlices);
      ImGui::SetItemTooltip("Test fewer lights on distant surfaces. The picture is the same. Resets on the next launch.");
      ImGui::Checkbox("Filter shadows in their own pass",&options.lampMask);
      ImGui::SetItemTooltip("Works out the shadows of the sun and up to 12 lamps before the surfaces are drawn, which is faster. Resets on the next launch.");
      options.showTiles=ImGui::TreeNode("Shadow atlas and fog cells");
      if(options.showTiles) {
        auto* draw=ImGui::GetWindowDrawList();
        auto origin=ImGui::GetCursorScreenPos();
        draw->AddRectFilled(origin,{origin.x+160,origin.y+160},IM_COL32(38,41,50,255));
        for(const auto& tile:lights.lampTiles) if(tile.rect.z>0) {
          const auto at=160.f/float(lights.lampAtlas.x)*tile.rect;
          const ImVec2 a{origin.x+at.x,origin.y+at.y},b{a.x+at.z-1,a.y+at.z-1};
          draw->AddRectFilled(a,b,
            tile.state==2?IM_COL32(255,158,60,255):tile.state==1?IM_COL32(48,185,158,255):IM_COL32(70,75,90,255));
          if(ImGui::IsMouseHoveringRect(a,b)) ImGui::SetTooltip("%d x %d",int(tile.rect.z),int(tile.rect.z));
        }
        ImGui::Dummy({160,160});
        ImGui::TextDisabled("Grey out of view / teal reused / orange redrawn");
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
      ImGui::TextWrapped("%s",metrics.status);
      ImGui::Text("Records %u   Updated %u   Clusters %u   Whole %u",metrics.records,metrics.changed,metrics.clusters,metrics.whole);
      ImGui::Text("Indirect slots %u   Groups %u   Shadow slots %u",metrics.commands,metrics.groups,metrics.shadowCommands);
      ImGui::Text("Cutouts %u   Glass %u   Single shadow draws %u",metrics.maskedCommands,metrics.glassCommands,metrics.shadowSingles);
      if(metrics.declined) ImGui::TextDisabled("Budget or batch fallback on %u draws",metrics.declined);
      ImGui::TextDisabled("Light grid activates above two submitted lights.");
      ImGui::Text("Depth hierarchy %s   GPU grid %s",metrics.hiz?"on":"off",metrics.lights?"on":"off");
      CullingCounts(metrics);
    }
    const auto& stats=app.renderer.Stats();
    ImGui::Text("High fog rays %d x %d   Glass grid %d x %d",
                stats.screenRays.x,stats.screenRays.y,stats.paneCells.x,stats.paneCells.y);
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
    ImGui::Text("Terrain detail   %u refined chunks   %u extra triangles",
                r.Stats().refinedChunks,r.Stats().extraTriangles);
    ImGui::Text("Terrain shadows   %u displaced draws   %u refined",
                r.Stats().displacedShadowDraws,r.Stats().refinedShadowDraws);
    ImGui::SetItemTooltip("Shadow draws submitted this frame. Refined draws use extra triangles. Cached shadows need no new draw.");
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

void LiveEditor::LogPanel(App& app)
{
  if (!ui::BeginPanel("Output Log", &app.view.logOpen)) {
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

#include "WaterEditor.inl"
#include "LevelViewport.inl"
#include "ArrangePanel.inl"
#include "CsgProfiles.inl"
#include "BevelTool.inl"

void LiveEditor::ScenePanel(App& app)
{
  if (!ui::BeginPanel("Outliner")) {
    ImGui::End();
    return;
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  const char* pivots[]={"Pivot - Selection center","Pivot - Active origin","Pivot - Individual origins","Pivot - Custom"};
  ImGui::Combo("##worldPivot",&pivotMode_,pivots,4);
  if (pivotMode_==3) ImGui::DragFloat3("Pivot",&customPivot_.x,.05f);
  ArrangePanel(app);
  ImGui::SameLine();
  if (inspecting_) ImGui::TextDisabled(ICON_LC_LOCK "  Read-only");
  else ImGui::TextDisabled("%d selected",int(selected_.keys.size()));
  ImGui::BeginDisabled(bool(inspecting_));
  if (ImGui::SmallButton("Group")) LevelHierarchy{app.scene}.Group(selected_,false);
  ImGui::SameLine();
  if (ImGui::SmallButton("Ungroup")) LevelHierarchy{app.scene}.Group(selected_,true);
  ImGui::SameLine();
  if (ImGui::SmallButton("Folder...")) ImGui::OpenPopup("Move to folder");
  if (ImGui::BeginPopup("Move to folder")) {
    static char folder[96]{};
    if (ImGui::InputText("Name",folder,sizeof(folder),ImGuiInputTextFlags_EnterReturnsTrue) ||
        ImGui::Button("Move selection")) {
      for (auto k:selected_.keys) LevelHierarchy{app.scene}.Edit(k).folder=folder;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::SetItemTooltip("Drop on an object to parent it or on World to detach.\nDrop between rows to reorder.");
  ImGui::EndDisabled();
  ImGui::SetNextItemWidth(-FLT_MIN);
  outlinerFilter_.Draw("##search");
  if (!outlinerFilter_.IsActive()) {  // placeholder text
    const ImVec2 r = ImGui::GetItemRectMin();
    ImGui::GetWindowDrawList()->AddText(ImVec2(r.x + ImGui::GetStyle().FramePadding.x, r.y + ImGui::GetStyle().FramePadding.y),
                                        ImGui::GetColorU32(ImGuiCol_TextDisabled), "Search...");
  }
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersOuterH |
                                ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp;
  if (!app.dependencyIssue.empty()) {
    ImGui::TextWrapped("%s",app.dependencyIssue.c_str());
    if (ImGui::SmallButton("Retry mesh dependencies")) app.ResolveModels(true);
  }
  if (ImGui::BeginTable("outliner", 2, flags)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Item Label", ImGuiTableColumnFlags_WidthStretch, 0.68f);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.32f);
    ImGui::TableHeadersRow();
    ui::PushSelectionColors();
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, 10.0f);
    LevelTree(app);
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

bool MatchesLevelMaterial(const SurfaceMaterial& m,std::string_view ref) {
  return ref.starts_with("asset://") ? !m.assetId.empty() && ref.substr(8)==m.assetId : ref==m.name;
}

void MaterialPicker(const char* label,std::string& slot,MaterialLibrary& library,bool inherit,bool actor)
{
  const char* fallback=inherit ? "Inherit" : "Use base color";
  auto assign=[&](const SurfaceMaterial& m) {
    slot=actor && !m.assetId.empty() ? "asset://"+m.assetId : m.name;
  };
  auto matches=[&](const SurfaceMaterial& m) {
    return MatchesLevelMaterial(m,slot);
  };
  auto active=std::find_if(library.entries.begin(),library.entries.end(),matches);
  const char* preview=slot.empty() ? fallback :
    active!=library.entries.end() ? active->name.c_str() : slot.c_str();
  ImGui::PushID(label);
  const float side=ImGui::GetFrameHeight()*2+ImGui::GetStyle().ItemSpacing.y;
  auto origin=ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##materialThumb",{side,side});
  auto* dl=ImGui::GetWindowDrawList();
  dl->AddRectFilled(origin,{origin.x+side,origin.y+side},IM_COL32(20,25,31,255),4);
  if (active!=library.entries.end()) {
    auto m=library.Effective(*active);
    auto pages=library.cached;
    int layer=pages ? pages->Find(m.baseMap,true) : -1;
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
      glm::vec2 uv((x+.5f)/16,(y+.5f)/16);
      auto q=uv*2.f-1.f;
      float r=glm::dot(q,q);
      if (r>1) continue;
      float light=.26f+.73f*std::max(0.f,.76f*std::sqrt(1-r)-.45f*(q.x+q.y));
      auto c=glm::sqrt(glm::max(glm::vec3(0),m.baseColor.rgb*light*(layer>=0?pages->Sample(layer,uv):glm::vec3(1))));
      float d=side/16;
      dl->AddRectFilled({origin.x+d*x,origin.y+d*y},{origin.x+d*(x+1),origin.y+d*(y+1)},
                        ImGui::GetColorU32(ImVec4(c.r,c.g,c.b,1)));
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
      Surfaces().Edit(active->name);
    }
    ImGui::SetItemTooltip("Double-click to edit %s",active->name.c_str());
  }
  ImGui::SameLine();
  auto pos=ImGui::GetCursorScreenPos();
  float width=std::max(50.f,ImGui::GetContentRegionAvail().x);
  ImGui::TextDisabled("%s",label);
  ImGui::SetCursorScreenPos({pos.x,pos.y+ImGui::GetFrameHeightWithSpacing()});
  ImGui::SetNextItemWidth(width);
  ImGui::SetNextWindowSizeConstraints({280,0},{640,430});
  if (!ImGui::BeginCombo("##surface",preview,ImGuiComboFlags_HeightLarge)) {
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
      Surfaces().Edit(active->name);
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
  rename(scene.materials.snow.material);
  rename(scene.materials.cliff.material);
  for (auto& paint:scene.rockPaint) rename(paint.materialId);
  for (auto& rule:scene.scatter.rules) rename(rule.material);
  for(auto& asset:scene.models) for(auto& slot:asset.slots) rename(slot.material);
  for(auto& o:scene.objects) {
    rename(o.material);
    for(auto& slot:o.overrides) rename(slot.material);
    for(int f=0;f<6;f++) rename(o.faceMaterials.At(f));
  }
  auto& browser=Surfaces();
  rename(browser.selected);
  rename(browser.editing);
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
static void SingleMaterial(App& app,MaterialBrowser& browser)
{
  auto& scene=app.scene;
  auto& library=scene.materials;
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
      ImGui::SetItemTooltip("Save a reusable project material. Other levels keep their current values.");
      ImGui::SameLine();
      if (ImGui::Button("Save all")) app.RequestSave();
      ImGui::SetItemTooltip("Save the level and its materials, including other pending edits.");
      if (!browser.status.empty()) ImGui::TextWrapped("%s",browser.status.c_str());
      MaterialFields(library,m);
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
}

static void MaterialPanel(App& app,MaterialBrowser& browser)
{
  auto& scene=app.scene;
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
  SingleMaterial(app,browser);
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
  if (editor.visible) {
    FirstPanelPlacement(840,620);
    if (ui::BeginPanel("Materials###Material Editor",&editor.visible)) {
      ui::ResetColumn resets;
      MaterialPanel(app,editor);
    }
    ImGui::End();
  }
  if (std::exchange(editor.open,false)) {
    editor.editing=editor.selected;
    ImGui::SetNextWindowFocus();
  }
  if (editor.editing.empty()) return;
  bool open=true;
  FirstPanelPlacement(530,690);
  if (ImGui::Begin((editor.editing+"###SingleMaterial").c_str(),&open)) {
    ui::ResetColumn resets;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##levelMaterial",editor.editing.c_str())) {
      for (const auto& m:app.scene.materials.entries) {
        const bool active=editor.editing==m.name;
        if (ImGui::Selectable(m.name.c_str(),active)) {
          editor.editing=editor.selected=m.name;
          editor.focusName=false;
          editor.status.clear();
        }
        if (active) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    std::swap(editor.selected,editor.editing);
    SingleMaterial(app,editor);
    std::swap(editor.selected,editor.editing);
  }
  ImGui::End();
  if (!open) editor.editing.clear();
}

void LiveEditor::AssetsPanel(App& app)
{
  auto& browser=Surfaces();
  ImGui::SetNextWindowSize({830,590},ImGuiCond_FirstUseEver);
  if (frame_==5 && app.options.offscreen && app.options.carverDebug.find("levelmaterials")!=std::string::npos) {
    Content().folder=ContentBrowser::LevelMaterials;
    ImGui::SetNextWindowFocus();
  }
  if (!ui::BeginPanel("Content Browser",&app.view.contentOpen)) { ImGui::End(); return; }
  ui::ResetColumn resets;
  auto& content=Content();
  if (browser.changed) {content.initialized=false;browser.changed=false;}
  bool level=false;
  content.Draw(app,importStatus_,browser,*this,dragging_,level);
  const auto wanted=std::exchange(openLevel,{});
  if (level && wanted!=LevelName(app)) LeaveLevel(app,FileAction::Open,wanted);
  ImGui::End();
}

void MobilityRow(Mobility& value,bool skeletal,bool csg)
{
  ImGui::SeparatorText("Mobility");
  ImGui::BeginDisabled(skeletal || csg);
  float w=std::max(1.f,(ImGui::GetContentRegionAvail().x-2*ImGui::GetStyle().ItemSpacing.x)/3);
  for (int i=0;i<3;++i) {
    if (i) ImGui::SameLine();
    auto mode=Mobility(i);
    bool selected=(skeletal ? Mobility::Movable : csg ? Mobility::Static : value)==mode;
    if (selected) ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(.08f,.39f,.40f,1));
    if (ImGui::Button(boost::describe::enum_to_string(mode,"?"),{w,0})) value=mode;
    if (selected) ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s",i==0?"Fixed geometry with baked surface lighting":i==1?
      "Fixed geometry that receives probe lighting":"Receives probes and can move without rebaking");
  }
  ImGui::EndDisabled();
}

bool MeshSlot(Scene& scene,std::string& model,PrimitiveShape& shape,bool allowModels)
{
  ImGui::SeparatorText(allowModels?"Mesh":"Shape");
  auto* asset=FindModel(scene,model);
  bool imported=asset!=nullptr,skinned=IsSkinned(scene,model);
  float size=ImGui::GetFrameHeight()*2;
  auto p=ImGui::GetCursorScreenPos();
  auto accept=[&]() -> std::string {
    std::string name;
    if (allowModels && ImGui::BeginDragDropTarget()) {
      if (auto* data=ImGui::AcceptDragDropPayload("CAVE_PLACE");data && data->DataSize>1) {
        std::string value(static_cast<const char*>(data->Data));
        if (value.starts_with("scene.model.")) name=value.substr(12);
        else if (!value.empty() && value.find_first_not_of("0123456789")==std::string::npos) {
          try {
            auto a=ReadContent(value);
            std::string status;
            if (AttachContent(scene,a,status)) name=a.model.name;
            else Surfaces().status=status;
          } catch (const std::exception& e) { Surfaces().status=e.what(); }
        }
      }
      ImGui::EndDragDropTarget();
    }
    return name;
  };
  ImGui::InvisibleButton("##meshThumb",{size,size});
  if (asset) {
    ContentBrowser::Entry e{ContentBrowser::Mesh,model,"",int(asset-scene.models.data())};
    ContentBrowser::Thumbnail(scene,e,p,size);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
      Content().focusMesh=model;
      Content().focusEditor=true;
    }
    ImGui::SetItemTooltip("Double-click to open %s",model.c_str());
  } else {
    auto* dl=ImGui::GetWindowDrawList();
    dl->AddRectFilled(p,{p.x+size,p.y+size},IM_COL32(20,25,31,255),4);
    ui::DrawPictogram(dl,ui::kPicBox+int(shape),{p.x+5,p.y+5},{p.x+size-5,p.y+size-5},ImGui::GetColorU32(ImGuiCol_Text));
  }
  auto dropped=accept();
  ImGui::SameLine();
  auto at=ImGui::GetCursorScreenPos();
  ImGui::TextDisabled("%s",imported ? skinned?"Skeletal mesh":"Static mesh":"Primitive");
  ImGui::SetCursorScreenPos({at.x,at.y+ImGui::GetFrameHeightWithSpacing()});
  ImGui::SetNextItemWidth(-1);
  bool changed=false;
  if (ImGui::BeginCombo("##mesh",model.empty()?boost::describe::enum_to_string(shape,"?"):model.c_str())) {
    static ImGuiTextFilter search;
    if (ImGui::IsWindowAppearing()) {search.Clear();ImGui::SetKeyboardFocusHere();}
    search.Draw("##filter",-1);
    for (int i=0;i<4;++i) {
      auto s=PrimitiveShape(i);
      const char* name=boost::describe::enum_to_string(s,"?");
      if (search.PassFilter(name) && ImGui::Selectable(name,model.empty() && shape==s)) {
        changed=!model.empty() || shape!=s;
        model.clear();shape=s;
      }
    }
    if (allowModels) for (auto& m:scene.models) {
      ImGui::PushID(&m);
      if (search.PassFilter(m.name.c_str()) && ImGui::Selectable(m.name.c_str(),model==m.name)) {
        changed=model!=m.name;
        model=m.name;
      }
      ImGui::PopID();
    }
    ImGui::EndCombo();
  } else if (auto name=dropped.empty()?accept():dropped; !name.empty() && name!=model && FindModel(scene,name)) {
    model=name;
    changed=true;
  }
  return changed;
}

static void ParentDetails(App& app,LevelCommands& edit,LevelKey child)
{
  LevelHierarchy hierarchy{app.scene};
  const auto parent=hierarchy.Parent(child);
  if (!parent) return;

  ImGui::SeparatorText("Attachment");
  auto items=LevelItems{edit.scene,edit.layout};
  std::string name;
  items.Visit([&](LevelKey key,const auto& item){if (key==parent) name=item.name;});
  ImGui::TextWrapped("Parent   %s",name.c_str());
  if (ImGui::SmallButton("Detach and keep world pose")) {
    LevelSelection one;
    one.Pick(child);
    hierarchy.ParentTo(one,{});
    return;
  }
  auto& nodes=app.Motion().nodes;
  auto node=nodes.find(child);
  if (node!=nodes.end() && node->second.blocked) {
    ImGui::TextColored({1,.7f,.25f,1},"Fixed in Play");
    Mobility* promote=nullptr;
    if (child.kind==LevelKind::Actor)
      for (auto& a:app.scene.actors) if (a.id==child.id) promote=&a.mobility;
    if (child.kind==LevelKind::Object)
      for (auto& o:app.scene.objects)
        if (o.id==child.id && o.brushType==BrushType::Standalone) promote=&o.mobility;
    if (promote && *promote!=Mobility::Movable) {
      ImGui::TextWrapped("Following a movable parent requires a movable child. This removes the child from static baking.");
      if (ImGui::Button("Make child movable")) *promote=Mobility::Movable;
    } else ImGui::TextWrapped("Check parent scale. Live CSG, Carver geometry, water and reflection captures stay fixed.");
  }
  if (child.kind==LevelKind::Actor) for (auto& a:app.scene.actors) if (a.id==child.id)
    if (auto* asset=FindActorAsset(app.actorAssets,a.asset)) for (auto& c:asset->components)
      if (auto* mesh=std::get_if<MeshPart>(&c);mesh && mesh->collisionBox) {
        if (mesh->simulatePhysics) ImGui::TextWrapped("Simulation owns this body's pose. Disable it on the actor before attaching.");
        break;
      }
  if (child.kind==LevelKind::Light && app.Motion().Moving(child))
    ImGui::TextWrapped("Dynamic light. Follows the parent in Play and stays out of the light bake.");
  if (child.Carver() || parent.Carver() || child.kind==LevelKind::Reflection) return;
  if (!ImGui::TreeNode("Relative transform")) return;
  const auto frame=edit.Anchor(parent);
  if (UsableFrame(frame)) {
    auto local=Relative(frame,edit.Anchor(child));
    bool changed=ImGui::DragFloat3("Position",&local.position.x,.02f);
    changed|=ImGui::DragFloat3("Rotation",&local.rotationDeg.x,.25f);
    if (child.kind!=LevelKind::Light)
      changed|=ImGui::DragFloat3("Scale",&local.scale.x,.01f,.001f,10000.f);
    if (changed && UsableFrame(local)) {
      const auto world=Compose(frame,local);
      items.Visit([&](LevelKey key,auto& v){
        if (key!=child) return;
        if constexpr (requires {v.transform;}) v.transform=world;
        else if constexpr (requires {v.waveHeight;}) {
          v.position=world.position;
          v.PointAlong(RotationMatrix(world.rotationDeg)[0]);
        } else if constexpr (requires {v.position;v.rotationDeg;}) {
          v.position=world.position;
          v.rotationDeg=world.rotationDeg;
        }
      });
    }
    ImGui::TextDisabled("World transform below");
  }
  ImGui::TreePop();
}

#include "BatchDetails.inl"
#include "CarverInspection.inl"

void LiveEditor::InspectorPanel(App& app)
{
  if (revealInspection_) {
    ImGui::SetNextWindowCollapsed(false);
    ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowScroll({-1.f,0.f});
  }
  if (!ui::BeginPanel("Details")) {
    ImGui::End();
    return;
  }
  if (inspecting_) {
    revealInspection_=false;
    CarverInspectionPanel(app);
    ImGui::End();
    return;
  }
  ui::ResetColumn resets;
  const auto primary=selected_.Primary();
  if (LevelCommands edit{app.scene,carver_.layout_}; selected_.keys.size()>1 && !carver_.HasPoint() && selected_.SameKind()) {
    ImGui::PushID("MultiEdit");
    BatchDetails(app,edit,selected_);
    ImGui::PopID();
    ImGui::End();
    return;
  }
  EditSelected(app,[&] {
    if (LevelCommands edit{app.scene,carver_.layout_}; primary && !carver_.HasPoint()) ParentDetails(app,edit,primary);
    BevelTool(app,false);
    if (!app.Tools()->DetailsPanel(app))
      ImGui::TextDisabled("Select something in the viewport or the Outliner to see its details.");
  });
  ImGui::End();
}

void LiveEditor::EditSelected(App& app,const std::function<void()>& body)
{
  LevelCommands edit{app.scene,carver_.layout_};
  const auto primary=selected_.Primary();
  const auto before=edit.Anchor(primary);
  body();
  if (primary && !carver_.HasPoint()) {
    auto after=edit.Anchor(primary);
    if (before.position!=after.position || before.rotationDeg!=after.rotationDeg || before.scale!=after.scale) {
      auto axes=RotationMatrix(before.rotationDeg);
      edit.TransformSet(selected_,before.position,after.position-before.position,
          RotationMatrix(after.rotationDeg)*glm::transpose(axes),
          after.scale/glm::max(glm::vec3(.001f),before.scale),false,axes,primary);
    }
  }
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
  if (auto* water=SelectedWater(app)) {
    WaterDetails(app,*water);
    return true;
  }
  if(auto* z=SelectedReflection(app)) {
    inspect::Inspect("name",z->name);
    inspect::Inspect("transform",z->transform,Transform{});
    ImGui::Checkbox("Enabled",&z->enabled);
    z->transform.scale=glm::clamp(z->transform.scale,glm::vec3(.1f),glm::vec3(20000));
    ImGui::TextWrapped("Place the center in open air. Scale is the full influence box in metres. Captures independently of hybrid lighting.");

    return true;
  }
  if (auto* z=SelectedFog(app)) {
    if (!app.scene.render.volumetricFog) ImGui::Checkbox("Enable volumetric fog",&app.scene.render.volumetricFog);
    MistDetails(*z);
    return true;
  }
  if (auto* actor=SelectedActor(app)) {
    inspect::Inspect("name",actor->name);
    inspect::Inspect("transform",actor->transform,Transform{});
    MobilityRow(actor->mobility);
    ImGui::SeparatorText("Actor");
    if (ImGui::BeginCombo("Actor asset",actor->asset.c_str())) {
      for (const auto& asset:app.actorAssets)
        if (asset.kind==ActorKind::Object && ImGui::Selectable(asset.name.c_str(),actor->asset==asset.name))
          if (actor->asset!=asset.name) { actor->bindings.clear(); actor->asset=asset.name; }
      ImGui::EndCombo();
    }
    if (ImGui::Button("Edit actor asset")) openActor=actor->id;
    if (auto* source=FindActorAsset(app.actorAssets,actor->asset)) BindingDetails(app,*source,actor->bindings);
    inspect::Inspect("enabled",actor->enabled);
    TagField("tags",actor->tags);
    ImGui::SeparatorText("Rendering");
    inspect::Inspect("castShadows",actor->castShadows,true);
    inspect::BakeVisibility(*actor);
    actor->transform.scale=glm::max(actor->transform.scale,glm::vec3(kMinBrushSize));
    return true;
  }
  if (Object* o = SelectedObject(app)) {
    ImGui::TextUnformatted(ICON_LC_BOX);
    ImGui::SameLine();
    ImGui::TextUnformatted(o->name.c_str());
    ImGui::Separator();
    inspect::Inspect("name",o->name);
    inspect::Inspect("transform",o->transform,Transform{});
    MobilityRow(o->mobility,IsSkinned(app.scene,o->model),o->brushType!=BrushType::Standalone);
    if (o->model.empty()) inspect::Inspect("brushType",o->brushType,BrushType::Additive);
    if (o->brushType!=BrushType::Standalone) {
      OrderSection(app,carver_.layout_,{Kind::Object,o->id},status_);
      o=SelectedObject(app);  // a new order sorts the list
    }
    auto oldModel=o->model;
    auto oldShape=o->shape;
    if (MeshSlot(app.scene,o->model,o->shape,o->brushType==BrushType::Standalone)) {
      if (!ModelPlacementsFit(app.scene)) {
        o->model=oldModel;
        o->shape=oldShape;
        status_="Mesh exceeds the level geometry budget";
      } else {
        const auto* model=FindModel(app.scene,o->model);
        o->modelId=model ? model->assetId : "";
        o->overrides.clear();
        o->playback={};
        o->autoClip=true;
        if (IsSkinned(app.scene,o->model)) o->mobility=Mobility::Movable;
        app.MarkCollisionDirty();
      }
    }
    if (o->brushType==BrushType::Standalone || o->shape!=PrimitiveShape::Box || !o->model.empty()) {
      o->profile={};
      if (o->brushType==BrushType::Standalone) o->booleanScope=0;
    }
    if (o->brushType!=BrushType::Standalone && o->model.empty() && CsgProfiles(*o,status_))
      app.MarkCollisionDirty();
    if (IsSkinned(app.scene,o->model)) {
      const auto& rig=*FindModel(app.scene,o->model)->Geometry()->skin;
      ImGui::SeparatorText("Animation");
      auto& pose=o->playback;
      BoardPicker(*FindModel(app.scene,o->model),pose);
      ImGui::BeginDisabled(!pose.board.empty());
      const auto first=FirstMove(rig);
      std::string label=o->autoClip ? (first.empty() ? "No clips" : "First clip ("+first+")")
                                   : (pose.clip.empty() ? "Rest pose" : pose.clip);
      if (ImGui::BeginCombo("Animation clip",label.c_str())) {
        if (ImGui::Selectable("First available",o->autoClip)) {o->autoClip=true;pose.clip.clear();}
        if (ImGui::Selectable("Rest pose",!o->autoClip && pose.clip.empty())) {o->autoClip=false;pose.clip.clear();}
        for (const auto& name:MovesOf(rig))
          if (ImGui::Selectable(name.c_str(),!o->autoClip && pose.clip==name)) {
            o->autoClip=false;
            pose.clip=name;
          }
        ImGui::EndCombo();
      }
      if (!o->autoClip && !pose.clip.empty() && !rig.FindClip(pose.clip))
        ImGui::TextWrapped("Clip missing from this revision.");
      if (!first.empty()) {
        ImGui::Checkbox("Loop",&pose.loop);
        ImGui::SliderFloat("Playback speed",&pose.speed,.05f,4.f,"%.2fx",ImGuiSliderFlags_AlwaysClamp);
        RootMotionPicker(rig,pose);
      } else ImGui::TextWrapped("Open the mesh in Content Browser to import animation.");
      ImGui::EndDisabled();
    }
    ImGui::SeparatorText("Materials");
    if (o->material.empty() && o->model.empty()) inspect::Inspect("albedo",o->albedo);
    MaterialPicker(o->model.empty()?"Surface":"All slots",o->material,app.scene.materials,!o->model.empty());
    if (!o->model.empty() && ImGui::TreeNodeEx("Instance slots",ImGuiTreeNodeFlags_DefaultOpen)) {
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
    ImGui::SeparatorText("Collision");
    inspect::Inspect("collides",o->collides);
    ImGui::SeparatorText("Rendering");
    inspect::Inspect("castShadows",o->castShadows,true);
    inspect::BakeVisibility(*o);
    return true;
  }
  if (Light* l = SelectedLight(app)) {
    ImGui::TextUnformatted(l->type == LightType::Spot ? ICON_LC_CONE : ICON_LC_LIGHTBULB);
    ImGui::SameLine();
    ImGui::TextUnformatted(l->name.c_str());
    ImGui::Separator();
    inspect::Inspect("name",l->name);
    ImGui::SeparatorText("Transform");
    inspect::Inspect("position",l->position);
    inspect::Inspect("rotationDeg",l->rotationDeg);
    ImGui::SeparatorText("Light");
    const Light defaults;
    inspect::Inspect("enabled",l->enabled,defaults.enabled);
    inspect::LightDetails(*l,l->type,defaults,defaults.type);
    return true;
  }
  return false;
}

namespace {
// Another player takes the place of the one in memory. Why that waits while she has changes that no file holds, and
// what to do first. Empty: she has none.
std::string UnsavedPlayer(App& app)
{
  const auto docs=app.Documents();
  if (std::none_of(docs.begin(),docs.end(),[](const Document& d){return d.kind=="player" && d.unsaved;})) return {};
  const auto& name=app.playerAsset.name;
  if (app.playerLoadFailure.empty()) return "Save the changes to "+name+" first.";
  // Nothing of her is saved while the failure stands.
  return name+" has changes that are not saved. "+
         (app.LevelPlayerFailed()?"Press Keep "+name+" and save them, or undo them first."
                                 :"Undo them first. Save recovery copy in the window Player & Actors puts them in a file of their own.");
}
}

std::string LiveEditor::ChoosePlayer(App& app,const std::string& stem)
{
  playerStatus_=UnsavedPlayer(app);
  if (!playerStatus_.empty()) return playerStatus_;
  std::error_code ec;
  if (!stem.empty() && !std::filesystem::is_regular_file(std::filesystem::path(app.options.usualPlayer).parent_path()/(stem+".actor.json"),ec) &&
      !MakePerson(stem,playerStatus_)) return playerStatus_;
  // Her file is read before the level asks for her: one that cannot be read leaves the level as it is.
  if (app.ChooseLevelPlayer(stem,playerStatus_)) app.ResolveModels(true);
  return playerStatus_;
}

void LiveEditor::PlayerTrouble(App& app)
{
  if (app.playerLoadFailure.empty()) return;
  ImGui::PushStyleColor(ImGuiCol_Text,ui::kWarning);
  ImGui::TextWrapped("%s",app.playerLoadFailure.c_str());
  ImGui::PopStyleColor();
  const std::string name=app.playerAsset.name;  // a copy: the buttons change the player
  const auto say=[&](const std::string& text) {
    playerStatus_=text;
    if (!text.empty()) app.Tools()->WorkMessage(app,text);
  };
  if (ImGui::Button("Try again")) {
    // The files are read again, and what they hold takes the place of the player in memory.
    if (auto unsaved=UnsavedPlayer(app);!unsaved.empty()) say(unsaved);
    else {
      app.ReloadPlayer();
      say(app.playerLoadFailure.empty()?app.playerAsset.name+" was read and is the player of this level.":std::string());
    }
  }
  ImGui::SetItemTooltip("Read the player file again after it was repaired.");
  if (!app.LevelPlayerFailed()) return;
  ImGui::SameLine();
  if (ImGui::Button(("Keep "+name).c_str())) {
    app.KeepLevelPlayer();
    say(name+" is the player of this level.");
  }
  ImGui::SetItemTooltip("This level asks for %s from now on, and it can be saved again. Ctrl+Z takes it back.",name.c_str());
}

// Who walks through this level: the usual player, or a person of its own.
void LiveEditor::LevelPlayer(App& app)
{
  if (app.options.usualPlayer.empty()) return;  // --player decides for this run
  if (ImGui::IsWindowAppearing()) template_=TemplatePerson(&templateName_);
  const auto& wanted=app.scene.playerActor;
  const std::string now=app.LevelPlayerFailed()?(wanted.empty()?std::string("The usual player"):wanted)+"   (cannot be read)":
                        wanted.empty()?"The same as in every level":app.playerAsset.name;
  if (ImGui::BeginCombo("Player of this level",now.c_str())) {
    if (ImGui::IsWindowAppearing()) {
      players_=PlayerFiles(app.options.usualPlayer);
      persons_=PersonFiles();  // who has no player file yet
      std::erase_if(persons_,[&](const std::string& p){return std::find(players_.begin(),players_.end(),p)!=players_.end();});
      players_.insert(players_.end(),persons_.begin(),persons_.end());
      SortPersons(players_);
      template_=TemplatePerson(&templateName_);
    }
    if (ImGui::Selectable("The same as in every level",wanted.empty())) ChoosePlayer(app,{});
    for (const auto& p:players_) {
      const bool fresh=std::find(persons_.begin(),persons_.end(),p)!=persons_.end();
      if (ImGui::Selectable((p+(p==template_?"   (template character)":fresh?"   (new person, takes some seconds)":"")).c_str(),wanted==p)) ChoosePlayer(app,p);
    }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Persons are the files in assets/people. Click the player start twice to change how she moves.");
  if (ImGui::Button(ICON_LC_USERS "  Open in People")) openPerson.emplace();
  ImGui::SetItemTooltip("Look, moves and settings of the persons, and new ones.");
  // One click for the figure new levels begin with, where somebody else plays.
  if (!template_.empty() && std::filesystem::path(app.options.playerPath).filename()!=template_+".actor.json") {
    ImGui::SameLine();
    if (ImGui::Button((ICON_LC_GAMEPAD_2 "  Play as "+templateName_).c_str())) ChoosePlayer(app,template_);
    ImGui::SetItemTooltip("%s, the template character, walks through this level. Ctrl+Z takes it back.",templateName_.c_str());
  }
  PlayerTrouble(app);
  if (!playerStatus_.empty()) ImGui::TextWrapped("%s",playerStatus_.c_str());
}

void LiveEditor::PersonMade(App& app)
{
  const bool settled=inspect::Same(app.scene,recordedScene_),saved=inspect::Same(app.scene,savedScene_);
  PreparePersons(app.scene,app.playerAsset,app.actorAssets);
  if (settled) recordedScene_=app.scene;
  if (saved) savedScene_=app.scene;
}

void LiveEditor::SettingsPanel(App& app)
{
  if (frame_ == 5 && app.options.carverDebug.find("worldsettings") != std::string::npos) ImGui::SetNextWindowFocus();  // captures
  if (!ui::BeginPanel("World Settings")) {
    ImGui::End();
    return;
  }
  ui::ResetColumn resets;
  RenderSettings& r = app.scene.render;
  const RenderSettings& d = inspect::Defaults<RenderSettings>();
  LevelPlayer(app);
  BindingDetails(app,app.playerAsset,app.scene.playerBindings);
  MaterialPicker("Carver rock",app.scene.materials.rock,app.scene.materials);
  if (bool paint=carver_.painting; ImGui::Checkbox("Paint Carver surfaces",&paint)) SetTool(app,paint?EditTool::Paint:EditTool::Select);
  if (carver_.painting) {
    auto& brush=carver_.brush;
    MaterialPicker("Brush material",brush.materialId,app.scene.materials);
    ImGui::SliderFloat("Brush radius",&brush.radius,.1f,4.f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat("Paint strength",&brush.strength,.01f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("Erase selected material",&brush.erase);
    ImGui::TextWrapped("Drag to paint. Press [ or ] to resize. Escape cancels the stroke or exits.");
    ImGui::Text("%zu paint stamps",app.scene.rockPaint.size());
    if (!app.scene.rockPaint.empty() && ImGui::Button("Remove last stamp")) app.scene.rockPaint.pop_back();
  }
  if (ImGui::Button("Content Browser")) app.view.contentOpen=true;
  ImGui::PushTextWrapPos(0.0f);
  if (ImGui::CollapsingHeader(ICON_LC_SUN "  Sun & Sky", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PushID("sun");
    bool atmosphere = r.sun.model == SkyModel::Atmosphere;
    if (ImGui::Checkbox(ui::Label("Atmosphere"), &atmosphere)) {
      r.sun.model = atmosphere ? SkyModel::Atmosphere : SkyModel::Gradient;
      // The camera follows the light of the day, or a low sun leaves the level dark.
      if (atmosphere) r.autoExposure = true;
    }
    ImGui::SetItemTooltip("Real air around the level. It colours the sun, the sky and everything far away, and the height of the sun decides the light.\nOff: the colours picked below.");
    ImGui::SliderFloat(ui::Label("Azimuth"), &r.sun.azimuthDeg, -180.0f, 180.0f, "%.1f deg");
    inspect::Reset(r.sun.azimuthDeg, d.sun.azimuthDeg);
    ImGui::SliderFloat(ui::Label("Elevation"), &r.sun.elevationDeg, -10.0f, 90.0f, "%.1f deg");
    if (atmosphere) ImGui::SetItemTooltip("Height of the sun. Near zero the light turns warm and weak, below it the dusk is left.");
    inspect::Reset(r.sun.elevationDeg, d.sun.elevationDeg);
    ImGui::Checkbox(ui::Label("Sun arrow in the view"), &sunGizmo_);
    ImGui::SetItemTooltip("Rotate the arrow to aim sunlight.");
    if (atmosphere) {
      auto& air = r.sun.air;
      ImGui::SliderFloat(ui::Label("Haze"), &air.haze, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Dust and moisture in the air. Now one sees about %.0f km far.", SightKm(air.haze));
      inspect::Reset(air.haze, d.sun.air.haze);
      ImGui::SliderFloat(ui::Label("Haze height"), &air.hazeHeight, 50.0f, 6000.0f, "%.0f m", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
      ImGui::SetItemTooltip("The haze lies below this height. Summits above it stand in clear air.");
      inspect::Reset(air.hazeHeight, d.sun.air.hazeHeight);
      inspect::Inspect("sunIntensity", r.sun.sunIntensity, d.sun.sunIntensity);
      ImGui::SetItemTooltip("Of a sun half way up. Lamps look weaker beside a stronger sun.");
      if (ImGui::TreeNodeEx("More about the air", ImGuiTreeNodeFlags_SpanAvailWidth)) {
        ImGui::DragFloat(ui::Label("Altitude"), &air.altitude, 10.0f, -400.0f, 9000.0f, "%.0f m", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("Height of the level's zero above the sea. High up the air is thin and the sky dark blue.");
        inspect::Reset(air.altitude, d.sun.air.altitude);
        ImGui::SliderFloat(ui::Label("Sky light"), &air.skyLight, 0.0f, 4.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("Light of the sky in the shade. 1 is what this air gives.");
        inspect::Reset(air.skyLight, d.sun.air.skyLight);
        inspect::Inspect("land", air.land, d.sun.air.land);
        ImGui::SetItemTooltip("Colour of the land beyond the level, down to the horizon. Bright land such as snow lights the sky from below.");
        ImGui::TreePop();
      }
    } else {
      inspect::Inspect("sunColor", r.sun.sunColor, d.sun.sunColor);
      inspect::Inspect("sunIntensity", r.sun.sunIntensity, d.sun.sunIntensity);
      inspect::Inspect("skyTop", r.sun.skyTop, d.sun.skyTop);
      inspect::Inspect("skyHorizon", r.sun.skyHorizon, d.sun.skyHorizon);
      inspect::Inspect("ground", r.sun.ground, d.sun.ground);
    }
    auto& clouds=r.clouds;
    ImGui::PushID("clouds");
    ImGui::Separator();
    ImGui::Checkbox(ui::Label("Atmospheric clouds"),&clouds.enabled);
    ImGui::SetItemTooltip("Add a sunlit cloud layer. Mountains can rise above it.");
    if (clouds.enabled) {
      ImGui::DragFloat(ui::Label("Cloud base"),&clouds.base,.1f,-100000.f,100000.f,"%.1f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Height of the bottom of the layer above world zero.");
      ImGui::DragFloat(ui::Label("Thickness"),&clouds.thickness,.1f,.5f,5000.f,"%.1f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::DragFloat(ui::Label("Cloud size"),&clouds.size,.1f,1.f,5000.f,"%.1f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SliderFloat(ui::Label("Coverage"),&clouds.coverage,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Higher values fill more of the sky.");
      ImGui::SliderFloat(ui::Label("Density"),&clouds.density,0.f,2.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Higher values let less light through.");
      ImGui::DragFloat(ui::Label("View distance"),&clouds.reach,1.f,5.f,50000.f,"%.1f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Clouds fade out before this distance from the camera.");
      ImGui::DragFloat2(ui::Label("Wind X / Z"),&clouds.wind.x,.02f,-100.f,100.f,"%.2f m/s",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Set both speeds to zero to keep clouds still.");
      ImGui::DragInt(ui::Label("Pattern seed"),&clouds.seed,1,0,1000000,"%d",ImGuiSliderFlags_AlwaysClamp);
      ImGui::Combo(ui::Label("Cloud quality"),&clouds.quality,"Low\0Balanced\0Fine\0");
      ImGui::SetItemTooltip("Adjusts the cloud grid and samples along each ray.");
      ImGui::TextDisabled("%s",app.renderer.cloudStatus);
      if (ImGui::Button("Reset clouds")) { clouds=d.clouds; clouds.enabled=true; }
    }
    ImGui::PopID();
    ImGui::PopID();
  }
  WaterSettings(app);
  if (ImGui::CollapsingHeader(ICON_LC_CLOUD_SUN "  Indirect Lighting", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PushID("indirect");
    int method=int(r.lightingMode);
    if(ImGui::Combo(ui::Label("Method"),&method,"Approximate\0Path Traced\0Static Probes\0")) {
      r.lightingMode=LightingMode(method);
      carver_.CancelFinal();
      carver_.tileEstimate.clear();
    }
    ImGui::SetItemTooltip("Save the level to keep this method and its settings.");
    const bool probes=r.StaticProbes();
    const bool path=!probes && r.PathTraced();
    const bool changing=path!=carver_.pathMode_ || probes!=carver_.probeMode_;
    const auto* result=changing ? nullptr : carver_.Surfels();
    const bool loaded=path && result && result->tiles;
    const auto status=carver_.BakeStatus();
    if(changing) ImGui::TextDisabled("Switching method...");
    else if(probes) {
      ImGui::Checkbox("Auto Bake",&r.autoBakeProbes);
      ImGui::SetItemTooltip("Update static lighting after edits. Turn off to bake manually.");
      ImGui::SameLine();
      ImGui::BeginDisabled(carver_.forceStaticBake_);
      if(ImGui::Button("Bake Now")) carver_.RestartBake();
      ImGui::SetItemTooltip("Rebuild static lighting and refresh reflections.");
      ImGui::EndDisabled();
      auto choice=[](const char* label,int& current,std::initializer_list<int> values,const char* suffix="") {
        const auto name=[&](int n) {return n?std::to_string(n)+suffix:std::string("Auto");};
        if(ImGui::BeginCombo(label,name(current).c_str())) {
          for(int value:values)
            if(ImGui::Selectable(name(value).c_str(),value==current)) current=value;
          ImGui::EndCombo();
        }
      };
      choice(ui::Label("Spacing"),r.probeSpacingCm,{0,25,50,75,100,125,150,200,250,300,400,500}," cm");
      ImGui::SetItemTooltip("Smaller spacing adds detail. The grid widens if it would exceed memory limits.");
      choice(ui::Label("Rays per probe"),r.probeRays,{32,64,96,128,192});
      ImGui::SetItemTooltip("More rays reduce noise and take longer to bake.");
      choice(ui::Label("Bounces"),r.probeBounces,{1,2,3,4});
      ImGui::SetItemTooltip("How many surfaces light can bounce off before reaching a probe.");
      ImGui::SliderFloat(ui::Label("Firefly clamp"),&r.probeFireflyClamp,0.f,256.f,
                         r.probeFireflyClamp==0.f?"%.2f (off)":"%.2f",
                         ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Limits bright specks in bounced light. Lower values can darken the scene. Zero turns it off.");
      inspect::Reset(r.probeFireflyClamp,d.probeFireflyClamp);
      if(result && result->preview) {
        const auto& field=*result->preview;
        ImGui::Text("%u active probes   %.1f cm apart",field.occupiedCells,field.cell*100);
        auto cacheStatus=[](const char* name,carver::ProbeCacheState state) {
          using State=carver::ProbeCacheState;
          if(state==State::WriteFailed) ImGui::TextWrapped("Could not save %s. Check the level folder.",name);
          else if(state==State::Loaded) ImGui::TextDisabled("Loaded %s from disk",name);
          else if(state==State::Saved) ImGui::TextDisabled("Saved %s to disk",name);
        };
        cacheStatus("indirect lighting",result->probeCacheState);
        if(result->reflections) cacheStatus("reflections",result->reflectionCacheState);
        if(r.probeSpacingCm && field.cell*100>r.probeSpacingCm+.01f)
          ImGui::TextWrapped("Spacing increased to stay within the memory limit.");
      }
    }
    else if(!path && !r.hybridLighting) ImGui::TextWrapped("In use   Probes only");
    else if(loaded) {
      ImGui::TextWrapped("In use   %.0f cm, %u samples, %u bounces",
                         100*result->targetSpacing,result->pathSamples,result->pathDepth);
      if(result->targetSpacing>.5f)
        ImGui::TextWrapped("Wide spacing can leave gaps on curves. Try a smaller spacing and check memory.");
    } else if(path) ImGui::TextWrapped("In use   Probes until a bake is ready");
    if(!changing && (probes || r.UsesSurfaces())) ImGui::TextWrapped("%s",status.c_str());
    if(path) {
      auto& bake=r.pathBake;
      const bool busy=carver_.BakingFinal();
      ImGui::SeparatorText("Next bake");
      ImGui::BeginDisabled(busy || changing);
      const auto before=bake;
      ImGui::DragInt(ui::Label("Spacing"),&bake.spacingCm,1,5,1000,"%d cm",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Distance between lighting points. Smaller values add detail and use more memory.");
      ImGui::DragInt(ui::Label("Samples"),&bake.samples,1,1,4096,"%d",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Rays traced at each point. More rays reduce noise and take longer.");
      ImGui::SliderInt(ui::Label("Bounces"),&bake.bounces,1,12,"%d",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("How many times light can reflect. More bounces take longer.");
      ImGui::SliderFloat(ui::Label("Smoothing"),&bake.smoothing,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Smooth out noise. Higher values can soften small details.");
      if(bake!=before) {
        carver_.tileEstimate.clear();
        carver_.finalError_.clear();
      }
      if(ImGui::Button("Check memory")) carver_.RequestFinal(true);
      ImGui::SetItemTooltip("Check whether this spacing fits before baking.");
      if(ui::ButtonInRow("Bake lighting",false)) carver_.RequestFinal();
      ImGui::SetItemTooltip("Save lighting for this level. A completed bake replaces the previous one.");
      ImGui::EndDisabled();
      if(busy && ImGui::Button("Cancel")) carver_.CancelFinal();
      if(!carver_.tileEstimate.empty()) ImGui::TextWrapped("%s",carver_.tileEstimate.c_str());
      if(!carver_.FinalError().empty()) ImGui::TextWrapped("%s",carver_.FinalError().c_str());
      if(loaded && !busy) {
        if(result->tiles->projectedChunks)
          ImGui::TextWrapped("Some terrain uses lower detail lighting. Curved surfaces may show seams.");
        const PathBakeSettings current{int(std::round(100*result->targetSpacing)),int(result->pathSamples),
                                       int(result->pathDepth),result->tiles->smoothing};
        if(current!=bake) {
          ImGui::TextWrapped("Settings changed. Bake before reopening to use them.");
          if(ImGui::SmallButton("Restore current settings")) {
            bake=current;
            carver_.tileEstimate.clear();
          }
        }
      }
    } else if(!probes) {
      if(r.hybridLighting) {
        int cm=int(std::round(100*r.surfelSpacing));
        if(ImGui::DragInt(ui::Label("Spacing"),&cm,1,5,50,"%d cm",ImGuiSliderFlags_AlwaysClamp))
          r.surfelSpacing=cm*.01f;
        ImGui::SetItemTooltip("Smaller values add detail. Large levels may use wider spacing.");
        ImGui::Combo(ui::Label("Samples"), &r.refinementLevel, "16\0" "32\0" "64\0" "128\0");
        ImGui::SetItemTooltip("More samples reduce noise while you edit.");
        ImGui::SliderFloat(ui::Label("Smoothing"), &r.bounceSmoothing,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("Higher values soften uneven lighting.");
      }
      if(ImGui::TreeNode("Advanced")) {
        ImGui::Checkbox("Surface lighting",&r.hybridLighting);
        ImGui::SetItemTooltip("Turn off to use only nearby lighting probes.");
        if(r.hybridLighting) {
          ImGui::Combo(ui::Label("Storage"),&r.surfaceLayout,
                       "Dense grid\0Sparse grid\0Surface maps\0Continuous grid\0");
          ImGui::SetItemTooltip("Choose how the preview stores light.");
          if(r.surfaceLayout==3) {
            ImGui::Checkbox("Extra detail near edges",&r.adaptiveLighting);
            ImGui::SetItemTooltip("Use spare memory for high contrast areas.");
          }
        }
        ImGui::TreePop();
      }
    }
    auto gain=[](const char* label,float& value,float reset) {
      ImGui::SliderFloat(ui::Label(label),&value,0.f,4.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      inspect::Reset(value,reset);
    };
    if(probes || r.UsesSurfaces()) {
      gain("Brightness",r.indirectIntensity,d.indirectIntensity);
      ImGui::SetItemTooltip("%s",probes ? "Adjusts bounce light immediately and refreshes reflections."
                                       : "Change reflected light without baking again.");
      if(!probes && ImGui::TreeNode("Bounce strength")) {
        gain("First bounce",r.firstBounce,d.firstBounce);
        gain("Later bounces",r.secondBounce,d.secondBounce);
        ImGui::TreePop();
      }
    }
    if(ImGui::TreeNode("Diagnostics")) {
      if(auto field=app.surfelPreview) {
        ImGui::Text("Lighting map   %.2f MiB",field->texels.size()/1048576.);
        ImGui::TextUnformatted(app.renderer.SurfaceReady()?"Ready to display":"Waiting for upload");
      }
      if(loaded) {
        const auto& t=*result->tiles;
        ImGui::Text("Lighting points   %zu",t.values.size());
        ImGui::Text("Extra overlaps   %u",t.conflicts);
        ImGui::SetItemTooltip("More surfaces shared a lighting point than the map could store. Gaps use nearby probes.");
        if(t.resumed) ImGui::Text("Reused points   %u",t.resumed);
        ImGui::Text("%s   %.3f s",t.restored?"Load time":"Bake time",t.seconds);
      }
      const auto& b=carver_.BakeBudget();
      ImGui::Text("Triangles   %llu unique, %llu placed",b.unique,b.placed);
      ImGui::Text("Terrain %llu   CSG %llu   Meshes %llu   Actors %llu",b.terrain,b.csg,b.models,b.actors);
      ImGui::Text("Geometry %.2f MiB   Disk %.2f MiB",b.resident/1048576.,b.disk/1048576.);
      ImGui::Text("Materials %.2f MiB   Textures %.2f MiB",b.materials/1048576.,b.textures/1048576.);
      ImGui::Text("Estimated peak   %.1f MiB",b.Peak()/1048576.);
      ImGui::SetItemTooltip("Estimated memory for the bake, including the previous result.");
      if(!probes) {
        if(ImGui::Button("Rebuild probes")) carver_.RestartBake();
        ImGui::SetItemTooltip("Recalculate lighting for moving objects and gaps in surface lighting.");
      }
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
  if(ImGui::CollapsingHeader("Ambient Light")) {
    ImGui::PushID("ambient");
    inspect::Inspect("ambient",r.ambient,d.ambient);
    ImGui::SetItemTooltip("Brightness of light from the sky and ground.");
    ImGui::Checkbox("Ambient occlusion",&r.ambientOcclusion);
    ImGui::SetItemTooltip("Darken creases and contacts. Only ambient and baked light, never direct light.");
    if (r.ambientOcclusion) {
      ImGui::SliderFloat("Occlusion radius",&r.occlusionRadius,.1f,5.f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SliderFloat("Occlusion strength",&r.occlusionStrength,0.f,4.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    }
    ImGui::Checkbox("Sky occlusion",&r.skyOcclusion);
    ImGui::SetItemTooltip("Darken surfaces hidden from the sky.");
    if(r.skyOcclusion) {
      ImGui::SliderFloat(ui::Label("Minimum light"),&r.skyAmbientFloor,0.f,1.f,"%.2f");
      ImGui::SetItemTooltip("Keep enclosed spaces from going completely dark.");
      if(!r.StaticProbes()) {
        ImGui::SliderFloat(ui::Label("Sun bounce"),&r.skyBounce,0.f,4.f,"%.2f");
        ImGui::SetItemTooltip("Reflected sunlight where probes provide the lighting.");
      }
    }
    ImGui::PopID();
  }
  if(ImGui::CollapsingHeader(ICON_LC_APERTURE "  Reflections")) {
    const bool autoPlacement=r.StaticProbes() || r.UsesSurfaces();
    ImGui::BeginDisabled(!autoPlacement);
    ImGui::Checkbox("Automatic placement",&r.autoReflections);
    ImGui::EndDisabled();
    const bool available=(autoPlacement && r.autoReflections) ||
      std::any_of(r.reflectionProbes.begin(),r.reflectionProbes.end(),[](const auto& p){return p.enabled;});
    const bool queued=carver_.probeUpdates_.force && carver_.SurfelError().empty();
    const bool needsBake=r.StaticProbes() && !r.autoBakeProbes && !carver_.Surfels();
    ImGui::BeginDisabled(!available || needsBake || queued || carver_.BakingFinal());
    if(ImGui::Button("Rebake All Reflection Probes")) {
      carver_.surfelError_.clear();
      carver_.probeUpdates_.RequestAll();
    }
    ImGui::SetItemTooltip("Capture every enabled reflection probe again. Keep the current diffuse lighting.");
    ImGui::EndDisabled();
    if(available && needsBake) ImGui::TextWrapped("Use Bake Now in Indirect Lighting before updating reflections.");
    else if(queued) ImGui::TextDisabled("Updating reflections...");
    ImGui::Checkbox("Screen-space reflections",&r.screenReflections);
    ImGui::SetItemTooltip("Reflect nearby objects visible on screen.");
    if(!autoPlacement) ImGui::TextWrapped("Enable surface lighting or static probes for automatic placement.");
    ImGui::BeginDisabled(r.reflectionProbes.size()>=ReflectionProbe::limit);
    if(ImGui::Button("+ Add reflection probe")) AddReflection(app);
    ImGui::EndDisabled();
  }
  FogControls(app);
  if (ImGui::CollapsingHeader(ICON_LC_APERTURE "  Exposure & Camera")) {
    ImGui::PushID("exposure");
    ImGui::TextDisabled("%s scene color / SDR display",app.renderer.SceneFormat());
    ImGui::SliderFloat("Exposure multiplier",&r.exposure,0.f,8.f,"%.3f");
    ImGui::Checkbox("Auto exposure",&r.autoExposure);
    ImGui::SetItemTooltip("Adjust to bright and dark places like an eye. The exposure multiplier still applies.\nUnder the atmosphere it follows the light of the day, and opens further only in caves and rooms.");
    if (r.autoExposure) {
      ImGui::SliderFloat("Exposure range",&r.autoExposureRange,.5f,8.f,"%.1f stops",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("The most that auto exposure may brighten or darken the image. One stop doubles or halves it.");
      ImGui::TextDisabled("Now %+.1f stops",app.renderer.Stats().exposureStops);
    }
    auto& grade=r.grade;
    int curve=int(grade.curve);
    if (ImGui::Combo("Tone curve",&curve,"Filmic\0Photo\0")) grade.curve=ToneCurve(curve);
    ImGui::SetItemTooltip("How light becomes a picture. Photo: bright colours fade to white as on film, and shade keeps its colour (AgX).\nFilmic: the curve of older levels.");
    ImGui::SliderFloat("Contrast",&grade.contrast,.5f,2.f);
    ImGui::SliderFloat("Saturation",&grade.saturation,0.f,2.f);
    ImGui::SliderFloat("Warmth",&grade.warmth,-1.f,1.f);
    ImGui::Checkbox("Bloom",&grade.bloom);
    ImGui::SetItemTooltip("Spread bright highlights into a soft glow.");
    if(grade.bloom) {
      ImGui::SliderFloat("Highlight threshold",&grade.threshold,0.f,8.f);
      ImGui::SetItemTooltip("Brightness after exposure, before tone mapping.");
      ImGui::SliderFloat("Bloom strength",&grade.strength,0.f,1.f);
      ImGui::SliderFloat("Bloom radius",&grade.radius,.25f,3.f);
      ImGui::SetItemTooltip("Higher values spread the same glow over a wider area.");
    }
    if(ImGui::Button("Reset color and bloom")) {grade={};grade.curve=ToneCurve(curve);r.exposure=d.exposure;}
    ImGui::Separator();
    auto& aa=r.specularAA;
    ImGui::Checkbox("Specular antialiasing",&aa.enabled);
    ImGui::SetItemTooltip("Reduce sparkling on shiny surfaces as the camera moves.");
    if (aa.enabled) {
      ImGui::SliderFloat("Filter strength",&aa.variance,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Soften highlights where the surface direction changes quickly.");
      ImGui::SliderFloat("Softening limit",&aa.threshold,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Lower this to keep reflections sharper.");
      if (ImGui::Button("Reset specular filter")) aa={};
    }
    ImGui::Separator();
    inspect::Inspect("fovDeg", r.fovDeg, d.fovDeg);
    ImGui::PopID();
  }
  if (ImGui::CollapsingHeader(ICON_LC_SUN_MOON "  Shadows")) {
    ImGui::Checkbox("Block sun in sealed spaces",&r.sunContainment);
    ImGui::SetItemTooltip("Keep direct sunlight out of enclosed terrain.");
    ImGui::PushID("shadows");
    inspect::Inspect("sunShadows", r.sunShadows, d.sunShadows);
    inspect::Inspect("sunAngularDiameter", r.sunAngularDiameter, d.sunAngularDiameter);
    ImGui::SetItemTooltip("Larger values soften distant shadows.");
    if (ImGui::TreeNode("Advanced")) {
      ImGui::Checkbox("Contact shadows",&r.contactShadows);
      ImGui::SetItemTooltip("Close the gap between small objects and their shadow.");
      if (r.contactShadows) ImGui::SliderFloat("Contact length",&r.contactShadowLength,.02f,2.f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
      inspect::Inspect("shadowBias", r.shadowBias, d.shadowBias);
      ImGui::SetItemTooltip("Increase to reduce shadow speckles. Too much can cause leaks.");
      inspect::Inspect("shadowNormalBias", r.shadowNormalBias, d.shadowNormalBias);
      ImGui::SetItemTooltip("Reduce speckles on sloped surfaces.");
      inspect::Inspect("shadowPush", r.shadowPush, d.shadowPush);
      ImGui::SetItemTooltip("Adjust the shadow offset on cave walls.");
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
  if (ImGui::CollapsingHeader(ICON_LC_PERSON_STANDING "  Player Start")) {
    ui::DragVec3("Player start", app.scene.playerStart, 0.05f);
    if (ImGui::Button("Player start = camera", ImVec2(-FLT_MIN, 0.0f)))
      app.scene.playerStart = app.camera.position - glm::vec3(0, app.Dims().eyeHeight, 0);
    if (ImGui::Button(ICON_LC_PERSON_STANDING "  Edit the player...", ImVec2(-FLT_MIN, 0.0f))) app.showWindow = "Player";
    ImGui::SetItemTooltip("Edit the player shared by all levels.");
  }
  if (ImGui::CollapsingHeader(ICON_LC_ARROW_DOWN_TO_LINE "  Fall Limit")) {
    PlayRules& play = app.scene.play;
    int kind = int(play.fallLimit);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::Combo("##falllimit", &kind, "Automatic\0At a height\0Off\0")) play.fallLimit = FallLimit(kind);
    if (play.fallLimit == FallLimit::Height) inspect::Inspect("fallHeight", play.fallHeight);
    ImGui::TextWrapped(play.fallLimit == FallLimit::Off ? "A player who falls out of the level falls for ever." :
                       play.fallLimit == FallLimit::Height ? "A player below this height comes back at the last checkpoint." :
                       "A player 20 m below the lowest ground comes back at the last checkpoint.");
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
  for(auto& z:app.scene.render.fogZones) if (!app.EditorHidden({Kind::Fog,z.id})) drawVolume(FogTransform(z.transform),SelectedFog(app)==&z,false);
  if(app.view.mode==ViewMode::ReflectionPlacement) {
    using Space=ReflectionField::Space;
    if(const auto* f=app.renderer.Captures(); f && f->Valid()) for(unsigned i=0;i<f->count;++i) {
      if(placementFocus_>=0 && placementFocus_!=int(i)) continue;
      const auto* rows=f->data.data()+4*i;
      const auto type=f->placement[i].type;
      const auto color=type==Space::Placed ? Im3d::Color(1.f,.65f,.12f,1.f) :
                       type==Space::Room ? Im3d::Color(.1f,.88f,1.f,1.f) :
                       type==Space::Passage ? Im3d::Color(.8f,.35f,1.f,1.f) : Im3d::Color(1,1,1,1);
      const glm::vec3 center(rows[1].w,rows[2].w,rows[3].w);
      glm::vec3 half[3];
      for(unsigned j=0;j<3;++j) {
        const glm::vec3 axis(rows[j+1]);
        half[j]=axis/glm::dot(axis,axis);
      }
      Im3d::BeginPoints();
      Im3d::Vertex(I3(glm::vec3(rows[0])),Px(12.f),color);
      Im3d::End();
      if(rows[0].w<0) {
        Im3d::PushColor(color);
        Im3d::PushSize(Px(1.5f));
        Im3d::DrawSphere(I3(center),glm::length(half[0]),24);
        Im3d::PopSize();
        Im3d::PopColor();
        continue;
      }
      Im3d::BeginLines();
      for(int k=0;k<8;++k) {
        auto p=center;
        for(int j=0;j<3;++j) p+=(k&(1<<j))?half[j]:-half[j];
        for(int j=0;j<3;++j) if(!(k&(1<<j))) {
          Im3d::Vertex(I3(p),Px(1.5f),color);
          Im3d::Vertex(I3(p+2.f*half[j]),Px(1.5f),color);
        }
      }
      Im3d::End();
    }
  } else for(auto& z:app.scene.render.reflectionProbes) if (!app.EditorHidden({Kind::Reflection,z.id})) drawVolume(z.transform,SelectedReflection(app)==&z,true);
  if(app.view.mode==ViewMode::ReflectionCoverage || app.view.mode==ViewMode::CapturedFaces) {
    if(auto* f=app.renderer.Captures()) {
      Im3d::BeginPoints();
      for(unsigned i=0;i<f->count;++i) {
        auto p=f->data[4*i];
        if(p.w<=0) Im3d::Vertex(I3(glm::vec3(p)),Px(12.f),Im3d::Color(.15f,.92f,1.f,1.f));
      }
      Im3d::End();
    }
  }
  ImDrawList* fg = ImGui::GetBackgroundDrawList();

  const ViewportShow& show = app.view.show;
  for (const Light& l : app.scene.lights) {
    if (app.EditorHidden({Kind::Light,l.id})) continue;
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
        const float radius = len * std::tan(glm::radians(std::clamp(l.spotAngleDeg,1.f,LightSettings::maxSpotAngle) * 0.5f));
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

  // Where the game's player starts: a ring around his feet, or the capsule of a player without a body.
  const PlayerDims ps = app.Dims();
  const glm::vec3 feet = app.scene.playerStart;
  if (app.StartShown()) {
    const float r = ps.radius;
    Im3d::PushColor(Im3d::Color(0.45f, 1.0f, 0.45f, 0.8f));
    Im3d::PushSize(Px(1.5f));
    if (app.StartStands()) Im3d::DrawCircle(I3(feet + glm::vec3(0, 0.02f, 0)), Im3d::Vec3(0, 1, 0), r + 0.12f);
    else Im3d::DrawCapsule(I3(feet + glm::vec3(0, r, 0)), I3(feet + glm::vec3(0, std::max(ps.height - r, r), 0)), r);
    Im3d::PopSize();
    Im3d::PopColor();
    ImVec2 sp;
    if (ToScreen(app, feet + glm::vec3(0, ps.height, 0), sp))
      fg->AddText(ImVec2(sp.x + 8, sp.y - 8), IM_COL32(140, 255, 140, 220), "Player start");
  }

  for (const auto& p:app.scene.actors) {
    if (app.EditorHidden({Kind::Actor,p.id})) continue;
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
  if (carver_.bevelMode_) BevelTool(app,true);
  else LevelGizmo(app);
  PickLevel(app);
}

void LiveEditor::Shortcuts(App& app)
{
  const ImGuiIO& io = ImGui::GetIO();
  if (!app.LevelShortcuts() || io.KeySuper || io.KeyAlt || flying_ || carver_.pointGesture_.Active()) return;
  const bool bevelKey = (app.view.bevelShortcut == 0 && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_B,false)) ||
                        (app.view.bevelShortcut == 1 && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V,false));
  if (bevelKey && !io.KeyShift && !io.KeyAlt && !ImGui::IsAnyItemActive() &&
      !ImGui::IsMouseDown(0) && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) {
    ToggleBevel(app);
    return;
  }
  if (!app.gameView && !io.KeyCtrl && !io.KeyAlt && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_B, false)) {
    SetTool(app, EditTool::Block, "scene.box");
  }

  const bool ctrl = io.KeyCtrl;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_N, false)) fileAction_ = FileAction::New;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) fileAction_ = FileAction::Open;
  // Undo/redo: the most recent step in any tool (App::undo), whatever has the focus.
  if (ctrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, true)) app.Request(App::kCmdUndo);
  if (ctrl && (ImGui::IsKeyPressed(ImGuiKey_Y, true) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, true))))
    app.Request(App::kCmdRedo);
  if (app.gameView || carver_.scatterPaint_>=0 || carver_.painting || carver_.sculpt_.active || io.WantTextInput) return;
  // The rest acts on this editor's selection: only while it has the focus.
  if (carver_.bevelMode_ || carver_.pointCommandFrame_ == ImGui::GetFrameCount() || carver_.HasPoint() || levelDrag_.active) return;
  if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_F,false)) FocusSelection(app);
  if (inspecting_) return;
  if (ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) ||
      drag_.axis>=0 || carver_.face_.axis>=0 || Im3d::GetActiveId()!=Im3d::Id_Invalid) return;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_G,false)) LevelHierarchy{app.scene}.Group(selected_,io.KeyShift);
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D,false)) DuplicateSelection(app);
  if (!ctrl && (ImGui::IsKeyPressed(ImGuiKey_Delete,false) || ImGui::IsKeyPressed(ImGuiKey_Backspace,false)))
    DeleteSelection(app);
}

// Records an undo step once an edit settles: no widget active, no gizmo held.
void LiveEditor::ResetLevelHistory(App& app)
{
  inspecting_={};
  revealInspection_=false;
  app.undo.Forget(this);
  levelDrag_={};
  app.editorHidden.clear();
  app.editorLocked.clear();
  carver_.CancelSculpt();
  carver_.paintGesture_={};
  carver_.sculpt_={};
  carver_.scatterPaint_=-1;
  precision_={};
  carver_.reloaded_=false;
  pickDirty_=true;
  carver::SettleOrder(app.scene,carver_.layout_);
  LevelHierarchy{app.scene}.Validate(carver_.layout_);
  recordedScene_=app.scene;
  recordedLayout_=carver_.layout_;
  history_.Reset(LevelSnapshot(app.scene,recordedLayout_));
}

void LiveEditor::State(App& app, std::map<std::string, std::string>& all)
{
  all["selected"] = std::to_string(selected_.keys.size());
  all["tool"] = InfoOf(ActiveTool(app)).name;
  all["panels"] = std::string(app.view.placeOpen ? "place " : "") + (app.view.contentOpen ? "assets " : "") + (app.view.logOpen ? "log " : "") +
                  (app.view.caveStatsOpen ? "stats " : "") + (app.view.checksOpen ? "checks " : "") + (app.view.oldPanels ? "old" : "new");
  all["message"] = status_;
  BoardEditor().State(all);
  all["editing"] = EditingLevel() ? "yes" : "no";
  all["unsaved"] = LevelSaved(app) ? "no" : "yes";
  all["undo"] = std::to_string(history_.UndoCount());
  if (const auto key = selected_.Primary()) {
    const Transform t = LevelCommands{app.scene, carver_.layout_}.Anchor(key);
    char at[96];
    std::snprintf(at, sizeof(at), "%.2f,%.2f,%.2f", t.position.x, t.position.y, t.position.z);
    all["position"] = at;
    std::snprintf(at, sizeof(at), "%.2f,%.2f,%.2f", t.scale.x, t.scale.y, t.scale.z);
    if (const auto* water = SelectedWater(app)) std::snprintf(at, sizeof(at), "%.2f,%.2f", water->size.x, water->size.y);  // a sea: 0,0
    all["size"] = at;
  }
  const auto window = ImGui::GetMainViewport()->Size;
  char text[32];
  std::snprintf(text, sizeof(text), "%.0f", 100 * app.viewRect.z * app.viewRect.w / std::max(window.x * window.y, 1.0f));
  all["levelshare"] = text;  // of the window, percent
}

bool LiveEditor::EditingLevel() const
{
  if (cancelled_) return false;
  return carver_.paintGesture_.field || carver_.pointGesture_.Active() || drag_.axis>=0 || carver_.face_.axis>=0 || levelDrag_.active ||
         (carver_.scatterPaint_>=0 && ImGui::IsMouseDown(0)) || carver_.sculpt_.dragging ||
         Im3d::GetActiveId()!=Im3d::Id_Invalid;
}

void LiveEditor::CommitIfSettled(App& app)
{
  if (!EditingLevel() && !ImGui::IsAnyItemActive()) Commit(app);
}

void LiveEditor::Commit(App& app)
{
  if (!inspect::Same(app.scene,recordedScene_) || !inspect::Same(carver_.layout_,recordedLayout_)) {
    if (LinkedMembers::Refresh(recordedScene_,recordedLayout_,app.scene,carver_.layout_))
      status_="Some linked items have a missing source, conflicting edit or limit. Check the Outliner.";
    const auto projection=carver::ReprojectSculpts(recordedLayout_,carver_.layout_);
    if (projection.skipped) {
      const auto* owner=carver_.layout_.FindShape(projection.firstSkipped);
      status_="Could not safely move sculpt detail on "+(owner?owner->name:std::to_string(projection.firstSkipped))+
              ". Original strokes kept. Undo to restore the surface.";
    }
    // Resolve newly placed actors before taking the snapshot so dependency
    // admission cannot become a second undo step.
    app.ResolveModels();
    pickDirty_=true;
    carver::SettleOrder(app.scene,carver_.layout_);  // what was placed now comes after everything else
    LevelHierarchy{app.scene}.Validate(carver_.layout_);
    Record(app,json(app.scene));
  }
}

void LiveEditor::Record(App& app,const json& state)
{
  if (history_.Commit(json{{"scene",state},{"layout",carver_.layout_}}))
    app.undo.Record(this, "Level edit", history_.UndoCount());
  const bool decorationsChanged=!(app.scene.scatter==recordedScene_.scatter);
  if (!decorationsChanged || !inspect::Same(recordedScene_.objects,app.scene.objects) ||
      !inspect::Same(recordedScene_.models,app.scene.models) || !inspect::Same(recordedScene_.actors,app.scene.actors) ||
      !inspect::Same(recordedLayout_,carver_.layout_)) app.MarkCollisionDirty();
  recordedScene_=app.scene;
  recordedLayout_=carver_.layout_;
}

void LiveEditor::ApplyState(App& app,const json& state)
{
  Commit(app);
  app.scene=state.get<Scene>();
  carver::SettleOrder(app.scene,carver_.layout_);
  LevelHierarchy{app.scene}.Validate(carver_.layout_);
  SelectLevel(app,{});
  Record(app,json(app.scene));
}

// The level a step back or a copy of unsaved work holds, read as the level's file is: the copy may come from an editor
// that knew water without numbers.
static Scene LevelOf(const json& state)
{
  auto scene=state.at("scene").get<Scene>();
  SettleWater(scene);
  return scene;
}

void LiveEditor::RestoreLevel(App& app,const json& state)
{
  // Validate both snapshots before replacing either document.
  auto scene=LevelOf(state);
  PreparePersons(scene,app.playerAsset,app.actorAssets);  // a step back in the level is none for the people in it
  carver_.ApplyLayout(state.at("layout"));
  pickDirty_=true;
  app.scene=std::move(scene);
  recordedScene_=app.scene;
  recordedLayout_=carver_.layout_;
  SelectLevel(app,{});
  app.MarkCollisionDirty();
}

bool LiveEditor::Undo(App& app)
{
  if (!history_.CanUndo()) return false;
  RestoreLevel(app,history_.Undo());
  return true;
}
bool LiveEditor::Redo(App& app)
{
  if (!history_.CanRedo()) return false;
  RestoreLevel(app,history_.Redo());
  return true;
}

void LiveEditor::MarkLevelSaved(const App& app)
{
  savedScene_=app.scene;
  savedLayout_=carver_.layout_;
}

bool LiveEditor::LevelSaved(const App& app) const
{
  return inspect::Same(app.scene,savedScene_) && inspect::Same(carver_.layout_,savedLayout_);
}

std::string LiveEditor::SaveLevel(App& app)
{
  Commit(app);
  std::string error;
  if (!carver_.SaveLevel(app,error)) return error.empty() ? "Its files cannot be written." : error;
  MarkLevelSaved(app);
  const std::time_t now = std::time(nullptr);
  char at[16];
  std::strftime(at, sizeof(at), "%H:%M", std::localtime(&now));
  savedAt_ = at;
  return {};
}

// The level is one document in two files: the scene here and Carver's layout.
// It is always listed, because saving also settles a message about its files
// (CarverEditor::levelMessage_) when nothing was edited.
void LiveEditor::Documents(App& app,std::vector<Document>& out)
{
  if (!initialized_) return;
  out.emplace_back("level","Level "+LevelName(app),std::vector{app.options.scenePath,app.options.carverPath},!LevelSaved(app),
                   [this,&app] { return SaveLevel(app); },
                   [this,&app] {
                     return [scene=app.scene,layout=carver_.layout_] { return json{{"scene",scene},{"layout",layout}}.dump(); };
                   });
}

std::optional<std::function<void()>> LiveEditor::Recover(App& app,const RecoveryCopy& copy)
{
  if (copy.kind!="level" || !copy.Of(app.options.scenePath)) return std::nullopt;
  const json data=copy.Data();
  if (inspect::Same(LevelOf(data),savedScene_) &&
      inspect::Same(data.at("layout").get<carver::Layout>(),savedLayout_)) return std::function<void()>{};
  return [this,&app,data] {
    RestoreLevel(app,data);
    app.ResolveModels(true);
    Record(app,json(app.scene));  // one step back is the level as saved
  };
}

glm::vec3 LiveEditor::SpawnPoint(const App& app) const
{
  return app.camera.Orthographic() ? app.camera.orthoCenter : app.camera.position + app.camera.Forward() * 4.0f;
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
  if (meshPlacement_) {
    o.brushType=BrushType::Standalone;
    o.mobility=Mobility(meshPlacement_-1);
  }
  o.name = boost::describe::enum_to_string(shape, "Object");
  o.transform.position = SpawnPoint(app);
  app.scene.objects.push_back(o);
  selection_ = {Kind::Object, o.id};
}

void LiveEditor::RestoreSelection(App& app,LevelSelection set)
{
  auto active=set.Primary();
  selected_=std::move(set);
  SelectLevel(app,active,true);
}

void LiveEditor::DeleteSelection(App& app)
{
  if (carver_.HasPoint()) return;
  LevelCommands{app.scene,carver_.layout_}.Erase(selected_);
  SelectLevel(app,{});
  hover_={};
}

void LiveEditor::DuplicateSelection(App& app)
{
  if (carver_.HasPoint()) return;
  LevelCommands commands{app.scene,carver_.layout_};
  if (!commands.Duplicate(selected_)) {status_="Duplicate rejected by level or geometry limits";return;}
  commands.TransformSet(selected_,{},{1,0,0});
  RestoreSelection(app,selected_);
}

void LiveEditor::LevelGizmo(App& app)
{
  auto& drag=levelDrag_;
  if (cancelled_) return;
  if (drag.active && !ImGui::IsMouseDown(0)) drag={};
  if (app.pointerMode || carver_.HasPoint() || !app.placing.empty() ||
      selected_.keys.empty() || app.actorEditorFocused) return;
  LevelItems items{app.scene,carver_.layout_,carver_.shapeSdf_.get()};
  LevelCommands commands{app.scene,carver_.layout_};
  if (!drag.active) {
    auto t=commands.Anchor(selected_.Primary());
    drag.pivot=t.position;
    drag.axes=RotationMatrix(t.rotationDeg);
    drag.scale=glm::max(t.scale,glm::vec3(.001f));
    if (pivotMode_==0 || pivotMode_==2) {
      carver::Aabb b;
      for (auto k:selected_.keys) {
        auto bounds=items.Bounds(k,app.actorAssets);
        if (bounds.Valid()) b.Expand(bounds);
      }
      if (b.Valid()) drag.pivot=(b.min+b.max)*.5f;
    } else if (pivotMode_==3) drag.pivot=customPivot_;
    // A sea is everywhere: its handles stand where it is held.
    if (const auto* sea=selected_.keys.size()==1 ? SelectedWater(app) : nullptr; sea && sea->Endless()) drag.pivot=WaterHandle(app,*sea);
  }
  auto before=drag.pivot,scale=drag.scale;
  auto axes=drag.axes;
  if (!Im3d::Gizmo("level_transform",&drag.pivot.x,&drag.axes[0][0],&drag.scale.x)) return;
  drag.scale=glm::max(drag.scale,glm::vec3(.001f));
  if (!drag.active) {
    if (!ImGui::IsMouseDragging(0,1.f)) return;
    if (ImGui::GetIO().KeyAlt) {
      if (!commands.Duplicate(selected_)) {
        status_="Duplicate rejected by level or geometry limits";
        drag={};cancelled_=true;
        return;
      }
      RestoreSelection(app,selected_);
    }
    drag.active=true;
  }
  if (Im3d::GetContext().m_gizmoMode==Im3d::GizmoMode_Translation) {
    auto travel=drag.pivot-before;
    // Keep the original constraint even when snapping altered the last pivot.
    if (glm::length(travel)>1e-6f && glm::length(drag.axis)<.5f) {
      const auto dirs=app.view.gizmoLocal ? axes : glm::mat3(1.f);
      for (int i=0;i<3;++i)
        if (std::abs(glm::dot(glm::normalize(travel),dirs[i]))>.999999f) drag.axis=dirs[i];
    }
    PrecisionSnap(app,drag.pivot,drag.axis);
  }
  commands.TransformSet(selected_,before,drag.pivot-before,drag.axes==axes?glm::mat3(1):drag.axes*glm::transpose(axes),
                        drag.scale/scale,pivotMode_==2,axes);
  if (pivotMode_==3) customPivot_=drag.pivot;
  if (auto* c=carver_.SelectedChamber()) carver_.lastChamber_=*c;
}

void LiveEditor::FocusSelection(App& app)
{
  LevelItems items{app.scene,carver_.layout_,carver_.shapeSdf_.get()};
  carver::Aabb bounds;
  if (inspecting_) {
    bounds=items.Bounds(inspecting_,app.actorAssets);
    if (inspecting_.kind==Kind::Shape && inspectionPart_>=0) {
      const auto* s=items.layout.FindShape(inspecting_.id);
      carver::ShapeFrame frame;
      if (s && inspectionPart_<int(s->primitives.size()) && ShapeFrameOf(items.layout,*s,frame))
        bounds=carver::ShapeBounds(frame,{s->primitives[inspectionPart_]});
    }
  }
  for (auto k:selected_.keys) {
    auto b=items.Bounds(k,app.actorAssets);
    if (b.Valid()) bounds.Expand(b);
  }
  if (bounds.Valid() && app.camera.Orthographic()) {
    app.FrameOrtho(bounds.min,bounds.max);
    return;
  }
  if (bounds.Valid()) app.camera.position=(bounds.min+bounds.max)*.5f-app.camera.Forward()*
      std::max(2.f,glm::length(bounds.max-bounds.min)*1.25f);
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
