#pragma once
// The light live editor: add/select/move lights and primitive objects, edit
// any field in a reflection-generated inspector, tune render and player
// settings, undo/redo, save. Works on the live world; F1 toggles Edit/Play.

#include <engine/App.h>
#include <live/History.h>

#include <imgui.h>

#include <string>

namespace cave {

void MaterialPicker(const char* label,std::string& slot,MaterialLibrary& library,bool inherit=false,bool actor=false);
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
  int openActorIndex=-2;
  std::string openLevel;
  void Update(App& app, float dt) override;
  void SetupImGui(App& app) override;
  bool Undo(App& app) override;
  bool Redo(App& app) override;
  void OutlinerItems(App& app, OutlinerBuilder& out) override;
  bool DetailsPanel(App& app) override;
  void PlaceItems(App& app, std::vector<PlaceItem>& items) override;

private:
  enum class Kind { None, Object, Light, Actor, Fog, Reflection };
  float savedDensity_=.016f;
  void FogControls(App&);
  ReflectionProbe* SelectedReflection(App&);
  void AddReflection(App&,bool duplicate=false);
  FogZone* SelectedFog(App&);
  void AddFog(App&,bool duplicate=false);
  ActorInstance* SelectedActor(App& app);
  struct Selection {
    Kind kind = Kind::None;
    uint32_t id = 0;
  };

  void FlyCamera(App& app, float dt);
  void MenuBar(App& app);
  CarverEditor& carver_;
  enum class FileAction { None, New, Open, SaveAs };
  FileAction fileAction_ = FileAction::None;
  char sceneName_[128]{};
  std::string fileError_;
  void SceneDialog(App& app);
  bool ChangeScene(App& app);


  bool layingFootprint_ = false;
  glm::vec3 footprint_{}, footprintEnd_{};
  std::vector<std::string> sceneList_;
  bool discardWarning_ = false;
  bool DragFootprint(App& app, glm::vec3& point, glm::vec3& size, bool begin);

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
  void PlacePanel(App& app);
  void AddMenu(App& app);
  void ToolPalette(App& app);
  void PlacementInput(App& app);
  void LogPanel();
  void ScenePanel(App& app);
  void InspectorPanel(App& app);
  void SettingsPanel(App& app);
  void AssetsPanel(App& app);
  bool showAssets_=false;
  std::string importStatus_;
  void SunGizmo(App& app);
  void Viewport(App& app);
  void Shortcuts(App& app);
  void CommitIfSettled(App& app);
  void ApplyState(App& app, const nlohmann::json& state);
  void Record(App& app, const nlohmann::json& state);

  void Save(App& app);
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
  Selection lastSelection_;
  SnapshotHistory history_;
  nlohmann::json lastCommitted_;  // the scene at the last undo step (names the next one)
  std::string savedState_;
  std::string status_;
  bool flying_ = false;
  bool showDemo_ = false;
  bool showPerformance_ = false;
  Scene savedScene_, recordedScene_;
  void PerformancePanel(App& app);
  bool showLog_ = true;
  bool resetLayout_ = false;
  bool viewCovered_ = false;
  glm::vec4 viewRectPoints_{0.0f};  // the 3D view in ImGui points (for overlays)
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
