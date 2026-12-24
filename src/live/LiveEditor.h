#pragma once
// The light live editor: add/select/move lights and primitive objects, edit
// any field in a reflection-generated inspector, tune render and player
// settings, undo/redo, save. Works on the live world; F1 toggles Edit/Play.

#include <engine/App.h>
#include <live/History.h>
#include <live/LevelSelection.h>

#include <imgui.h>

#include <string>

namespace cave {

void MobilityRow(Mobility& value,bool skeletal=false,bool csg=false);
bool MeshSlot(Scene& scene,std::string& model,PrimitiveShape& shape,bool allowModels=true);
void MaterialPicker(const char* label,std::string& slot,MaterialLibrary& library,bool inherit=false,bool actor=false);
std::string LevelName(const App& app);  // the open level's file without its extensions
class CarverEditor;
class LiveEditor : public ToolLayer {
public:
  explicit LiveEditor(CarverEditor& carver) : carver_(carver) {}
  ~LiveEditor() override;
  void BeginFrame(App& app) override;
  void SelectPlaced(App& app,uint32_t id) {
    selection_=id ? Selection{Kind::Actor,id} : Selection{};
    app.focusOwner=this;
  }
  uint32_t ActiveActor(const App& app) const {
    return app.focusOwner==this && selection_.kind==Kind::Actor ? selection_.id : 0;
  }
  uint32_t openActor=0;
  std::string openFragment,openEvent;
  int openActorIndex=-2;
  std::string openLevel;
  void Update(App& app, float dt) override;
  void Documents(App& app, std::vector<Document>& out) override;
  std::optional<std::function<void()>> Recover(App& app, const RecoveryCopy& copy) override;
  bool Editing(App&) override { return EditingLevel(); }
  void WorkMessage(App&, const std::string& text) override { status_ = text; }
  void SetupImGui(App& app) override;
  bool Undo(App& app) override;
  bool Redo(App& app) override;
  void OutlinerItems(App& app, OutlinerBuilder& out) override;
  bool DetailsPanel(App& app) override;
  void PlaceItems(App& app, std::vector<PlaceItem>& items) override;

private:
  using Kind=LevelKind;
  float savedDensity_=.016f;
  void FogControls(App&);
  ReflectionProbe* SelectedReflection(App&);
  void AddReflection(App&,bool duplicate=false);
  FogZone* SelectedFog(App&);
  void AddFog(App&,bool duplicate=false);
  ActorInstance* SelectedActor(App& app);
  using Selection=LevelKey;
  LevelSelection selected_;
  OperationMove pendingOrder_;
  Selection hover_;
  std::vector<Selection> candidates_;
  ImVec2 marqueeStart_{};
  bool marquee_=false;
  double nextPick_=0;
  glm::vec3 lastEye_{},lastRay_{};
  bool pickDirty_=true;
  size_t pickedBuild_=0;
  bool helpers_=false;
  void SelectLevel(App&,LevelKey,bool add=false,bool toggle=false);
  void SyncLevelSelection(App&);
  void PickLevel(App&);
  void Highlight(App&,LevelKey,bool);
  void LevelTree(App&);
  void LevelGizmo(App&);
  bool CanSelectLevel(const App&,LevelKey) const;
  void ArrangePanel(App&);
  void SelectionDimensions(App&);
  struct ArrangeSettings {
    int axis=0, side=1, copies=3, steps=10, stairKind=0;
    float degrees=0, rise=.18f, tread=.32f, width=1.6f, radius=3.f, sweep=90.f;
    glm::vec3 step{1,0,0};
    uint32_t path=0;
    bool follow=true;
    glm::vec2 offset{};
  } arrange_;
  bool CanBevel(App& app);
  void ToggleBevel(App& app);
  void BevelTool(App& app, bool viewport);
  struct BevelSelection {
    LevelKey target{};
    int part = -1, kind = -1;
    std::vector<int> selected;
    std::vector<glm::vec3> cutEndpoints;
    bool cutsOnly = false;
  } bevel_;
  void RestoreSelection(App&,LevelSelection);
  void RestoreLevel(App&,const json&);
  void ResetLevelHistory(App&);
  int pivotMode_=0;
  glm::vec3 customPivot_{};
  struct DragState {
    bool active=false, cancelled=false;
    glm::vec3 pivot{}, startPivot{}, axis{}, scale{1.f};
    glm::mat3 axes{1.f};
    LevelSelection start;
    json before;
  } levelDrag_;
  carver::Layout recordedLayout_;


  void FlyCamera(App& app, float dt);
  void MenuBar(App& app);
  CarverEditor& carver_;
  enum class FileAction { None, New, Open, SaveAs };
  FileAction fileAction_ = FileAction::None;
  char sceneName_[128]{};
  std::string fileError_;
  void SceneDialog(App& app);
  void LeaveLevel(App& app, FileAction action, const std::string& name);
  bool ChangeScene(App& app, FileAction action, const std::string& name);
  bool WorkDialogs(App& app);

  friend class CarverEditor;
  struct PrecisionState {
    enum Tool { None, PickPlane, Distance, Angle } tool = None;
    enum Target { Grid, VertexPoint, Edge, Midpoint, Face, Surface };
    int target = Grid;
    int plane = 0;  // auto, XZ, XY, YZ, picked face
    glm::vec3 origin{};
    glm::mat3 axes{1.f};
    bool showGrid = true;
    int count = 0;
    glm::vec3 points[3]{}, pinned[4]{};
    int pinCount=0;
    glm::vec3 position{}, dimensions{1.f};
    std::string numericItem;
    bool numeric = false;
  } precision_;
  bool PrecisionInput(App&);
  void PrecisionMenu(App&);
  void PlacementNumbers(App&);
  bool PrecisionSnap(App&, glm::vec3& world, glm::vec3 axis = {});
  bool PrecisionTarget(App&, glm::vec3 ro, glm::vec3 rd, glm::vec3& point, glm::vec3& normal, bool skipEdited);
  bool PrecisionPlacement(App&, glm::vec3 ro, glm::vec3 rd, glm::vec3& at);
  glm::mat3 WorkAxes(const App&) const;
  bool WorkPoint(const App&, glm::vec3 ro, glm::vec3 rd, glm::vec3& point) const;

  bool layingFootprint_ = false;
  glm::vec3 footprint_{}, footprintEnd_{};
  std::vector<std::string> sceneList_;
  bool DragFootprint(App& app, glm::vec3& point, glm::vec3& size, bool begin, bool precise);

  uint32_t handleObjectId_ = 0;
  void BlockTool(App& app);
  struct FaceDrag {
    int axis = -1;
    float sign = 1;
    bool mirrored = false;
    glm::vec2 start{}, pixelsPerMeter{};
    glm::vec3 center{}, size{};
  } drag_;
  // The editor frame, Unreal-style: a toolbar under the menus, a status bar,
  // and a dock space (Carver left, the 3D view in the middle, Outliner and
  // Details/World Settings right, Output Log below). The first run, or
  // View > Reset layout, builds the default docking.
  void Toolbar(App& app);
  void StatusBar(App& app);
  void DockSpace(App& app);
  void BuildDefaultLayout(unsigned int dockId);
  void ViewportOverlay(App& app);
  void DrawIndirectView(App& app);
  void DrawSurfels(App& app);
  void StaticProbePlacement(App& app);
  struct StaticProbeInspector {
    int channel=0, filter=0, slice=0, radius=2;
    bool follow=true;
    float gain=4.f, size=.065f;
    glm::ivec3 center{};
  } staticProbeView_;
  int surfelChannel_ = 7, surfelFilter_ = 0;
  float surfelRange_ = 6.f, surfelExposure_ = 1.f;
  bool surfelNormals_ = true, surfelFront_ = true;
  void LightingProbes(App& app);
  int probeChannel_ = 0, probeRadius_ = 3, probeSlice_ = 0, probeFilter_ = 0;
  bool probeNormals_ = true, probeFollow_ = true;
  glm::ivec3 probeCenter_{};
  // Viewport toolbar (Viewport.cpp): menu, view mode, Show flags, transform
  // tools, snapping, camera speed; App::view is kept in imgui.ini.
  void ViewportToolbar(App& app);
  void RegisterViewSettings(App& app);
  // Adding things (PlacePanel.cpp): the Place panel, Shift+A menu, the tool
  // palette on the view's left edge, and placing lights and primitives.
  void Arm(App& app, const std::string& id);
  int meshPlacement_ = 0;
  void PlacePanel(App& app);
  void AddMenu(App& app);
  void ToolPalette(App& app);
  void PlacementInput(App& app);
  void LogPanel();
  void ScenePanel(App& app);
  void InspectorPanel(App& app);
  void SettingsPanel(App& app);
  void AssetsPanel(App& app);
  bool restoredPanels_=false;
  std::string importStatus_;
  void SunGizmo(App& app);
  void Viewport(App& app);
  void Shortcuts(App& app);
  bool EditingLevel() const;
  void CommitIfSettled(App& app);
  void Commit(App& app);
  void ApplyState(App& app, const nlohmann::json& state);
  void Record(App& app, const nlohmann::json& state);

  // The level as its two files hold it.
  Scene savedScene_;
  carver::Layout savedLayout_;
  void MarkLevelSaved(const App& app);
  bool LevelSaved(const App& app) const;
  std::string SaveLevel(App& app);  // an error, or empty
  void AddLight(App& app, LightType type);
  void AddObject(App& app, PrimitiveShape shape);
  void DeleteSelection(App& app);
  void DuplicateSelection(App& app);
  void FocusSelection(App& app);
  Object* SelectedObject(App& app);
  Light* SelectedLight(App& app);
  glm::vec3 SpawnPoint(const App& app) const;

  bool initialized_ = false;
  Selection selection_;
  SnapshotHistory history_;
  std::string status_;
  bool flying_ = false;
  bool showDemo_ = false;
  bool showPerformance_ = false;
  bool showRenderSettings_=false,syncFailed_=false;
  int pendingRenderPercent_=0;
  void RenderSettingsPanel(App& app);
  bool showCalibration_ = false;
  Scene recordedScene_;
  void PerformancePanel(App& app);
  bool showLog_ = true;
  bool resetLayout_ = false;
  bool viewCovered_ = false;
  glm::vec4 viewRectPoints_{0.0f};  // the 3D view in ImGui points (for overlays)
  int placementFocus_=-1;
  float toolbarHeight_ = 0.0f;      // the viewport toolbar's height in points
  ImVec2 toolbarWidths_{0.0f, 0.0f};  // its left and right groups with labels (last frame)
  std::string viewState_;           // App::view as last seen (ini dirty check)
  bool sunGizmo_ = false;           // World Settings > Sun & Sky: the sun arrow in the view
  bool dragging_ = false;           // a Place tile is being dragged
  glm::vec2 addMenuAt_{-1.0f};      // where Shift+A was pressed (pixels)
  std::string placeCategory_ = "Cave";  // the Place panel's category
  bool debugPlaced_ = false;        // --carver-debug placenow done
  std::string placePanelArmed_;     // App::placing as the Place panel last saw it
  float paletteWidth_ = 0.0f;       // the tool palette's width in points (last frame)
  int frame_ = 0;                   // edit frames drawn (automated captures open menus on one)
  ImGuiTextFilter outlinerFilter_, logFilter_;
};

}  // namespace cave
