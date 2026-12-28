#pragma once
// The light live editor: add/select/move lights and primitive objects, edit
// any field in a reflection-generated inspector, tune render and player
// settings, undo/redo, save. Works on the live world; F1 toggles Edit/Play.

#include <carver/NewLevel.h>
#include <engine/App.h>
#include <live/AxisDrag.h>
#include <live/EditTool.h>
#include <live/History.h>
#include <live/LevelSelection.h>
#include <engine/scene/WaterPlace.h>

#include <imgui.h>

#include <functional>
#include <optional>
#include <string>

namespace cave {

void MobilityRow(Mobility& value,bool skeletal=false,bool csg=false);
bool MeshSlot(Scene& scene,std::string& model,PrimitiveShape& shape,bool allowModels=true);
// Pool, lake, sea and the like: values of a water that belong together (WaterEditor.inl). True: it was set to one.
bool WaterKindCombo(const char* label,WaterBody& body);
void WaterKindCombo(const char* label,int& kind);
// The place in the one order, and what a cut does: what it opens and how its inside looks (engine/scene/Cut.h).
void OrderSection(App& app,carver::Layout& layout,LevelKey key,std::string& status);
// Levels from before the one order: lets their cuts work on everything.
void OldCutsSection(App& app,carver::Layout& layout);
bool MatchesLevelMaterial(const SurfaceMaterial& m,std::string_view ref);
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
  // Somebody to open in the window People: a person file, or empty for the player of this level.
  std::optional<std::string> openPerson;
  // Puts an instance of this actor on the ground in front of the camera, looking at it, and selects it.
  void PlacePerson(App& app, const std::string& asset, const std::string& name);
  // Her mesh was made again: the level shows the new one. That is no change of the level.
  void PersonMade(App& app);
  // The player of this level from now on, empty: the usual one. A person who has no player file yet gets it first.
  // What stood in the way, empty: nothing did.
  std::string ChoosePlayer(App& app, const std::string& stem);
  // While a player file cannot be read: why, and the ways out. In World Settings and in the Player window.
  void PlayerTrouble(App& app);
  void Update(App& app, float dt) override;
  void Documents(App& app, std::vector<Document>& out) override;
  std::optional<std::function<void()>> Recover(App& app, const RecoveryCopy& copy) override;
  bool Editing(App&) override { return EditingLevel(); }
  void WorkMessage(App&, const std::string& text) override { status_ = text; }
  void State(App& app, std::map<std::string, std::string>& all) override;
  void SetupImGui(App& app) override;
  bool Undo(App& app) override;
  bool Redo(App& app) override;
  void OutlinerItems(App& app, OutlinerBuilder& out) override;
  bool DetailsPanel(App& app) override;

private:
  using Kind=LevelKind;
  float savedDensity_=.016f;
  void FogControls(App&);
  ReflectionProbe* SelectedReflection(App&);
  void AddReflection(App&,bool duplicate=false);
  FogZone* SelectedFog(App&);
  void AddFog(App&,bool duplicate=false);
  // Water as a thing of the level (WaterEditor.inl): put down with the Water tool, held by its dots, its values in Details.
  WaterBody* SelectedWater(App&);
  WaterGround LevelGround(App&);
  glm::vec3 WaterHandle(App&,const WaterBody&);
  void PlaceWater(App&,glm::vec3 ro,glm::vec3 rd,glm::vec3 at,bool exact,bool click);
  void WaterDots(App&,WaterBody&);
  void WaterDetails(App&,WaterBody&);
  void WaterSettings(App&);
  struct WaterGhost {
    glm::vec3 place{1e30f};  // what the spot was found for
    bool sea=false;
    WaterSpot spot;
    double next=0;           // not looked for again before this time
    glm::vec3 press{};       // where the button went down, on the surface of the spot
  } waterGhost_;
  int waterKind_[2]={1,2};   // of the next water and the next sea: a calm lake, an open sea
  uint32_t seaHeld_=0;       // the sea whose handle is placed
  glm::vec3 seaOffset_{};    // from its stored place to where it is held
  ActorInstance* SelectedActor(App& app);
  using Selection=LevelKey;
  LevelSelection selected_;
  // A protected Carver row can drive Details but never any edit command.
  LevelKey inspecting_;
  int inspectionPart_=-1;
  bool revealInspection_=false, inspectionOutline_=true;
  void InspectCarver(App&,LevelKey);
  void CarverInspectionPanel(App&);
  const char* InspectionReason(const App&,LevelKey) const;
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
  void OpenThing(App&,LevelKey);
  void LevelGizmo(App&);
  bool CanSelectLevel(const App&,LevelKey) const;
  void ArrangePanel(App&);
  void SelectionBar(App&);
  void EditSelected(App&,const std::function<void()>& body);  // moving one of several moves all of them
  bool MountainBar(App&);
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
    bool active=false;
    glm::vec3 pivot{}, axis{}, scale{1.f};
    glm::mat3 axes{1.f};
  } levelDrag_;
  carver::Layout recordedLayout_;


  void FlyCamera(App& app, float dt);
  void MenuBar(App& app);
  CarverEditor& carver_;
  enum class FileAction { None, New, Open, SaveAs };
  FileAction fileAction_ = FileAction::None;
  char sceneName_[128]{};
  std::string fileError_;
  carver::NewLevel newLevel_ = carver::NewLevel::Yard;  // chosen in the dialog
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
  float SnapMove(const App& app, float distance) const;  // to the steps of the view, unless Ctrl says otherwise

  uint32_t handleObjectId_ = 0;
  void BlockTool(App& app);
  struct FaceDrag {
    static constexpr int waterMove=3, waterCorner=4; // 0, 1, 2 follow the local axes
    int axis = -1;
    float sign = 1;
    bool mirrored = false;
    AxisDrag mouse;
    glm::vec3 center{}, size{};
    glm::vec2 corner{};       // signed X and Z sides at mouse-down
    uint32_t waterId=0;       // never carry a water drag over to a block
  } drag_;
  // The editor's frame (PanelLayout.cpp): one bar at the top, a status bar, and between them the panels around the
  // level. The first start builds the new screen and keeps an earlier arrangement as "My old panels".
  void TopBar(App& app);
  void StatusBar(App& app);
  void DockSpace(App& app);
  void BuildDefaultLayout(App& app, unsigned int dockId);
  bool KeepOldPanels(App& app);
  void NewPanels(App& app);   // which panels are open at the start
  void CleanView(App& app);   // no outlines and dots but those of the thing you work on
  void PanelFrame(App& app);  // Ctrl+Space
  std::string savedAt_;              // the time of the last save in this session
  // The tools (EditTool.h, ToolBar.cpp). SetTool is the only way to change the tool, ActiveTool the only answer.
  EditTool ActiveTool(const App& app) const;
  void SetTool(App& app, EditTool tool, const std::string& item = {});
  void ToolKeys(App& app);           // Esc, and keys 1 to 0
  // Esc takes back one step (EscSteps.h), and nothing else in the level view reads the key. A cancelled drag of any
  // kind goes back to the level as it was last recorded, which is always the one from before the drag.
  void EscKey(App& app);
  bool Dragging(const App& app) const;
  void CancelDrag(App& app);
  bool DrawingOutline() const;       // of a block, in Details (CsgProfiles.inl)
  void DropOutline();
  bool cancelled_ = false;           // until the button is released, so that the drag does not begin again
  unsigned int heldItem_ = 0;        // the field that was being dragged when this frame began
  LevelSelection dragSelection_;     // from before the button went down
  glm::vec3 dragPivot_{};
  // A setting of a tool is not in the level, so it is put back by itself.
  struct { unsigned int item = 0; std::function<void()> undo; } heldSetting_;
  void ToolCard(App& app);
  void HintLine(App& app);
  void ToolCursor(App& app);
  std::string lastItem_[size_t(EditTool::Count)];  // each tool goes on with what it placed last
  std::string cursorNote_;           // why a click would do nothing here, beside the pointer
  std::string afterPlacing_;         // goes on after a drop or Shift+A placed something else in between
  bool popupOpen_ = false, crosshair_ = false;     // popupOpen_: when this frame began
  std::optional<std::pair<EditTool, std::string>> playedWith_;  // the tool and its thing when Play began
  bool chooseObject_ = false;        // the list of the Object tool opens in this frame
  // The values of the active tool or the selected thing, at the top middle (ValueBar.cpp).
  void ValueBar(App& app);
  void ToolItems(App& app, EditTool tool);
  void ObjectList(App& app);
  ImVec2 BarPlace(EditTool tool) const;
  void MeasureBar(EditTool tool);
  template <class T> bool ToolNumber(const char* name, float width, T& value, float speed, T low, T high, const char* format);
  float barWidth_[size_t(EditTool::Count)]{};  // of this bar for each tool, 0: not drawn yet
  float cardRight_ = 0;                        // the view card's width (last frame)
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
  // The view card (Viewport.cpp): camera, view mode, Show flags, snapping and
  // workplanes; App::view is kept in imgui.ini.
  void ViewportToolbar(App& app);
  void RegisterViewSettings(App& app);
  // Adding things (PlacePanel.cpp): the Place panel, Shift+A menu, and
  // placing lights, primitives, built rooms, openings and stairs.
  static std::vector<PlaceItem> PlaceItems(const App& app);
  bool Aiming(const App& app) const;
  void Arm(App& app, const std::string& id);
  struct { glm::vec3 size{4, 3, 4}; float wall = 0.25f; } room_;        // a click gives this size, a drag the floor
  struct OpeningSize { float width = 1.25f, door = 2.25f, window = 1.25f; } opening_;
  int meshPlacement_ = 0;
  void MeshPlacement();
  void PlacePanel(App& app);
  void AddMenu(App& app);
  void PlacementInput(App& app);
  void FinishPlacing(App& app);  // after a click the tool stays on, after a drop it does not
  struct OpeningSpot { glm::vec3 position{}, size{}, rotationDeg{}; int scope = 0; std::string problem; };
  OpeningSpot OpeningAt(App& app, glm::vec3 origin, glm::vec3 ray);
  bool StairsFit(const App& app) const;
  std::vector<Transform> StairSteps(glm::vec3 base, float yawDeg) const;
  void BuildStairs(App& app, glm::vec3 base, float yawDeg);
  void LogPanel(App& app);
  void ScenePanel(App& app);
  void InspectorPanel(App& app);
  void SettingsPanel(App& app);
  void LevelPlayer(App& app);
  std::vector<std::string> players_, persons_;  // to choose from, read when the list opens. persons_: those without a player file
  std::string template_, templateName_;         // the template character, read when the panel comes up: his file and what he is called
  std::string playerStatus_;
  void AssetsPanel(App& app);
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
  bool showRenderSettings_=false,syncFailed_=false;
  int pendingRenderPercent_=0;
  void RenderSettingsPanel(App& app);
  bool showCalibration_ = false;
  Scene recordedScene_;
  void PerformancePanel(App& app);
  bool resetLayout_ = false;
  bool viewCovered_ = false;
  glm::vec4 viewRectPoints_{0.0f};  // the 3D view in ImGui points (for overlays)
  int placementFocus_=-1;
  float toolbarHeight_ = 0.0f;      // the view card's height in points
  std::string viewState_;           // App::view as last seen (ini dirty check)
  bool sunGizmo_ = false;           // World Settings > Sun & Sky: the sun arrow in the view
  bool dragging_ = false;           // a Place tile is being dragged
  glm::vec2 addMenuAt_{-1.0f};      // where Shift+A was pressed (pixels)
  EditTool placeTab_ = EditTool::Room;  // of the Place panel
  bool debugPlaced_ = false;        // --carver-debug placenow done
  std::string placePanelArmed_;     // App::placing as the Place panel last saw it
  float paletteWidth_ = 0.0f;       // the tool card's width in points (last frame)
  int frame_ = 0;                   // edit frames drawn (automated captures open menus on one)
  ImGuiTextFilter outlinerFilter_, logFilter_;
};

}  // namespace cave
