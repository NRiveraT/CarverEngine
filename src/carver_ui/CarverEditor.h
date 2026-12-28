#pragma once
#include <carver/LandWork.h>
#include <carver/ProbeUpdates.h>
#include <carver/BakePages.h>
#include <carver/PaintField.h>
// Carver's editor mode: edit chambers, footprints and passages; the cave
// regenerates in the background while you edit. Draws the chunks, gives their
// collision to Play mode, and has a debug view of the chunking and
// meshoptimizer output.

#include <carver/CaveMesh.h>
#include <carver/Checks.h>
#include <carver/Surfels.h>
#include <carver/Shapes.h>
#include <carver/SharedCuts.h>
#include <carver/Spline.h>
#include <carver/SkyVisibility.h>
#include <carver/Layout.h>
#include <carver/PassageGeometry.h>
#include <carver/PlantPlaces.h>
#include <engine/App.h>
#include <live/AxisDrag.h>
#include <carver/TerrainScatter.h>
#include <engine/TerrainScatterDraw.h>
#include "RockClusters.h"

#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace cave {

class LiveEditor;
class CarverEditor : public ToolLayer {
  friend class LiveEditor;
  LiveEditor* precisionEditor_ = nullptr;  // optional, non-owning editor tool
  bool HasPoint() const {
    if (multi_) return false;
    return pointGesture_.Active() || (shape_ && (primitive_ >= 0 || pathPoint_ >= 0)) ||
           (chamber_ && (footprintPoint_ >= 0 || wallPoint_ != -1)) ||
           (passage_ && (passagePoint_ >= 0 || passageEnd_ >= 0 || passageWallPoint_ != -1));
  }
  void ClearPoint() {
    primitive_ = pathPoint_ = footprintPoint_ = passagePoint_ = passageEnd_ = -1;
    wallPoint_ = passageWallPoint_ = -1;
    passageSize_ = 0;
  }
  int pointCommandFrame_ = -1;
  bool showLayers_=false;
  void LayerPanel(App& app);
  struct SculptState {
    struct Dab { glm::vec3 p,n; uint32_t owner=0; };
    bool open=false, active=false;
    int tool=0, seed=12;
    float radius=1.f, depth=.35f, spacing=.45f, soft=.15f, target=0, terrace=.5f;
    int iterations=6, mode=0, strokeTool=0, space=0;
    float smoothStrength=.8f;
    static constexpr int kSmooth=10;  // of kSculptBrushes, also with Shift
    float& Strength(int brush) { return brush==kSmooth?smoothStrength:depth; }
    std::unique_ptr<carver::SculptDraft> draft;
    size_t blockBudget=0;
    float preserve=.2f;
    size_t revision=0, submitted=0, remaining=0, layerRoom=0;
    uint64_t nextPreview=0;
    bool dragging=false, continuous=false, previewWanted=false, exhausted=false;
    Dab first{}, last{};
    glm::vec2 cursor{}, noted{};  // noted: where the message belongs to
    std::vector<carver::Shape> layers;
    size_t stamps=0;
    std::string message;
  } sculpt_;
  struct SculptChunk {
    GpuMesh mesh;
    carver::TerrainPalette palette;
    std::vector<carver::PaintRun> runs;
  };
  std::unordered_map<carver::ChunkKey,SculptChunk,carver::ChunkKeyHash> sculptPreview_;
  bool fullPreview_=false;
  void ClearSculptPreview();
  void CancelSculpt();
  void PollSculptPreview(App& app);
  bool SculptTool(App& app);
  static constexpr const char* kSculptBrushes[]={"Raise","Lower","Inflate","Deflate","Fill","Cut","Flatten","Plane","Terrace","Noise","Smooth"};
  bool bevelMode_=false;
  bool viewportCovered_=false;
  bool reloaded_=false;
  bool multi_=false;
public:
  ~CarverEditor() override;
  const carver::SurfelSet* Surfels() const { return surfelKey_ == skyRevision_ ? surfels_.get() : nullptr; }
  bool painting=false;
private:
  struct PaintGesture {
    std::unique_ptr<carver::PaintField> field;
    size_t start=0;
    glm::vec2 cursor{};
    glm::vec3 last{};
    bool connected=false,full=false;
  } paintGesture_;
  void PaintTerrain(App&);
  void ScatterControls(App&);
  bool PaintScatter(App&);
  void DrawScatter(App&,std::vector<DrawItem>&);
  struct ScatterCache {
    std::weak_ptr<const carver::CaveSdf> surface;
    ScatterRule rule;
    glm::vec3 spawn{};
    std::vector<carver::ScatterPlacement> placements;
    std::string error;
  };
  std::vector<ScatterCache> scatterCache_; // one per rule
  std::vector<DrawItem> scatterRanges_; // scratch only, cleared before returning
  int scatterPaint_=-1;
  float scatterRadius_=2.f;
  bool scatterInclude_=true, openScatter_=false;  // open: World Settings scrolls to it in the next frame
  void StartScatter(App&);
  unsigned scatterDrawn_=0, scatterLimited_=0;
public:
  // The Edges slider of the selected landmass, solid path, room or passage. Once turned, that rock has exact edges.
  bool HasEdges();
  void EdgesRow(const char* label);
  // What breaks the walls of the selected landmass, room or passage into blocks. Null when nothing like that is selected.
  carver::RockSet* SelectedRockSet();
  void RockSetRow(const char* label);
  void RockSetRows(); // the same with its values
  carver::PaintStamp brush;
  std::string BakeStatus() const;
  std::string tileEstimate;
  bool BakingFinal() const { return finalQueued_ || finalRunning_; }
  void RequestFinal(bool estimate=false) {
    estimateQueued_=estimate;
    tileEstimate.clear();
    if(surfelCancel_) surfelCancel_->store(true);
    finalQueued_=true;
    finalError_.clear();
  }
  void CancelFinal() {
    finalQueued_=false;
    if(finalRunning_ && surfelCancel_) surfelCancel_->store(true);
  }
  const auto& FinalError() const { return finalError_; }
  const auto& BakeBudget() const { return bakeCounts_; }
  void RestartBake() {
    CancelFinal();
    finalError_.clear();
    if (skyJob_) skyJob_->cancel->store(true);
    if (surfelCancel_) surfelCancel_->store(true);
    ++skyRevision_;
    skyCache_.reset();
    forceBake_=true;
    forceStaticBake_=probeMode_;
    probeSchedule_.FinishRestore(); // Supersede a pending read-only restore.
    skyError_.clear();
    surfelError_.clear();
    surfelRepack_=false;
  }
  const std::string& SurfelError() const { return surfelError_; }
  int IssueCount() const { return int(checks_.issues.size()+worldIssues_.size()); }
  void Update(App& app, float dt) override;
  // The layout is half of the level. The live editor lists, saves and restores both halves as one.
  void Documents(App&, std::vector<Document>&) override {}
  std::optional<std::function<void()>> Recover(App&, const RecoveryCopy&) override { return std::nullopt; }
  void AddDrawItems(App& app, std::vector<DrawItem>& items) override;
  void AddStaticMeshes(App& app, std::vector<StaticMesh>& meshes, bool reuse) override;
  // Panels owned by the live editor (CarverDetails.cpp).
  void OutlinerItems(App& app, OutlinerBuilder& out) override;
  bool DetailsPanel(App& app) override;
  void WorldSettings(App& app) override;
  void FileMenuItems(App& app) override;
  // Placing from the Place panel, Shift+A and the palette (CarverPlace.cpp).
  bool RaycastSurface(App& app, const glm::vec3& ro, const glm::vec3& rd, float& t) override;
  std::string Status(App& app) override;
  void State(App& app, std::map<std::string, std::string>& all) override;
  std::string Working(App& app) override;
  const carver::Layout& LayoutData() const { return layout_; }
  void InitialLayout(carver::Layout&& data, std::string message) {
    layout_ = std::move(data);
    levelMessage_ = std::move(message);
  }
  void ResetLevelLighting(App& app) {
    CancelFinal();
    missingTiles_.clear();
    restoreAttempt_=0;
    tileEstimate.clear();
    finalError_.clear();
    if (skyJob_) skyJob_->cancel->store(true);
    if (surfelCancel_) surfelCancel_->store(true);
    surfels_.reset();
    surfelKey_ = 0;
    app.skyVolume.reset();
    app.surfelPreview.reset();
    app.renderer.SetReflections(nullptr);
    probeUpdates_={};
    probeSchedule_={};
    forceBake_=forceStaticBake_=false;
    publishedGeometry_=0;
    skyError_.clear();
    surfelError_.clear();
    publishedPreview_=false;
    skyCache_.reset();
    skyScene_.clear();
    skyKey_ = 0;
  }
  void SwitchLayout(App& app, const carver::Layout& layout) {
    scatterPaint_=-1;
    scatterCache_.clear();
    plants_=std::make_unique<carver::PlantPlaces>();
    levelMessage_.clear();
    ResetLevelLighting(app);
    path_ = app.options.carverPath;
    SelectChamber(0);
    SelectShape(0);
    pathCache_.clear();
    ApplyLayout(json(layout));
    requestedRevision_ = 0;
    density_ = {};
    coarser_ = 0;
    status_ = "Loaded " + path_;
  }

private:
  enum class Pick { None, Chamber, FootprintPoint, PassagePoint, WallBase, WallPoint, PassageEnd, PointWidth, PointHeight,
                    PassageWallBase, PassageWallPoint, PassageLine, ChamberOutline,
                    ShapeOrigin, ShapePrimitive, PathPoint,
                    Surface /* the cave wall/floor/ceiling of a chamber or passage */ };
  // What is under the cursor: handles first, then passage lines and chamber
  // outlines, then the cave surface itself (unless a scene object is in front).
  struct PickHit {
    Pick pick = Pick::None;
    uint32_t id = 0;
    int index = -1;
  };
  using Clock = std::chrono::steady_clock;

  bool Load(App& app);
  void ApplyBuild(App& app);
  void ChamberSection(App& app);
  static void SizeChamber(carver::Chamber& c, float radius, float height);  // sculpted detail keeps its place
  void ShellSection(carver::RockShell& shell);
  int pathPoint_ = -1;
  struct PointGesture {
    carver::SurfacePathDrag drag;
    glm::vec3 origin{}, press{};
    uint32_t passage = 0;  // instead of a shape: a point of this passage
    bool direct = false, cancelled = false;
    bool Active() const { return drag.shape || passage || cancelled; }
  } pointGesture_;
  bool StartPointDrag(carver::Shape&, int index, bool duplicate);
  bool PickPathPoint(App&);
  bool PickPassagePoint(App&);
  void UpdatePointDrag(App&);
  glm::vec3 PointWorld(const carver::Shape&,const carver::ShapeFrame&,int) const;
  glm::vec3 PointLocal(const carver::Shape&,const carver::ShapeFrame&,glm::vec3) const;
  void TerrainSection(App&,carver::Shape&);
  // Solved mountains (CarverMountain.cpp).
  static const land::Preset* MountainFromId(const std::string& id);
  static std::string MountainId(const land::Preset&);  // what arms it
  glm::vec3 MountainSpot(const App&, float size, bool hit, glm::vec3 at) const;
  void AddMountain(App&, const land::Preset&, glm::vec3 at);
  void ViewMountain(App&, const land::Preset&, glm::vec3 at);  // the camera steps back until all of it is in view
  bool LandShapeRow(App&, carver::Shape&);  // "Shape" in Details. True when the land is another one now
  int nextLandLook_ = 0; // tool choice only, never serialized into the level
  static int LandLookCombo(const char* label,int current,bool placing);
  bool LandLookRow(App&, carver::Shape&);
  void Say(std::string text);  // in the status line of the editor
  void UpdateMountains(App&, bool dragging);
  void MountainSection(App&, carver::Shape&);
  carver::LandWork landWork_;
  void TerrainOutline(const carver::Shape&,const carver::ShapeFrame&,bool selected) const;
  void RemoveTerrainPoint(carver::Shape&);
  void InsertTerrainPoint(App&,carver::Shape&);
  // While a cave.* item is armed: the ghost under the cursor, and the click
  // that places it. True while anything is armed (no click-to-select then).
  bool PlaceUpdate(App& app);
  void SelectPassage(uint32_t id);
  void ExteriorSettings();
  void RockDensity(App& app);
  void ChecksPanel(App& app);
  void FocusSelection(App& app);
  void PassageSection(App& app);
  // The Cave Stats tab: last build, timings, the chunk table (hover highlights a chunk).
  void StatsPanel(App& app);
  void SyncDebugView(App& app);
  void Overlay(App& app);
  void DebugOverlay(App& app);
  void Handles(App& app);
  void ClickPick(App& app);
  PickHit PickAt(App& app, bool handlesOnly = false);
  void HoverHint(App& app);
  void Shortcuts(App& app);
  void ApplyLayout(const json& state);
  void TakeLayout(carver::Layout l);  // in place of the one there is: undo, a cancelled drag
  bool SaveLevel(App& app, std::string& error);
  void DragBench(App& app, float dt);

  // Passages (CarverPassages.cpp).
  void ConnectSection(App& app, carver::Chamber& c);
  void Connect(App& app, uint32_t fromChamber, carver::AttachKind kind, uint32_t target);
  void PassageOverlay(App& app);
  void PassageHandles(carver::Passage& p);
  bool InsertPassagePointAtCursor(App& app);
  glm::vec3 EndMouth(const carver::Passage& p, int end) const;  // 0 = from, 1 = to
  // A passage's full path, centre line (0.25 m) and end mouths, cached: the
  // overlays, handles and picking ask for them many times a frame. Keyed on
  // everything the path depends on, so it is never stale, even mid-drag.
  struct PassageCache {
    uint64_t key = 0;
    std::vector<carver::PassagePoint> path;
    std::vector<carver::CenterlineSample> line;
    glm::vec3 mouth[2]{};
  };
  const PassageCache& PathOf(const carver::Passage& p) const;
  bool PointFrame(const carver::Passage& p, int point, glm::vec3& side, glm::vec3& up) const;
  void Route(App& app, carver::Passage& p);

  // Passage wall paths (CarverPassageWalls.cpp).
  void PassageWallSection(carver::Passage& p);
  bool PassageWallCanvas(carver::PassageWallPath& wp);
  void PassageWallOverlay(App& app);
  void PassageWallHandles(carver::Passage& p);
  bool AddPassageWallAtCursor(App& app, const glm::vec2& mousePixels);
  glm::vec3 PassageWallPointWorld(const carver::Passage& p, const carver::PassageWallPath& wp, glm::vec2 point) const;
  carver::PassageWallPath* SelectedPassageWall();

  // Wall paths (CarverWallPaths.cpp).
  void WallPathSection(carver::Chamber& c);
  bool ProfileCanvas(carver::WallPath& wp, const carver::Chamber& c);
  void WallPathOverlay(App& app);
  void WallPathHandles(carver::Chamber& c);
  void AddWallPathAt(carver::Chamber& c, float s);
  float ChamberInradius(const carver::Chamber& c) const;
  carver::WallPath* SelectedWallPath();
  void SelectChamber(uint32_t id);

  // Free shapes and the exterior (CarverShapes.cpp).
  void ShapeSection(App& app);
  void RefreshShapes();
  void ShapeOverlay(App& app);
  void ShapePicks(const App& app, const std::function<void(const glm::vec3&, Pick, uint32_t, int)>& test) const;
  std::vector<carver::SplineSample> SplineSamples(const carver::Shape& s) const;
  void SplineSection(carver::Shape&);
  void SplineControlSection(carver::Shape&,int);
  carver::TrailOverride copiedSection_{};
  bool copiedSurface_=false, hasSection_=false;
  struct TangentDrag {
    uint32_t id=0;
    int index=-1, side=0;
  } tangentDrag_;
  void ShapeHandles(App& app, carver::Shape& s);
  void ShapeFaces(App& app);
  void LandmassFaces(App& app, carver::Shape& s);
  struct FaceDrag {
    uint32_t shape=0;
    int index=-1,axis=-1;
    float sign=1;
    bool mirror=false;
    AxisDrag mouse;
    carver::Primitive before;
    carver::SculptLayer sculpt;
    std::unique_ptr<carver::Shape> land;
    glm::ivec3 sides{0};
    glm::vec3 grip{0};
  } face_;
  // Shape presets for the Place list; a preset's shape where a ray meets the
  // cave (wall presets attach to the surface, the rest stand on the floor).
  static bool ShapePresetFromId(const std::string& id, carver::ShapePreset& out);
  carver::Shape ShapeAtRay(const App& app, carver::ShapePreset preset, const glm::vec3& ro, const glm::vec3& rd) const;
  void DrawShapeGhost(const carver::Shape& s, int onlyPrimitive = -1) const;
  void AddShape(App& app, carver::Shape s);  // new id, selected
  carver::Shape* SelectedShape();
  void SelectShape(uint32_t id);

  // Live checks (CarverChecks.cpp): run in the background on each settled
  // build; the panel lists issues and readouts, the overlay marks them.
  void UpdateChecks(App& app);
  // The sky visibility volume (CarverSky.cpp): baked in the background from
  // each settled build and the sun's direction, then handed to App::skyVolume.
  void UpdateSkyVolume(App& app);
  void UpdatePlants(App& app); // on the last finished rock (CarverPlants.cpp)
  void LandPlants(carver::Shape& land);
  void LevelPlants(App& app);
  void ChecksSection(App& app);
  void ChecksOverlay(App& app);
  void GoToIssue(App& app, const carver::CheckIssue& issue);
  void SelectElement(uint32_t id);

  carver::Chamber* SelectedChamber();
  carver::Passage* SelectedPassage();

  bool loaded_ = false;
  Gpu* gpu_ = nullptr;
  std::string path_;
  carver::Layout layout_, observedLayout_;
  std::vector<carver::PaintStamp> observedPaint_;
  uint64_t nextPreview_ = 0, settleAt_ = 0;
  mutable std::unordered_map<uint32_t, PassageCache> pathCache_;
  PickHit hover_;  // this frame, for highlighting
  carver::CaveMesher mesher_;
  std::unique_ptr<carver::PlantPlaces> plants_=std::make_unique<carver::PlantPlaces>();
  std::unordered_map<carver::ChunkKey, uint64_t, carver::ChunkKeyHash> rockRevision_; // counts up with every build of a chunk
  uint64_t rockBuilds_ = 0;
  std::unordered_map<carver::ChunkKey, GpuMesh, carver::ChunkKeyHash> gpuChunks_;
  RockClusters rockClusters_;
  std::unordered_map<carver::ChunkKey, GpuMesh, carver::ChunkKeyHash> gpuRaw_;  // debug: before simplification
  std::unordered_map<carver::ChunkKey, Clock::time_point, carver::ChunkKeyHash> rebuiltAt_;
  size_t requestedRevision_ = 0;  // layout state of the last build started
  size_t layoutRevision_ = 0;
  carver::RegenStats stats_;
  double uploadMs_ = 0.0;
  std::string status_;

  std::string levelMessage_;

  uint32_t chamber_ = 0;   // selected chamber id
  int footprintPoint_ = -1;
  uint32_t passage_ = 0;   // selected passage id
  int passagePoint_ = -1;
  int passageEnd_ = -1;    // selected end handle: 0 from, 1 to
  int passageSize_ = 0;    // on the selected point: 1 width handle, 2 height handle
  int passageWall_ = -1;   // selected wall path of the selected passage
  int passageWallPoint_ = -1;  // its selected profile point; kWallBase = its base handle
  std::string routeMessage_;
  int connectTo_ = -1;     // index into chambers for "Connect"
  int wallPath_ = -1;      // index into the selected chamber's wall paths
  int wallPoint_ = -1;     // profile point of that wall path; kWallBase = its base handle
  static constexpr int kWallBase = -2;
  int canvasDrag_ = -1;    // profile canvas: point being dragged
  bool scrollToWallPath_ = false;  // a wall path was picked in 3D: bring its editor into view
  carver::Chamber lastChamber_;  // pose of the selected chamber last frame

  uint32_t shape_ = 0;      // selected shape id
  int primitive_ = -1;      // its selected primitive; -1 = the whole shape
  uint32_t connectFrom_ = 0;  // placing a passage: the chamber clicked first
  struct {
    std::vector<glm::vec3> points;  // clicked so far
    uint32_t passage = 0;           // there from the second click on
    glm::vec2 size{2.f, 2.5f};      // width and height, kept for the next tunnel
    bool Started() const { return !points.empty(); }
  } tunnel_;
  void EndTunnel() { tunnel_.points.clear(); tunnel_.passage = 0; }
  void SizeTunnel();
  void DrawTunnel(App& app, bool now, bool hit, glm::vec3 at);
  bool scrollToShape_ = false;  // a shape was picked in 3D: bring its settings into view
  struct ShapeView {
    bool valid = false;
    carver::ShapeFrame attach, frame;  // surface frame (world for a free shape), and the shape's own
    bool opens = false;                // from the last finished build
    glm::vec3 exit{0.0f};
  };
  std::unordered_map<uint32_t, ShapeView> shapeView_;  // for overlay, picking and handles; recomputed when the layout or build changes
  size_t shapeViewRevision_ = 0;
  std::shared_ptr<const carver::CaveSdf> shapeSdf_;

  carver::CutSharing cutSharing_;
  carver::Layout buildingLayout_, builtLayout_;  // the layout of the running build, and of the applied one
  uint64_t buildCount_ = 0;                      // builds applied
  // World Settings > Density: the size looked at, what it would cost, and for which state of the level that was measured.
  struct Density {
    float wanted = 0;
    size_t revision = 0;
    bool measured = false;
    carver::CaveMesher::Forecast cost;
  } density_;
  float coarser_ = 0;  // a level that is too much for this computer is shown with this voxel size, the level itself stays
  struct CheckJob {
    std::future<carver::CheckReport> result;
    std::shared_ptr<std::atomic<bool>> cancel;
    size_t key = 0;
  };
  std::unique_ptr<CheckJob> checkJob_;
  std::vector<FogZone> floorZones_;
  uint64_t floorSettleAt_=0;
  std::shared_ptr<const carver::SkyCache> skyCache_;
  std::shared_ptr<std::atomic<unsigned>> traceProgress_;
  bool forceBake_=false, forceStaticBake_=false, tracingPreview_=false;
  size_t previewRevision_=0;
  std::string skyError_;
  std::unordered_map<carver::ChunkKey,std::vector<carver::PaintRun>,carver::ChunkKeyHash> paintRuns_;
  std::vector<Object> skyObjects_;
  std::vector<ActorDraw> skyActors_, pendingActors_;
  MaterialLibrary skyMaterials_;
  std::vector<ModelAsset> skyModels_;
  glm::vec3 skySun_{};
  uint64_t skyBuild_ = 0, skySettleAt_ = 0;
  size_t skyRevision_ = 0;
  std::string skyScene_;
  carver::BakeCounts bakeCounts_;
  struct SkyJob {
    std::shared_ptr<carver::SkyUpdate> update;
    std::future<std::shared_ptr<SkyVolume>> result;
    std::shared_ptr<std::atomic<bool>> cancel;
    size_t key = 0;
    bool cacheOnly=false;
    std::shared_ptr<carver::SkyVisibilityStats> stats;
  };
  std::unique_ptr<SkyJob> skyJob_;
  void UpdateSurfels(App& app, bool settled);
  std::shared_ptr<const carver::SurfelSet> surfels_;
  std::future<std::shared_ptr<const carver::SurfelSet>> surfelJob_;
  std::shared_ptr<std::atomic<bool>> surfelCancel_;
  size_t surfelKey_ = 0, surfelPending_ = 0, publishedGeometry_ = 0;
  std::string surfelError_, finalError_;
  bool finalQueued_=false, finalRunning_=false;
  bool estimateQueued_=false, estimating_=false, restoring_=false;
  bool pathMode_=false, probeMode_=false;
  PathBakeSettings requestedBake_;
  std::string missingTiles_;
  size_t restoreAttempt_=0;
  uint64_t restoreLight_=0;
  std::weak_ptr<const carver::SurfelSet> diagnosticSource_;
  void SelectTileView(App& app);
  uint64_t lightingRevision_=0, pendingLight_=0;
  carver::SurfelLighting surfelInput_;
  carver::ProbeUpdates probeUpdates_;
  carver::ProbeBakeSchedule probeSchedule_;
  bool refreshingProbes_=false, publishedPreview_=false, repacking_=false;
  SurfaceLayout surfelLayout_ = SurfaceLayout::Dense;
  float surfelSpacing_ = 0.20f;
  bool surfelRepack_ = false;
  uint64_t surfelSettleAt_ = 0;
  size_t skyKey_ = 0;
  carver::SkyVisibilityStats skyStats_;
  std::vector<carver::CheckIssue> worldIssues_;
  bool worldChecked_=false;
  carver::CheckReport checks_;
  size_t checksKey_ = 0;  // inputs of checks_ (0: none yet)
  carver::CheckSettings checkSettings_;
  bool checksOn_ = true;
  int checkIssue_ = -1;  // highlighted issue
  bool scrollToChecks_ = false;
  bool goToFirstIssue_ = false;  // debug flag "goissue": look at the first issue once the checks are in

  struct DebugView {  // from the viewport's Show flags (SyncDebugView)
    bool data = false;        // keep raw meshes, locked vertices, brick boxes
    bool bounds = false;
    bool locked = false;
    bool bricks = false;
    bool hasSelected = false, hasHovered = false;
    carver::ChunkKey selected, hovered;
  } debug_;

  // Where the editor's frame goes (CPU ms, this frame), for the stats panel and the drag bench.
  enum Section { kApply, kState, kPanel, kOverlay, kPick, kHandles, kTools, kRender, kSections };
  double sectionMs_[kSections] = {};

  struct DragBenchState {
    int frame = 0;
    glm::vec2 base{0.0f};
    Clock::time_point changedAt, jobChangedAt;
    std::vector<double> frameMs, latencyMs;
    double sectionSum[kSections] = {}, sectionMax[kSections] = {};
  } bench_;
};

}  // namespace cave
