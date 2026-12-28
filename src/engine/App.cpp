#include <game/Fragments.h>
#include "App.h"
#include <engine/scene/MoveLibrary.h>
#include <engine/scene/Motion.h>
#include <game/Person.h>
#include "FrameMeter.h"
#include "GpuPassMeter.h"
#include <engine/scene/ClusterTree.h>
#include <numeric>
#include <functional>
#include <optional>
#include <game/ModelDependencies.h>
#include <engine/scene/AnimBoard.h>
#include <engine/scene/ModelUse.h>

#include <game/Player.h>

#include <SDL3/SDL.h>
#include <engine/GizmoInput.h>
#include <engine/gpu/vk/VulkanGpu.h>
#include <engine/core/Clock.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <limits>
#include <filesystem>
#include <fstream>

namespace cave {

bool FrameInput::KeyDown(SDL_Scancode sc) const
{
  int count = 0;
  const bool* state = SDL_GetKeyboardState(&count);
  return (sc < count && state[sc]) || forced[sc];
}

bool LoadPlayerAsset(const std::string& path, ActorAsset& player, std::string& error)
{
  if (!LoadActor(path, player, &error)) return false;
  if (player.kind!=ActorKind::Player) {
    error=path+": Expected a player asset";
    return false;
  }
  if (const int added=AddMissingBindings(player)) SDL_Log("Player: %d new actions given their default keys", added);
  return true;
}

namespace {
// What is shown while the file of the loaded player cannot be read. The player in memory is not written over it.
std::string ProtectedPlayerText(const std::string& why,const std::string& name)
{
  return "The player file cannot be read and is left as it is: "+why+". "+name+
         " is not saved meanwhile. Repair the file and press Try again.";
}
}

bool App::Init(const AppOptions& opts, std::unique_ptr<ToolLayer> tools, Scene&& initialScene,
               std::unique_ptr<RuntimeTerrain> terrain)
{
  options = opts;
  tools_ = std::move(tools);

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_Log("SDL_Init failed: %s", SDL_GetError());
    return false;
  }
  const auto prefs=RenderPreferences::Load();
  preferredVSync=prefs.vsync;
  if (!options.exitAfterFrames && !options.offscreen) {
    fpsLimit=prefs.fpsLimit;
    options.noVsync|=!preferredVSync;
  }
  renderer.quality=prefs.quality;
  if (options.quality>=0) renderer.quality=options.quality==0 ? RenderQuality::Laptop() : options.quality==1 ? RenderQuality::Balanced() : RenderQuality{};
  if (options.plantLevel>0) renderer.quality.plants=options.plantLevel;
  if (options.ambientOcclusion>=0) renderer.quality.ambientOcclusion=options.ambientOcclusion;
  // The memory guard of an automated run counts textures too.
  if (options.textureMemory>0) renderer.quality.textureMemory=options.textureMemory;
  else if (options.exitAfterFrames || options.offscreen) renderer.quality.textureMemory=std::min(renderer.quality.textureMemory,48);
  if (options.contactLamps>=0) renderer.quality.contactLamps=options.contactLamps;
  if (options.contactShadows>=0) renderer.quality.contactShadows=options.contactShadows!=0;
  if (options.anisotropy>0) renderer.quality.anisotropy=options.anisotropy;
  if (options.antialias>=0) renderer.quality.antialias=options.antialias;
  static_cast<RenderPathQuality&>(renderer.driven.options)=prefs.path;
  if (options.carverDebug.find("fulllamps")!=std::string::npos) renderer.driven.options.halfLamps=false;
  if (options.carverDebug.find("fulldetail")!=std::string::npos) renderer.driven.options.lod=false;
  if (options.carverDebug.find("nolampmask")!=std::string::npos) renderer.driven.options.lampMask=false;
  // Reference comparisons must cover identical geometry at native 1080p.
  if (options.tileCheck<0) {
    renderer.lightDistances=prefs.distances;
    renderer.scale=prefs.scale;
  }
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (options.offscreen) flags |= SDL_WINDOW_HIDDEN;
  const auto size=options.offscreenSize.x ? options.offscreenSize :
                  options.tileCheck>=0 ? glm::ivec2(1920,1080) : glm::ivec2(1600,900);
  if (options.offscreenSize.x) flags&=~SDL_WINDOW_HIGH_PIXEL_DENSITY;
  std::string why;
  const auto open=[&](GpuBackend backend) {
    SelectGpuBackend(backend);
    window = SDL_CreateWindow("CarverEngine", size.x, size.y, flags|(backend==GpuBackend::Vulkan ? SDL_WINDOW_VULKAN : 0));
    if (window && gpu.Init(window, options.gpuDebug, !options.noVsync)) return true;
    why=SDL_GetError();
    SDL_Log("%s renderer unavailable: %s",backend==GpuBackend::Vulkan ? "Vulkan" : "SDL",why.c_str());
    if (window) SDL_DestroyWindow(window);
    window=nullptr;
    return false;
  };
  // Vulkan draws unless the command line names SDL's renderer. A renderer that was named draws or the start
  // fails, so that a run measures what it asked for. When none was named and Vulkan cannot start on this
  // computer, SDL's renderer takes over and the status bar says why.
  vk::PretendNoGpu(options.carverDebug.find("novulkan")!=std::string::npos);
  if (options.vulkan && !open(GpuBackend::Vulkan)) {
    if (options.rendererNamed) {
      startError="The Vulkan renderer cannot start: "+why+"\nWithout --renderer vulkan Carver draws with SDL's renderer on this computer.";
      return false;
    }
    rendererNotice="Vulkan cannot start on this computer: "+why;
    SDL_Log("%s. SDL's renderer draws instead.",rendererNotice.c_str());
  }
  if (!window && !open(GpuBackend::SDL)) {
    startError="No renderer can start: "+why;
    return false;
  }
  options.noVsync=!gpu.VSync();
  const auto props = SDL_GetGPUDeviceProperties(gpu.Device());
  const char* name = SDL_GetStringProperty(props, SDL_PROP_GPU_DEVICE_NAME_STRING, "");
  if(options.tileCheck>=0 || options.offscreenSize.x) {
    int w=0,h=0;
    SDL_GetWindowSizeInPixels(window,&w,&h);
    SDL_Log("%s device %s, %d x %d",options.tileCheck>=0 ? "Tile comparison" : "Offscreen",name,w,h);
    if(w!=size.x || h!=size.y) return false;
  }
  renderer.useTextureTable=options.textureTable;
  if (!gpu.memory.Init(name, options.exitAfterFrames > 0) || !renderer.Init(gpu)) return false;
  // Automated runs measure and capture the final shaders. Building them before
  // the level loads also keeps the peak memory of both apart.
  if (options.offscreen || options.exitAfterFrames) renderer.WaitForShaders();
  renderer.SetOffscreen(options.offscreen,options.tileClusters && options.tileCheck>=0,options.offscreenSize.x!=0);

  // ImGui with the SDL3 platform and SDL GPU renderer backends.
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  if (!options.iniPath.empty()) io.IniFilename = options.iniPath.c_str();  // the same layout whatever the current directory
  if (options.offscreen) io.IniFilename = nullptr;  // automated runs leave the user's panel layout alone
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
  io.ConfigDragClickToInputText = true;  // a click on a number types it, a drag changes it
  layoutToLoad = options.layoutPath;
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

  {
    std::vector<MeshData> shapes;
    std::vector<const MeshData*> sources;
    for (size_t i=0;i<primitives_.size();++i) shapes.push_back(MakePrimitive(static_cast<PrimitiveShape>(i)));
    for (const auto& shape:shapes) sources.push_back(&shape);
    auto meshes=gpu.CreateMeshes(sources,false,{},{},true);
    std::move(meshes.begin(),meshes.end(),primitives_.begin());
  }

  if (gpu.UploadFailed() || !physics.Init()) return false;

  SDL_Log("Scene: %s", options.scenePath.c_str());
  std::string error;
  scene = std::move(initialScene);
  options.ApplyProbeOverrides(scene.render);
  SDL_Log("Player: %s", options.playerPath.c_str());
  bool unreadable = false;
  if (std::filesystem::exists(options.playerPath)) {
    playerAssetLoaded = LoadPlayerAsset(options.playerPath, playerAsset, error);
    unreadable = !playerAssetLoaded;
    if (unreadable) SDL_Log("Failed to load %s: %s. Using the default player.", options.playerPath.c_str(), error.c_str());
  }
  if (!playerAssetLoaded) {
    const bool old = scene.legacyPlayer.is_object();
    playerAsset = old ? MakeDefaultPlayer(scene.legacyPlayer) : StandInPlayer();
    if (unreadable) {
      playerFileFailure_ = playerLoadFailure = ProtectedPlayerText(error, playerAsset.name);
      SDL_Log("%s", playerLoadFailure.c_str());
      if (tools_) tools_->WorkMessage(*this, playerLoadFailure);
    }
    else SDL_Log("Player: %s; it is written on the next save.", old ? "made from this level's old player settings" : playerAsset.name.c_str());
  }
  for (const auto& issue:LoadObjectActors(options.playerPath,scene,playerAsset,actorAssets,&actorPaths))
    SDL_Log("%s",issue.c_str());
  PreparePersons(scene,playerAsset,actorAssets);
  ResolveModels(true);
  ShowStart(scene.playerStart + glm::vec3(0, Dims().eyeHeight, 0));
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
  if (options.hasCamera) {  // moved, so Play begins there
    camera.position = options.cameraPos;
    camera.yawDeg = options.cameraYawPitch.x;
    camera.pitchDeg = options.cameraYawPitch.y;
  }

  terrain_=std::move(terrain);
  if (terrain_ && !terrain_->Start(*this)) return false;
  if (tools_ && !options.recoveryFolder.empty()) recovery.Open(options.recoveryFolder, options.recoverySeconds);
  if (tools_ && !options.startInPlay) EnterEdit();
  else EnterPlay();
  return true;
}

void App::SaveRenderPreferences()
{
  if (!renderPreferencesDirty || options.offscreen || options.exitAfterFrames) return;
  renderPreferencesDirty=false;
  renderPreferencesFailed=!CurrentRenderPreferences().Save();
  if (renderPreferencesFailed) SDL_Log("Unable to save device render settings");
}

void App::Shutdown()
{
  if (!window) return;
  SaveRenderPreferences();
  if (mode_ == Mode::Play) {
    player_.EndPlay();
    actorWorld.End();
  }
  if (gpu.Device()) SDL_WaitForGPUIdle(gpu.Device());
  terrain_.reset();
  tools_.reset();
  gpu.DestroyMesh(collisionWire_);
  physics.Shutdown();
  for (auto& [id, entry] : brushMeshes_) gpu.DestroyMesh(entry);
  for (auto& [id, entry] : bakedBrushes_) gpu.DestroyMesh(entry.mesh);
  for (auto& [key, entry] : modelMeshes_) gpu.DestroyMesh(entry);
  modelMeshes_.clear();
  for (auto& [key,entry]:poses_) gpu.DestroyMesh(entry.mesh);
  poses_.clear();
  bodies_.clear();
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
std::vector<std::string> LoadObjectActors(const std::string& playerPath, const Scene& scene,
    ActorAsset& playerAsset, std::vector<ActorAsset>& actorAssets,
    std::map<std::string,std::string>* actorPaths)
{
  constexpr size_t kMaxAssets = 256;
  const std::string suffix = ".actor.json";
  const std::filesystem::path player(playerPath);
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
    if (asset.kind == ActorKind::Player) continue;  // the player of some level
    if (asset.kind != ActorKind::Object || FindActorAsset(actorAssets, asset.name)) {
      SDL_Log("Skipped duplicate or incompatible actor %s",file.string().c_str());
      continue;
    }
    AddMissingBindings(asset);
    if (actorPaths) (*actorPaths)[asset.name] = file.string();
    actorAssets.push_back(std::move(asset));
  }
  // Keep unrelated library diagnostics out of the level's error count.
  std::vector<std::string> issues;
  if (ec) issues.push_back("Cannot list actor assets. "+ec.message());
  auto refresh=[&](ActorAsset& a) {
    auto issue=RefreshFragments(a,Fragments());
    if (issue.empty()) return;
    if (&a==&playerAsset || std::any_of(scene.actors.begin(),scene.actors.end(),
        [&](const auto& placed){return placed.enabled && placed.asset==a.name;}))
      issues.push_back("Fragments: "+issue);
    else SDL_Log("Fragments: %s",issue.c_str());
  };
  refresh(playerAsset);
  for (auto& a:actorAssets) refresh(a);
  SDL_Log("Actors: %d object actor asset(s), %d placed in this level", static_cast<int>(actorAssets.size()),
          static_cast<int>(scene.actors.size()));
  return issues;
}

// What plants need from the game: the moment to show, and whoever walks through them.
void App::AddPlants(std::vector<DrawItem>& items, int frame)
{
  auto& plants=renderer.plants.options;
  plants.wanted=options.plants;
  // Runs that are compared must not depend on how busy the computer is.
  const bool steady=options.offscreenSize.x || options.exitAfterFrames || options.plantLevel>0;
  if (steady) renderer.plants.pace={};
  else renderer.plants.pace.Take(renderer.gpuTimers.Latest());
  plants.level=renderer.quality.plants*renderer.plants.pace.share;
  plants.depth=options.plantDepth;
  plants.showLists=options.plantLists;
  plants.feet.clear();
  double seconds=double(Clock::Ns())*1e-9;
  if (options.plantTime && options.exitAfterFrames) seconds=*options.plantTime-(options.exitAfterFrames-1-frame)/60.0;
  plants.time=seconds;
  const auto* ground=renderer.plants.ground.get();
  if (!ground || ground->Empty()) return;
  if (mode_==Mode::Play) plants.feet.push_back({physics.CharacterFeet(),.42f});
  if (!options.plantWalk) return;
  const auto& walk=*options.plantWalk;
  const float whole=glm::distance(walk.from,walk.to);
  const auto at=glm::mix(walk.from,walk.to,glm::clamp((float(seconds)-walk.start)*walk.speed/std::max(whole,.01f),0.f,1.f));
  const float height=ground->HeightAt(at);
  if (height<-1e29f) return;
  plants.feet.push_back({at.x,height,at.y,.55f});
  DrawItem ball;
  ball.mesh=&PrimitiveMesh(PrimitiveShape::Sphere);
  ball.model=glm::scale(glm::translate(glm::mat4(1),{at.x,height+.28f,at.y}),glm::vec3(.6f));
  ball.albedo={.55f,.09f,.04f};
  ball.grid=false;
  items.push_back(ball);
}

void App::AddActorDrawItems(std::vector<DrawItem>& items)
{
  actorDraws_.clear();
  if (actorWorld.Running()) {
    if (player_.Attachments().visible && (watch_.on || !player_.BodyHidden()))
      AppendActorDraws(player_.Logic().Running() ? player_.Attachments().asset : playerAsset,ToMatrix(player_.AttachmentRoot(*this)),0,actorDraws_,Mobility::Movable,true,&player_.BodyRoot());
    actorWorld.Collect(actorDraws_);  // Play: where the movers and rules have put them
  } else {
    for (const ActorInstance& placed : scene.actors) {  // Edit: as authored
      if (EditorHidden({LevelKind::Actor,placed.id})) continue;
      const ActorAsset* asset = placed.enabled ? FindActorAsset(actorAssets, placed.asset) : nullptr;
      if (asset) AppendActorDraws(*asset, ToMatrix(placed.transform), placed.id, actorDraws_, placed.mobility, placed.castShadows,
                                  nullptr,placed.affectsGI,placed.visibleInReflectionProbes);
    }
    const size_t placed = actorDraws_.size();
    if (StartShown()) {
      const Transform body{scene.playerStart};
      AppendActorDraws(playerAsset, glm::mat4(1), 0, actorDraws_, Mobility::Movable, true, &body, false, false);
      actorDraws_.erase(std::remove_if(actorDraws_.begin() + placed, actorDraws_.end(), [&](const ActorDraw& d) {
        return !d.onBody || (!d.modelAsset.empty() && !FindModel(scene, d.modelAsset));
      }), actorDraws_.end());
    }
    startStands_ = actorDraws_.size() > placed;
  }
  for (const ActorDraw& draw : actorDraws_) {
    DrawItem item;
    item.mesh = &PrimitiveMesh(draw.shape);
    item.model = draw.model;
    item.albedo = draw.albedo;
    item.materialName = draw.material;
    item.look = draw.look;
    item.primitive = int(draw.shape);
    item.grid = false;
    // Moving receivers sample irradiance at their current world position.
    item.castShadows = draw.castShadows;
    item.staticSurface = draw.mobility == Mobility::Static && draw.affectsGI;
    item.surfaceOwner = item.staticSurface ? draw.instance : 0;
    item.staticImport = !draw.modelAsset.empty() && draw.mobility==Mobility::Static;
    if (!draw.modelAsset.empty()) ModelDraws(items,item,draw.modelAsset,nullptr,&draw.pose,actorWorld.Running() ? 0 : draw.instance);
    else items.push_back(item);
  }
}

// The player this level asks for, the file she is saved to and the note that the wish is answered: all of them
// together, or none of them when her file cannot be read.
bool App::TakeLevelPlayer(std::string& error)
{
  const auto path=LevelPlayerPath(options.usualPlayer,scene);
  if (path!=options.playerPath) {
    ActorAsset next;
    if (!LoadPlayerAsset(path,next,error)) return false;
    playerAsset=std::move(next);
    playerAssetLoaded=true;
    options.playerPath=path;
    playerFileFailure_.clear();
    playerLoadFailure.clear();
    RefreshFragments(playerAsset,Fragments());
    PreparePersons(scene,playerAsset,actorAssets);
  }
  else if (playerActorFailed_) playerLoadFailure=playerFileFailure_;  // the complaint was about a wish the level no longer has
  playerActorSeen_=scene.playerActor;
  playerActorFailed_.reset();
  return true;
}

void App::UseLevelPlayer(bool again)
{
  if (options.usualPlayer.empty()) return;  // --player holds for all levels
  const auto& wanted=scene.playerActor;
  if (playerActorFailed_ ? !again && *playerActorFailed_==wanted : playerActorSeen_==wanted) return;
  std::string error;
  if (TakeLevelPlayer(error)) return;
  playerActorFailed_=wanted;
  playerLoadFailure=(wanted.empty()?std::string("The usual player"):"The player "+wanted+" of this level")+
      " cannot be read: "+error+". "+playerAsset.name+" stays the player for now and is not saved meanwhile. "
      "Repair the file and press Try again, or choose another player for this level.";
  SDL_Log("%s",playerLoadFailure.c_str());
  if (tools_) tools_->WorkMessage(*this,playerLoadFailure);
}

bool App::ChooseLevelPlayer(const std::string& stem,std::string& error)
{
  if (options.usualPlayer.empty()) {
    error="--player holds for all levels in this session.";
    return false;
  }
  const auto before=std::exchange(scene.playerActor,stem);
  std::string why;
  if (TakeLevelPlayer(why)) return true;
  scene.playerActor=before;  // nothing else was changed
  error=(stem.empty()?std::string("The usual player"):"The player "+stem)+" cannot be read: "+why+". This level keeps "+
        playerAsset.name+". Repair the file and choose again.";
  return false;
}

void App::KeepLevelPlayer()
{
  if (!playerActorFailed_) return;
  // The wish she was loaded for. The usual player is asked for by no name: a name whose file was missing led to her too.
  scene.playerActor=options.playerPath==options.usualPlayer?std::string():playerActorSeen_;
  playerActorFailed_.reset();
  playerLoadFailure=playerFileFailure_;
}

void App::ReloadPlayer()
{
  ActorAsset next;
  std::string error;
  std::error_code ec;
  if (LoadPlayerAsset(options.playerPath,next,error)) {
    playerAsset=std::move(next);
    playerAssetLoaded=true;
    playerFileFailure_.clear();
    RefreshFragments(playerAsset,Fragments());
    ++actorsReloaded;
  }
  else if (std::filesystem::exists(options.playerPath,ec) || ec) {
    // The player in memory stays, and the file is not written over.
    playerFileFailure_=ProtectedPlayerText(error,playerAsset.name);
    SDL_Log("%s",playerFileFailure_.c_str());
    if (tools_ && !playerActorFailed_) tools_->WorkMessage(*this,playerFileFailure_);
  }
  else {
    // No file: there is nothing to protect. The next save writes the player, as one that was made at start.
    SDL_Log("Player: %s",error.c_str());
    const bool hadFile=std::exchange(playerAssetLoaded,false) || !playerFileFailure_.empty();
    playerFileFailure_.clear();
    if (hadFile) ++actorsReloaded;
  }
  if (!playerActorFailed_) playerLoadFailure=playerFileFailure_;
  UseLevelPlayer(true);  // a player the level asked for in vain is asked for again
}

void App::ResolveModels(bool reload)
{
  UseLevelPlayer(reload);
  const auto key=ModelDependencies::Key(scene,playerAsset,actorAssets,previewAsset);
  if (!reload && key==dependencyKey) return;
  dependencyIssue=ModelDependencies::Resolve(scene,playerAsset,actorAssets,previewAsset,reload);
  if (!dependencyIssue.empty()) SDL_Log("%s",dependencyIssue.c_str());
  dependencyKey=ModelDependencies::Key(scene,playerAsset,actorAssets,previewAsset);
  MarkCollisionDirty();
}

void App::RenewPoses(const std::string& revision)
{
  bodies_.erase(revision);
  for (auto it=poses_.begin();it!=poses_.end();)
    if (it->first.starts_with(revision+"/")) {gpu.DestroyMesh(it->second.mesh);it=poses_.erase(it);} else ++it;
}

float App::PixelsPerMetre(glm::vec3 at) const
{
  const float height=std::max(viewRect.w,1.f);
  const float scale=std::abs(camera.Projection(std::max(viewRect.z,1.f)/height)[1][1])*height*.5f;
  return camera.Orthographic() ? scale : scale/std::max(glm::distance(at,camera.Eye()),.1f);
}

void App::SyncModels()
{
  if (bodiesStill_ && !toldStill_) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"%d people or other bodies with bones stand still: graphics memory is short.",bodiesStill_);
    toldStill_=true;
  } else if (!bodiesStill_) toldStill_=false;
  bodiesStill_=0;
  for (auto it=poses_.begin();it!=poses_.end();) {
    if (it->second.used) { it->second.used=false; ++it; }
    else { gpu.DestroyMesh(it->second.mesh); it=poses_.erase(it); }
  }
  // Share one pair of buffers per content revision, including actor instances.
  std::map<std::string,const ModelAsset*> requested;
  for (const auto& model : scene.models)
    if (model.Geometry()) requested.emplace(model.revision,&model);
  if (showroom) for (const auto& model : showroom->scene.models)
    if (model.Geometry()) requested.emplace(model.revision,&model);
  for (auto i=modelMeshes_.begin();i!=modelMeshes_.end();) {
    if (requested.contains(i->first)) { ++i; continue; }
    gpu.DestroyMesh(i->second);
    i=modelMeshes_.erase(i);
  }
  const bool near=Showing();
  std::erase_if(bodies_,[&](const auto& b){return !requested.contains(b.first) || (b.second.nearOnly && !near);});
  std::vector<std::pair<const ModelAsset*,BodyModel*>> fresh;
  for (auto& [key,asset]:requested)
    if (asset->Geometry()->skin && !bodies_.contains(key)) fresh.push_back({asset,&bodies_[key]});
  if (!fresh.empty()) {
    const auto began=std::chrono::steady_clock::now();
    std::atomic<size_t> next{0};
    const auto work=[&] {
      for (size_t i;(i=next++)<fresh.size();) {
        const auto& mesh=*fresh[i].first->Geometry();
        std::vector<uint32_t> counts;
        for (const auto& slot:fresh[i].first->slots) counts.push_back(slot.count);
        // The person in the window People is always near, and changes while a slider moves.
        auto& body=*fresh[i].second;
        body.boxes=JointBoxes(*mesh.skin);
        body.nearOnly=near;
        if (near) {body.levels.resize(1);body.levels[0].counts=counts;}
        else body.levels=MakeSkinLevels(*mesh.skin,mesh.indices,counts);
        body.points.resize(body.levels.size());
      }
    };
    {
      std::vector<std::jthread> others;
      for (size_t n=1;n<std::min<size_t>(fresh.size(),std::max(1u,std::thread::hardware_concurrency()));++n) others.emplace_back(work);
      work();
    }
    size_t whole=0,simple=0;
    for (const auto& [asset,body]:fresh) {
      whole+=asset->Geometry()->indices.size()/3;
      simple+=body->levels.back().indices.size()/3;
    }
    SDL_Log("Simpler copies of %zu bodies: %zu triangles near, %zu far away, in %.0f ms",fresh.size(),whole,simple,
            std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count());
  }
  std::vector<const MeshData*> pending;
  std::vector<const ModelAsset*> assets;
  size_t upload=0;
  for (auto& [key,asset]:requested) if (!modelMeshes_.contains(key)) {
    const auto* mesh=asset->Geometry();
    pending.push_back(mesh);
    assets.push_back(asset);
    upload+=mesh->indices.size()*4+mesh->vertices.size()*sizeof(Vertex);
  }
  if (pending.empty() || gpu.UploadFailed()) return;

  // Every model gets its clusters at load. All of them fit, or the one that does not is drawn whole.
  const auto began=std::chrono::steady_clock::now();
  std::vector<ClusterBuild> clusters(pending.size());
  {
    std::atomic<size_t> next{0};
    const auto work=[&] {
      for(size_t i;(i=next++)<pending.size();) if(!pending[i]->skin) {
        std::vector<uint32_t> counts;
        for(const auto& slot:assets[i]->slots) counts.push_back(slot.count);
        if(counts.empty()) counts.push_back(uint32_t(pending[i]->indices.size()));
        clusters[i]=BuildClusters(*pending[i],counts);
      }
    };
    std::vector<std::jthread> others;
    for(size_t n=1;n<std::min<size_t>(pending.size(),std::max(1u,std::thread::hardware_concurrency()));++n) others.emplace_back(work);
    work();
  }
  std::vector<std::span<const uint32_t>> extra(pending.size());
  for(size_t i=0;i<pending.size();++i) {
    const size_t more=clusters[i].indices.size()*4;
    if(!gpu.memory.Available() || gpu.memory.FitsOptional(2*(upload+more)+8*MemoryBudget::MiB)) {
      extra[i]=clusters[i].indices;
      upload+=more;
    } else {
      clusters[i].set.reset();
      SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"%s keeps all its triangles, graphics memory is short.",assets[i]->name.c_str());
    }
  }
  auto uploaded=gpu.CreateMeshes(pending,false,extra,{},true);
  size_t rows=0;
  for(size_t i=0;i<assets.size();++i) {
    auto& m=uploaded[i];
    if(!m.indexCount) continue;
    m.clusters=clusters[i].set;
    if(m.clusters) rows+=m.clusters->rows.size();
    modelMeshes_.emplace(assets[i]->revision,std::move(m));
  }
  SDL_Log("Clusters of %zu models: %zu in %.0f ms",pending.size(),rows,
          std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count());
}

void App::ModelDraws(std::vector<DrawItem>& items,DrawItem item,const std::string& model,const Object* placed,const JointPose* pose,uint32_t seed)
{
  if (placed) seed=placed->id;
  const auto* asset=FindModel(scene,model);
  if (!asset || !asset->Geometry()) return;
  auto it=modelMeshes_.find(asset->revision);
  if (it==modelMeshes_.end() || !it->second.indexCount) return;
  item.mesh=&it->second;
  const auto& source=*asset->Geometry();
  const std::vector<uint32_t>* counts=nullptr; // of a body that bends, its slots are drawn from this copy
  if (source.skin) {
    item.staticImport=false;
    item.staticSurface=false;
    item.surfaceOwner=0;
    // Share identical poses. Rest uses the original revision with no extra upload.
    JointPose defaultPose;
    if (placed) {
      defaultPose=placed->playback;
      if (placed->autoClip) defaultPose.clip=FirstMove(*source.skin);
      pose=&defaultPose;
    }
    if (!pose) {
      defaultPose.clip=FirstMove(*source.skin);
      if (!defaultPose.clip.empty()) pose=&defaultPose;
    }
    const bool running=PeopleMove();
    // People who are placed side by side do not breathe in step.
    const float apart=running && seed && pose && !pose->board.empty() ? std::fmod(float(seed)*4.7f,23.f) : 0.f;
    const float clock=animationTime_+apart;
    JointPose evaluated;
    if (pose) {evaluated=EvaluatePose(*asset,*pose,running && pose->cursor<0?clock:0);pose=&evaluated;}
    const bool animated=pose && (!pose->clip.empty() || !pose->blendClip.empty() || !pose->mix.empty() || (pose->solved && running));
    const auto body=bodies_.find(asset->revision);
    if (pose && body!=bodies_.end() && (animated || (!pose->joint.empty() && pose->rotationDeg!=glm::vec3(0)))) {
      const float time=animated && running ? (pose->cursor>=0?pose->cursor:clock*glm::clamp(pose->speed,0.f,4.f)) : 0.f;
      auto& model=body->second;
      const float stretch=std::max({glm::length(glm::vec3(item.model[0])),glm::length(glm::vec3(item.model[1])),glm::length(glm::vec3(item.model[2]))});
      const auto middle=glm::vec3(item.model*glm::vec4((it->second.boundsMin+it->second.boundsMax)*.5f,1));
      const float scale=stretch*PixelsPerMetre(middle);
      std::string key;
      if (pose->stream) key=asset->revision+"/instance/"+std::to_string(pose->stream);
      else if (seed && (pose->mix.size()>1 || apart>0)) key=asset->revision+(placed ? "/object/" : "/actor/")+std::to_string(seed);
      else {
        // Who stands the same way is bent once.
        key=asset->revision+"/"+pose->joint;
        key.append(reinterpret_cast<const char*>(&pose->rotationDeg),sizeof(glm::vec3));
        if (animated) {
          key.push_back(0);
          key+=pose->clip;
          key.push_back(0);
          key+=pose->blendClip;
          key.append(reinterpret_cast<const char*>(&pose->blend),sizeof(float));
          key.append(reinterpret_cast<const char*>(&pose->speed),sizeof(float));
          key.push_back(pose->loop);
          key+=pose->lockedRoot;
          key+="/"+std::to_string(MovesChanged()); // a move that was corrected is another move
        }
        for (const auto& layer:pose->mix) for (const auto& play:layer.plays) {
          key+=play.clip;
          key.append(reinterpret_cast<const char*>(&play.weight),sizeof(float));
        }
        key+="/"+std::to_string(PickLevel(model.levels,scale));
      }
      auto& entry=poses_[key];
      const auto firstLook=!entry.used; // of this frame
      if (firstLook) {
        const int level=PickLevel(model.levels,scale,entry.level);
        if (level!=entry.level) {
          const auto& rig=*source.skin;
          auto& points=model.points[level];
          const auto& copy=model.levels[level];
          if (!points) points=level ? gpu.LoadSkin(copy.points,copy.influences) : gpu.LoadSkin(rig.source,rig.influences);
          auto mesh=gpu.PlaceSkin(points,level ? std::span<const uint32_t>(copy.indices) : source.indices);
          // Without room the copy that is there goes on.
          if (mesh.indexCount) {
            mesh.skinPose=std::move(entry.mesh.skinPose);
            gpu.DestroyMesh(entry.mesh);
            entry.mesh=std::move(mesh);
            entry.level=level;
            entry.bent=false;
          }
        }
        const bool solved=pose->solved && running;
        if (entry.mesh.indexCount && (!entry.bent || (solved ? entry.lastPose.solved!=pose->solved : time!=entry.sampledAt || entry.lastPose!=*pose))) {
          // A running body has its bones already, with standing feet and soft changes.
          std::vector<glm::mat4> own;
          if (solved || source.skin->Pose(*pose,own,time))
            entry.bent|=gpu.Bend(entry.mesh,*source.skin,model.boxes,solved ? *pose->solved : own);
          entry.sampledAt=time;
          entry.lastPose=*pose;
        }
        entry.used=true;
      }
      if (entry.bent) {
        item.mesh=&entry.mesh;
        counts=&model.levels[entry.level].counts;
      } else ++bodiesStill_;
    }
  }
  item.projection=Projection::Authored;
  if(placed && item.staticImport && item.staticSurface && surfelPreview) {
    const auto* volume=surfelPreview.get();
    for(const auto& r:volume->mappedImports) {
      if(!r.Matches(item.surfaceOwner,item.model,item.mesh->vertexCount,nullptr,
                    std::hash<std::string>{}(asset->revision))) continue;
      item.terrainVolume=volume;
      item.terrainFirst=r.first;
      item.terrainCount=r.count;
      item.terrainLod=false;
      break;
    }
  }
  const auto overrideName=item.materialName;
  for (size_t i=0;i<asset->slots.size();++i) {
    const auto& slot=asset->slots[i];
    const auto count=counts && i<counts->size() ? (*counts)[i] : slot.count;
    if (!count) continue;
    if (count>item.mesh->indexCount-item.firstIndex) break;
    item.materialName=placed ? placed->SlotName(slot.key,slot.material) :
      (overrideName.empty() ? slot.material : overrideName);
    item.rangeCount=count;
    item.hasSlotBounds=!counts && slot.lo!=slot.hi;
    item.slotMin=slot.lo;
    item.slotMax=slot.hi;
    items.push_back(item);
    item.firstIndex+=count;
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
  std::vector<const Object*> brushes;
  for (const auto* solid : geometry->Solids(geometry->inputs)) {
    const auto& o = *solid;
    const auto it=geometry->surfaces.find(o.id);
    if (it==geometry->surfaces.end() || brushMeshes_.contains(o.id) || it->second->indices.empty()) continue;
    data.push_back(it->second.get());
    brushes.push_back(&o);
    ids.push_back(o.id);
  }
  if (!data.empty()) {
    const auto meshes = gpu.CreateMeshes(data,true,{},brushes,true);
    for (size_t i = 0; i < ids.size(); ++i) brushMeshes_[ids[i]] = meshes[i];
  }
  uploadedGeometry_ = geometry;
}

const LevelMotion& App::Motion()
{
  if (actorWorld.Running()) return actorWorld.Motion();
  if (motionDirty_) {
    editMotion_.Build(scene);
    motionDirty_=false;
  }
  return editMotion_;
}

void App::CollectStaticMeshes(std::vector<StaticMesh>& meshes, bool reuse)
{
  const auto geometry = scene.Geometry();
  for (const auto* solid : geometry->Solids(scene.objects)) {
    const auto& o = *solid;
    if (!o.collides) continue;
    if (actorWorld.Running() && Motion().Moving({LevelKind::Object,o.id})) continue;
    const bool standalone = o.brushType == BrushType::Standalone;
    if (!standalone && !geometry->surfaces.contains(o.id)) continue;
    if (standalone && !o.model.empty()) {
      StaticMesh collision;
      if (ModelCollision(scene,o,collision)) {
        collision.key={StaticKey::Model,o.id};
        meshes.push_back(std::move(collision));
      }
      continue;
    }
    const auto& data = standalone ? UnitMesh(o.shape) : *geometry->surfaces.at(o.id);
    if (data.indices.empty()) continue;
    const auto m = standalone ? ToMatrix(o.transform) : glm::mat4(1);
    StaticMesh sm;
    sm.key={StaticKey::Object,o.id};
    sm.positions.reserve(data.vertices.size());
    for (const Vertex& v : data.vertices) sm.positions.push_back(glm::vec3(m * glm::vec4(v.position, 1.0f)));
    sm.indices = data.indices;
    meshes.push_back(std::move(sm));
  }
  if (terrain_) terrain_->AddStaticMeshes(*this,meshes,reuse);
  if (tools_) tools_->AddStaticMeshes(*this, meshes, reuse);
}

void App::RebuildPhysics()
{
  std::vector<StaticMesh> meshes;
  CollectStaticMeshes(meshes,true);
  physics.SetStaticMeshes(meshes);
  lowestCollision_ = physics.LowestPoint();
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
  const int bakeMode = view.mode == ViewMode::BakeReconstruction ? 12 :
                       view.mode == ViewMode::BakePrecision ? 14 : view.mode == ViewMode::BakeLoss ? 15 : 0;
  debug.surfelLighting = bakeMode || view.mode == ViewMode::SurfelLighting;
  debug.probeLighting = view.mode == ViewMode::ProbeLighting;
  debug.surfaceDiagnostic = bakeMode ? bakeMode : surfaceDiagnostic;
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
  showroom.reset();
  camera.projectionMode=CameraView::Perspective;
  camera.sectionEnabled=false;
  orthoPanning_=false;
  // Where the camera was moved to ("play from here"). Else where the player was, or at the player start when nobody has played
  // yet. The character is recreated so capsule settings edited in the inspector take effect.
  const bool cameraMoved = glm::distance(camera.position, editStartCamera_) > 0.01f;
  if (cameraMoved || !hasCharacter_) playStart_ = {scene.playerStart, camera.yawDeg, camera.pitchDeg};
  else playStart_ = {physics.CharacterFeet(), playYaw_, playPitch_};
  if (cameraMoved) playStart_.feet = camera.position - glm::vec3(0, Dims().eyeHeight, 0);
  BeginPlay(false);
  playMouseFree = false;
  HoldMouse();
  // Gamepads are looked for when the first game starts. An automated run has only the one of its script.
  if (!options.offscreen && !SDL_WasInit(SDL_INIT_GAMEPAD) && !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
    SDL_Log("No gamepads: %s", SDL_GetError());
}

// The game has the mouse, except while it is paused or a card on screen needs it.
void App::HoldMouse()
{
  if (!options.offscreen) SDL_SetWindowRelativeMouseMode(window, mode_ == Mode::Play && !paused_ && !playMouseFree);
}

void App::FreePlayMouse(bool free)
{
  if (mode_ != Mode::Play || playMouseFree == free) return;
  playMouseFree = free;
  HoldMouse();
}

void App::BeginPlay(bool dark)
{
  const PlayerDims dims = Dims();
  const glm::vec3 feet = playStart_.feet;
  animationTime_ = 0;
  playYaw_ = playStart_.yaw;
  playPitch_ = playStart_.pitch;
  player_.Reset(playStart_, dark);
  hasCharacter_ = true;
  // An automated run throws the same dice every time.
  actorWorld.SeedRandom(Clock::step > 0 ? 1u : uint32_t(SDL_GetPerformanceCounter()));
  // Begin Play runs here, before the player is in the world. What it asks of her is written down and done after her
  // first step, like the orders of every step. Without a place to write, such a card did nothing and stopped its wire.
  LogicContext start;
  player_.DescribeStart(playStart_, start);
  start.scene=&scene;
  start.objects = &scene.objects;
  actorWorld.Begin(scene.actors, actorAssets,start);  // always from the authored state
  // A parented mesh is represented by its kinematic shape only.
  if (collisionDirty_ || !Motion().colliders.empty()) RebuildPhysics();
  physics.CreateCharacter(dims,feet);
  physics.StepActors(actorWorld,0);
  mode_ = Mode::Play;
}

void App::EndPlay()
{
  player_.EndPlay();
  physics.ClearActors();
  if (!actorWorld.Motion().colliders.empty()) MarkCollisionDirty();
  actorWorld.End();  // runtime copies only: the placed actors were never changed
}

void App::RestartPlay(bool dark)
{
  if (mode_ != Mode::Play) return;
  EndPlay();
  BeginPlay(dark);
  ++restarts_;
}

void App::PausePlay(bool on)
{
  if (mode_ != Mode::Play || on == paused_) return;
  paused_ = on;
  stepOnce_ = false;
  Clock::Hold(on);
  HoldMouse();
}

void App::StepPlay() { stepOnce_ = paused_; }

void App::PlacePlayer(const PlaySpot& spot)
{
  physics.TeleportCharacter(spot.feet);
  player_.Placed(spot);
  playYaw_ = spot.yaw;
  playPitch_ = glm::clamp(spot.pitch, -89.0f, 89.0f);
}

WaterHere App::WaterAt(glm::vec3 place, float above) const
{
  return waterField.At(place, [this](glm::vec3 from, float down) -> std::optional<float> {
    RayHit hit;
    if (!physics.Raycast(from, {0, -1, 0}, down, hit, true)) return {};
    return hit.position.y;
  }, above);
}

float App::FallHeight() const
{
  const PlayRules& rules = scene.play;
  if (rules.fallLimit == FallLimit::Height) return rules.fallHeight;
  if (rules.fallLimit == FallLimit::Off || lowestCollision_ > 1e29f) return -std::numeric_limits<float>::infinity();
  return lowestCollision_ - PlayRules::kBelow;
}

// F5 restart, F6 or Pause hold and go on, F7 one step, held down: one after the other.
void App::PlayKeys()
{
  if (!tools_) return;
  if (input.Pressed(SDL_SCANCODE_F6) || input.Pressed(SDL_SCANCODE_PAUSE)) PausePlay(!paused_);
  if (input.Pressed(SDL_SCANCODE_F5)) RestartPlay();
  if (input.Pressed(SDL_SCANCODE_F7)) PausePlay(true), StepPlay();
  stepHeld_ = input.KeyDown(SDL_SCANCODE_F7) ? stepHeld_ + frameHistory[(historyIndex + int(frameHistory.size()) - 1) % int(frameHistory.size())] * 1e-3f : 0.0f;
  if (stepHeld_ > 0.5f) stepHeld_ -= 0.1f, StepPlay();
}

void App::EnterEdit()
{
  PausePlay(false);
  mode_ = Mode::Edit;
  EndPlay();
  if (hasCharacter_) editStartCamera_ = camera.position;  // after a game: while the camera stays here, the next one goes on where he was
  HoldMouse();
}

bool App::StartShown() const
{
  const glm::vec3 away = camera.position - scene.playerStart;
  return mode_ == Mode::Edit && tools_ && !gameView && !showroom && view.show.playerStart &&
         glm::length(glm::vec2(away.x, away.z)) > Dims().radius + 0.3f;
}

void App::ShowStart(glm::vec3 eye, float yaw, float pitch)
{
  SetCameraView(CameraView::Perspective);
  camera.position = editStartCamera_ = eye;
  camera.yawDeg = yaw;
  camera.pitchDeg = pitch;
  hasCharacter_ = false;
}

glm::vec2 App::ViewportPixels() const { return {std::max(viewRect.z, 1.0f), std::max(viewRect.w, 1.0f)}; }

void App::SetCameraView(CameraView projection)
{
  if(mode_!=Mode::Edit || projection==camera.projectionMode) return;
  if(!camera.Orthographic()) {
    // Start at the current line of sight, then keep the same world pivot
    // and zoom when switching between elevations and the plan view.
    camera.orthoCenter=camera.position+camera.Forward()*6.f;
  }
  camera.projectionMode=projection;
  camera.sectionEnabled=false;
  camera.sectionOffset=0;
  orthoPanning_=false;
  SyncGizmoCamera();
}

void App::FrameOrtho(glm::vec3 lo,glm::vec3 hi)
{
  if(!camera.Orthographic()) return;
  const auto size=hi-lo;
  const auto vp=ViewportPixels();
  const float width=glm::dot(glm::abs(camera.Right()),size);
  const float height=glm::dot(glm::abs(camera.Up()),size);
  camera.orthoCenter=(lo+hi)*.5f;
  camera.orthoHeight=std::clamp(1.2f*std::max(height,width*vp.y/vp.x),.25f,camera.farZ);
  camera.sectionOffset=0;
  SyncGizmoCamera();
}

void App::NavigateOrtho(bool overViewport)
{
  if(!camera.Orthographic()) return;
  const auto buttons=SDL_GetMouseState(nullptr,nullptr);
  const bool pan=(buttons & SDL_BUTTON_RMASK)!=0;
  const auto vp=ViewportPixels();
  const auto cursor=input.mousePixels;
  const auto screenDelta=[&](glm::vec2 delta) {
    return (camera.Right()*delta.x-camera.Up()*delta.y)/vp.y;
  };
  if(!overViewport || (buttons & SDL_BUTTON_LMASK)) orthoPanning_=false;
  else {
    if(pan && orthoPanning_)
      camera.orthoCenter-=screenDelta(cursor-orthoPanStart_)*camera.orthoHeight;
    orthoPanStart_=cursor;
    orthoPanning_=pan && (orthoPanning_ || input.mousePressed.test(SDL_BUTTON_RIGHT));
    if(input.wheel!=0) {
      const float old=camera.orthoHeight;
      camera.orthoHeight=std::clamp(old*std::pow(1.2f,-input.wheel),.25f,camera.farZ);
      // Keep the point under the cursor fixed even in a docked viewport.
      camera.orthoCenter+=screenDelta(cursor-glm::vec2(viewRect)-.5f*vp)*(old-camera.orthoHeight);
    }
  }
  // The toolbar, viewport bounds and camera can change after BeginIm3dFrame.
  SyncGizmoCamera();
}

bool App::WorldToPixels(const glm::vec3& p, glm::vec2& out) const
{
  const glm::vec4 clip = ViewProjection() * glm::vec4(p, 1.0f);
  if (clip.w <= 0.0f || (camera.Orthographic() && (clip.z<0 || clip.z>clip.w))) return false;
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
  if(camera.Orthographic()) {
    origin=camera.Eye()+camera.Right()*(ndc.x/proj[0][0])+camera.Up()*(ndc.y/proj[1][1]);
    dir=camera.Forward();
    return;
  }
  glm::vec3 d(ndc.x / proj[0][0], ndc.y / proj[1][1], -1.0f);
  const glm::mat4 world = glm::inverse(camera.View());
  origin = camera.position;
  dir = glm::normalize(glm::vec3(world * glm::vec4(glm::normalize(d), 0.0f)));
}

void App::SyncGizmoCamera()
{
  Im3d::AppData& ad = Im3d::GetAppData();
  const glm::vec2 vp = ViewportPixels();
  // Im3d uses the eye to orient a free rotation handle. Keep it behind the
  // visible volume even if that handle lies exactly on the section plane.
  const auto eye=camera.Orthographic() ? camera.Eye()-camera.Forward()*(.5f*camera.farZ) : camera.position;
  ad.m_viewportSize = Im3d::Vec2(vp.x, vp.y);
  ad.m_viewOrigin = Im3d::Vec3(eye.x, eye.y, eye.z);
  const glm::vec3 f = camera.Forward();
  ad.m_viewDirection = Im3d::Vec3(f.x, f.y, f.z);
  ad.m_worldUp = Im3d::Vec3(0, 1, 0);
  ad.m_projOrtho = camera.Orthographic();
  ad.m_projScaleY = ad.m_projOrtho ? camera.orthoHeight : std::tan(glm::radians(camera.fovDeg) * 0.5f) * 2.0f;
  glm::vec3 ro, rd;
  CursorRay(ro, rd);
  ad.m_cursorRayOrigin = Im3d::Vec3(ro.x, ro.y, ro.z);
  ad.m_cursorRayDirection = Im3d::Vec3(rd.x, rd.y, rd.z);
}

// ImGui keyboard navigation captures keys even on an idle dock. Route by
// the focused panel instead. A child list inherits its owning panel, and
// docking a separate asset/logic editor alongside it grants no level keys.
void App::LoadPanels()
{
  const bool starting = !ImGui::GetCurrentContext()->SettingsLoaded;
  ViewportSettings mine = view;
  view = {};
  ImGui::LoadIniSettingsFromDisk(layoutToLoad.c_str());  // fills view as well
  layoutToLoad.clear();
  if (starting) return;
  // Only the panels change places. Snapping, speed and brightness stay as they are now.
  mine.TakePanels(view);
  mine.layoutVersion = kPanelLayout;
  mine.oldPanels = true;
  view = mine;
}

bool App::LevelShortcuts() const
{
  if (mode_!=Mode::Edit || actorEditorFocused || ImGui::GetIO().WantTextInput ||
      ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) return false;
  auto* focused=ImGui::GetCurrentContext()->NavWindow;
  if (!focused) return true; // empty 3D viewport
  const auto* root=focused->RootWindow;
  if (!root || root->Viewport!=ImGui::GetMainViewport()) return false;
  if (root->IsFallbackWindow || (root->DockNodeAsHost && root->DockNodeAsHost->IsDockSpace())) return true;
  // The frame that holds the docked panels has the focus after the start and after Play. It takes no keys itself.
  if (root->Flags & ImGuiWindowFlags_NoNavFocus) return true;
  static const ImGuiID primary[]={
    ImHashStr("Place"),ImHashStr("Outliner"),ImHashStr("Details"),ImHashStr("World Settings"),
    ImHashStr("Output Log"),ImHashStr("Content Browser"),ImHashStr("Checks"),ImHashStr("Cave Stats"),
    ImHashStr("Performance"),ImHashStr("Render Settings"),ImHashStr("Terrain Layers"),ImHashStr("Sculpt terrain"),
    ImHashStr("##Toolbar"),ImHashStr("##StatusBar"),ImHashStr("##MainMenuBar"),
    ImHashStr("##viewtools_left"),ImHashStr("##viewtools_right"),ImHashStr("##toolpalette"),
    ImHashStr("##valuebar"),ImHashStr("##viewcard"),ImHashStr("##topbar")
  };
  for (auto id:primary) if (root->ID==id) return true;
  return false;
}

void App::BeginIm3dFrame(float dt)
{
  SyncGizmoCamera();
  Im3d::AppData& ad=Im3d::GetAppData();
  ad.m_deltaTime=dt;

  const bool editing = mode_ == Mode::Edit;
  const ImGuiIO& io = ImGui::GetIO();
  const SDL_MouseButtonFlags buttons = SDL_GetMouseState(nullptr, nullptr);
  SetGizmoButton(Im3d::GetContext(), editing && !gameView && ImGui::IsMouseDown(ImGuiMouseButton_Left) && !io.WantCaptureMouse);
  const bool keys = !gameView && !viewportCovered && !(buttons & SDL_BUTTON_RMASK) &&
                    !io.KeyCtrl && !io.KeyAlt && !io.KeySuper && LevelShortcuts();
  // Only the press can switch tools. Holding a key as a field loses focus
  // or the fly camera exits must not trigger a second action.
  auto tool=[&](SDL_Scancode code){ return keys && input.Pressed(code); };
  if (tool(SDL_SCANCODE_Q)) pointerMode=true;
  if (tool(SDL_SCANCODE_W) || tool(SDL_SCANCODE_E) || tool(SDL_SCANCODE_R)) pointerMode=false;
  ad.m_keyDown[Im3d::Key_T] = tool(SDL_SCANCODE_W);
  ad.m_keyDown[Im3d::Key_R] = tool(SDL_SCANCODE_E);
  ad.m_keyDown[Im3d::Key_S] = tool(SDL_SCANCODE_R);
  ad.m_keyDown[Im3d::Key_L] = tool(SDL_SCANCODE_L);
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
  animationTime_+=dt;
  // Collision that changed during Play (the cave finishing its first build
  // after --play, a hot reload) is picked up here; the character is kept.
  if (collisionDirty_) RebuildPhysics();
  // The moment the renderer draws.
  waterField.Set(scene.render.water, renderer.waterClock.value_or(static_cast<float>(Clock::Ms()) * 0.001f));
  waterTouches.clear();
  player_.Look(*this, playYaw_, playPitch_, dt);
  player_.Update(*this, dt);
  LogicContext context;
  context.scene=&scene;
  context.classes=&actorAssets;
  context.placements=&scene.actors;
  context.objects = &scene.objects;
  context.hasPlayer = hasCharacter_;
  context.playerPosition = physics.CharacterFeet();
  context.down = [this](const ActorAsset& a,const std::string& key){return ActionDown(*this,a.input,key);};
  context.pressed = [this](const ActorAsset& actor, const std::string& action) { return ActionPressed(*this, actor.input, action); };
  context.eye=camera.position;
  context.forward=camera.Forward();
  context.playerState=&player_.RuntimePlayer();
  context.playerFrames=true;
  context.playerView=player_.AttachmentRoot(*this);
  context.playerBody=player_.BodyRoot();
  context.terrain=[&](glm::vec3 p,glm::vec3 dir,float length){
    RayHit hit;
    if (physics.Raycast(p,dir,length,hit,true))
      return QueryHit{true,-1,-1,hit.distance,hit.position,hit.normal};
    return QueryHit{};
  };
  context.height=physics.CharacterHeight();
  context.radius=Dims().radius;
  context.interactPressed=ActionPressed(*this,playerAsset.input,"Interact");
  context.interactReleased=!ActionDown(*this,playerAsset.input,"Interact");
  player_.Describe(*this, context);
  actorWorld.Step(dt, context);
  physics.StepActors(actorWorld,dt,&waterField);
  for (const auto& touch:physics.TakeWaterTouches()) waterTouches.push_back(touch);
  renderer.waterStirs=physics.TakeWaterStirs();
  if (const auto stir=player_.StirWater(Dims())) renderer.waterStirs.push_back(*stir);
  actorWorld.Deliver(physics.TakeHits(), &player_.RuntimePlayer());
  const float bottom = FallHeight();
  const auto& actors = actorWorld.Actors();
  for (int i = 0; i < int(actors.size()); ++i)
    if (actors[i].alive && actors[i].dynamicBody && actors[i].Pose().position.y < bottom) actorWorld.QueueDestroy(i);
  actorWorld.PoseBodies(context,dt);
  player_.Obey(*this, dt);  // after everything else: it may start the level again
  if (watch_.on) {
    // An automated run looks at the player from outside. The next picture starts from her own view again.
    camera.position=watch_.at+(watch_.follow?player_.BodyRoot().position:glm::vec3(0));
    camera.yawDeg=watch_.look.x;
    camera.pitchDeg=watch_.look.y;
  }
}

// This is also the headless smoke test's light submission boundary.
void App::CollectLights(std::vector<Light>& lights,RenderDebug& debug)
{
  lights.clear();
  if (mode_ == Mode::Play) player_.AddLights(*this, lights);
  const auto playerLights=uint32_t(std::count_if(lights.begin(),lights.end(),[](auto& l){return l.enabled;}));
  // Keep dynamic emitters outside the baked scene-light range.
  if (actorWorld.Running()) {
    for (const auto& actor : actorWorld.Actors())
      if (actor.alive && actor.visible) AppendActorLights(actor.asset,actor.Pose(),&actor.lights,lights);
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
  Motion().AppendLights(scene.lights,lights,true);
  const auto sceneBegin = enabledCount();
  Motion().AppendLights(scene.lights,lights,false);
  const auto sceneEnd = enabledCount();
  if (tools_) tools_->AddLights(*this, lights);
  debug.playerLights=playerLights;
  debug.sceneLightBegin=sceneBegin;
  debug.sceneLightEnd=sceneEnd;
}

#include "PerformanceOverlay.inl"
#include "CullingCheck.inl"

void App::HandleEvent(const SDL_Event& e)
{
  ImGui_ImplSDL3_ProcessEvent(&e);
  if (e.type == SDL_EVENT_QUIT) RequestQuit();
  if (e.type == SDL_EVENT_MOUSE_MOTION) input.mouseDelta += glm::vec2(e.motion.xrel, e.motion.yrel);
  if (e.type == SDL_EVENT_MOUSE_WHEEL) input.wheel += e.wheel.y;
  if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) input.pressed.set(e.key.scancode);
  if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button < input.mousePressed.size()) input.mousePressed.set(e.button.button);
  if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP)
    if (e.button.button < input.mouseHeld.size()) input.mouseHeld.set(e.button.button, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
  if (e.type == SDL_EVENT_GAMEPAD_ADDED) input.pad.Connected(e.gdevice.which);
  if (e.type == SDL_EVENT_GAMEPAD_REMOVED) input.pad.Removed(e.gdevice.which);
  if (tools_) tools_->OnEvent(*this, e);
}

std::map<std::string, std::string> App::State()
{
  std::map<std::string, std::string> all;
  char text[96];
  all["mode"] = mode_ == Mode::Play ? "play" : "edit";
  std::snprintf(text, sizeof(text), "%.2f,%.2f,%.2f", camera.position.x, camera.position.y, camera.position.z);
  all["camera"] = text;
  all["unsaved"] = std::to_string(unsaved.size());
  all["placing"] = placing;
  all["objects"] = std::to_string(scene.objects.size());
  all["sky"] = scene.render.sun.model == SkyModel::Atmosphere ? "atmosphere" : "gradient";
  all["bodies"] = std::to_string(poses_.size());         // with bones, on the graphics card
  all["bodies.still"] = std::to_string(bodiesStill_);   // that found no room there
  all["bodies.bent"] = std::to_string(gpu.skins.bodies); // in the last frame
  if (mode_ == Mode::Play) {
    const auto& go = player_.Attachments().going;
    std::snprintf(text, sizeof(text), "%.3f,%.3f,%.3f", go.at.x, go.at.y, go.at.z);
    all["player"] = text;
    std::snprintf(text, sizeof(text), "%.2f", go.speed);
    all["player.speed"] = text;
    all["player.ground"] = go.ground ? "1" : "0";
    std::snprintf(text, sizeof(text), "%.2f", go.side);
    all["player.side"] = text;
    std::snprintf(text, sizeof(text), "%.2f", go.forward);
    all["player.forward"] = text;
    std::snprintf(text, sizeof(text), "%.2f", go.crouch);
    all["player.crouch"] = text;
    std::snprintf(text, sizeof(text), "%.2f", player_.LastDrop());
    all["player.drop"] = text;
    all["player.swims"] = go.swims ? "1" : "0";
    all["player.under"] = player_.InWater().under ? "1" : "0";
    std::snprintf(text, sizeof(text), "%.2f", go.water);
    all["player.water"] = text;
    all["player.view"] = player_.FirstPerson() ? "eyes" : "behind";
    std::snprintf(text, sizeof(text), "%.0f", player_.BodyRoot().rotationDeg.y);
    all["player.yaw"] = text;
    std::snprintf(text, sizeof(text), "%.2f", glm::distance(camera.position, go.at + glm::vec3(0, Dims().eyeHeight, 0)));
    all["player.arm"] = text;
    for (const auto& part : player_.Attachments().asset.components)
      if (const auto* mesh = std::get_if<MeshPart>(&part); mesh && mesh->body) {
        all["player.state"] = std::to_string(mesh->pose.state);
        // The furthest a standing foot went over the ground since Play began, millimetres.
        std::snprintf(text, sizeof(text), "%.1f", 1000 * mesh->body->Slide());
        all["player.slide"] = text;
        std::snprintf(text, sizeof(text), "%.0f", mesh->body->LookYaw());
        all["player.look"] = text;
      }
  }
  // Who the player is, the file a save of her goes to, and what stands in the way of it: nothing, a player the level
  // asked for in vain, or her own file that cannot be read.
  all["player.name"] = playerAsset.name;
  all["player.file"] = std::filesystem::path(options.playerPath).filename().string();
  all["player.trouble"] = playerLoadFailure.empty() ? "none" : playerActorFailed_ ? "level" : "file";
  all["actors"] = std::to_string(scene.actors.size());
  all["lights"] = std::to_string(scene.lights.size());
  if (mode_ == Mode::Play) for (const auto& actor : actorWorld.Actors()) if (actor.alive && actor.dynamicBody && !actor.name.empty()) {
    // A loose thing by its name: height, metres of it under water, and the water above it.
    const auto at = actor.Pose().position;
    std::snprintf(text, sizeof(text), "%.3f", at.y);
    all["height." + actor.name] = text;
    std::snprintf(text, sizeof(text), "%.3f", actor.going.water);
    all["water." + actor.name] = text;
  }
  all["waters"] = std::to_string(scene.render.water.bodies.size());
  if (mode_ == Mode::Play) {
    const auto feet = physics.CharacterFeet();
    std::snprintf(text, sizeof(text), "%.2f,%.2f,%.2f", feet.x, feet.y, feet.z);
    all["player"] = text;
    all["paused"] = paused_ ? "1" : "0";
    all["grounded"] = physics.CharacterOnGround() ? "1" : "0";
    all["respawns"] = std::to_string(player_.Respawns());
    all["restarts"] = std::to_string(restarts_);
    const auto* body = Find<CharacterMovement>(player_.Attachments().asset);
    std::snprintf(text, sizeof(text), "%.0f", std::min(player_.Health(), body ? body->health.max : 0.0f));
    all["health"] = text;
    const auto& back = player_.Checkpoint().feet;
    std::snprintf(text, sizeof(text), "%.2f,%.2f,%.2f", back.x, back.y, back.z);
    all["checkpoint"] = text;
    all["live actors"] = std::to_string(std::count_if(actorWorld.Actors().begin(), actorWorld.Actors().end(), [](auto& a) { return a.alive; }));
  }
  if (tools_) tools_->State(*this, all);
  return all;
}

// ---------------------------------------------------------------------------
// Mountains
// ---------------------------------------------------------------------------
void App::ShowPeaks(std::shared_ptr<const peaks::Peaks> land)
{
  if (peaks_.read.valid()) peaks_.read = {};  // what is shown now is newer than the file
  peaks_.failure.clear();
  peaks_.shown = std::move(land);
}

void App::UpdatePeaks()
{
  std::string file = options.peaks;
  if (file.empty() && !scene.peaks.file.empty())
    file = (std::filesystem::path(options.scenePath).parent_path() / scene.peaks.file).lexically_normal().string();
  if (file != peaks_.file) {
    ShowPeaks(nullptr);
    peaks_.file = file;
    peaks_.keepsPlace = options.peaks.empty();
    if (!file.empty()) peaks_.read = std::async(std::launch::async, [file] { return peaks::Read(file); });
  }
  if (peaks_.read.valid() && peaks_.read.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    try {
      peaks_.shown = peaks_.read.get();
      const auto& land = *peaks_.shown;
      if (!peaks_.keepsPlace) scene.peaks.centre = land.centre, scene.peaks.turnDeg = land.turnDeg;
      SDL_Log("Mountains: %s, %.1f km wide, %d points, %.0f to %.0f m", file.c_str(), land.main.Width() * .001f, land.main.points,
              land.main.lowest, land.main.highest);
    } catch (const std::exception& e) {
      peaks_.failure = e.what();
      SDL_Log("%s", e.what());
    }
  }
  // Mountains are seen from far. Everything else keeps the distance it always had.
  const bool land = peaks_.shown && scene.peaks.enabled;
  camera.farZ = !land ? Camera{}.farZ : camera.Orthographic() ? 12000.f : 120000.f;
}

bool App::RaycastPeaks(const glm::vec3& from, const glm::vec3& way, float& t) const
{
  if (!peaks_.shown || !scene.peaks.enabled) return false;
  const auto& land = *peaks_.shown;
  const auto& place = scene.peaks;
  return peaks::Raycast(land, peaks::ToLevel(peaks::ToLand(from, place.centre, place.turnDeg), land.centre, land.turnDeg),
                        peaks::ToLevel(peaks::ToLand(way, {}, place.turnDeg), {}, land.turnDeg), t);
}

std::optional<float> App::PeaksHeight(glm::vec2 xz) const
{
  if (!peaks_.shown || !scene.peaks.enabled) return std::nullopt;
  const auto p = peaks::ToLand({xz.x, 0, xz.y}, scene.peaks.centre, scene.peaks.turnDeg);
  return scene.peaks.centre.y + peaks::HeightFromMiddle(*peaks_.shown, {p.x, p.z});
}

std::string App::Working()
{
  if (peaks_.read.valid()) return "mountains";
  if (!renderer.SurfacesReady()) return "shaders";
  if (renderer.TexturesArriving()) return "textures";
  return tools_ ? tools_->Working(*this) : "";
}

// ---------------------------------------------------------------------------
// Saving, closing and recovery
// ---------------------------------------------------------------------------
std::vector<Document> App::Documents()
{
  std::vector<Document> all;
  if (tools_) tools_->Documents(*this, all);
  return all;
}

void App::SaveWork(const DocumentFilter& wanted)
{
  const std::string result = SaveDocuments([this] { return Documents(); }, wanted).Text();
  nextLook_ = 0.0;
  SDL_Log("%s", result.c_str());
  if (tools_) tools_->WorkMessage(*this, result);
}

// Somebody, or the script of an automated run, can answer a question.
bool App::Attended() const
{
  if (!tools_ || options.hideUi) return false;
  return !options.script.steps.empty() || (!options.offscreen && !options.exitAfterFrames && !options.carverDragBench);
}

void App::RequestQuit()
{
  if (Attended()) leave.Ask({"closing", "close", {}, [this] { quit_ = leftOnPurpose_ = true; }});
  else quit_ = true;
}

// A drag whose tool was hidden meanwhile ends with the mouse button.
bool App::Dragging()
{
  const bool mouse = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseReleased(ImGuiMouseButton_Left);
  return mouse && (ImGui::IsAnyItemActive() || tools_->Editing(*this));
}

// Once a frame, between the edits of two frames.
void App::UpdateWork()
{
  WatchMoves();
  if (!toolsStarted_) return;
  const bool dragging = Dragging();
  const bool rest = !dragging && !ImGui::IsAnyItemActive();  // the documents hold what is on screen
  if (rest && std::exchange(saveRequested_, false)) SaveWork();
  const bool asked = leave.Waiting();
  if (rest) leave.Step([this] { return Documents(); });
  if (leave.Waiting() && !asked && !options.offscreen) {
    if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(window);
    SDL_RaiseWindow(window);
  }
  const double now = static_cast<double>(SDL_GetTicks()) * 1e-3;
  if (mode_ == Mode::Play) {
    if (leave.Waiting()) EnterEdit();
    else if (!recovery.Due(now)) return;  // Play changes no document
  }
  if (lostWork && lostWorkAnswer_) {
    bool done = true;
    if (*lostWorkAnswer_) {
      lostWork->Restore();
      recovery.WriteNow(Documents());  // before its only other copy goes
      done = recovery.Problem().empty();
    }
    if (done) {
      lostWork->Remove(recovery);
      searchedFor_.clear();  // an earlier session may have lost some too
    }
    lostWork.reset();
  }
  lostWorkAnswer_.reset();

  // The list for the status bar and the copies. Making it compares whole
  // documents with their files, so not every frame. Saving and closing make their own.
  if (now < nextLook_) return;
  nextLook_ = now + 0.25;
  const std::vector<Document> documents = Documents();
  unsaved = UnsavedTitles(documents);
  recovery.Update(documents, now, !dragging);
  if (!recovery.On() || lostWork || mode_ == Mode::Play || searchedFor_ == options.scenePath) return;
  searchedFor_ = options.scenePath;
  std::set<std::string> elsewhere;
  lostWork = FindLostWork(recovery, [&](const RecoveryCopy& copy) {
    auto apply = tools_->Recover(*this, copy);
    if (!apply && std::filesystem::path(copy.files.at(0)).parent_path() == std::filesystem::path(options.scenePath).parent_path())
      elsewhere.insert(copy.title);
    return apply;
  });
  if (!elsewhere.empty())
    tools_->WorkMessage(*this, "Unsaved work kept for " + NameList({elsewhere.begin(), elsewhere.end()}) + ". Open it to restore the work.");
}

// Ctrl+S and Ctrl+Shift+S belong to the editor as a whole: no window or text
// field takes them, and none has to pass them on.
void App::SaveShortcuts()
{
  if (!tools_ || mode_ != Mode::Edit) return;
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl && !io.KeyAlt && !io.KeySuper && !lostWork && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
    if (io.KeyShift) {
      if (!leave.Waiting()) Request(kCmdSaveAs);
    } else if (leave.Waiting()) {
      leave.Answer(LeaveQuestion::Reply::Save);
    } else {
      RequestSave();
    }
  }
  // End what is being typed: its field takes the text when it is drawn in this
  // frame. Not with a mouse button in use, that would eat the click.
  const bool wanted = saveRequested_ || (leave.Open() && !leave.Waiting());
  if (wanted && !ImGui::IsAnyMouseDown() && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) ImGui::ClearActiveID();
}

void App::Run()
{
  FrameMeter meter;
  GpuPassMeter gpuMeter,checkMeter[2];
  std::vector<float> checkCosts[2];
  uint64_t checkStart=0;
  int profileFrame=0;
  static constexpr std::array benchLabels{"Frame interval","Game","Tools","Brush sync","Render submit","Wait for GPU",
    "  setup + lights","  visibility + batches + records","  sun shadows","  local shadows","  depth prepass","  fog","  main pass","  post + UI"};
  std::array<std::vector<float>,benchLabels.size()> benchCpu;
  FrameMeter::Times previous{};
  Mode measuredMode=mode_;
  glm::vec2 measuredSize{};
  std::string measuredScene;
  int measuredLimit=-1;
  bool measuredSync=false, sampling=false;
  RenderPreferences measuredSettings{};
  uint64_t last = SDL_GetPerformanceCounter();
  int frame = 0;
  double measuredMs = 0.0;
  int measuredFrames = 0;
  int readyFrames=0;
  uint64_t peakLocal=0, peakShared=0;
  std::vector<double> tileTimes, featureDisabled;
  uint64_t shadowFaces=0,reusedFaces=0,staticHits=0,staticFills=0,shadowDraws=0;
  uint32_t peakDroppedLampCells=0;
  const bool scripted = !options.script.steps.empty();
  int playedFrame = -1, held = 0, calm = 0;
  uint64_t waitedSince = 0;
  InputScript::Host scriptHost;
  scriptHost.send = [this](const SDL_Event& event) { HandleEvent(event); };
  scriptHost.pixel = [this](glm::vec3 p) {
    glm::vec2 at;
    return WorldToPixels(p, at) ? std::optional(at) : std::nullopt;
  };
  scriptHost.hold = [this](SDL_Scancode key, bool down) { input.forced.set(size_t(key), down); };
  scriptHost.pad = [this](int button, bool down) { input.pad.forced.set(size_t(button), down); };
  scriptHost.stick = [this](bool right, glm::vec2 at) { (right ? input.pad.forcedRight : input.pad.forcedLeft) = at; };
  scriptHost.camera = [this](glm::vec3 at, glm::vec2 look) {
    camera.position = at;
    camera.yawDeg = look.x;
    camera.pitchDeg = look.y;
  };
  scriptHost.watch = [this](glm::vec3 at, glm::vec2 look, bool follow) { watch_ = {true, follow, at, look}; };
  scriptHost.stand = [this](glm::vec3 at, float yaw) {
    const PlaySpot spot{at, yaw, playPitch_};
    player_.Reset(spot);
    PlacePlayer(spot);
  };
  scriptHost.look = [this](glm::vec2 look) { playYaw_ = look.x; playPitch_ = look.y; };
  scriptHost.state = [this](const std::string& name) {
    const auto all = State();
    const auto found = all.find(name);
    return found == all.end() ? std::nullopt : std::optional(found->second);
  };
  // The level's render settings as its file writes them, one value replaced, read back.
  scriptHost.set = [this](const std::string& name, const std::string& value) {
    json all = scene.render;
    std::string path = "/" + name;
    std::replace(path.begin(), path.end(), '.', '/');
    const json::json_pointer at(path);
    if (!all.contains(at)) return false;
    json to = json::parse(value, nullptr, false);
    all[at] = to.is_discarded() ? json(value) : to;  // a name of a choice is no JSON
    all.get_to(scene.render);
    return true;
  };
  if (scripted) {
    ImGui::GetCurrentContext()->TestEngineHookItems = true;
    if (options.offscreen) ImGui::GetIO().MouseDrawCursor = true;  // no system cursor in a picture
  }
  renderer.captureFilm = options.film.path;
  renderer.captureTo = options.film.On() ? std::function<void(SDL_Surface*)>([this](SDL_Surface* shot) { options.film.Add(shot); }) : nullptr;
  while (!quit_) {
    if (!gpu.memory.Sample()) break;
    // Input.
    input.mouseDelta = glm::vec2(0.0f);
    input.wheel = 0.0f;
    input.pressed.reset();
    input.mousePressed.reset();
    clickConsumed = false;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      // Offscreen runs take no keyboard or mouse input but their script's.
      if (options.offscreen && e.type != SDL_EVENT_QUIT && e.type != SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) continue;
      HandleEvent(e);
    }
    // A script's frames stand still while a "wait" lasts. Its steps must not run twice.
    if (frame != playedFrame) {
      playedFrame = frame;
      options.script.Play(frame, SDL_GetWindowID(window), scriptHost);
      if (!options.script.failure.empty()) {
        SDL_Log("%s", options.script.failure.c_str());
        std::fprintf(stderr, "%s\n", options.script.failure.c_str());
        tileCheckFailed = quit_ = true;
      }
    }
    input.pad.Read();
    if (scripted) ScriptItems::NextFrame();
    glm::vec4 full;
    {
      float mx = 0, my = 0;
      SDL_GetMouseState(&mx, &my);
      int ww = 1, wh = 1, pw = 1, ph = 1;
      SDL_GetWindowSize(window, &ww, &wh);
      SDL_GetWindowSizeInPixels(window, &pw, &ph);
      input.mousePixels = glm::vec2(mx * pw / static_cast<float>(ww), my * ph / static_cast<float>(wh));
      if (options.script.cursor.x >= 0.0f) input.mousePixels = options.script.cursor;
      // The 3D view: the whole window unless the editor (Edit mode, UI shown)
      // has set its dock area; always inside the window.
      full={0.0f, 0.0f, static_cast<float>(std::max(pw, 1)), static_cast<float>(std::max(ph, 1))};
      if (mode_ == Mode::Play || !tools_ || options.hideUi || viewRect.z < 1.0f || viewRect.w < 1.0f) viewRect = full;
      viewRect.x = std::clamp(viewRect.x, 0.0f, full.z - 1.0f);
      viewRect.y = std::clamp(viewRect.y, 0.0f, full.w - 1.0f);
      viewRect.z = std::clamp(viewRect.z, 1.0f, full.z - viewRect.x);
      viewRect.w = std::clamp(viewRect.w, 1.0f, full.w - viewRect.y);
    }
    commands_ = pendingCommands_;
    pendingCommands_ = 0;
    UpdateWork();
    if (Requested(kCmdPlay) && mode_ == Mode::Edit) EnterPlay();
    if (mode_ == Mode::Edit) {
      // One undo order across tools: the most recent step, whoever made it.
      // A step whose tool can no longer undo it (history trimmed) is skipped.
      if (Requested(kCmdUndo))
        while (undo.NextUndo() && !undo.PopUndo().owner->Undo(*this)) {}
      if (Requested(kCmdRedo))
        while (undo.NextRedo() && !undo.PopRedo().owner->Redo(*this)) {}
    }

    float limiterMs=0;
    const int limit = options.bench ? 0 : options.exitAfterFrames ? AppOptions::MaxAutomationFps : fpsLimit;
    if (limit > 0) {
      const double elapsed = double(SDL_GetPerformanceCounter() - last) / SDL_GetPerformanceFrequency();
      const double remaining = 1.0 / limit - elapsed;
      if (remaining > 0) {
        const auto begin=SDL_GetPerformanceCounter();
        SDL_DelayPrecise(uint64_t(remaining * 1e9));
        limiterMs=float(1000.0*(SDL_GetPerformanceCounter()-begin)/SDL_GetPerformanceFrequency());
      }
    }
    const uint64_t now = SDL_GetPerformanceCounter();
    const float rawDt = static_cast<float>(now - last) / static_cast<float>(SDL_GetPerformanceFrequency());
    // With --step every frame is equally long. It stands still while a script waits.
    const float dt = Clock::step > 0 ? (held ? 0.0f : float(Clock::step)) : std::min(rawDt, 0.1f);
    last = now;
    frameHistory[historyIndex] = rawDt * 1000;
    historyIndex = (historyIndex + 1) % int(frameHistory.size());
    frameMs = frameMs * 0.9f + rawDt * 1000.0f * 0.1f;
    if (frame >= 30) {  // skip start-up frames
      measuredMs += rawDt * 1000.0;
      ++measuredFrames;
    }

    // Mode switching. F1 toggles Edit/Play when tools exist; Esc frees the mouse in Play.
    if (tools_ && input.Pressed(SDL_SCANCODE_F1) && !leave.Waiting() && !lostWork) {
      if (mode_ == Mode::Play) EnterEdit();
      else EnterPlay();
    }
    if (mode_ == Mode::Play && input.Pressed(SDL_SCANCODE_ESCAPE)) {
      if (playMouseFree) FreePlayMouse(false);  // first the card, then the game
      else if (tools_) EnterEdit();
      else RequestQuit();
    }
    if (mode_ == Mode::Play) PlayKeys();

    // F1 and the toolbar can enter Play after the input viewport was read.
    if (mode_==Mode::Play) viewRect=full;
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    if (Clock::step > 0) ImGui::GetIO().DeltaTime = std::max(dt, 1e-4f);
    if (!layoutToLoad.empty()) LoadPanels();
    ImGui::NewFrame();
    SaveShortcuts();
    const auto& io=ImGui::GetIO();
    const bool meterKey=input.Pressed(SDL_SCANCODE_F4) && (mode_==Mode::Play || LevelShortcuts()) && !io.WantTextInput && !io.KeyAlt && !io.KeyCtrl && !io.KeySuper;
    if (meterKey && !io.KeyShift) {
      view.performanceOverlay=!view.performanceOverlay;
      if (tools_) ImGui::MarkIniSettingsDirty();
    }
    const auto gameStart=SDL_GetPerformanceCounter();
    BeginIm3dFrame(dt);

    camera.fovDeg = scene.render.fovDeg;
    UpdatePeaks();
    if (mode_ == Mode::Play) {
      if (terrain_) terrain_->Update(*this);
      if (!paused_) UpdatePlay(dt);
      else if (std::exchange(stepOnce_, false)) {
        UpdatePlay(Player::kStep);
        Clock::Forward(Player::kStep);
      }
      player_.DrawHud(*this);
    }
    else if (view.peopleMove && !Showing()) animationTime_+=dt;
    const uint64_t toolsStart = SDL_GetPerformanceCounter();
    previewAsset.clear();
    if (tools_) {
      tools_->BeginFrame(*this);
      tools_->Update(*this, dt);
      toolsStarted_ = true;
      if (renderPreferencesDirty && !ImGui::IsAnyItemActive()) SaveRenderPreferences();
      if (mode_==Mode::Edit) ResolveModels();
    }
    const double tickMs = 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency());
    toolsMs = static_cast<float>((SDL_GetPerformanceCounter() - toolsStart) * tickMs);

    const bool showMeter=view.performanceOverlay && !options.hideUi && (mode_==Mode::Play || !viewportCovered);
    const bool growing=renderer.plants.ground && !renderer.plants.ground->Empty(); // plants keep to a part of the frame
    renderer.measureGPU=showMeter || growing || (options.offscreenSize.x && !options.screenshotPath.empty());
    if (showMeter) {
      // The interval ending at "now" belongs to the previous submitted frame.
      // Discard transitions rather than combining two levels or resolutions.
      const auto size=ViewportPixels();
      if(!sampling || measuredMode!=mode_ || size!=measuredSize || measuredScene!=options.scenePath ||
         measuredLimit!=limit || measuredSync!=options.noVsync || measuredSettings!=CurrentRenderPreferences() ||
         (meterKey && io.KeyShift)) {
        meter={};
        gpuMeter={};
        renderer.gpuTimers.Reset();
        measuredMode=mode_;
        measuredSize=size;
        measuredScene=options.scenePath;
        measuredLimit=limit;
        measuredSync=options.noVsync;
        measuredSettings=CurrentRenderPreferences();
      } else {
        previous.frame=rawDt*1000.f;
        previous.limiter=limiterMs;
        meter.Record(previous);
      }
      gpuMeter.Record(renderer.gpuTimers.Latest(),float(rawDt*1000.0));
      DrawPerformanceOverlay(*this,meter,gpuMeter.report);
    }
    sampling=showMeter;
    if (!renderer.SurfacesReady()) {
      const auto progress=renderer.ShaderProgress();
      char text[96];
      std::snprintf(text,sizeof(text),"Preparing shaders for this graphics card. First launch only (%d of %d)",progress.x,progress.y);
      const auto size=ImGui::CalcTextSize(text);
      const ImVec2 at(viewRect.x+(viewRect.z-size.x)*.5f,viewRect.y+(viewRect.w-size.y)*.5f);
      auto* draw=ImGui::GetForegroundDrawList();
      draw->AddRectFilled({at.x-16,at.y-10},{at.x+size.x+16,at.y+size.y+10},IM_COL32(20,20,24,230),6);
      draw->AddText(at,IM_COL32(240,240,240,255),text);
    }
    Im3d::EndFrame();
    ImGui::Render();

    std::vector<DrawItem> items;
    const auto brushStart = SDL_GetPerformanceCounter();
    SyncBrushMeshes();
    // The scene of a showroom stands in for the level while this frame is drawn, and only then.
    struct StandIn {
      App& app;
      const bool on;
      void Swap() {if (on) {std::swap(app.scene,app.showroom->scene);std::swap(app.camera,app.showroom->camera);}}
      explicit StandIn(App& a):app(a),on(a.Showing()) {Swap();}
      ~StandIn() {Swap();}
    } standIn(*this);
    SyncModels();
    brushMs = float((SDL_GetPerformanceCounter() - brushStart) * tickMs);
    items.reserve(scene.objects.size() + 64);
    if (standIn.on) {
      const auto& show=*showroom;
      if (show.floor>0) {
        DrawItem floor;
        floor.mesh=&PrimitiveMesh(PrimitiveShape::Cylinder);
        floor.model=ToMatrix({{0,-.05f,0},{},{show.floor,.1f,show.floor}});
        floor.primitive=int(PrimitiveShape::Cylinder);
        floor.albedo=glm::vec3(.42f,.43f,.45f);
        floor.grid=false;
        items.push_back(floor);
      }
      DrawItem body;
      body.model=show.place;
      body.albedo=glm::vec3(1);
      body.grid=false;
      ModelDraws(items,body,show.model,nullptr,&show.pose);
    } else for (const auto* solid : uploadedGeometry_->Solids(scene.objects)) {
      const auto& o = *solid;
      if (EditorHidden({LevelKind::Object,o.id})) continue;
      DrawItem item;
      if (o.brushType == BrushType::Standalone) {
        item.mesh = &PrimitiveMesh(o.shape);
        item.model = ToMatrix(actorWorld.Running() ?
          Motion().World({LevelKind::Object,o.id},o.transform) : o.transform);
      } else {
        const auto brush = brushMeshes_.find(o.id);
        if (brush == brushMeshes_.end()) continue;
        item.mesh = &brush->second;
        item.model = glm::mat4(1);
      }
      item.castShadows = o.castShadows;
      item.staticSurface = o.affectsGI && (o.brushType != BrushType::Standalone || o.mobility == Mobility::Static);
      item.surfaceOwner = item.staticSurface ? o.id : 0;
      item.albedo = o.albedo.rgb;
      item.materialName = o.material;
      item.primitive = int(o.shape);
      item.projection = o.brushType == BrushType::Standalone ? Projection::Primitive : Projection::Dominant;
      if(o.brushType==BrushType::Standalone && o.model.empty() &&
         item.staticSurface && surfelPreview) {
        for(const auto& r:surfelPreview->mappedImports) {
          if(!r.Matches(o.id,item.model,item.mesh->vertexCount,&UnitMesh(o.shape),1u+unsigned(o.shape))) continue;
          item.terrainVolume=surfelPreview.get();
          item.terrainFirst=r.first;
          item.terrainCount=r.count;
          item.mappedBrush=true;
          break;
        }
      }
      const MeshData* refined=nullptr;
      if(o.brushType!=BrushType::Standalone && item.staticSurface && surfelPreview && uploadedGeometry_) {
        const auto* volume=surfelPreview.get();
        const auto original=uploadedGeometry_->surfaces.find(o.id);
        for(const auto& r:volume->mappedImports) {
          if(!r.brush || r.owner!=o.id || original==uploadedGeometry_->surfaces.end() ||
             r.brushMesh.lock()!=original->second) continue;
          // Use the same index layout for every pass. Keeping the original GPU
          // mesh makes switching off a bake or editing the cut immediate.
          if(r.refined) {
            if(r.count!=r.refined->vertices.size()) continue;
            auto& draw=bakedBrushes_[o.id];
            if(draw.surface!=r.refined) {
              gpu.DestroyMesh(draw.mesh);
              draw.surface=r.refined;
              const Object* brush=&o;
              draw.mesh=gpu.CreateMeshes({r.refined.get()},true,{},{&brush,1}).front();
            }
            draw.used=true;
            if(draw.mesh.vertexCount!=r.count || !draw.mesh.indexCount) continue;
            refined=draw.surface.get();
            item.mesh=&draw.mesh;
          }
          if(r.count!=item.mesh->vertexCount) continue;
          item.terrainVolume=volume;
          item.terrainFirst=r.first;
          item.terrainCount=r.count;
          item.mappedBrush=true;
          break;
        }
      }
      if (o.brushType==BrushType::Standalone && !o.model.empty()) {
        item.staticImport=o.mobility==Mobility::Static;
        ModelDraws(items,item,o.model,&o);
      } else if (o.brushType!=BrushType::Standalone && o.faceMaterials.Any()) {
        const auto& ranges=refined ? refined->faceCounts:uploadedGeometry_->surfaces.at(o.id)->faceCounts;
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
    for(auto it=bakedBrushes_.begin();it!=bakedBrushes_.end();) {
      if(it->second.used) {
        it->second.used=false;
        ++it;
      } else {
        gpu.DestroyMesh(it->second.mesh);
        it=bakedBrushes_.erase(it);
      }
    }
    if (!standIn.on) {
      AddActorDrawItems(items);
      if (terrain_) terrain_->AddDrawItems(*this,items);
      if (tools_) tools_->AddDrawItems(*this, items);
      AddPlants(items, frame);
    }
    gpu.BendAll();
    if (!options.screenshotPath.empty() && options.exitAfterFrames > 0 && frame + 1 == options.exitAfterFrames)
      renderer.RequestCapture(options.screenshotPath);
    if (options.film.Wants(frame) && !held) {
      options.film.Moment(frame, double(frame) * Clock::step);
      renderer.RequestCapture(options.film.path);
    }
    // Alternate ABBA within a single guarded run. Exclude warmup and
    // the final screenshot. Restore all features for the capture.
    const auto& compare=options.compareCost;
    const bool profiling=options.offscreenSize.x && !options.screenshotPath.empty();
    const bool ready=profiling && (!options.ReadOnlyProbes() ||
        (renderer.SurfaceReady() && (!scene.render.skyOcclusion || skyVolume) &&
         (!renderer.Captures() || renderer.ProbesResident())));
    const bool omitFeature=!compare.empty() && (profiling ? ready : tileCheckReady) &&
        frame+1<options.exitAfterFrames && (((profiling ? profileFrame : readyFrames)+1)&2);
    const uint64_t renderStart = SDL_GetPerformanceCounter();
    std::vector<Light> lights;
    RenderDebug debug;
    if (!standIn.on) ApplyView(items, debug);
    // Docking updates its center rectangle even when ImGui draw data
    // is hidden. Force full render coverage for finite comparisons.
    if(options.tileCheck>=0) viewRect=glm::vec4(0,0,1920,1080);
    renderer.SetViewRect(viewRect);
    // Draft views are unlit. Perspective-only effects use the authored
    // settings again as soon as the editor or player returns to perspective.
    const bool drafting=camera.Orthographic();
    if(drafting) {
      const bool grid=debug.grid;
      debug={};
      debug.grid=grid;
    } else if (standIn.on) {
      lights=scene.lights;
      debug.sceneLightEnd=uint32_t(lights.size());
    } else CollectLights(lights,debug);
    const auto* inspection=!drafting && mode_==Mode::Edit && tools_ && !gameView && !standIn.on ? DiagnosticFor(view.mode) : nullptr;
    renderer.displayGamma=(!drafting && (mode_==Mode::Play || standIn.on || gameView || view.mode==ViewMode::Lit))
        ? std::clamp(view.displayGamma,1.6f,2.8f) : 2.2f;
    renderer.fogView=inspection ? inspection->fog : 0;
    renderer.reflectionView=inspection ? inspection->reflection : 0;
    renderer.driven.options.lightView=inspection ? inspection->light : 0;
    if (const auto at=options.carverDebug.find("lightview"); at!=std::string::npos && at+9<options.carverDebug.size())
      renderer.driven.options.lightView=std::clamp(options.carverDebug[at+9]-'0',0,5);
    renderer.driven.options.clusterView=inspection && inspection->mode==ViewMode::ClusterLod;
    renderer.adaptiveView=inspection && inspection->mode==ViewMode::AdaptiveDisplacement;
    if (!renderer.driven.options.clusterView) renderer.driven.options.freezeClusters=false;
    renderer.SetSkyVolume(standIn.on ? nullptr : skyVolume);
    if (standIn.on) renderer.SetReflections(nullptr);
    renderer.SetMaterials(scene.materials);
    auto lighting=standIn.on ? nullptr : surfelPreview;
    if(debug.surfelLighting && (debug.surfaceDiagnostic==6 || debug.surfaceDiagnostic==7 || debug.surfaceDiagnostic==11 || debug.surfaceDiagnostic==15)) {
      if(surfelPreview && tileView && tileViewMode==debug.surfaceDiagnostic) {
        // TileDiagnostic copies the verified layout and replaces only
        // sample values. Keep draws paired with the selected atlas for
        // every diagnostic, including raw and filtered comparisons.
        lighting=tileView;
        for(auto& item:items)
          if(item.terrainVolume==surfelPreview.get()) item.terrainVolume=lighting.get();
      } else debug.surfaceDiagnostic=0;
    }
    renderer.SetSurfaceVolume(scene.render.StaticProbes() || scene.render.UsesSurfaces() || debug.surfelLighting || options.tileCheck>0 ? lighting : nullptr);
    if (gpu.UploadFailed()) {
      if(options.tileCheck>=0) tileCheckFailed=true;
      SDL_Log("GPU mesh upload failed: %s", SDL_GetError());
      break;
    }
    const RenderSettings* settings=&scene.render;
    std::optional<RenderSettings> movingFog;
    if(drafting) {
      auto& draft=movingFog.emplace();
      draft.sunShadows=draft.sunContainment=draft.skyOcclusion=false;
      draft.sun.sunIntensity=0;
      draft.exposure=scene.render.exposure;
      draft.grade.bloom=false;
      draft.sun.skyTop.rgb=draft.sun.skyHorizon.rgb=draft.sun.ground.rgb=glm::vec3(.055f,.066f,.082f);
      settings=&draft;
    } else if (actorWorld.Running() && !scene.render.fogZones.empty()) {
      movingFog=scene.render;
      Motion().ApplyFog(*movingFog);
      settings=&*movingFog;
    }
    const auto savedOptions=renderer.driven.options;
    const auto savedQuality=renderer.quality;
    const auto savedPlants=renderer.plants.options;
    if(compare=="two-phase") renderer.driven.options.twoPhase=true;
    renderer.showWater=!options.noWater && !(omitFeature && compare=="water");
    if(options.waterTime>=0) renderer.waterClock=std::max(options.waterTime-std::max(options.exitAfterFrames-1-frame,0)/60.f,0.f);
    if(omitFeature) {
      debug.comparisonFrame=true;
      if(compare=="lit-shader") debug.generalProbeShader=true;
      else if(compare=="shadow-filter") renderer.driven.options.skipFilter=true;
      else if(compare=="height-shadows") {
        for(auto& light:lights) light.heightFieldShadows=false;
      }
      else if(compare=="probe-shader") debug.generalProbeShader=true;
      else if(compare=="local") renderer.driven.options.isolateLocal=true;
      else if(compare=="surface-lights") renderer.driven.options.skipDirect=true;
      else if(compare=="fog-lights") renderer.driven.options.isolateFog=true;
      else if(compare=="multidraw") renderer.driven.options.multidraw=false;
      else if(compare=="two-phase") renderer.driven.options.twoPhase=false;
      else if(compare=="anisotropy") renderer.quality.anisotropy=1;
      else if(compare=="occlusion") renderer.quality.ambientOcclusion=0;
      else if(compare=="contact") renderer.quality.contactShadows=false;
      else if(compare=="draw-counts") renderer.driven.options.drawCounts=false;
      else if(compare=="lamp-contact") renderer.quality.contactLamps=0;
      else if(compare=="lamp-mask") renderer.driven.options.lampMask=false;
      else if(compare=="lamp-shadows") renderer.driven.options.skipMaps=true;
      else if(compare=="lamp-half") renderer.driven.options.halfLamps=false;
      else if(compare=="view-slices") renderer.driven.options.viewSlices=false;
      else if(compare=="hiz") renderer.driven.options.hiz=false;
      else if(compare=="plants") renderer.plants.options.wanted=0;
      else if(compare=="lod") renderer.driven.options.lod=false;
      else {
        if(!movingFog) movingFog=scene.render;
        if(compare=="gather") movingFog->indirectIntensity=0;
        if(compare=="fog") movingFog->volumetricFog=false;
        if(compare=="ssr") movingFog->screenReflections=false;
        settings=&*movingFog;
      }
    }
    if (options.autoExposure) {
      if (!movingFog) movingFog=*settings;
      movingFog->autoExposure=true;
      settings=&*movingFog;
    }
    // The editor's view of the water: without what is hidden there, and with what a tool is about to put down.
    const auto hiddenWater=editorHidden.lower_bound({LevelKind::Water,0});
    if (mode_==Mode::Edit && !gameView && (waterPreview || (hiddenWater!=editorHidden.end() && hiddenWater->kind==LevelKind::Water))) {
      if (!movingFog) movingFog=*settings;
      for (auto& body:movingFog->water.bodies) if (EditorHidden({LevelKind::Water,body.id})) body.enabled=false;
      if (waterPreview) movingFog->water.bodies.push_back(*waterPreview);
      settings=&*movingFog;
    }
    waterPreview.reset();
    const auto draw=[&](const Camera& from) {
      renderer.RenderFrame(from, *settings, debug, lights, items, mode_ != Mode::Edit || !gameView, options.hideUi ? nullptr : ImGui::GetDrawData());
    };
    if (options.checkCulling && frame + 1 == options.exitAfterFrames) {
      // These carry something over from the frame before.
      if (!movingFog) movingFog=*settings;
      movingFog->volumetricFog=movingFog->screenReflections=movingFog->autoExposure=false;
      settings=&*movingFog;
      if (!CheckCulling(draw)) tileCheckFailed=true;
    } else draw(camera);
    renderMs = static_cast<float>((SDL_GetPerformanceCounter() - renderStart) * tickMs);

    if(sampling) {
      const float acquire=renderer.Stats().acquireMs;
      previous={0,float((toolsStart-gameStart)*tickMs),toolsMs,brushMs,std::max(0.f,renderMs-acquire),acquire,0};
    }
    if(omitFeature) {
      renderer.driven.options=savedOptions;
      renderer.quality=savedQuality;
      renderer.plants.options=savedPlants;
    }
    if (renderer.SubmissionFailed()) {
      if(options.tileCheck>=0) tileCheckFailed=true;
      SDL_Log("Stopping after GPU failure: %s", SDL_GetError());
      break;
    }
    if (profiling) {
      const auto& sample=renderer.gpuTimers.Latest();
      if (!ready) {
        checkStart=sample.serial;
        profileFrame=0;
      } else {
        ++profileFrame;
        if (options.bench && profileFrame>8 && !omitFeature) {
          const auto& r=renderer;
          const float acquire=r.Stats().acquireMs;
          const float row[]={rawDt*1000.f,float((toolsStart-gameStart)*tickMs),toolsMs,brushMs,std::max(0.f,renderMs-acquire),acquire,
                             r.stageMs[0],r.stageMs[1],r.stageMs[2],r.stageMs[3],r.stageMs[4],r.stageMs[5],r.cpuPassMs[1],r.cpuPassMs[2]};
          static_assert(std::size(row)==benchLabels.size());
          for(size_t k=0;k<benchLabels.size();++k) benchCpu[k].push_back(row[k]);
        }
        // The query resolves after its submit fence. Use the original frame's
        // tag, never the settings of the frame retiring that fence.
        const unsigned i=sample.comparison ? 1 : 0;
        if (sample.serial>checkStart+8 && checkMeter[i].Accumulate(sample))
          checkCosts[i].push_back(sample.totalMs);
      }
    }
    if(options.tileCheck>=0 && tileCheckReady) {
      // Wall time for the render section through queue drain. Includes
      // submission overhead. Never stall the interactive renderer.
      if(!SDL_WaitForGPUIdle(gpu.Device()) || (options.tileCheck && !renderer.SurfaceReady())) {
        tileCheckFailed=true;
        break;
      }
      const double elapsed=(SDL_GetPerformanceCounter()-renderStart)*tickMs;
      peakLocal=std::max(peakLocal,gpu.memory.local.used);
      peakShared=std::max(peakShared,gpu.memory.shared.used);
      if(++readyFrames>8 && frame+1<options.exitAfterFrames) {
        (omitFeature ? featureDisabled : tileTimes).push_back(elapsed);
        if(!omitFeature) {
          const auto& stats=renderer.Stats();
          shadowFaces+=stats.localViews;
          reusedFaces+=stats.reusedViews;
          staticHits+=stats.staticHits;
          staticFills+=stats.staticFills;
          shadowDraws+=stats.shadowDrawCalls;
          peakDroppedLampCells=std::max(peakDroppedLampCells,stats.droppedFogLights);
        }
      }
    }
    // Hold this frame until what is being made is on screen: a few frames in a row, because one result can start more
    // work. The guard of automated runs ends a wait that never does.
    constexpr int startFrame = 4;
    if ((options.settle && frame == startFrame) || options.script.Waits(frame)) {
      const auto work = Working();
      calm = work.empty() ? calm + 1 : 0;
      if (!work.empty() && now - waitedSince > 2 * SDL_GetPerformanceFrequency()) {
        SDL_Log("Frame %d still waits for %s", frame, work.c_str());
        waitedSince = now;
      }
      ++held;
      if (calm < 4) continue;
    }
    held = calm = 0;
    ++frame;
    ++Clock::frames;
    if (options.exitAfterFrames > 0 && frame >= options.exitAfterFrames) quit_ = true;
  }
  if (options.film.On() && !options.film.Save()) tileCheckFailed = true;
  // Now, while it still can: a lost device can block everything after this.
  if (leftOnPurpose_) recovery.Clear();
  else if (toolsStarted_) {
    const std::vector<Document> documents = Documents();
    recovery.WriteNow(documents);
    if (const auto kept = UnsavedTitles(documents); recovery.On() && !kept.empty() && recovery.Problem().empty())
      SDL_Log("Kept %s in %s. The editor offers it when it starts again.", NameList(kept).c_str(), options.recoveryFolder.c_str());
  }
  // Medians hide stalls. List the slow frames and what each one waited on.
  if (options.bench && !benchCpu[0].empty()) {
    auto sorted=benchCpu[0];
    std::nth_element(sorted.begin(),sorted.begin()+sorted.size()/2,sorted.end());
    const float limit=3*sorted[sorted.size()/2];
    int slow=0;
    for (size_t i=0;i<benchCpu[0].size();++i) if (benchCpu[0][i]>limit && ++slow<=12)
      SDL_Log("Slow frame %zu: %.2f ms, previous submit %.2f, previous wait %.2f",i,benchCpu[0][i],i?benchCpu[4][i-1]:0.f,i?benchCpu[5][i-1]:0.f);
    SDL_Log("Slow frames over 3x median: %d of %zu",slow,benchCpu[0].size());
  }
  if (options.bench) for (size_t k=0;k<benchLabels.size();++k) {
    auto& v=benchCpu[k];
    if (v.empty()) continue;
    std::sort(v.begin(),v.end());
    SDL_Log("CPU %s median %.3f ms, p95 %.3f ms",benchLabels[k],v[v.size()/2],v[(95*v.size()-1)/100]);
  }
  for (int i=0;i<2;++i) {
    auto& costs=checkCosts[i];
    if (costs.empty()) continue;
    checkMeter[i].Publish();
    const auto& summary=checkMeter[i].report;
    std::sort(costs.begin(),costs.end());
    const size_t n=costs.size();
    if (!options.compareCost.empty()) SDL_Log("GPU configuration %s %s",i?"without":"with",options.compareCost.c_str());
    SDL_Log("GPU samples %u after 8 warmup, median %.3f ms, mean %.3f ms, p95 %.3f ms",
            summary.frames,.5f*(costs[(n-1)/2]+costs[n/2]),summary.total.mean,costs[(95*n-1)/100]);
    for (unsigned pass=0;pass<summary.rows;++pass)
      SDL_Log("Mean %s %.3f ms",summary.passes[pass].label,summary.passes[pass].mean);
  }
  if (options.offscreenSize.x && !options.compareCost.empty() && (checkCosts[0].empty() || checkCosts[1].empty())) {
    SDL_Log("Comparison incomplete. No matched samples after warmup.");
    tileCheckFailed=true;
  }
  if (!options.playKeys.empty())
    SDL_Log("Play end camera (m): %.2f %.2f %.2f", camera.position.x, camera.position.y, camera.position.z);
  if(options.tileCheck>=0) {
    const auto& stats=renderer.driven.stats;
    if(options.tileClusters && (!stats.clusters || !stats.cameraActive || !stats.hiz || stats.unplaced))
      tileCheckFailed=true;
    if(!tileCheckReady || tileTimes.empty()) {
      if(!options.screenshotPath.empty() && ((options.tileClusters && !scene.render.StaticProbes()) || !tileCheckFailed))
        std::ofstream(options.screenshotPath+".timing.txt")<<"No measured frames. Ready frames "<<readyFrames
            <<" "<<stats.status<<"\n";
      tileCheckFailed=true;
    }
    else {
      std::sort(tileTimes.begin(),tileTimes.end());
      auto m=tileTimes.size()/2;
      if(!options.screenshotPath.empty()) {
        // The supervised child has no inherited console.
        std::ofstream report(options.screenshotPath+".timing.txt");
        const auto props=SDL_GetGPUDeviceProperties(gpu.Device());
        report<<SDL_GetStringProperty(props,SDL_PROP_GPU_DEVICE_NAME_STRING,"unknown")<<" "
              <<viewRect.z<<"x"<<viewRect.w<<" mode "<<options.tileCheck<<" frames "<<tileTimes.size()
              <<" median ms "<<(tileTimes[m]+tileTimes[(tileTimes.size()-1)/2])*.5
              <<" max ms "<<tileTimes.back()<<" draws "<<renderer.Stats().drawCalls
              <<" tris "<<renderer.Stats().triangles<<" sampled peak local/shared MiB "
              <<peakLocal/1048576.<<" / "<<peakShared/1048576.<<" cluster records "<<renderer.driven.stats.clusters
              <<" camera active "<<renderer.driven.stats.cameraActive<<" HiZ "<<renderer.driven.stats.hiz<<" tile cm "
              <<(surfelPreview?surfelPreview->cell*100:0)
              <<" fog "<<(!renderer.fogDispatched ? "off" : renderer.screenFogActive ? "screen" : "froxel")
              <<" fog view "<<renderer.fogView<<" ray divisor "<<renderer.quality.divisor
              <<" step cap "<<renderer.quality.maxSteps<<" lamps "<<renderer.fogLampCount<<" zones "<<renderer.fogZoneCount<<"\n";
        report<<"Enabled frames local shadow faces "<<shadowFaces<<" reused "<<reusedFaces
              <<" static hits "<<staticHits<<" fills "<<staticFills<<" total shadow draws "<<shadowDraws
              <<" peak dropped fog light-cell pairs "<<peakDroppedLampCells<<"\n";
        if(scene.render.StaticProbes() && surfelPreview) {
          if(!options.compareCost.empty()) {
            if(featureDisabled.empty()) tileCheckFailed=true;
            else {
              std::sort(featureDisabled.begin(),featureDisabled.end());
              const auto n=featureDisabled.size();
              report<<"Without "<<options.compareCost<<" frames "<<n<<" median ms "<<
                (featureDisabled[n/2]+featureDisabled[(n-1)/2])*.5<<"\n";
            }
          }
          if(!probeCacheReport.empty()) report<<probeCacheReport<<"\n";
          report<<"Rays "<<scene.render.probeRays<<" bounces "<<scene.render.probeBounces<<"\n";
          report<<"Static probes "<<surfelPreview->occupiedCells<<" active, "<<surfelPreview->texels.size()
                <<" bytes, spacing "<<surfelPreview->cell<<" m\n";
        }
        if(options.tileCheck>=16 && renderer.Captures()) {
          const auto& f=*renderer.Captures();
          report<<"Probe check "<<f.count<<" captures, "<<f.UploadBytes()<<" bytes, "
                <<f.gridPlaced<<" grid, "<<f.coveredChunks<<"/"<<f.rockChunks<<" Carver chunks, "
                <<f.passageCovered<<"/"<<f.passageValid<<" passage sites\n";
        }
        if(options.tileClusters) report<<"Cluster check "<<(tileCheckFailed?"failed":"passed")
            <<" unplaced "<<stats.unplaced<<" "<<stats.status<<"\n";
        if(!report) tileCheckFailed=true;
      }
      SDL_Log("Tile check %d, %zu frames, median %.3f ms, max %.3f ms, draws %u, triangles %u",
              options.tileCheck,tileTimes.size(),(tileTimes[m]+tileTimes[(tileTimes.size()-1)/2])*.5,
              tileTimes.back(),renderer.Stats().drawCalls,renderer.Stats().triangles);
    }
  }
  if (measuredFrames > 0)
    SDL_Log("Average frame: %.2f ms over %d frames (%s); last frame: %u draws, %u triangles, %u culled", measuredMs / measuredFrames,
            measuredFrames, options.noVsync ? "no vsync" : "vsync", renderer.Stats().drawCalls, renderer.Stats().triangles,
            renderer.Stats().culled);
}

}  // namespace cave
