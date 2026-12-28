#pragma once
// The engine's main loop. Owns the window, GPU, renderer, physics and the
// scene. Tools (live editor, Carver) plug in through ToolLayer and are compiled
// out of a shipping build; without tools the app is always in Play mode.

#include <engine/Documents.h>
#include <engine/Film.h>
#include <engine/InputScript.h>
#include <engine/Recovery.h>
#include <engine/UndoOrder.h>
#include <engine/ViewOptions.h>
#include <engine/gpu/Gpu.h>
#include <engine/gpu/Renderer.h>
#include <engine/physics/Physics.h>
#include <engine/scene/Scene.h>
#include <engine/scene/WaterField.h>
#include <game/ActorAsset.h>
#include <game/Gameplay.h>
#include <game/Player.h>
#include <peaks/Peaks.h>

#include <SDL3/SDL_events.h>

#include <map>
#include <set>
#include <array>
#include <engine/Gamepad.h>

#include <bitset>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace cave {

class App;

// Shared CPU startup for the editor and the headless world check.
bool LoadPlayerAsset(const std::string& path, ActorAsset& player, std::string& error);
std::vector<std::string> LoadObjectActors(const std::string& playerPath, const Scene& scene,
    ActorAsset& playerAsset, std::vector<ActorAsset>& actorAssets,
    std::map<std::string,std::string>* actorPaths=nullptr);

enum class Mode { Edit, Play };

struct FrameInput {
  glm::vec2 mousePixels{0.0f};   // cursor in swapchain pixels
  glm::vec2 mouseDelta{0.0f};    // relative motion this frame (pixels)
  float wheel = 0.0f;
  std::bitset<SDL_SCANCODE_COUNT> pressed;  // went down this frame
  std::bitset<8> mouseHeld;                  // and the ones that are down, also those of a script
  std::bitset<8> mousePressed;               // mouse buttons (SDL_BUTTON_*) that went down this frame
  Gamepad pad;
  std::bitset<SDL_SCANCODE_COUNT> forced;    // held down by --play-keys (automated Play runs)
  bool KeyDown(SDL_Scancode sc) const;
  bool Pressed(SDL_Scancode sc) const { return pressed[sc]; }
};

// The Outliner as the tool layers see it: folders and rows (the live editor
// draws them as a tree, filtered by its search box).
class OutlinerBuilder {
public:
  virtual ~OutlinerBuilder() = default;
  // True when open: add rows, then call EndFolder.
  virtual bool BeginFolder(const char* icon, const char* name, int count) = 0;
  virtual void EndFolder() = 0;
  // True when clicked this frame.
  virtual bool Row(const char* icon, const std::string& name, const char* type, bool selected, bool dim = false, uint32_t objectId = 0) = 0;
};

class ToolLayer {
public:
  virtual ~ToolLayer() = default;
  virtual void OnEvent(App&, const SDL_Event&) {}
  // Called every frame inside the ImGui and im3d frames, in both modes:
  // BeginFrame for every layer first (frame-wide UI such as the dock space,
  // which must exist before the windows docked in it), then Update.
  virtual void BeginFrame(App&) {}
  virtual void Update(App&, float dt) = 0;
  // Every open document of this layer that its files do not hold as it is.
  // Pure like Recover: a new layer must say what it keeps, or Save, the
  // question before closing and the recovery copies would all miss it.
  virtual void Documents(App&, std::vector<Document>&) = 0;
  // What a copy left by a session that was cut short means here (Recoverer).
  virtual std::optional<std::function<void()>> Recover(App&, const RecoveryCopy&) = 0;
  // In the middle of a drag or a stroke: saving waits for its end.
  virtual bool Editing(App&) { return false; }
  // What saving or recovery did, for this layer's status text.
  virtual void WorkMessage(App&, const std::string&) {}
  // Extra things to draw (e.g. Carver's cave chunks).
  virtual void AddDrawItems(App&, std::vector<DrawItem>&) {}
  // Extra static collision (e.g. the cave mesh), added on entering Play.
  virtual void AddStaticMeshes(App&, std::vector<StaticMesh>&, bool) {}
  // Extra lights for this frame only, not part of the scene (e.g. previews).
  virtual void AddLights(App&, std::vector<Light>&) {}
  // Once, after ImGui is created and before DPI scaling: style and fonts.
  virtual void SetupImGui(App&) {}
  // One step of this layer's own history, called by the app in the shared
  // undo order (App::undo). False: nothing to undo or redo.
  virtual bool Undo(App&) { return false; }
  virtual bool Redo(App&) { return false; }
  // Editor panels owned by the live editor, filled in by each layer:
  // Outliner rows; the Details of this layer's selection (only when it has
  // the focus: return true when drawn); World Settings categories; File menu items.
  virtual void OutlinerItems(App&, OutlinerBuilder&) {}
  virtual bool DetailsPanel(App&) { return false; }
  virtual void WorldSettings(App&) {}
  virtual void FileMenuItems(App&) {}
  virtual void WindowMenuItems(App&) {}
  // The nearest surface along a ray among this layer's geometry (the cave).
  virtual bool RaycastSurface(App&, const glm::vec3&, const glm::vec3&, float&) { return false; }
  // A short status for the status bar (e.g. "Regenerating cave..."), or empty.
  virtual std::string Status(App&) { return {}; }
  // Plain values by name for the checks of an automated run (--script "9 expect tool=Block").
  virtual void State(App&, std::map<std::string, std::string>&) {}
  // Work in the background whose result is not on screen yet. A script's "wait" lasts until all are done.
  virtual std::string Working(App&) { return {}; }  // what is still being made in the background, empty: nothing
};

// A small scene of its own that is drawn in the editor in place of the level (the window People). The level, its
// selection and its camera wait untouched. Only the layer that shows it is updated meanwhile.
struct Showroom {
  ToolLayer* owner = nullptr;
  Scene scene;           // light, materials and the models that are shown
  Camera camera;
  std::string model;     // the one on the floor, by its name in `scene`
  glm::mat4 place{1.0f};
  JointPose pose;        // with the finished bones in `solved`
  float floor = 6.0f;    // metres across, 0: none
};

// Runs several tool layers in order (earlier layers see clicks first).
class ToolStack : public ToolLayer {
public:
  void Add(std::unique_ptr<ToolLayer> layer) { layers_.push_back(std::move(layer)); }
  void OnEvent(App& app, const SDL_Event& e) override
  {
    for (auto& l : layers_) l->OnEvent(app, e);
  }
  ToolLayer* Alone(App& app) const;  // the layer of a showroom that is open, else null
  void BeginFrame(App& app) override
  {
    for (auto& l : layers_) l->BeginFrame(app);
  }
  void Update(App& app, float dt) override
  {
    if (auto* alone = Alone(app)) return alone->Update(app, dt);
    for (auto& l : layers_) l->Update(app, dt);
  }
  void Documents(App& app, std::vector<Document>& out) override
  {
    for (auto& l : layers_) l->Documents(app, out);
  }
  std::optional<std::function<void()>> Recover(App& app, const RecoveryCopy& copy) override
  {
    for (auto& l : layers_)
      if (auto apply = l->Recover(app, copy)) return apply;
    return std::nullopt;
  }
  bool Editing(App& app) override
  {
    return std::any_of(layers_.begin(), layers_.end(), [&](auto& l) { return l->Editing(app); });
  }
  void WorkMessage(App& app, const std::string& text) override
  {
    for (auto& l : layers_) l->WorkMessage(app, text);
  }
  void SetupImGui(App& app) override
  {
    for (auto& l : layers_) l->SetupImGui(app);
  }
  void OutlinerItems(App& app, OutlinerBuilder& out) override
  {
    for (auto& l : layers_) l->OutlinerItems(app, out);
  }
  bool DetailsPanel(App& app) override
  {
    for (auto& l : layers_)
      if (l->DetailsPanel(app)) return true;
    return false;
  }
  void WorldSettings(App& app) override
  {
    for (auto& l : layers_) l->WorldSettings(app);
  }
  void FileMenuItems(App& app) override
  {
    for (auto& l : layers_) l->FileMenuItems(app);
  }
  void WindowMenuItems(App& app) override
  {
    for (auto& l : layers_) l->WindowMenuItems(app);
  }
  bool RaycastSurface(App& app, const glm::vec3& ro, const glm::vec3& rd, float& t) override;
  std::string Status(App& app) override
  {
    std::string s;
    for (auto& l : layers_) {
      const std::string m = l->Status(app);
      if (!m.empty()) s += (s.empty() ? "" : "   ") + m;
    }
    return s;
  }
  void State(App& app, std::map<std::string, std::string>& all) override
  {
    for (auto& l : layers_) l->State(app, all);
  }
  std::string Working(App& app) override
  {
    if (auto* alone = Alone(app)) return alone->Working(app);
    for (auto& l : layers_)
      if (auto work = l->Working(app); !work.empty()) return work;
    return {};
  }
  void AddDrawItems(App& app, std::vector<DrawItem>& items) override
  {
    for (auto& l : layers_) l->AddDrawItems(app, items);
  }
  void AddStaticMeshes(App& app, std::vector<StaticMesh>& meshes, bool reuse) override
  {
    for (auto& l : layers_) l->AddStaticMeshes(app, meshes, reuse);
  }
  void AddLights(App& app, std::vector<Light>& lights) override
  {
    for (auto& l : layers_) l->AddLights(app, lights);
  }

private:
  std::vector<std::unique_ptr<ToolLayer>> layers_;
};

// Standalone world services run even in builds without editor tools.
// Start publishes terrain and collision before the character is created.
class RuntimeTerrain {
public:
  virtual ~RuntimeTerrain()=default;
  virtual bool Start(App&)=0;
  virtual void Update(App&)=0;
  virtual void AddStaticMeshes(App&,std::vector<StaticMesh>&,bool)=0;
  virtual void AddDrawItems(App&,std::vector<DrawItem>&)=0;
};

struct AppOptions {

  std::string scenePath = "levels/main.scene.json";  // absolute after main(): see engine/Paths.h
  std::string carverPath;  // derived from scenePath: <name>.carver.json
  std::string playerPath = "assets/player.actor.json";  // the player actor of the open level (absolute after main())
  std::string usualPlayer;    // the one of every level that names no other, empty: --player holds for all levels
  std::string layoutPath;  // --layout: an automated run starts with this panel file and keeps the old panels beside it
  std::string iniPath;     // ImGui layout file (project root), empty: ImGui's default
  bool noVsync = false;
  static constexpr int MaxAutomationFps = 30;
  glm::ivec2 offscreenSize{}; // Optional, finite offscreen runs only
  bool tileClusters=false;
  bool staticProbeGI=false; // Explicit launch override for the initial level
  int probeRays=-1, probeBounces=-1, probeSpacingCm=-1; // Unspecified values use level settings
  void ApplyProbeOverrides(RenderSettings& r) const {
    if(staticProbeGI) r.lightingMode=LightingMode::StaticProbes;
    else if(tileCheck>=0) r.lightingMode=LightingMode::PathTraced; // Explicit reference comparison
    if(probeRays>=0) r.probeRays=probeRays;
    if(probeBounces>=0) r.probeBounces=probeBounces;
    if(probeSpacingCm>=0) r.probeSpacingCm=probeSpacingCm;
  }
  bool probeCache=false; // opt in to sidecars for isolated offscreen checks
  bool ReadOnlyProbes() const { return offscreenSize.x>0 && probeCache; }
  std::string compareCost; // paired offscreen measurements only
  bool checkCulling=false; // --check-culling: the last frame must look the same with and without the depth test
  bool bench=false; // uncapped finite offscreen timing. A capped GPU downclocks between frames.
  int tileCheck=-1; // opt-in, guarded, offscreen comparisons only
  int exitAfterFrames = 0;  // > 0: quit after N frames (smoke tests)
  bool startInPlay = false;
  bool gpuDebug = false;
  bool autoExposure = false; // --auto-exposure, for this run only
  bool textureTable = true;  // --no-texture-table keeps the texture arrays on Vulkan
  int textureMemory = 0;     // --texture-memory MiB, 0 keeps the saved setting (48 in automated runs)
  int contactLamps = -1;     // --contact-lamps 0..3, -1 keeps the saved setting
  int contactShadows = -1;   // --contact on|off, -1 keeps the saved setting
  int ambientOcclusion = -1; // --ao 0..2, -1 keeps the saved setting
  int anisotropy = 0;   // --anisotropy, 0 keeps the saved setting
  int antialias = -1;   // --aa, -1 keeps the saved setting
  float waterTime = -1; // --water-time: seconds the water shows in the last frame, one 60th less in each before it
  bool noWater = false; // --no-water, for this run only
  int quality = -1;     // --quality laptop|balanced|high: a whole preset in place of the saved settings
  int plants = -1;      // --plants: how many the camera should see, 0 none, -1 by quality
  float plantLevel = 0; // --plant-level: density and distance, 0 keeps the setting
  bool plantDepth = false, plantLists = false; // --plant-depth: also in the depth pass. --plant-lists: colours by shape
  std::optional<double> plantTime; // --plant-time: the last frame shows this second, the ones before it 1/60 s each
  struct Walk {glm::vec2 from{0},to{0}; float start=0,speed=1.4f;};
  std::optional<Walk> plantWalk; // --plant-walk x,z,x,z,start,speed: a ball that rolls through the plants
  bool vulkan = true;          // --renderer vulkan|sdl: Carver's own backend or SDL's. Vulkan unless the command line names SDL's
  bool rendererNamed = false;  // the command line named the renderer: it draws or the start fails. Not named: SDL's takes over when Vulkan cannot start
  std::string screenshotPath;  // with exitAfterFrames: save the last frame here (.bmp)
  std::string selectName;      // tools: select the object or light with this name at start
  std::string carverDebug;     // Carver debug view at start: comma list of bounds,tint,wire,raw,locked,bricks,selwall
  std::string peaks;           // --peaks: these mountains in place of the level's own (engine/App.cpp, UpdatePeaks)
  std::string playKeys;        // --play-keys "W,Left Shift": keys held down in Play (automated runs; logs the player)
  InputScript script;          // --script: keys, text and clicks of an automated run, answered like a person's
  Film film;                   // --film: many moments of an automated run in one picture
  bool settle = false;         // --settle: the script starts only after rock and textures are complete
  std::optional<std::string> people;  // --people: this person open in the window People at the start
  std::string recoveryFolder;  // copies of unsaved work (engine/Recovery.h). Empty: none are made or offered
  double recoverySeconds = 120.0;
  int carverDragBench = 0;    // > 0: Carver drags a footprint point for N frames, logs timings, quits
  bool offscreen = false;      // hidden window, no swapchain, no input: automated runs never touch the desktop
  bool hideUi = false;       // draw no ImGui panels (screenshots); 3D overlays stay
  bool hasCamera = false;      // start camera: position + yaw/pitch (degrees)
  glm::vec3 cameraPos{0.0f};
  glm::vec2 cameraYawPitch{0.0f};
};

class App {
public:
  bool Init(const AppOptions& options, std::unique_ptr<ToolLayer> tools, Scene&& initialScene,
            std::unique_ptr<RuntimeTerrain> terrain = {});
  void Run();
  void Shutdown();

  void EnterPlay();
  void EnterEdit();
  // The editor shows where the player begins, unless the camera is in the middle of it. StartStands: with his body in its real size.
  bool StartShown() const;
  bool StartStands() const { return startStands_ && StartShown(); }
  // The view of a level that was just opened. Play begins at its player start until somebody moves the camera: then it begins there.
  void ShowStart(glm::vec3 eye, float yaw = 0, float pitch = 0);
  // The level as it was when Play began, and the player where they began. `dark`: out of black.
  void RestartPlay(bool dark = false);
  void PausePlay(bool on);
  void HoldMouse();  // the game has it, except while paused or while a card on screen needs it
  void StepPlay();  // while paused: one step of 1/60 s in the next frame
  bool Paused() const { return paused_; }
  const Player& ThePlayer() const { return player_; }
  void PlacePlayer(const PlaySpot& spot);
  // The water a place is in now, waves included, or the one at most `above` metres below it.
  WaterHere WaterAt(glm::vec3 place, float above = 0) const;
  // Below it the player comes back at the last checkpoint, and loose things are gone (Scene::play).
  float FallHeight() const;
  void LoadPanels();
  Mode CurrentMode() const { return mode_; }
  const Player& PlayerRef() const { return player_; }
  std::unique_ptr<Showroom> showroom;
  bool Showing() const { return showroom && mode_ == Mode::Edit; }
  void RenewPoses(const std::string& revision);  // the points of this model changed in place, a slider of People moves

  // The mountains of the level. They are read in the background from the file that the level names. A tool that makes land
  // shows every stage of it here, null takes it away. Where they stand says Scene::peaks, also while they move.
  void ShowPeaks(std::shared_ptr<const peaks::Peaks> land);
  const std::shared_ptr<const peaks::Peaks>& Peaks() const { return peaks_.shown; }
  bool RaycastPeaks(const glm::vec3& from, const glm::vec3& way, float& t) const;
  std::optional<float> PeaksHeight(glm::vec2 xz) const;
  const std::string& PeaksFailure() const { return peaks_.failure; }

  // Call after any edit that changes collision (objects, cave). Physics is
  // rebuilt on the next EnterPlay.
  void MarkCollisionDirty() { motionDirty_=true; collisionDirty_ = collisionWireDirty_ = true; }
  // Collision as the level is now, for a tool that asks where the ground is while nothing plays.
  void UpdateCollision() { if (collisionDirty_) RebuildPhysics(); }

  // All tool layers (the live editor calls the panel hooks through it).
  ToolLayer* Tools() { return tools_.get(); }

  const GpuMesh& PrimitiveMesh(PrimitiveShape shape) const { return primitives_[static_cast<size_t>(shape)]; }
  MeshData PrimitiveMeshData(PrimitiveShape shape) const;
  // Emit shared GPU ranges only. Decorative meshes never become bake owners.
  void DecorationDraws(std::vector<DrawItem>& items,DrawItem item,const std::string& model) {
    item.staticImport=true;
    item.staticSurface=false;
    item.castShadows=false;
    ModelDraws(items,item,model);
  }

  // The 3D view: a rectangle of the window in pixels (x, y, w, h). The whole
  // window in Play mode; in Edit mode the editor's central dock area.
  glm::vec4 viewRect{0.0f};
  void SetViewRect(const glm::vec4& rect) { if (!options.hideUi) viewRect = rect; }
  void SetCameraView(CameraView projection);
  void FrameOrtho(glm::vec3 lo, glm::vec3 hi);
  void NavigateOrtho(bool overViewport);
  // Cursor ray in world space from the current camera.
  void CursorRay(glm::vec3& origin, glm::vec3& dir) const;
  void RayAtPixels(const glm::vec2& pixels, glm::vec3& origin, glm::vec3& dir) const;
  // Where placement aims: the Shift+A spot while its menu placed something, else the cursor.
  void PlacementRay(glm::vec3& origin, glm::vec3& dir) const;
  glm::vec2 ViewportPixels() const;  // size of the 3D view
  glm::mat4 ViewProjection() const;
  // A world point in window pixels (inside the view rectangle); false behind the camera.
  bool WorldToPixels(const glm::vec3& p, glm::vec2& out) const;
  bool CursorInView() const;

  // Editor commands from buttons and keys, seen by every tool layer during the
  // next frame. The app itself undoes and enters Play.
  enum Command : uint32_t { kCmdUndo = 1, kCmdRedo = 2, kCmdPlay = 4, kCmdSaveAs = 8 };
  void Request(Command c) { pendingCommands_ |= c; }
  bool Requested(Command c) const { return (commands_ & c) != 0; }

  // The open documents of every tool layer. Valid during this call's frame.
  std::vector<Document> Documents();
  // Ctrl+S, the toolbar and the menu: saves them all, as soon as nothing is
  // being typed or dragged. Not a command, so no layer can answer it for the others.
  void RequestSave() { saveRequested_ = true; }
  // Saves them now, or those wanted.
  void SaveWork(const DocumentFilter& wanted = {});
  std::vector<std::string> unsaved;  // titles of the documents with unsaved work
  std::vector<std::string> dropped;  // files for the tool Moves: dropped on the window while it is open
  // Asked before unsaved work would be dropped. The live editor draws it.
  LeaveQuestion leave;
  // The window's close button, Alt+F4 and File > Quit. Asks first, except in
  // runs where nobody could answer.
  void RequestQuit();
  bool Quitting() const { return quit_; }
  // Unsaved work kept outside the project, and what an earlier session lost
  // of it, until the user takes it back or lets it go.
  RecoveryStore recovery;
  std::optional<LostWork> lostWork;
  void AnswerLostWork(bool restore) { lostWorkAnswer_ = restore; }

  SDL_Window* window = nullptr;
  Gpu gpu;
  Renderer renderer;
  Physics physics;
  Scene scene;
  // Session-only display filter. Never alter the authored scene, lighting
  // inputs, collision state or the in-game visibility of hidden objects.
  std::set<LevelKey> editorHidden, editorLocked;
  bool EditorRockHidden() const {
    if (mode_!=Mode::Edit || gameView || editorHidden.empty()) return false;
    return editorHidden.lower_bound({LevelKind::Shape,0})!=editorHidden.end();
  }
  bool EditorHidden(LevelKey k) const {
    return mode_==Mode::Edit && !gameView && editorHidden.contains(k);
  }
  // Water a tool is about to put down. It is drawn in the next frame as if it were in the level, and then forgotten.
  std::optional<WaterBody> waterPreview;
  std::string dependencyIssue, previewAsset;
  size_t dependencyKey=0;
  void ResolveModels(bool reload=false);
  // The player actor (assets/player.actor.json), edited in the Player window.
  ActorAsset playerAsset;
  // Why the player is not saved for now, empty: she is. Her own file cannot be read and stays protected, or the level
  // asks for a player whose file cannot be read: then the player from before stays, with her file.
  std::string playerLoadFailure;
  // Loads the player this level asks for (Scene::playerActor) if another one is loaded. After opening a level and undo.
  // A file that cannot be read changes nothing. It is read again when somebody asks for it (`again`), not in every frame.
  void UseLevelPlayer(bool again=false);
  // Another player for this level, empty: the usual one. False: her file cannot be read, and the level is as it was.
  bool ChooseLevelPlayer(const std::string& stem,std::string& error);
  // The level asked for a player whose file cannot be read, and the player from before is still there.
  bool LevelPlayerFailed() const { return playerActorFailed_.has_value(); }
  // The file of the loaded player is there, cannot be read and is not written over.
  bool PlayerFileProtected() const { return !playerFileFailure_.empty(); }
  // Gives that wish up: from now on the level asks for the player that stayed. Nothing is read, nothing is replaced.
  void KeepLevelPlayer();
  // Players and actors whose files another tool has written: their editor takes them over as saved. Also the way to
  // try again after a player file could not be read.
  void ReloadPlayer();
  int actorsReloaded = 0;
  bool playerAssetLoaded = false;  // false: made at start (from the level's old player block or defaults), not saved yet
  PlayerDims Dims() const { return PlayerDimsOf(playerAsset); }
  // Object actors (assets/<name>.actor.json next to the player's), placed in
  // levels as Scene::actors. In Play they run in actorWorld, which works on
  // copies: leaving Play drops them and the level is as it was authored.
  std::vector<ActorAsset> actorAssets;
  // Preserve each asset's original filename, including hand-authored files.
  std::map<std::string,std::string> actorPaths;
  ActorWorld actorWorld;
  WaterField waterField;
  std::vector<WaterTouch> waterTouches;  // of the last step, for sounds and splashes
  const LevelMotion& Motion();
  void UpdatePlay(float dt);  // CPU simulation only, shared with the Play smoke test
  void CollectLights(std::vector<Light>& out,RenderDebug& debug);
  // For scripts: what the editor and the game are doing, as plain values, and whether something is still being made.
  std::map<std::string, std::string> State();
  std::string Working();

  std::string ActorPath(const std::string& actorName) const;
  Camera camera;
  FrameInput input;
  AppOptions options;
  int fpsLimit = 0;
  // Remember the requested device mode independently of --no-vsync
  // and any swapchain fallback. Only explicit editor changes get saved.
  bool preferredVSync=true;
  bool renderPreferencesDirty=false,renderPreferencesFailed=false;
  RenderPreferences CurrentRenderPreferences() const {
    return {preferredVSync,fpsLimit,renderer.quality,renderer.driven.options,renderer.lightDistances,renderer.scale};
  }
  void SaveRenderPreferences();
  std::array<float, 240> frameHistory{};
  int historyIndex = 0;
  float brushMs = 0;
  float frameMs = 0.0f;
  // Editor handles and overlay lines: their pixel sizes are multiplied by
  // this (the user's "Handle size") and the display scale; see Px().
  float handleSize = 1.25f;
  static inline float handlePxScale = 1.0f;  // handleSize x display scale, this frame
  float toolsMs = 0.0f, renderMs = 0.0f;  // CPU time of the last frame's tool update and render submission

  // Shared between tool layers, per frame: a layer that used this frame's
  // click sets clickConsumed so later layers don't also pick. focusOwner is the
  // layer whose selection (and gizmo) is active.
  bool clickConsumed = false;
  const void* focusOwner = nullptr;
  bool actorEditorFocused=false;
  bool LevelShortcuts() const;
  // Viewport toolbar state: view mode, Show flags, snapping (Edit mode).
  bool pointerMode = true;
  ViewportSettings view;
  bool viewportCovered = false; // No performance overlay over a docked editor tab.
  // The file that keeps the panels, empty when this run may not write one. layoutToLoad is read just before the next
  // frame of the user interface: Dear ImGui cannot change its panels in the middle of one.
  std::string PanelFile() const { return options.offscreen ? options.layoutPath : options.iniPath; }
  std::string layoutToLoad;
  // In Play the mouse turns the view. A card of the editor sets it free.
  bool playMouseFree = false;
  void FreePlayMouse(bool free);
  Player& ThePlayer() { return player_; }
  bool gameView = false;  // temporary edit-mode overlay mask, never serialized
  // What the next click places: an id of live/EditTool.h kItems, or empty. "cave.*" belongs to Carver, "scene.*" to the live editor.
  // The owning layer places it on the next click in the view; placeNow
  // places it at once (a tile dropped on the view, a Shift+A pick), at
  // placeAtPixels when that is set (>= 0).
  std::string placing;
  bool placeNow = false;
  glm::vec2 placeAtPixels{-1.0f};
  // Sky light in the cave (made by the cave tools; null: everything sees the sky).
  std::shared_ptr<const SkyVolume> skyVolume;
  std::shared_ptr<const SkyVolume> surfelPreview;
  float indirectGain = 1.f;
  std::string probeCacheReport;
  bool tileCheckReady=false, tileCheckFailed=false;
  int tileViewMode=0;
  std::shared_ptr<const SkyVolume> tileView;
  int surfaceDiagnostic = 0;
  bool includeProbeSky = true;
  // A tool window to open and bring forward on the next frame, by its title
  // ("Player"); the layer that owns it clears it.
  std::string showWindow;
  // Which tool made each undo step, in order (kCmdUndo / kCmdRedo use it).
  UndoOrder undo;
  // Set at start when a stray levels/ folder sits next to the executable
  // (saved there by an older build run from build/<cfg>/bin).
  std::string strayLevels;
  // Why SDL's renderer draws although nobody asked for it: Vulkan could not start. For the status bar, empty otherwise.
  std::string rendererNotice;
  // Why Init gave up, in words for a person. Empty when it said nothing.
  std::string startError;

private:
  void HandleEvent(const SDL_Event& e);
  bool Attended() const;
  bool Dragging();
  void UpdateWork();
  void SaveShortcuts();
  bool quit_ = false;
  bool saveRequested_ = false;
  bool leftOnPurpose_ = false;       // nothing unsaved was left, or the user gave it up
  bool toolsStarted_ = false;
  double nextLook_ = 0.0;            // when `unsaved` and the copies are brought up to date again
  std::string searchedFor_;          // the level lost work was last looked for with
  std::optional<bool> lostWorkAnswer_;
  void BeginIm3dFrame(float dt);
  void SyncGizmoCamera();
  glm::vec2 orthoPanStart_{0};
  bool orthoPanning_=false;
  void RebuildPhysics();
  void UpdatePeaks();
  struct {
    std::string file, failure;  // read, or being read
    std::future<std::shared_ptr<peaks::Peaks>> read;
    std::shared_ptr<const peaks::Peaks> shown;
    bool keepsPlace = true;     // false: the place comes from the file as well (--peaks)
  } peaks_;
  void CollectStaticMeshes(std::vector<StaticMesh>& meshes, bool reuse=false);
  // Edit-mode view mode and Show flags applied to this frame's draw list and render settings.
  void ApplyView(std::vector<DrawItem>& items, RenderDebug& debug);
  bool CheckCulling(const std::function<void(const Camera&)>& draw);
  // Placed actors as runtime draw items: probe-lit, outside the static surface cache.
  void AddActorDrawItems(std::vector<DrawItem>& items);
  bool startStands_ = false;
  void AddPlants(std::vector<DrawItem>& items, int frame);

  std::vector<ActorDraw> actorDraws_;  // reused each frame
  std::unique_ptr<ToolLayer> tools_;
  std::unique_ptr<RuntimeTerrain> terrain_;
  Mode mode_ = Mode::Play;
  LevelMotion editMotion_;
  bool motionDirty_=true;
  bool collisionDirty_ = true;
  bool collisionWireDirty_ = true;
  GpuMesh collisionWire_;  // Show > Collision: all static collision as one line mesh
  std::shared_ptr<const WorldGeometry> uploadedGeometry_;
  std::map<uint32_t, GpuMesh> brushMeshes_;
  struct BakedBrush {
    std::shared_ptr<const MeshData> surface;
    GpuMesh mesh;
    bool used=false;
  };
  std::map<uint32_t, BakedBrush> bakedBrushes_;
  void SyncBrushMeshes();
  std::map<std::string,GpuMesh> modelMeshes_;
  float animationTime_=0;
  // A body with bones, once for every model, and what is on screen of it.
  struct BodyModel {
    std::vector<SkinLevel> levels;
    std::vector<JointBox> boxes;
    bool nearOnly=false; // made for the window People, without simpler copies
    std::vector<std::shared_ptr<const SkinPoints>> points; // of every level, on the graphics card when first drawn
  };
  std::map<std::string,BodyModel> bodies_; // by revision
  struct PosedModel {
    GpuMesh mesh;
    int level=-1;
    bool used=false,bent=false;
    float sampledAt=0;
    JointPose lastPose;
  };
  std::map<std::string,PosedModel> poses_;
  int bodiesStill_=0;      // that found no room on the graphics card this frame
  bool toldStill_=false;
  float PixelsPerMetre(glm::vec3 at) const; // that the camera sees there
  bool PeopleMove() const {return mode_==Mode::Play || showroom || view.peopleMove;}
  std::string playerActorSeen_;                   // the wish of the level that was last answered
  std::optional<std::string> playerActorFailed_;  // the wish whose file could not be read, until it is asked again
  std::string playerFileFailure_;                 // why the file of the loaded player is protected, empty: it is not
  bool TakeLevelPlayer(std::string& error);
  struct Watch { bool on=false,follow=false; glm::vec3 at{}; glm::vec2 look{}; } watch_;  // script actions watch and follow
  void SyncModels();
  void ModelDraws(std::vector<DrawItem>& items,DrawItem item,const std::string& model,const Object* placed=nullptr,const JointPose* pose=nullptr,uint32_t seed=0);
  std::array<GpuMesh, 4> primitives_{};
  void BeginPlay(bool dark);
  void EndPlay();
  void PlayKeys();
  PlaySpot playStart_;
  bool paused_ = false, stepOnce_ = false;
  int restarts_ = 0;
  float stepHeld_ = 0.0f;         // seconds the step key is down
  float lowestCollision_ = 1e30f;
  float playYaw_ = 0.0f, playPitch_ = 0.0f;
  bool hasCharacter_ = false;
  Player player_;
  glm::vec3 editStartCamera_{0.0f};
  uint32_t commands_ = 0, pendingCommands_ = 0;
};

inline ToolLayer* ToolStack::Alone(App& app) const { return app.Showing() ? app.showroom->owner : nullptr; }

inline bool ToolStack::RaycastSurface(App& app, const glm::vec3& ro, const glm::vec3& rd, float& t)
{
  float best = 1e30f, tl = 0.0f;
  bool hit = app.RaycastPeaks(ro, rd, tl);
  if (hit) best = tl;
  for (auto& l : layers_)
    if (l->RaycastSurface(app, ro, rd, tl) && tl < best) {
      best = tl;
      hit = true;
    }
  if (hit) t = best;
  return hit;
}

// A handle/overlay size in pixels, scaled for the display and the user's handle size.
inline float Px(float px) { return px * App::handlePxScale; }

}  // namespace cave
