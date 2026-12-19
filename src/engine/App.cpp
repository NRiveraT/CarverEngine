#include "App.h"
#include <engine/scene/ModelUse.h>

#include <game/Player.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <filesystem>

namespace cave {

bool FrameInput::KeyDown(SDL_Scancode sc) const
{
  int count = 0;
  const bool* state = SDL_GetKeyboardState(&count);
  return (sc < count && state[sc]) || forced[sc];
}

bool App::Init(const AppOptions& opts, std::unique_ptr<ToolLayer> tools)
{
  options = opts;
  tools_ = std::move(tools);

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_Log("SDL_Init failed: %s", SDL_GetError());
    return false;
  }
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (options.offscreen) flags |= SDL_WINDOW_HIDDEN;
  window = SDL_CreateWindow("CarverEngine", 1600, 900, flags);
  if (!window || !gpu.Init(window, options.gpuDebug, !options.noVsync)) return false;
  const auto props = SDL_GetGPUDeviceProperties(gpu.Device());
  const char* name = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_NAME_STRING, "");
  if (!gpu.memory.Init(name, options.exitAfterFrames > 0) || !renderer.Init(gpu)) return false;
  renderer.SetOffscreen(options.offscreen);

  // ImGui with the SDL3 platform and SDL GPU renderer backends.
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  if (!options.iniPath.empty()) io.IniFilename = options.iniPath.c_str();  // the same layout whatever the current directory
  if (options.offscreen) io.IniFilename = nullptr;  // automated runs leave the user's panel layout alone
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
  ImGui::StyleColorsDark();
  // A TrueType font so text stays crisp at any DPI (ImGui 1.92 rasterises at
  // the scaled size); the built-in bitmap font is the fallback.
  const char* uiFont = "C:/Windows/Fonts/segoeui.ttf";
  if (std::filesystem::exists(uiFont)) io.Fonts->AddFontFromFileTTF(uiFont, 16.0f);
  if (tools_) tools_->SetupImGui(*this);
  const float dpi = SDL_GetWindowDisplayScale(window);
  if (dpi > 0.0f && dpi != 1.0f) {
    ImGui::GetStyle().ScaleAllSizes(dpi);
    ImGui::GetStyle().FontScaleDpi = dpi;
  }
  if (!ImGui_ImplSDL3_InitForSDLGPU(window)) return false;
  ImGui_ImplSDLGPU3_InitInfo ii{};
  ii.Device = gpu.Device();
  ii.ColorTargetFormat = gpu.SwapchainFormat();
  if (!ImGui_ImplSDLGPU3_Init(&ii)) return false;

  for (size_t i = 0; i < primitives_.size(); ++i)
    primitives_[i] = gpu.CreateMesh(MakePrimitive(static_cast<PrimitiveShape>(i)));

  if (gpu.UploadFailed() || !physics.Init()) return false;

  SDL_Log("Scene: %s", options.scenePath.c_str());
  std::string error;
  if (std::filesystem::exists(options.scenePath)) {
    if (!LoadScene(options.scenePath, scene, &error)) {
      SDL_Log("Failed to load %s: %s. Using the default scene.", options.scenePath.c_str(), error.c_str());
      scene = MakeDefaultScene();
    }
  } else {
    scene = MakeDefaultScene();
  }
  SDL_Log("Player: %s", options.playerPath.c_str());
  if (std::filesystem::exists(options.playerPath)) {
    playerAssetLoaded = LoadActor(options.playerPath, playerAsset, &error);
    if (playerAssetLoaded && playerAsset.kind!=ActorKind::Player) {
      playerAssetLoaded=false;
      error="Expected a player asset";
    }
    if (!playerAssetLoaded) {
      playerLoadFailure=error;
      SDL_Log("Save blocked for unreadable player file. Repair the original and reopen the editor.");
    }
    if (!playerAssetLoaded) SDL_Log("Failed to load %s: %s. Using the default player.", options.playerPath.c_str(), error.c_str());
    else if (const int added = AddMissingBindings(playerAsset)) SDL_Log("Player: %d new actions given their default keys", added);
  }
  if (!playerAssetLoaded) {
    playerAsset = MakeDefaultPlayer(scene.legacyPlayer);
    SDL_Log("Player: %s; it is written on the next save.",
            scene.legacyPlayer.is_object() ? "made from this level's old player settings" : "default player");
  }
  LoadActorAssets();
  camera.position = scene.playerStart + glm::vec3(0, Dims().eyeHeight, 0);
  // Keys held for automated Play runs: "W,Left Shift".
  for (size_t start = 0; start < options.playKeys.size();) {
    const size_t comma = options.playKeys.find(',', start);
    const std::string name = options.playKeys.substr(start, comma - start);
    const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    if (sc != SDL_SCANCODE_UNKNOWN) input.forced.set(sc);
    else SDL_Log("--play-keys: unknown key %s", name.c_str());
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  if (options.hasCamera) {
    camera.position = options.cameraPos;
    camera.yawDeg = options.cameraYawPitch.x;
    camera.pitchDeg = options.cameraYawPitch.y;
  }

  if (tools_ && !options.startInPlay) EnterEdit();
  else EnterPlay();
  return true;
}

void App::Shutdown()
{
  if (!window) return;
  if (mode_ == Mode::Play) {
    player_.EndPlay();
    actorWorld.End();
  }
  if (gpu.Device()) SDL_WaitForGPUIdle(gpu.Device());
  tools_.reset();
  gpu.DestroyMesh(collisionWire_);
  physics.Shutdown();
  for (auto& [id, entry] : brushMeshes_) gpu.DestroyMesh(entry);
  for (auto& [key, entry] : modelMeshes_) gpu.DestroyMesh(entry);
  modelMeshes_.clear();
  for (GpuMesh& m : primitives_) gpu.DestroyMesh(m);
  if (ImGui::GetCurrentContext()) {
    if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplSDLGPU3_Shutdown();
    if (ImGui::GetIO().BackendPlatformUserData) ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
  }
  renderer.Shutdown();
  gpu.Shutdown();
  SDL_DestroyWindow(window);
  window = nullptr;
  SDL_Quit();
}

MeshData App::PrimitiveMeshData(PrimitiveShape shape) const { return MakePrimitive(shape); }

std::string App::ActorPath(const std::string& actorName) const
{
  if (auto it = actorPaths.find(actorName); it != actorPaths.end()) return it->second;
  return (std::filesystem::path(options.playerPath).parent_path() / (ActorFileStem(actorName) + ".actor.json")).string();
}

// Every object actor next to the player's file. The player's own file, files
// that fail to load and a second actor with a name already taken are skipped.
void App::LoadActorAssets()
{
  constexpr size_t kMaxAssets = 256;
  const std::string suffix = ".actor.json";
  const std::filesystem::path player(options.playerPath);
  std::error_code ec;
  std::vector<std::filesystem::path> files;
  for (std::filesystem::directory_iterator it(player.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
    const std::string file = it->path().filename().string();
    const bool actorFile = file.size() > suffix.size() && file.compare(file.size() - suffix.size(), suffix.size(), suffix) == 0;
    if (actorFile && it->path().filename() != player.filename()) files.push_back(it->path());
  }
  std::sort(files.begin(), files.end());  // the same order on every run
  for (const auto& file : files) {
    if (actorAssets.size() >= kMaxAssets) { SDL_Log("Actor file limit reached at %s",file.string().c_str()); break; }
    ActorAsset asset;
    std::string error;
    if (!LoadActor(file.string(), asset, &error)) {
      SDL_Log("Actor %s: %s", file.string().c_str(), error.c_str());
      continue;
    }
    if (asset.kind != ActorKind::Object || FindActorAsset(actorAssets, asset.name)) {
      SDL_Log("Skipped duplicate or incompatible actor %s",file.string().c_str());
      continue;
    }
    AddMissingBindings(asset);
    actorPaths[asset.name] = file.string();
    actorAssets.push_back(std::move(asset));
  }
  SDL_Log("Actors: %d object actor asset(s), %d placed in this level", static_cast<int>(actorAssets.size()),
          static_cast<int>(scene.actors.size()));
}

void App::AddActorDrawItems(std::vector<DrawItem>& items)
{
  actorDraws_.clear();
  if (actorWorld.Running()) {
    if (player_.Attachments().visible)
      AppendActorDraws(player_.Logic().Running() ? player_.Attachments().asset : playerAsset,ToMatrix(player_.AttachmentRoot(*this)),0,actorDraws_);
    actorWorld.Collect(actorDraws_);  // Play: where the movers and rules have put them
  } else {
    for (const ActorInstance& placed : scene.actors) {  // Edit: as authored
      const ActorAsset* asset = placed.enabled ? FindActorAsset(actorAssets, placed.asset) : nullptr;
      if (asset) AppendActorDraws(*asset, ToMatrix(placed.transform), placed.id, actorDraws_);
    }
  }
  for (const ActorDraw& draw : actorDraws_) {
    DrawItem item;
    item.mesh = &PrimitiveMesh(draw.shape);
    item.model = draw.model;
    item.albedo = draw.albedo;
    item.materialName = draw.material;
    item.primitive = int(draw.shape);
    item.grid = false;
    // Not a static surface: no surface-cache lookup (it would show the baked
    // lighting of wherever the actor is passing), the probe volume instead.
    item.staticSurface = false;
    item.surfaceOwner = 0;
    if (!draw.modelAsset.empty()) ModelDraws(items,item,draw.modelAsset);
    else items.push_back(item);
  }
}

void App::SyncModels()
{
  // Share one pair of buffers per content revision, including actor instances.
  std::map<std::string,const MeshData*> requested;
  for (const auto& model : scene.models)
    if (const auto* mesh=model.Geometry()) requested.emplace(model.revision,mesh);
  for (auto i=modelMeshes_.begin();i!=modelMeshes_.end();) {
    if (requested.contains(i->first)) { ++i; continue; }
    gpu.DestroyMesh(i->second);
    i=modelMeshes_.erase(i);
  }
  std::vector<const MeshData*> pending;
  std::vector<std::string> keys;
  for (auto& [key,mesh]:requested) if (!modelMeshes_.contains(key)) {
    pending.push_back(mesh);
    keys.push_back(key);
  }
  if (!pending.empty() && !gpu.UploadFailed()) {
    auto uploaded=gpu.CreateMeshes(pending);
    for (size_t i=0;i<keys.size();++i) modelMeshes_.emplace(keys[i],uploaded[i]);
  }
}

void App::ModelDraws(std::vector<DrawItem>& items,DrawItem item,const std::string& model,const Object* placed)
{
  const auto* asset=FindModel(scene,model);
  if (!asset || !asset->Geometry()) return;
  auto it=modelMeshes_.find(asset->revision);
  if (it==modelMeshes_.end() || !it->second.indexCount) return;
  item.mesh=&it->second;
  item.projection=Projection::Authored;
  const auto overrideName=item.materialName;
  for (const auto& slot:asset->slots) {
    if (!slot.count) continue;
    if (slot.count>item.mesh->indexCount-item.firstIndex) break;
    item.materialName=placed ? placed->SlotName(slot.key,slot.material) :
      (overrideName.empty() ? slot.material : overrideName);
    item.rangeCount=slot.count;
    item.hasSlotBounds=slot.lo!=slot.hi;
    item.slotMin=slot.lo;
    item.slotMax=slot.hi;
    items.push_back(item);
    item.firstIndex+=slot.count;
  }
}

void App::SyncBrushMeshes()
{
  auto geometry = scene.Geometry();
  if (geometry == uploadedGeometry_) return;
  for (auto it = brushMeshes_.begin(); it != brushMeshes_.end();) {
    const auto id = it->first;
    if (uploadedGeometry_ && geometry->surfaces.contains(id) &&
        geometry->surfaces.at(id) == uploadedGeometry_->surfaces.at(id)) {
      ++it;
    } else {
      gpu.DestroyMesh(it->second);
      it = brushMeshes_.erase(it);
    }
  }
  std::vector<const MeshData*> data;
  std::vector<uint32_t> ids;
  for (const auto& [id, surface] : geometry->surfaces) {
    if (brushMeshes_.contains(id) || surface->indices.empty()) continue;
    data.push_back(surface.get());
    ids.push_back(id);
  }
  if (!data.empty()) {
    const auto meshes = gpu.CreateMeshes(data,true);
    for (size_t i = 0; i < ids.size(); ++i) brushMeshes_[ids[i]] = meshes[i];
  }
  uploadedGeometry_ = geometry;
}

void App::CollectStaticMeshes(std::vector<StaticMesh>& meshes)
{
  const auto geometry = scene.Geometry();
  for (const Object& o : scene.objects) {
    if (!o.collides) continue;
    const bool standalone = o.brushType == BrushType::Standalone;
    if (!standalone && !geometry->surfaces.contains(o.id)) continue;
    if (standalone && !o.model.empty()) {
      StaticMesh collision;
      if (ModelCollision(scene,o,collision)) meshes.push_back(std::move(collision));
      continue;
    }
    const auto& data = standalone ? UnitMesh(o.shape) : *geometry->surfaces.at(o.id);
    if (data.indices.empty()) continue;
    const auto m = standalone ? ToMatrix(o.transform) : glm::mat4(1);
    StaticMesh sm;
    sm.positions.reserve(data.vertices.size());
    for (const Vertex& v : data.vertices) sm.positions.push_back(glm::vec3(m * glm::vec4(v.position, 1.0f)));
    sm.indices = data.indices;
    meshes.push_back(std::move(sm));
  }
  if (tools_) tools_->AddStaticMeshes(*this, meshes);
}

void App::RebuildPhysics()
{
  std::vector<StaticMesh> meshes;
  CollectStaticMeshes(meshes);
  physics.SetStaticMeshes(meshes);
  collisionDirty_ = false;
}

void App::ApplyView(std::vector<DrawItem>& items, RenderDebug& debug)
{
  debug = {};
  debug.grid = mode_==Mode::Edit && tools_ && !gameView && view.show.grid;
  if (mode_ != Mode::Edit || !tools_) return;
  if (gameView) { debug.grid = false; return; }
  debug.shadowDiagnostic = view.mode == ViewMode::SunContact ? 4 :
                           view.mode == ViewMode::SunDepthGap ? 5 :
                           view.mode == ViewMode::FaceSides ? 6 : 0;
  debug.rawSunShadow = view.mode == ViewMode::RawSunShadow;
  debug.bakedSun = view.mode == ViewMode::BakedSun;
  debug.sunVisibility = view.mode == ViewMode::SunVisibility;
  debug.skyVisibility = view.mode == ViewMode::SkyVisibility;
  debug.surfelLighting = view.mode == ViewMode::SurfelLighting;
  debug.probeLighting = view.mode == ViewMode::ProbeLighting;
  debug.surfaceDiagnostic = surfaceDiagnostic;
  debug.includeProbeSky = includeProbeSky;
  debug.indirectGain = indirectGain;

  const size_t solid = items.size();
  switch (view.mode) {
  case ViewMode::Unlit:
    for (DrawItem& i : items)
      if (!i.wireframe) i.unlit = true;
    break;
  case ViewMode::Wireframe:
    for (DrawItem& i : items)
      if (!i.wireframe) {
        i.wireframe = i.unlit = true;
        i.grid = false;
        i.albedo = glm::mix(i.albedo, glm::vec3(1.0f), 0.35f);
      }
    break;
  case ViewMode::LitWireframe:
    for (size_t k = 0; k < solid; ++k)
      if (!items[k].wireframe) {
        DrawItem w = items[k];
        w.wireframe = w.unlit = true;
        w.grid = false;
        w.albedo = glm::vec3(0.15f, 0.9f, 0.35f);
        items.push_back(w);
      }
    break;
  default: break;
  }

  // Show > Collision: what the player collides with, as lines (rebuilt when collision changes).
  if (view.show.collision) {
    if (collisionWireDirty_ || !collisionWire_.indexCount) {
      std::vector<StaticMesh> meshes;
      CollectStaticMeshes(meshes);
      MeshData all;
      for (const StaticMesh& m : meshes) {
        const uint32_t base = static_cast<uint32_t>(all.vertices.size());
        for (const glm::vec3& p : m.positions) all.vertices.push_back({p, glm::vec3(0, 1, 0)});
        for (uint32_t i : m.indices) all.indices.push_back(base + i);
      }
      gpu.DestroyMesh(collisionWire_);
      if (!all.indices.empty()) collisionWire_ = gpu.CreateMesh(all);
      collisionWireDirty_ = false;
    }
    if (collisionWire_.indexCount) {
      DrawItem w;
      w.mesh = &collisionWire_;
      w.wireframe = w.unlit = true;
      w.grid = false;
      w.albedo = glm::vec3(0.2f, 0.95f, 0.95f);
      items.push_back(w);
    }
  }
}

void App::EnterPlay()
{
  if (collisionDirty_) RebuildPhysics();
  // Resume where the player was if the editor camera didn't move; otherwise
  // play from the camera ("play from here"). The character is recreated so
  // capsule settings edited in the inspector take effect.
  const bool cameraMoved = glm::distance(camera.position, editStartCamera_) > 0.01f;
  const PlayerDims dims = Dims();
  const glm::vec3 feet = (!hasCharacter_ || cameraMoved) ? camera.position - glm::vec3(0, dims.eyeHeight, 0)
                                                         : physics.CharacterFeet();
  if (!hasCharacter_ || cameraMoved) {
    playYaw_ = camera.yawDeg;
    playPitch_ = camera.pitchDeg;
  }
  physics.CreateCharacter(dims, feet);
  player_.Reset(feet);
  hasCharacter_ = true;
  LogicContext start;
  start.hasPlayer = true;
  start.playerPosition = feet;
  start.objects = &scene.objects;
  actorWorld.Begin(scene.actors, actorAssets,start);  // always from the authored state
  actorWorld.CollectBoxes(actorBoxes_);
  physics.SyncBoxes(actorBoxes_);
  mode_ = Mode::Play;
  if (!options.offscreen) SDL_SetWindowRelativeMouseMode(window, true);
}

void App::EnterEdit()
{
  mode_ = Mode::Edit;
  player_.EndPlay();
  physics.SyncBoxes({});
  actorWorld.End();  // runtime copies only: the placed actors were never changed
  editStartCamera_ = camera.position;
  if (!options.offscreen) SDL_SetWindowRelativeMouseMode(window, false);
}

glm::vec2 App::ViewportPixels() const { return {std::max(viewRect.z, 1.0f), std::max(viewRect.w, 1.0f)}; }

bool App::WorldToPixels(const glm::vec3& p, glm::vec2& out) const
{
  const glm::vec4 clip = ViewProjection() * glm::vec4(p, 1.0f);
  if (clip.w <= 0.0f) return false;
  const glm::vec2 ndc = glm::vec2(clip) / clip.w;
  const glm::vec2 vp = ViewportPixels();
  out = glm::vec2(viewRect.x + (ndc.x * 0.5f + 0.5f) * vp.x, viewRect.y + (0.5f - ndc.y * 0.5f) * vp.y);
  return true;
}

bool App::CursorInView() const
{
  const glm::vec2 m = input.mousePixels;
  return m.x >= viewRect.x && m.y >= viewRect.y && m.x < viewRect.x + viewRect.z && m.y < viewRect.y + viewRect.w;
}

glm::mat4 App::ViewProjection() const
{
  const glm::vec2 vp = ViewportPixels();
  return camera.Projection(vp.x / vp.y) * camera.View();
}

void App::CursorRay(glm::vec3& origin, glm::vec3& dir) const { RayAtPixels(input.mousePixels, origin, dir); }

void App::PlacementRay(glm::vec3& origin, glm::vec3& dir) const
{
  RayAtPixels(placeAtPixels.x >= 0.0f ? placeAtPixels : input.mousePixels, origin, dir);
}

void App::RayAtPixels(const glm::vec2& pixels, glm::vec3& origin, glm::vec3& dir) const
{
  const glm::vec2 vp = ViewportPixels();
  const glm::vec2 m = pixels - glm::vec2(viewRect.x, viewRect.y);
  const glm::vec2 ndc = glm::vec2(m.x / vp.x * 2.0f - 1.0f, 1.0f - m.y / vp.y * 2.0f);
  const glm::mat4 proj = camera.Projection(vp.x / vp.y);
  glm::vec3 d(ndc.x / proj[0][0], ndc.y / proj[1][1], -1.0f);
  const glm::mat4 world = glm::inverse(camera.View());
  origin = camera.position;
  dir = glm::normalize(glm::vec3(world * glm::vec4(glm::normalize(d), 0.0f)));
}

void App::BeginIm3dFrame(float dt)
{
  Im3d::AppData& ad = Im3d::GetAppData();
  const glm::vec2 vp = ViewportPixels();
  ad.m_deltaTime = dt;
  ad.m_viewportSize = Im3d::Vec2(vp.x, vp.y);
  ad.m_viewOrigin = Im3d::Vec3(camera.position.x, camera.position.y, camera.position.z);
  const glm::vec3 f = camera.Forward();
  ad.m_viewDirection = Im3d::Vec3(f.x, f.y, f.z);
  ad.m_worldUp = Im3d::Vec3(0, 1, 0);
  ad.m_projOrtho = false;
  ad.m_projScaleY = std::tan(glm::radians(camera.fovDeg) * 0.5f) * 2.0f;
  glm::vec3 ro, rd;
  CursorRay(ro, rd);
  ad.m_cursorRayOrigin = Im3d::Vec3(ro.x, ro.y, ro.z);
  ad.m_cursorRayDirection = Im3d::Vec3(rd.x, rd.y, rd.z);

  const bool editing = mode_ == Mode::Edit;
  const ImGuiIO& io = ImGui::GetIO();
  const SDL_MouseButtonFlags buttons = SDL_GetMouseState(nullptr, nullptr);
  ad.m_keyDown[Im3d::Mouse_Left] = editing && (buttons & SDL_BUTTON_LMASK) && !io.WantCaptureMouse;
  const bool keys = editing && !actorEditorFocused && !io.WantCaptureKeyboard && !(buttons & SDL_BUTTON_RMASK);
  if (keys && !io.KeyCtrl && !io.KeyAlt) {
    if (input.KeyDown(SDL_SCANCODE_Q)) pointerMode = true;
    if (input.KeyDown(SDL_SCANCODE_W) || input.KeyDown(SDL_SCANCODE_E) || input.KeyDown(SDL_SCANCODE_R))
      pointerMode = false;
  }
  ad.m_keyDown[Im3d::Key_T] = keys && input.KeyDown(SDL_SCANCODE_W);  // translate
  ad.m_keyDown[Im3d::Key_R] = keys && input.KeyDown(SDL_SCANCODE_E);  // rotate
  ad.m_keyDown[Im3d::Key_S] = keys && input.KeyDown(SDL_SCANCODE_R);  // scale
  ad.m_keyDown[Im3d::Key_L] = keys && input.KeyDown(SDL_SCANCODE_L);  // local/world
  const bool ctrl = input.KeyDown(SDL_SCANCODE_LCTRL) || input.KeyDown(SDL_SCANCODE_RCTRL);
  const bool snap = view.snap != ctrl;  // Ctrl inverts the toolbar's snap toggle
  ad.m_snapTranslation = snap ? view.snapMove : 0.0f;
  ad.m_snapRotation = snap ? glm::radians(view.snapRotateDeg) : 0.0f;
  ad.m_snapScale = snap ? view.snapScale : 0.0f;
  handlePxScale = std::max(handleSize, 0.25f) * SDL_GetWindowDisplayScale(window);
  Im3d::GetContext().m_gizmoLocal = view.gizmoLocal;
  Im3d::NewFrame();
  view.gizmoLocal = Im3d::GetContext().m_gizmoLocal;  // L toggles it
  // Gizmo size and line thickness (im3d's defaults are 64 and 5 pixels).
  Im3d::GetContext().m_gizmoHeightPixels = Px(64.0f);
  Im3d::GetContext().m_gizmoSizePixels = Px(5.0f);
}

void App::UpdatePlay(float dt)
{
  // Collision that changed during Play (the cave finishing its first build
  // after --play, a hot reload) is picked up here; the character is kept.
  if (collisionDirty_) RebuildPhysics();
  const PlayerCamera* cam = Find<PlayerCamera>(player_.Logic().Running() ? player_.Attachments().asset : playerAsset);
  const float sens = cam ? cam->mouseSensitivity : 0.12f;
  const float dy = cam && cam->invertY ? -input.mouseDelta.y : input.mouseDelta.y;
  playYaw_ -= input.mouseDelta.x * sens;
  playPitch_ = glm::clamp(playPitch_ - dy * sens, -89.0f, 89.0f);
  camera.yawDeg = playYaw_;
  camera.pitchDeg = playPitch_;
  player_.Update(*this, dt);
  player_.DrawHud(*this);
  LogicContext context;
  context.objects = &scene.objects;
  context.hasPlayer = hasCharacter_;
  context.playerPosition = physics.CharacterFeet();
  context.pressed = [this](const ActorAsset& actor, const std::string& action) { return ActionPressed(*this, actor.input, action); };
  context.height=physics.CharacterHeight();
  context.radius=Dims().radius;
  context.interactPressed=ActionPressed(*this,playerAsset.input,"Interact");
  context.interactReleased=!ActionDown(*this,playerAsset.input,"Interact");
  actorWorld.Step(dt, context);
  actorWorld.CollectBoxes(actorBoxes_);
  physics.SyncBoxes(actorBoxes_);
}

void App::Run()
{
  uint64_t last = SDL_GetPerformanceCounter();
  int frame = 0;
  double measuredMs = 0.0;
  int measuredFrames = 0;
  while (!quit) {
    if (!gpu.memory.Sample()) break;
    // Input.
    input.mouseDelta = glm::vec2(0.0f);
    input.wheel = 0.0f;
    input.pressed.reset();
    input.mousePressed.reset();
    clickConsumed = false;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      // Offscreen runs take no keyboard or mouse input at all.
      if (options.offscreen && e.type != SDL_EVENT_QUIT && e.type != SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) continue;
      ImGui_ImplSDL3_ProcessEvent(&e);
      if (e.type == SDL_EVENT_QUIT) quit = true;
      if (e.type == SDL_EVENT_MOUSE_MOTION) input.mouseDelta += glm::vec2(e.motion.xrel, e.motion.yrel);
      if (e.type == SDL_EVENT_MOUSE_WHEEL) input.wheel += e.wheel.y;
      if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) input.pressed.set(e.key.scancode);
      if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button < input.mousePressed.size()) input.mousePressed.set(e.button.button);
      if (tools_) tools_->OnEvent(*this, e);
    }
    {
      float mx = 0, my = 0;
      SDL_GetMouseState(&mx, &my);
      int ww = 1, wh = 1, pw = 1, ph = 1;
      SDL_GetWindowSize(window, &ww, &wh);
      SDL_GetWindowSizeInPixels(window, &pw, &ph);
      input.mousePixels = glm::vec2(mx * pw / static_cast<float>(ww), my * ph / static_cast<float>(wh));
      // The 3D view: the whole window unless the editor (Edit mode, UI shown)
      // has set its dock area; always inside the window.
      const glm::vec4 full(0.0f, 0.0f, static_cast<float>(std::max(pw, 1)), static_cast<float>(std::max(ph, 1)));
      if (mode_ == Mode::Play || !tools_ || options.hideUi || viewRect.z < 1.0f || viewRect.w < 1.0f) viewRect = full;
      viewRect.x = std::clamp(viewRect.x, 0.0f, full.z - 1.0f);
      viewRect.y = std::clamp(viewRect.y, 0.0f, full.w - 1.0f);
      viewRect.z = std::clamp(viewRect.z, 1.0f, full.z - viewRect.x);
      viewRect.w = std::clamp(viewRect.w, 1.0f, full.w - viewRect.y);
    }
    commands_ = pendingCommands_;
    pendingCommands_ = 0;
    if (Requested(kCmdPlay) && mode_ == Mode::Edit) EnterPlay();
    if (mode_ == Mode::Edit) {
      // One undo order across tools: the most recent step, whoever made it.
      // A step whose tool can no longer undo it (history trimmed) is skipped.
      if (Requested(kCmdUndo))
        while (undo.NextUndo() && !undo.PopUndo().owner->Undo(*this)) {}
      if (Requested(kCmdRedo))
        while (undo.NextRedo() && !undo.PopRedo().owner->Redo(*this)) {}
    }

    const int limit = options.exitAfterFrames ? AppOptions::MaxAutomationFps : fpsLimit;
    if (limit > 0) {
      const double elapsed = double(SDL_GetPerformanceCounter() - last) / SDL_GetPerformanceFrequency();
      const double remaining = 1.0 / limit - elapsed;
      if (remaining > 0) SDL_DelayPrecise(uint64_t(remaining * 1e9));
    }
    const uint64_t now = SDL_GetPerformanceCounter();
    const float rawDt = static_cast<float>(now - last) / static_cast<float>(SDL_GetPerformanceFrequency());
    const float dt = std::min(rawDt, 0.1f);
    last = now;
    frameHistory[historyIndex] = rawDt * 1000;
    historyIndex = (historyIndex + 1) % int(frameHistory.size());
    frameMs = frameMs * 0.9f + dt * 1000.0f * 0.1f;
    if (frame >= 30) {  // skip start-up frames
      measuredMs += rawDt * 1000.0;
      ++measuredFrames;
    }

    // Mode switching. F1 toggles Edit/Play when tools exist; Esc frees the mouse in Play.
    if (tools_ && input.Pressed(SDL_SCANCODE_F1)) {
      if (mode_ == Mode::Play) EnterEdit();
      else EnterPlay();
    }
    if (mode_ == Mode::Play && input.Pressed(SDL_SCANCODE_ESCAPE)) {
      if (tools_) EnterEdit();
      else quit = true;
    }

    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    BeginIm3dFrame(dt);

    camera.fovDeg = scene.render.fovDeg;
    if (mode_ == Mode::Play) UpdatePlay(dt);
    const uint64_t toolsStart = SDL_GetPerformanceCounter();
    if (tools_) {
      tools_->BeginFrame(*this);
      tools_->Update(*this, dt);
    }
    const double tickMs = 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency());
    toolsMs = static_cast<float>((SDL_GetPerformanceCounter() - toolsStart) * tickMs);

    Im3d::EndFrame();
    ImGui::Render();

    std::vector<DrawItem> items;
    const auto brushStart = SDL_GetPerformanceCounter();
    SyncBrushMeshes();
    SyncModels();
    brushMs = float((SDL_GetPerformanceCounter() - brushStart) * tickMs);
    items.reserve(scene.objects.size() + 64);
    for (const Object& o : scene.objects) {
      DrawItem item;
      if (o.brushType == BrushType::Standalone) {
        item.mesh = &PrimitiveMesh(o.shape);
        item.model = ToMatrix(o.transform);
      } else {
        const auto brush = brushMeshes_.find(o.id);
        if (brush == brushMeshes_.end()) continue;
        item.mesh = &brush->second;
        item.model = glm::mat4(1);
      }
      item.surfaceOwner = o.id;
      item.staticSurface = true;
      item.albedo = o.albedo.rgb;
      item.materialName = o.material;
      item.primitive = int(o.shape);
      item.projection = o.brushType == BrushType::Standalone ? Projection::Primitive : Projection::Dominant;
      if (o.brushType==BrushType::Standalone && !o.model.empty()) {
        ModelDraws(items,item,o.model,&o);
      } else if (o.brushType!=BrushType::Standalone && o.faceMaterials.Any()) {
        const auto& ranges=uploadedGeometry_->surfaces.at(o.id)->faceCounts;
        for (int f=0;f<6;++f) {
          if (!ranges[f]) continue;
          if (ranges[f]>item.mesh->indexCount-item.firstIndex) break;
          item.rangeCount=ranges[f];
          item.materialName=o.faceMaterials.At(f).empty() ? o.material : o.faceMaterials.At(f);
          items.push_back(item);
          item.firstIndex+=ranges[f];
        }
      } else items.push_back(item);
    }
    AddActorDrawItems(items);
    if (tools_) tools_->AddDrawItems(*this, items);
    if (!options.screenshotPath.empty() && options.exitAfterFrames > 0 && frame + 1 == options.exitAfterFrames)
      renderer.RequestCapture(options.screenshotPath);
    const uint64_t renderStart = SDL_GetPerformanceCounter();
    std::vector<Light> lights;
    if (mode_ == Mode::Play) player_.AddLights(*this, lights);
    const auto playerLights=uint32_t(std::count_if(lights.begin(),lights.end(),[](auto& l){return l.enabled;}));
    // Keep dynamic emitters outside the baked scene-light range.
    if (actorWorld.Running()) {
      for (const auto& actor : actorWorld.Actors())
        if (actor.visible) AppendActorLights(actor.asset,actor.Pose(),&actor.lights,lights);
    } else {
      for (const auto& placed : scene.actors) {
        const auto* asset = placed.enabled ? FindActorAsset(actorAssets,placed.asset) : nullptr;
        if (asset) AppendActorLights(*asset,placed.transform,nullptr,lights);
      }
    }
    const auto enabledCount = [&] {
      return static_cast<uint32_t>(std::count_if(lights.begin(), lights.end(),
          [](const Light& light) { return light.enabled; }));
    };
    const auto sceneBegin = enabledCount();
    lights.insert(lights.end(), scene.lights.begin(), scene.lights.end());
    const auto sceneEnd = enabledCount();
    if (tools_) tools_->AddLights(*this, lights);
    RenderDebug debug;
    ApplyView(items, debug);
    renderer.SetViewRect(viewRect);
    debug.playerLights=playerLights;
    debug.sceneLightBegin = sceneBegin;
    debug.sceneLightEnd = sceneEnd;
    const auto* inspection=mode_==Mode::Edit && tools_ && !gameView ? DiagnosticFor(view.mode) : nullptr;
    renderer.fogView=inspection ? inspection->fog : 0;
    renderer.reflectionView=inspection ? inspection->reflection : 0;
    renderer.driven.options.lightView=inspection ? inspection->light : 0;
    renderer.SetSkyVolume(skyVolume);
    renderer.SetMaterials(scene.materials);
    renderer.SetSurfaceVolume(scene.render.hybridLighting || debug.surfelLighting ? surfelPreview : nullptr);
    if (gpu.UploadFailed()) {
      SDL_Log("GPU mesh upload failed: %s", SDL_GetError());
      break;
    }
    renderer.RenderFrame(camera, scene.render, debug, lights, items, mode_ != Mode::Edit || !gameView, options.hideUi ? nullptr : ImGui::GetDrawData());
    renderMs = static_cast<float>((SDL_GetPerformanceCounter() - renderStart) * tickMs);

    if (renderer.SubmissionFailed()) {
      SDL_Log("Stopping after GPU failure: %s", SDL_GetError());
      break;
    }
    ++frame;
    if (options.exitAfterFrames > 0 && frame >= options.exitAfterFrames) quit = true;
  }
  if (!options.playKeys.empty())
    SDL_Log("Play end camera (m): %.2f %.2f %.2f", camera.position.x, camera.position.y, camera.position.z);
  if (measuredFrames > 0)
    SDL_Log("Average frame: %.2f ms over %d frames (%s); last frame: %u draws, %u triangles, %u culled", measuredMs / measuredFrames,
            measuredFrames, options.noVsync ? "no vsync" : "vsync", renderer.Stats().drawCalls, renderer.Stats().triangles,
            renderer.Stats().culled);
}

}  // namespace cave
