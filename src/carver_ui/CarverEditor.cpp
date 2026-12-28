#include "CarverEditor.h"

#include <live/Icons.h>
#include <live/LiveEditor.h>

#include <live/EditorUi.h>

#include <carver/PassageGeometry.h>
#include <carver/LevelFiles.h>
#include <carver/LandStore.h>
#include <carver/Sdf.h>
#include <engine/scene/Picking.h>
#include <engine/scene/ActorPick.h>
#include <engine/gpu/Frustum.h>
#include <live/Inspector.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <tuple>
#include <cmath>
#include <filesystem>

namespace cave {

using namespace carver;

namespace {

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

bool ToScreen(const App& app, const glm::vec3& p, glm::vec2& out) { return app.WorldToPixels(p, out); }

// ImGui draws in window points; the swapchain is in pixels.
ImVec2 ToImGui(const glm::vec2& pixels)
{
  const float s = ImGui::GetIO().DisplayFramebufferScale.x > 0 ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
  return ImVec2(pixels.x / s, pixels.y / s);
}

// A stable, distinct colour per chunk.
glm::vec3 ChunkColor(const ChunkKey& k)
{
  const uint32_t h = static_cast<uint32_t>(ChunkKeyHash{}(k) * 2654435761u);
  const float hue = static_cast<float>(h % 360) / 60.0f;
  const float x = 1.0f - std::abs(std::fmod(hue, 2.0f) - 1.0f);
  glm::vec3 rgb = hue < 1 ? glm::vec3(1, x, 0) : hue < 2 ? glm::vec3(x, 1, 0) : hue < 3 ? glm::vec3(0, 1, x)
                : hue < 4 ? glm::vec3(0, x, 1) : hue < 5 ? glm::vec3(x, 0, 1) : glm::vec3(1, 0, x);
  return glm::mix(glm::vec3(0.35f), rgb, 0.55f);
}

glm::mat3 ChamberFrame(const Chamber& c)
{
  glm::vec3 x, z;
  ChamberBasis(c, x, z);
  return glm::mat3(x, glm::normalize(c.up), z);
}

// The points the user can grab: the footprint's, or for a circle the 12 it
// becomes on the first edit (it stays an exact circle until then).
std::vector<glm::vec2> EditablePoints(const Chamber& c)
{
  if (!c.footprint.empty()) return c.footprint;
  Chamber copy = c;
  FootprintToPoints(copy, 12);
  return copy.footprint;
}

}  // namespace

CarverEditor::~CarverEditor()
{
  if (checkJob_) {
    checkJob_->cancel->store(true);
    checkJob_->result.wait();
  }
  if (surfelCancel_) surfelCancel_->store(true);
  if (skyJob_) {
    skyJob_->cancel->store(true);
    skyJob_->result.wait();
  }
  if (!gpu_) return;
  ClearSculptPreview();
  rockClusters_.Clear(*gpu_);
  for (auto& [k, m] : gpuChunks_) gpu_->DestroyMesh(m);
  for (auto& [k, m] : gpuRaw_) gpu_->DestroyMesh(m);
}

bool CarverEditor::Load(App& app)
{
  if (loaded_) {
    // The scene that is open stays, so the layout comes from the level's own files or not at all.
    const LevelFiles files{app.options.scenePath, app.options.carverPath};
    if (!files.Reload(layout_, levelMessage_)) return false;
  }
  loaded_ = true;
  gpu_ = &app.gpu;
  path_ = app.options.carverPath;
  status_ = "Loaded " + path_;
  worldIssues_.clear(); worldChecked_=false;
  reloaded_=true;
  scatterPaint_=-1;
  requestedRevision_ = 0;
  density_ = {};
  coarser_ = 0;

  // --select <name> also finds chambers, passages and shapes.
  const std::string& want = app.options.selectName;
  if (!want.empty()) {
    for (const Chamber& c : layout_.chambers)
      if (c.name == want) SelectElement(c.id), app.focusOwner = this;
    for (const Passage& p : layout_.passages)
      if (p.name == want) SelectElement(p.id), app.focusOwner = this;
    for (const Shape& sh : layout_.shapes)
      if (sh.name == want) SelectElement(sh.id), app.focusOwner = this;
  }

  // Debug view from the command line (automated screenshots).
  const std::string& d = app.options.carverDebug;
  if (!d.empty()) {
    auto has = [&](const char* w) { return d.find(w) != std::string::npos; };
    // The viewport's view mode and Show flags (normally set from its toolbar).
    ViewportShow& show = app.view.show;
    show.chunkBounds = has("bounds");
    if (has("tint")) app.view.mode = ViewMode::ChunkColors;
    if (has("wire")) app.view.mode = ViewMode::LitWireframe;
    if (has("noslices")) app.renderer.driven.options.viewSlices = false;
    if (has("nocounts")) app.renderer.driven.options.drawCounts = false;
    if (has("view:unlit")) app.view.mode = ViewMode::Unlit;
    if (has("view:wireonly")) app.view.mode = ViewMode::Wireframe;
    if (has("view:sun")) app.view.mode = ViewMode::SunVisibility;
    if (has("view:sky")) app.view.mode = ViewMode::SkyVisibility;
    if (has("view:ao")) app.view.mode = ViewMode::AmbientOcclusion;
    if (has("view:candidates")) app.view.mode = ViewMode::LightCandidates;
    if (has("view:contributors")) app.view.mode = ViewMode::LightContributors;
    if (has("collision")) show.collision = true;
    if (has("lightranges")) show.lightRanges = true;
    show.rawWire = has("raw");
    show.lockedVertices = has("locked");
    show.bricks = has("bricks");
    if (has("nooverlay")) show.chambers = show.passages = show.wallPaths = show.passageWalls = show.shapes = false;
    goToFirstIssue_ = has("goissue");
    if (show.bricks) {  // show bricks for the chunk at chamber A's floor centre
      debug_.hasSelected = true;
      debug_.selected = {0, 0, 0};
    }
    if (has("selpwall") && !layout_.passages.empty() && !layout_.passages[0].wallPaths.empty()) {
      passage_ = layout_.passages[0].id;
      passageWall_ = 0;
      passageWallPoint_ = 1;
      app.focusOwner = this;
    }
    if (has("reroute"))
      for (Passage& p : layout_.passages) Route(app, p);  // in file order, so branches route after their hosts
    if ((has("selshape") || has("selprim")) && !layout_.shapes.empty()) {
      SelectShape(layout_.shapes[0].id);
      if (has("selprim") && !layout_.shapes[0].primitives.empty()) primitive_ = 0;
      scrollToShape_ = true;
      app.focusOwner = this;
    }
    if (has("selwall") && !layout_.chambers.empty() && !layout_.chambers[0].wallPaths.empty()) {
      SelectChamber(layout_.chambers[0].id);
      wallPath_ = 0;
      wallPoint_ = 1;
      scrollToWallPath_ = true;
      app.focusOwner = this;
    }
  }
  return true;
}

// --carver-drag-bench N: drags chamber A's first footprint point every frame
// for N frames, then logs the editor's frame time and how long the mesh lags
// behind the edit (build latency).
void CarverEditor::DragBench(App& app, float dt)
{
  const int n = app.options.carverDragBench;
  ++bench_.frame;
  if (layout_.chambers.empty()) return;
  Chamber& a = layout_.chambers[0];
  if (bench_.frame == 10) {
    FootprintToPoints(a, 12);
    bench_.base = a.footprint[0];
  }
  if (bench_.frame <= 30) return;
  const int k = bench_.frame - 30;
  if (k <= n) {
    a.footprint[0] = bench_.base + glm::vec2(1.5f * std::sin(0.15f * k), 0.0f);
    bench_.changedAt = Clock::now();
    if (k > 1) {
      bench_.frameMs.push_back(dt * 1000.0);
      // The previous frame's sections (this frame's are still running).
      sectionMs_[kTools] = app.toolsMs;
      sectionMs_[kRender] = app.renderMs;
      for (int i = 0; i < kSections; ++i) {
        bench_.sectionSum[i] += sectionMs_[i];
        bench_.sectionMax[i] = std::max(bench_.sectionMax[i], sectionMs_[i]);
      }
    }
  } else if (k == n + 1) {
    std::sort(bench_.frameMs.begin(), bench_.frameMs.end());
    std::sort(bench_.latencyMs.begin(), bench_.latencyMs.end());
    auto avg = [](const std::vector<double>& v) {
      double s = 0;
      for (double x : v) s += x;
      return v.empty() ? 0.0 : s / v.size();
    };
    auto pct = [](const std::vector<double>& v, double p) { return v.empty() ? 0.0 : v[std::min(v.size() - 1, size_t(p * v.size()))]; };
    SDL_Log("Drag bench (%d frames): frame avg %.1f ms, p95 %.1f ms, max %.1f ms | mesh latency avg %.1f ms, p95 %.1f ms, %zu builds applied",
            n, avg(bench_.frameMs), pct(bench_.frameMs, 0.95), bench_.frameMs.empty() ? 0.0 : bench_.frameMs.back(),
            avg(bench_.latencyMs), pct(bench_.latencyMs, 0.95), bench_.latencyMs.size());
    static const char* names[kSections] = {"apply", "state", "panel", "overlay", "pick", "handles", "tools total", "render"};
    for (int i = 0; i < kSections; ++i)
      SDL_Log("  %-12s avg %6.2f ms  max %6.2f ms", names[i], bench_.sectionSum[i] / std::max<size_t>(bench_.frameMs.size(), 1),
              bench_.sectionMax[i]);
    app.RequestQuit();
  }
}

void CarverEditor::Update(App& app, float dt)
{
  if (!loaded_) Load(app);
  UpdatePointDrag(app);
  UpdateMountains(app, ImGui::IsAnyItemActive() || Im3d::GetActiveId() != Im3d::Id_Invalid);
  if (app.options.carverDragBench > 0) DragBench(app, dt);

  // Background regeneration: apply a finished build, then start the next one
  // if the layout moved on. At most one build runs; the latest state wins.
  auto t = Clock::now();
  auto lap = [&](Section s) {
    const auto now = Clock::now();
    sectionMs_[s] = std::chrono::duration<double, std::milli>(now - t).count();
    t = now;
  };
  sectionMs_[kApply] = 0.0;
  if (paintGesture_.field && (!painting || !ImGui::IsMouseDown(0) || app.CurrentMode()!=Mode::Edit ||
      !app.placing.empty() || app.gameView || app.EditorRockHidden() || reloaded_)) paintGesture_={};
  PollSculptPreview(app);
  if (mesher_.Poll()) ApplyBuild(app);
  lap(kApply);
  const auto ticks = SDL_GetTicks();
  // The rock and the buildings read each other's cuts from here on, also in the middle of a drag.
  const bool dragging = paintGesture_.field || pointGesture_.Active() || face_.axis>=0 || ImGui::IsAnyItemActive() || Im3d::GetActiveId() != Im3d::Id_Invalid;
  cutSharing_.Update(app.scene, layout_, dragging && !app.options.offscreenSize.x);
  // Names, plants, guide visibility and selection locks participate in save and
  // undo, but must not schedule field extraction or lighting updates.
  if (layout_.shapes.size() == observedLayout_.shapes.size()) {
    for (size_t i = 0; i < layout_.shapes.size(); ++i) {
      const auto& current = layout_.shapes[i];
      auto& before = observedLayout_.shapes[i];
      if (current.id != before.id) continue;
      before.terrain.slopeLimit = current.terrain.slopeLimit;
      before.terrain.plants = current.terrain.plants;
      before.layer.visible = current.layer.visible;
      before.layer.locked = current.layer.locked;
      if (before.name != current.name) before.name = current.name;
    }
  }
  if (!layoutRevision_ || !inspect::Same(layout_, observedLayout_) || !SameSharedCuts(layout_, observedLayout_) || observedPaint_!=app.scene.rockPaint) {
    observedPaint_=app.scene.rockPaint;
    observedLayout_ = layout_;
    if (layoutRevision_) settleAt_ = ticks + 120;
    ++layoutRevision_;
  }
  // Keep full-resolution seams. Coalesce rapid input when previews are expensive.
  if (layoutRevision_ != requestedRevision_ && !mesher_.Busy() &&
      (!dragging || ticks >= nextPreview_ || !requestedRevision_)) {
    nextPreview_ = ticks + uint64_t(std::clamp(double(stats_.wallMs) * 1.5, 16.0, 100.0));
    mesher_.SetKeepDebug(debug_.data);
    auto paint=std::make_shared<PaintField>();
    for (const auto& stamp:app.scene.rockPaint) if (!paint->Add(stamp)) break;
    mesher_.onChunk = [paint](ChunkMesh& c) {c.leaves = std::make_shared<RockLeaves>(c,*paint);};
    rockClusters_.Stop();
    auto next = layout_;
    next.params.voxelSize = std::max(next.params.voxelSize, coarser_);
    if (mesher_.Begin(next,false,app.scene.rockPaint)) {
      buildingLayout_ = std::move(next);
      requestedRevision_ = layoutRevision_;
      bench_.jobChangedAt = bench_.changedAt;
    }
  }
  // A forecast uses the same worker threads as the builds and waits for them.
  if (mesher_.PollForecast(density_.cost)) density_.measured = density_.cost.voxelSize == density_.wanted;
  if (density_.wanted && (!density_.measured || density_.revision != layoutRevision_) && !dragging &&
      layoutRevision_ == requestedRevision_ && !mesher_.Busy()) {
    auto next = layout_;
    next.params.voxelSize = density_.wanted;
    density_.revision = layoutRevision_;
    density_.measured = false;
    mesher_.BeginForecast(next,app.scene.rockPaint);
  }
  // A finite capture can exhaust its frame count before async terrain is
  // loaded. Only supervised comparisons wait, inside the existing watchdog.
  if((app.options.tileCheck>=0 || app.options.offscreenSize.x) && mesher_.Busy() && !mesher_.Previewing()) {
    while(!mesher_.Poll()) SDL_Delay(1);
    ApplyBuild(app);
  }
  UpdateChecks(app);
  UpdateSkyVolume(app);
  UpdatePlants(app);
  rockClusters_.Update(app,mesher_,dragging);
  lap(kState);

  if (app.CurrentMode() != Mode::Edit) { scatterPaint_=-1; face_={}; CancelSculpt(); sculpt_.active=false; return; }
  SyncDebugView(app);
  RefreshShapes();
  if (showLayers_ && !app.gameView && !app.actorEditorFocused) LayerPanel(app);
  StatsPanel(app);
  ChecksPanel(app);
  lap(kPanel);
  if (SculptTool(app)) return;
  if (app.gameView || viewportCovered_) {
    face_={};
    Shortcuts(app);
    return;
  }
  if (app.EditorRockHidden()) {scatterPaint_=-1;face_={};Shortcuts(app);return;}
  if (PaintScatter(app)) { face_={}; return; }
  if (painting && app.placing.empty()) {
    face_={};
    PaintTerrain(app);
    return;
  }
  const bool handles = !multi_ && !bevelMode_ && !pointGesture_.Active() && app.focusOwner == this &&
                       !app.actorEditorFocused && app.placing.empty() && (shape_ || chamber_ || passage_);
  if (handles && app.CursorInView()) HoverHint(app); else hover_={};
  Overlay(app);
  PassageOverlay(app);
  ShapeOverlay(app);
  PassageWallOverlay(app);
  WallPathOverlay(app);
  DebugOverlay(app);
  ChecksOverlay(app);
  lap(kOverlay);
  // Placing (Place panel, Shift+A, palette) replaces click-to-select.
  if (multi_ || bevelMode_ || !app.placing.empty()) face_={};
  if (bevelMode_ && app.placing.empty()) {
    Shortcuts(app); // Save still belongs to both level documents.
    return;
  }
  if (!multi_) ShapeFaces(app);
  if (!PlaceUpdate(app) && handles) ClickPick(app);
  lap(kPick);
  Handles(app);
  Shortcuts(app);
  lap(kHandles);
}

void CarverEditor::PaintTerrain(App& app)
{
  auto& io=ImGui::GetIO();
  auto& paint=app.scene.rockPaint;
  auto& g=paintGesture_;
  if (g.field) app.clickConsumed=true;
  auto sdf=mesher_.LastSdf();
  if (!sdf || !app.CursorInView() || io.WantCaptureMouse || ImGui::IsMouseDown(1)) {
    g.connected=false;
    return;
  }
  if (app.LevelShortcuts() && ui::BrushResize(brush.radius,.1f,4.f)) g.connected=false;
  auto hit=[&](glm::vec2 pixels,PaintStamp& stamp) {
    glm::vec3 ro,rd;
    app.RayAtPixels(pixels,ro,rd);
    float t=0,other=0;
    if (!sdf->Raycast(ro,rd,app.camera.Orthographic()?app.camera.farZ:500.f,t) ||
        (RaycastScene(app.scene,ro,rd,other) && other<t)) return false;
    stamp.center=ro+rd*t;
    auto n=-sdf->Gradient(stamp.center,.03f);
    if (!(glm::length(n)>.0001f)) return false;
    stamp.normal=glm::normalize(n);
    return true;
  };
  const auto cursor=app.input.mousePixels;
  auto tip=brush;
  if (!hit(cursor,tip)) {g.connected=false;return;}
  Im3d::DrawCircle(I3(tip.center+tip.normal*.02f),I3(tip.normal),tip.radius,48);
  if (ImGui::IsMouseClicked(0) && !app.clickConsumed && !brush.materialId.empty()) {
    g={};
    g.field=std::make_unique<PaintField>();
    g.start=paint.size();
    for (const auto& s:paint) if (!g.field->Add(s)) {
      status_="Fix invalid paint or remove stamps before painting.";
      g={};
      return;
    }
  }
  if (!g.field || g.full) return;
  app.clickConsumed=true;
  for (const auto& m:app.scene.materials.entries)
    if (m.name==tip.materialId && !m.assetId.empty()) {tip.materialId="asset://"+m.assetId;break;}
  const float spacing=.35f*tip.radius;
  auto add=[&](const PaintStamp& stamp) {
    if (g.full || (g.connected && glm::distance(g.last,stamp.center)<spacing)) return;
    if (!g.field->Add(stamp)) {
      status_="Paint budget reached. Remove stamps or use a smaller brush.";
      g.full=true;
      return;
    }
    paint.push_back(stamp);
    g.last=stamp.center;
    g.connected=true;
  };
  // Raycast along the screen path so a rapid stroke cannot paint through a gap.
  if (g.connected && g.cursor!=cursor) {
    const auto span=std::max(glm::distance(g.last,tip.center)/spacing,glm::distance(g.cursor,cursor)/10.f);
    const int steps=int(std::ceil(std::clamp(span,1.f,32.f)));
    for (int i=1;i<steps && !g.full;++i) {
      auto mid=tip;
      if (hit(glm::mix(g.cursor,cursor,float(i)/steps),mid)) add(mid);
      else g.connected=false;
    }
  }
  if (g.cursor!=cursor || paint.size()==g.start) add(tip);
  g.cursor=cursor;
}

void CarverEditor::ApplyBuild(App& app)
{
  ClearSculptPreview();
  sculpt_.previewWanted=false;
  if (!mesher_.Error().empty()) {
    status_=mesher_.Error();
    // Never a level without rock: with nothing to keep, show it coarser. The value in the level stays.
    if (mesher_.OverLimits() && mesher_.Chunks().empty() && buildingLayout_.params.voxelSize < 8) {
      coarser_=2*buildingLayout_.params.voxelSize;
      requestedRevision_=0;
    }
    SDL_Log("Carver kept the last good mesh. %s",status_.c_str());
    return;
  }
  stats_ = mesher_.LastStats();
  builtLayout_ = buildingLayout_;
  ++buildCount_;
  const auto t0 = Clock::now();
  std::vector<ChunkKey> present;
  std::vector<const MeshData*> finals, raws;
  std::vector<ChunkKey> rawKeys;
  for (const ChunkKey& k : mesher_.Changed()) {
    rockRevision_[k]=++rockBuilds_;
    for (auto* map : {&gpuChunks_, &gpuRaw_}) {
      auto old = map->find(k);
      if (old != map->end()) {
        app.gpu.DestroyMesh(old->second);
        map->erase(old);
      }
    }
    auto it = mesher_.Chunks().find(k);
    if (it == mesher_.Chunks().end()) continue;
    present.push_back(k);
    finals.push_back(&it->second.mesh);
    if (!it->second.raw.indices.empty()) {
      rawKeys.push_back(k);
      raws.push_back(&it->second.raw);
    }
    rebuiltAt_[k] = t0;
  }
  // The clusters of a chunk are more indices behind its own.
  std::vector<std::shared_ptr<RockLeaves>> leaves(finals.size());
  std::vector<std::span<const uint32_t>> extra(finals.size());
  for (size_t i=0;i<finals.size();++i) {
    leaves[i]=mesher_.TakeLeaves(present[i]);
    if (leaves[i]) extra[i]=leaves[i]->build.indices;
  }
  std::vector<GpuMesh> meshes = app.gpu.CreateMeshes(finals,true,extra,{},true);
  for (const auto& k:mesher_.Changed()) rockClusters_.Forget(k);
  for (size_t i=0;i<present.size();++i) {
    auto& m=meshes[i];
    if (m.indexCount && leaves[i] && leaves[i]->build.set) {
      m.clusters=leaves[i]->build.set;
      rockClusters_.Take(present[i],std::move(*leaves[i]));
    }
    gpuChunks_[present[i]]=std::move(m);
  }
  std::vector<GpuMesh> rawMeshes = app.gpu.CreateMeshes(raws);
  for (size_t i = 0; i < rawKeys.size(); ++i) gpuRaw_[rawKeys[i]] = rawMeshes[i];
  uploadMs_ = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
  app.MarkCollisionDirty();

  if (app.options.carverDragBench > 0) {
    if (bench_.frame > 31 && bench_.jobChangedAt != Clock::time_point{})
      bench_.latencyMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - bench_.jobChangedAt).count());
    return;
  }
  SDL_Log("Carver build: %.1f ms (sdf %.1f, extract %.1f, simplify %.1f ms CPU), upload %.1f ms, %d/%d chunks, %llu -> %llu tris",
          stats_.wallMs, stats_.sdfMs, stats_.extractMs, stats_.simplifyMs, uploadMs_, stats_.chunksRebuilt, stats_.chunksTotal,
          static_cast<unsigned long long>(stats_.rawTriangles), static_cast<unsigned long long>(stats_.finalTriangles));
}

#include "Scatter.inl"

void CarverEditor::AddDrawItems(App& app, std::vector<DrawItem>& items)
{
  if (app.EditorRockHidden()) return;
  DrawScatter(app,items);
  // Show > Raw mesh: the shaded surface is the raw mesh too, so its lines lie
  // on it (the simplified surface is up to half a voxel off).
  const bool edit = app.CurrentMode() == Mode::Edit && !app.gameView;
  const auto* inspection=DiagnosticFor(app.view.mode);
  const bool raw = edit && !(inspection && inspection->geometry) && app.view.show.rawWire && !gpuRaw_.empty();
  const bool tint = edit && app.view.mode == ViewMode::ChunkColors;
  const auto sdf = mesher_.LastSdf();
  const bool sealedView=sdf && sdf->SealedAir(app.camera.position);
  const bool previewing=edit && sculpt_.previewWanted;
  const auto replaced=[&](ChunkKey k) {return previewing && (fullPreview_ || sculptPreview_.contains(k));};
  const auto draw=[&](const ChunkKey& k,const GpuMesh& m,const TerrainPalette& palette,
                      const std::vector<PaintRun>& runs,bool preview) {
    DrawItem item;
    item.mesh = &m;
    item.albedo = tint ? ChunkColor(k) : glm::vec3(0.42f, 0.40f, 0.37f);
    if (!tint && !raw) item.materialName = app.scene.materials.rock;
    item.terrainBase = !tint && !raw && (app.scene.materials.snow.enabled || app.scene.materials.cliff.enabled);
    item.projection = Projection::Triplanar;
    item.staticSurface = !raw;
    if(!raw && !preview && app.surfelPreview && !app.surfelPreview->terrain.empty()) {
      const auto& ranges=app.surfelPreview->terrain;
      auto it=std::lower_bound(ranges.begin(),ranges.end(),k,[](const TerrainRange& r,const ChunkKey& key) {
        return std::tie(r.x,r.y,r.z)<std::tie(key.x,key.y,key.z);
      });
      if(it!=ranges.end() && it->x==k.x && it->y==k.y && it->z==k.z && it->count==m.vertexCount) {
        item.terrainVolume=app.surfelPreview.get();
        item.terrainFirst=it->first;
        item.terrainCount=it->count;
        item.terrainLod=it->lod;
      }
    }
    item.sealedView=sealedView;
    item.sealedRock = sdf && sdf->SealedRock({m.boundsMin,m.boundsMax});
    if (sdf && sdf->Cover().grid.w>0)
      item.cover=std::shared_ptr<const SunCover>(sdf,&sdf->Cover());
    item.solidBehind = true;  // rock behind every cave surface
    if (!raw && !tint && !previewing && !preview) item.terrainSource=&mesher_.Chunks().at(k).mesh;
    if (!raw && !tint && palette.Active()) item.terrainCoats=&palette.names;
    if (!raw && !tint && !runs.empty()) {
      for (const auto& run:runs) {
        item.terrainBase=(item.terrainCoats || run.slot.empty()) && (app.scene.materials.snow.enabled || app.scene.materials.cliff.enabled);
        item.materialName=(item.terrainCoats || run.slot.empty())?app.scene.materials.rock:run.slot;
        item.firstIndex=run.first;
        item.rangeCount=run.count;
        items.push_back(item);
      }
    } else items.push_back(item);
  };
  for (const auto& [k, m] : raw ? gpuRaw_ : gpuChunks_) {
    if (replaced(k)) continue;
    const auto it=paintRuns_.find(k);
    const auto& chunk=mesher_.Chunks().at(k);
    draw(k,m,chunk.palette,it==paintRuns_.end()?chunk.terrainSlots:it->second,false);
  }
  if (!raw && !tint) rockClusters_.Draw(app,sdf,sealedView,items);
  if (previewing) for (const auto& [k,c]:sculptPreview_)
    if (c.mesh.indexCount) draw(k,c.mesh,c.palette,c.runs,true);
  if (!raw) return;
  auto wire=[&](const GpuMesh& m) {
    DrawItem item;
    item.mesh = &m;
    item.wireframe = true;
    item.unlit = true;
    item.grid = false;
    item.albedo = glm::vec3(1.0f, 0.55f, 0.15f);
    items.push_back(item);
  };
  for (const auto& [k,m]:gpuRaw_) if (!replaced(k)) wire(m);
  if (previewing) for (const auto& [k,c]:sculptPreview_) if (c.mesh.indexCount) wire(c.mesh);
}

// The cave debug views follow the viewport's Show flags; the raw mesh, border
// vertices and bricks need the mesher's debug data (a full rebuild to switch).
void CarverEditor::SyncDebugView(App& app)
{
  const ViewportShow& show = app.view.show;
  debug_.bounds = show.chunkBounds;
  debug_.locked = show.lockedVertices;
  debug_.bricks = show.bricks;
  debug_.data = show.rawWire || show.lockedVertices || show.bricks;
  if (debug_.data != mesher_.KeepDebug() && !mesher_.Busy()) {
    mesher_.SetKeepDebug(debug_.data);
    requestedRevision_ = 0;
  }
}

void CarverEditor::AddStaticMeshes(App& app, std::vector<StaticMesh>& meshes, bool reuse)
{
  for (const auto& [k, chunk] : mesher_.Chunks()) {
    if (chunk.mesh.indices.empty()) continue;
    StaticMesh s;
    s.key={StaticKey::Chunk,k.x,k.y,k.z};
    s.hash=chunk.collisionHash;
    s.retain=reuse && app.physics.MatchesStatic(s.key,s.hash,chunk.mesh.vertices.size(),chunk.CollisionIndices().size());
    if (!s.retain) {
      s.positions.reserve(chunk.mesh.vertices.size());
      for (const Vertex& v : chunk.mesh.vertices) s.positions.push_back(v.position);
      s.indices=chunk.CollisionIndices();
    }
    meshes.push_back(std::move(s));
  }
}

// ---------------------------------------------------------------------------
// Undo, save, shortcuts
// ---------------------------------------------------------------------------
// LiveEditor owns undo for the scene and layout together.
void CarverEditor::ApplyLayout(const json& state) { TakeLayout(state.get<Layout>()); }

void CarverEditor::TakeLayout(Layout l)
{
  CancelSculpt();
  worldIssues_.clear(); worldChecked_=false;
  face_={};
  pointGesture_={};
  paintGesture_={};
  tangentDrag_={};
  layout_ = std::move(l);
  if (!SelectedChamber()) {
    chamber_ = 0;
    footprintPoint_ = -1;
  }
  if (!SelectedPassage()) {
    passage_ = 0;
    passagePoint_ = -1;
  }
  if (!SelectedWallPath()) wallPath_ = wallPoint_ = -1;
  if (Chamber* c = SelectedChamber()) {
    lastChamber_ = *c;  // a restored pose is not a move: don't drag passages along
    if (footprintPoint_ >= static_cast<int>(c->footprint.size())) footprintPoint_ = -1;
  }
}

bool CarverEditor::SaveLevel(App& app, std::string& error)
{
  const LevelFiles files{app.options.scenePath, app.options.carverPath};
  if (!files.Save(app.scene, layout_, error)) return false;  // with the texts of its mountains
  for (const auto& s : layout_.shapes)
    if (const auto& r = s.terrain.relief; !r.plan.empty() && !LandStore::SaveLand(r, error)) return false;
  levelMessage_.clear();
  status_ = "Saved " + path_;
  return true;
}

void CarverEditor::Shortcuts(App& app)
{
  const ImGuiIO& io = ImGui::GetIO();
  if (!app.LevelShortcuts() || io.KeyAlt || io.KeySuper || app.gameView || viewportCovered_) return;
  if (bevelMode_ || pointGesture_.Active() || !HasPoint() || app.focusOwner!=this || ImGui::IsAnyItemActive() ||
      ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) return;
  if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) FocusSelection(app);

  // Don't let a point deletion clear the selection and delete its parent
  // in LiveEditor's shortcut pass later in this same frame.
  if (ImGui::IsKeyPressed(ImGuiKey_Delete,false) || ImGui::IsKeyPressed(ImGuiKey_Backspace,false))
    pointCommandFrame_ = ImGui::GetFrameCount();
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D,false)) {
    if (auto* path = SelectedShape(); path && pathPoint_ >= 0 && pathPoint_ < int(path->pathPoints.size())) {
      carver::SurfacePathDrag copy;
      if (copy.Begin(layout_, *path, pathPoint_)) {
        const auto& frame = shapeView_[shape_].frame;
        const int next = pathPoint_ + 1 < int(path->pathPoints.size()) ? pathPoint_+1 : pathPoint_-1;
        if (next >= 0) {
          const auto p = path->pathPoints[pathPoint_];
          const auto step = path->pathPoints[next] - p;
          const bool endpoint = !path->closedPath && path->terrain.kind != TerrainKind::Landmass &&
                                (!pathPoint_ || pathPoint_+1 == int(path->pathPoints.size()));
          pathPoint_ = copy.Move(*path, frame, p + step * (endpoint ? -1.f : .5f));
        }
      }
    }
  }
  // Ctrl+D duplicates the selected primitive.
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false))
    if (Shape* s = SelectedShape(); s && primitive_ >= 0 && primitive_<int(s->primitives.size()) && s->primitives.size()<128) {
      Primitive copy = s->primitives[primitive_];
      copy.pos += glm::vec3(0.5f, 0.0f, 0.0f);
      s->primitives.insert(s->primitives.begin() + primitive_ + 1, copy);
      ++primitive_;
    }
  // Del removes the selected point (or primitive).
  if (!io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace,false))) {
    if (Shape* s = SelectedShape(); s && pathPoint_>=0) {
      RemoveTerrainPoint(*s);
    } else if (s && primitive_ >= 0 && primitive_<int(s->primitives.size())) {
      s->primitives.erase(s->primitives.begin() + primitive_);
      primitive_ = -1;
    } else if (PassageWallPath* pw = SelectedPassageWall(); pw && passageWallPoint_ >= 0 && pw->profile.size() > 2) {
      pw->profile.erase(pw->profile.begin() + passageWallPoint_);
      passageWallPoint_ = -1;
    } else if (WallPath* wp = SelectedWallPath(); wp && wallPoint_ >= 0 && wp->profile.size() > 2) {
      wp->profile.erase(wp->profile.begin() + wallPoint_);
      wallPoint_ = -1;
    } else if (Chamber* c = SelectedChamber(); c && footprintPoint_ >= 0 && (c->footprint.empty() || c->footprint.size() > 3)) {
      if (c->footprint.empty()) FootprintToPoints(*c, 12);  // a circle becomes points first
      c->footprint.erase(c->footprint.begin() + footprintPoint_);
      footprintPoint_ = -1;
    } else if (Passage* p = SelectedPassage(); p && passagePoint_ >= 0 && p->points.size() > 2) {
      p->points.erase(p->points.begin() + passagePoint_);
      passagePoint_ = -1;
    }
  }
  // PageUp / PageDown raise and lower the selection: 0.5 m, Shift 0.1 m.
  const float step = io.KeyShift ? 0.1f : 0.5f;
  float dy = 0.0f;
  if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true)) dy += step;
  if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true)) dy -= step;
  if (dy != 0.0f) {
    if (Shape* s = SelectedShape(); s && pathPoint_>=0 && pathPoint_<int(s->pathPoints.size()))
      s->pathPoints[pathPoint_].y+=dy;
    else if (s && primitive_>=0 && primitive_<int(s->primitives.size())) s->primitives[primitive_].pos.y += dy;
    else if (s) s->pos.y += dy;
    else if (Chamber* c = SelectedChamber()) c->pos.y += dy;
    else if (Passage* p = SelectedPassage(); p && passagePoint_ >= 0) p->points[passagePoint_].pos.y += dy;
  }
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------
Chamber* CarverEditor::SelectedChamber() { return layout_.FindChamber(chamber_); }

Passage* CarverEditor::SelectedPassage()
{
  for (Passage& p : layout_.passages)
    if (p.id == passage_) return &p;
  return nullptr;
}

void CarverEditor::SizeChamber(Chamber& c, float radius, float height)
{
  radius=std::max(radius,.5f);
  height=std::max(height,.5f);
  if (radius==c.radius && height==c.height) return;
  const float across=c.footprint.empty()?radius/c.radius:1.f;
  if (c.radius>0 && c.height>0 && !c.sculpt.Scale({across,height/c.height,across})) return;
  c.radius=radius;
  c.height=height;
}

// Details of the selected chamber.
void CarverEditor::ChamberSection(App& app)
{
  Chamber* c = SelectedChamber();
  if (!c) return;
  ImGui::SeparatorText((std::string(ICON_LC_CIRCLE_DOT "  ") + c->name).c_str());
  ImGui::PushID("chamber");
  inspect::Inspect("name", c->name);
  inspect::Inspect("pos", c->pos);
  ImGui::DragFloat(ui::Label("floor height"), &c->pos.y, 0.05f);
  const Chamber& d = inspect::Defaults<Chamber>();
  inspect::Inspect("up", c->up, d.up);
  inspect::Inspect("yawDeg", c->yawDeg, d.yawDeg);
  float radius=c->radius,height=c->height;
  inspect::Inspect("radius", radius, d.radius);
  inspect::Inspect("height", height, d.height);
  SizeChamber(*c,radius,height);
  EdgesRow("Edges");
  RockSetRows();
  ShellSection(c->shell);
  ImGui::Checkbox(ui::Label("auto dome start"), &c->autoDomeStart);
  inspect::Reset(c->autoDomeStart, d.autoDomeStart);
  if (c->autoDomeStart) {
    ImGui::SameLine();
    ImGui::TextDisabled("%.2f m (above the highest opening)", EffectiveDomeStart(layout_, *c));
  } else {
    inspect::Inspect("domeStart", c->domeStart, d.domeStart);
  }
  if (glm::length(c->up) < 1e-3f) c->up = glm::vec3(0, 1, 0);
  ImGui::TextDisabled("W move / E rotate | PageUp/Down raise/lower (Shift: fine)");

  if (c->footprint.empty()) {
    ImGui::TextDisabled("Footprint: circle. Drag any white point on its outline to reshape it");
    ImGui::TextDisabled("(it becomes 12 editable points), or Shift+click the outline to add one.");
    if (ImGui::Button("Convert to 12 points")) FootprintToPoints(*c, 12);
  } else {
    ImGui::Text("Footprint: %zu points", c->footprint.size());
    ImGui::TextDisabled("Click a point to move it | Shift+click the outline to add | Del removes");
    if (footprintPoint_ >= 0 && footprintPoint_ < static_cast<int>(c->footprint.size())) {
      ImGui::DragFloat2(ui::Label("point (x, z)"), &c->footprint[footprintPoint_].x, 0.05f);
      if (c->footprint.size() > 3 && ImGui::Button("Delete point")) {
        c->footprint.erase(c->footprint.begin() + footprintPoint_);
        footprintPoint_ = -1;
      }
    }
    if (ImGui::Button("Back to circle")) {
      c->footprint.clear();
      footprintPoint_ = -1;
    }
  }

  WallPathSection(*c);

  ConnectSection(app, *c);
  if (ImGui::Button("Delete chamber")) {
    const uint32_t id = c->id;
    auto attached = [&](const Attach& a) { return a.kind == AttachKind::Chamber && a.id == id; };
    std::erase_if(layout_.passages, [&](const Passage& p) { return p.from == id || p.to == id || attached(p.fromAttach) || attached(p.toAttach); });
    std::erase_if(layout_.chambers, [&](const Chamber& x) { return x.id == id; });
    chamber_ = 0;
    footprintPoint_ = -1;
  }
  ImGui::PopID();
}

// ---------------------------------------------------------------------------
// Debug view: how the cave is chunked and what meshoptimizer did to it.
// ---------------------------------------------------------------------------
void CarverEditor::StatsPanel(App& app)
{
  debug_.hasHovered = false;
  if (!app.view.caveStatsOpen) return;
  if (!ui::BeginPanel("Cave Stats", &app.view.caveStatsOpen)) {
    ImGui::End();
    return;
  }
  const bool pending = mesher_.Busy() || layoutRevision_ != requestedRevision_;
  if (pending) ImGui::TextColored(ui::kWarning, "Regenerating...");
  else if (!mesher_.Error().empty()) ImGui::TextColored(ui::kWarning,"%s",mesher_.Error().c_str());
  else ImGui::TextColored(ui::kGood, "Up to date");
  ImGui::SameLine(0.0f, 20.0f);
  ImGui::Text("Last build %.1f ms: %d of %d chunks  |  CPU sdf %.0f, extract %.0f, simplify %.0f ms  |  upload %.1f ms  |  %.2f M samples",
              stats_.wallMs, stats_.chunksRebuilt, stats_.chunksTotal, stats_.sdfMs, stats_.extractMs, stats_.simplifyMs, uploadMs_,
              stats_.samplesEvaluated / 1e6);
  if (stats_.detailFallback) ImGui::TextColored(ui::kWarning,"Fine detail exceeded the budget. Using base spacing.");
  else if (stats_.refinedCells)
    ImGui::Text("Refined cells in last build  %llu",static_cast<unsigned long long>(stats_.refinedCells));
  ImGui::TextDisabled("Editor frame: panel %.1f  overlays %.1f  pick %.1f  handles %.1f  state %.1f  render %.1f ms",
                      sectionMs_[kPanel], sectionMs_[kOverlay], sectionMs_[kPick], sectionMs_[kHandles], sectionMs_[kState],
                      app.renderMs);
  ImGui::TextDisabled("World lighting: %s%zu triangles, %d / %d cells traced, %d reused, %.0f ms",
                      skyJob_ ? "baking...  " : skyStats_.diskHit ? "cached  " : "",
                      skyStats_.triangles, skyStats_.traced, skyStats_.cells, skyStats_.reused, skyStats_.ms);

  // Per-chunk table. Hover a row to highlight the chunk; click to select it.
  std::vector<ChunkKey> keys;
  for (const auto& [k, c] : mesher_.Chunks()) keys.push_back(k);
  std::sort(keys.begin(), keys.end(), [](const ChunkKey& a, const ChunkKey& b) {
    return std::tie(a.y, a.z, a.x) < std::tie(b.y, b.z, b.x);
  });
  uint64_t raw = 0, fin = 0;
  size_t collision = 0, reduced = 0;
  for (const auto& [k, c] : mesher_.Chunks()) {
    raw += c.rawTriangles;
    fin += c.mesh.indices.size() / 3;
    collision += c.CollisionIndices().size()/3;
    reduced += !c.collisionIndices.empty();
  }
  ImGui::Text("%zu chunks of %d^3 cells (%.0f m), %llu -> %llu triangles (%.0f%% removed)", keys.size(), kChunkCells,
              kChunkCells * layout_.params.voxelSize, static_cast<unsigned long long>(raw), static_cast<unsigned long long>(fin),
              raw ? 100.0 * (1.0 - static_cast<double>(fin) / raw) : 0.0);
  const auto bodies=app.physics.StaticStats();
  ImGui::Text("Collision %zu triangles   %zu reduced chunks",collision,reduced);
  ImGui::TextDisabled("Last static update   %zu reused   %zu created   %zu removed",bodies.reused,bodies.created,bodies.removed);
  if (bodies.rejected) ImGui::TextColored({1,.48f,.18f,1},"%zu collision meshes rejected",bodies.rejected);
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
  const auto& driven=app.renderer.driven;
  const bool frozen=app.view.mode==ViewMode::ClusterLod && driven.frozen;
  const Frustum frustum = Frustum::FromViewProjection(frozen ? driven.culling.vp : app.ViewProjection());
  size_t inView = 0;
  for (const auto& [k, m] : gpuChunks_)
    if (frustum.Intersects(m.boundsMin, m.boundsMax)) ++inView;
  ImGui::Text("%s frustum   %zu of %zu chunks",frozen?"Frozen":"Live",inView,gpuChunks_.size());
  ImGui::TextDisabled("Hover a row to highlight its chunk; click to select it (Show > Bricks draws its bricks).");
  if (ImGui::BeginTable("chunks", 6, flags)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("chunk");
    ImGui::TableSetupColumn("raw / render / collision");
    ImGui::TableSetupColumn("verts");
    ImGui::TableSetupColumn("ms");
    ImGui::TableSetupColumn("bricks eval/skip");
    ImGui::TableSetupColumn("in view");
    ImGui::TableHeadersRow();
    for (const ChunkKey& k : keys) {
      const ChunkMesh& c = mesher_.Chunks().at(k);
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      char label[48];
      std::snprintf(label, sizeof(label), "%d,%d,%d", k.x, k.y, k.z);
      const bool selected = debug_.hasSelected && debug_.selected == k;
      if (ImGui::Selectable(label, selected, ImGuiSelectableFlags_SpanAllColumns)) {
        debug_.selected = k;
        debug_.hasSelected = !selected;
      }
      if (ImGui::IsItemHovered()) {
        debug_.hovered = k;
        debug_.hasHovered = true;
      }
      ImGui::TableNextColumn();
      ImGui::Text("%u / %zu / %zu", c.rawTriangles, c.mesh.indices.size()/3, c.CollisionIndices().size()/3);
      ImGui::TableNextColumn();
      ImGui::Text("%zu", c.mesh.vertices.size());
      ImGui::TableNextColumn();
      ImGui::Text("%.1f", c.buildMs);
      ImGui::TableNextColumn();
      ImGui::Text("%u / %u", c.bricksEvaluated, c.bricksSkipped);
      ImGui::TableNextColumn();
      auto g = gpuChunks_.find(k);
      ImGui::TextUnformatted(g != gpuChunks_.end() && frustum.Intersects(g->second.boundsMin, g->second.boundsMax) ? "yes" : "-");
    }
    ImGui::EndTable();
  }
  ImGui::End();
}

void CarverEditor::DebugOverlay(App& app)
{
  const float v = layout_.params.voxelSize;
  const auto now = Clock::now();
  ImDrawList* fg = ImGui::GetBackgroundDrawList();
  auto label = [&](const ChunkKey& k, const ChunkMesh& c) {
    const Aabb b = ChunkBounds(k, v);
    glm::vec2 s;
    if (!ToScreen(app, (b.min + b.max) * 0.5f, s)) return;
    char text[96];
    std::snprintf(text, sizeof(text), "%d,%d,%d\n%u > %zu tris", k.x, k.y, k.z, c.rawTriangles, c.mesh.indices.size() / 3);
    fg->AddText(ToImGui(s), IM_COL32(255, 230, 120, 255), text);
  };

  for (const auto& [k, c] : mesher_.Chunks()) {
    const bool selected = debug_.hasSelected && debug_.selected == k;
    const bool hovered = debug_.hasHovered && debug_.hovered == k;
    auto it = rebuiltAt_.find(k);
    const float age = it == rebuiltAt_.end() ? 99.0f : std::chrono::duration<float>(now - it->second).count();
    if (debug_.bounds || selected || hovered) {
      const Aabb b = ChunkBounds(k, v);
      if (selected || hovered) Im3d::PushColor(Im3d::Color(1.0f, 0.9f, 0.2f, 1.0f));
      else if (age < 1.0f) Im3d::PushColor(Im3d::Color(1.0f, 0.5f, 0.1f, 1.0f - 0.6f * age));  // just rebuilt
      else Im3d::PushColor(Im3d::Color(0.4f, 0.65f, 1.0f, 0.35f));
      Im3d::PushSize(Px(selected || hovered || age < 1.0f ? 3.0f : 1.5f));
      Im3d::DrawAlignedBox(I3(b.min), I3(b.max));
      Im3d::PopSize();
      Im3d::PopColor();
    }
    if (selected || hovered) label(k, c);
    if (debug_.locked && !c.lockedVertices.empty()) {
      Im3d::BeginPoints();
      for (const glm::vec3& p : c.lockedVertices) Im3d::Vertex(I3(p), Px(5.0f), Im3d::Color(1.0f, 0.2f, 0.9f, 1.0f));
      Im3d::End();
    }
    if (debug_.bricks && selected) {
      Im3d::PushColor(Im3d::Color(0.2f, 1.0f, 1.0f, 0.5f));
      for (const Aabb& b : c.evaluatedBricks) Im3d::DrawAlignedBox(I3(b.min), I3(b.max));
      Im3d::PopColor();
    }
  }
}

// ---------------------------------------------------------------------------
// In the 3D view: footprints, passage centrelines and control points.
// ---------------------------------------------------------------------------
void CarverEditor::Overlay(App& app)
{
  for (const Chamber& c : layout_.chambers) {
    const bool selected = c.id == chamber_;
    if (!selected && !app.view.show.chambers) continue;
    const bool hovered =
        hover_.id == c.id && (hover_.pick == Pick::Chamber || hover_.pick == Pick::ChamberOutline || hover_.pick == Pick::Surface);
    Im3d::PushSize(Px(selected || hovered ? 3.5f : 2.0f));
    Im3d::PushColor(selected  ? Im3d::Color(1.0f, 0.75f, 0.2f, 1.0f)
                    : hovered ? Im3d::Color(0.75f, 0.95f, 1.0f, 1.0f)
                              : Im3d::Color(0.3f, 0.8f, 1.0f, 0.8f));
    std::vector<glm::vec2> outline;
    if (c.footprint.size() >= 3) {
      outline = SampleClosedCurve(c.footprint, 8);
    } else {
      for (int i = 0; i < 64; ++i) {
        const float a = 6.28318530718f * i / 64.0f;
        outline.push_back(glm::vec2(std::cos(a), std::sin(a)) * c.radius);
      }
    }
    Im3d::BeginLineLoop();
    for (const glm::vec2& f : outline) Im3d::Vertex(I3(FootprintToWorld(c, f) + c.up * 0.02f));
    Im3d::End();
    Im3d::BeginPoints();
    Im3d::Vertex(I3(c.pos + c.up * 0.02f), Px(hovered ? 18.0f : 14.0f), Im3d::GetColor());
    Im3d::End();
    if (selected) {
      const std::vector<glm::vec2> points = EditablePoints(c);
      Im3d::BeginPoints();
      for (int i = 0; i < static_cast<int>(points.size()); ++i)
        Im3d::Vertex(I3(FootprintToWorld(c, points[i])), i == footprintPoint_ ? Px(14.0f) : Px(10.0f),
                     i == footprintPoint_ ? Im3d::Color(1, 1, 0, 1) : Im3d::Color(1, 1, 1, 1));
      Im3d::End();
    }
    Im3d::PopColor();
    Im3d::PopSize();
  }
}

// What a click here would select. Handles (points) win over lines; among
// lines, the nearest passage centre line or chamber outline on screen.
CarverEditor::PickHit CarverEditor::PickAt(App& app, bool handlesOnly)
{
  const glm::vec2 mouse = app.input.mousePixels;
  const float radius = Px(14.0f);
  float best = radius;
  Pick pick = Pick::None;
  uint32_t id = 0;
  int index = -1;
  auto test = [&](const glm::vec3& world, Pick kind, uint32_t elementId, int i) {
    if (handlesOnly && ((elementId != shape_ && elementId != passage_ && elementId != chamber_) ||
                        kind == Pick::Chamber || kind == Pick::ShapeOrigin)) return;
    glm::vec2 s;
    if (!ToScreen(app, world, s)) return;
    const float d = glm::distance(s, mouse);
    if (d < best) {
      best = d;
      pick = kind;
      id = elementId;
      index = i;
    }
  };
  // Only what is shown can be picked (Show flags); the selection always can.
  const ViewportShow& show = app.view.show;
  for (const Chamber& c : layout_.chambers) {
    if (c.id != chamber_ && !show.chambers) continue;
    test(c.pos, Pick::Chamber, c.id, -1);
    if (c.id != chamber_) continue;
    const std::vector<glm::vec2> points = EditablePoints(c);
    for (int i = 0; i < static_cast<int>(points.size()); ++i) test(FootprintToWorld(c, points[i]), Pick::FootprintPoint, c.id, i);
    // Wall path bases, and the selected wall path's profile points.
    const std::vector<glm::vec2> outline = c.wallPaths.empty() ? std::vector<glm::vec2>{} : ChamberOutline(c);
    for (int i = 0; i < static_cast<int>(c.wallPaths.size()); ++i) {
      glm::vec2 at, outward;
      OutlineAt(outline, c.wallPaths[i].s, at, outward);
      glm::vec3 x, z;
      ChamberBasis(c, x, z);
      const glm::vec3 base = FootprintToWorld(c, at);
      const glm::vec3 inward = -glm::normalize(x * outward.x + z * outward.y);
      if (show.wallPaths || i == wallPath_) test(base, Pick::WallBase, c.id, i);
      if (i == wallPath_)
        for (int k = 0; k < static_cast<int>(c.wallPaths[i].profile.size()); ++k) {
          const glm::vec2 hp = c.wallPaths[i].profile[k];
          test(base + inward * hp.y + glm::normalize(c.up) * hp.x, Pick::WallPoint, c.id, k);
        }
    }
  }
  ShapePicks(app, test);
  for (const Passage& p : layout_.passages) {
    if (p.id != passage_ && !show.passages) continue;
    for (int i = 0; i < static_cast<int>(p.points.size()); ++i) test(p.points[i].pos, Pick::PassagePoint, p.id, i);
    if (p.id != passage_) continue;
    for (int end = 0; end < 2; ++end)
      if ((end == 0 ? p.fromAttach : p.toAttach).kind != AttachKind::None) test(EndMouth(p, end), Pick::PassageEnd, p.id, end);
    for (int w = 0; w < static_cast<int>(p.wallPaths.size()); ++w) {
      if (show.passageWalls || w == passageWall_)
        test(PassageWallPointWorld(p, p.wallPaths[w], {0.5f, 0.0f}), Pick::PassageWallBase, p.id, w);
      if (w == passageWall_)
        for (int k = 0; k < static_cast<int>(p.wallPaths[w].profile.size()); ++k)
          test(PassageWallPointWorld(p, p.wallPaths[w], p.wallPaths[w].profile[k]), Pick::PassageWallPoint, p.id, k);
    }
    glm::vec3 side, up;
    if (passagePoint_ >= 0 && PointFrame(p, passagePoint_, side, up)) {
      const PassagePoint& pt = p.points[passagePoint_];
      test(pt.pos + side * (0.5f * pt.width), Pick::PointWidth, p.id, passagePoint_);
      test(pt.pos + up * pt.height, Pick::PointHeight, p.id, passagePoint_);
    }
  }

  if (handlesOnly) return {pick,id,index};
  if (pick == Pick::None) {
    const float lineRadius = Px(9.0f);
    best = lineRadius;
    auto testSegment = [&](const glm::vec3& a, const glm::vec3& b, Pick kind, uint32_t elementId) {
      glm::vec2 sa, sb;
      if (!ToScreen(app, a, sa) || !ToScreen(app, b, sb)) return;
      const glm::vec2 ab = sb - sa;
      const float len2 = glm::dot(ab, ab);
      const float t = len2 > 1e-6f ? glm::clamp(glm::dot(mouse - sa, ab) / len2, 0.0f, 1.0f) : 0.0f;
      const float d = glm::distance(mouse, sa + ab * t);
      if (d < best) {
        best = d;
        pick = kind;
        id = elementId;
        index = -1;
      }
    };
    for (const Passage& p : layout_.passages) {
      if (p.id != passage_ && !show.passages) continue;
      const auto& line = PathOf(p).line;
      for (size_t i = 0; i + 1 < line.size(); ++i)
        testSegment(line[i].p + line[i].n * 0.05f, line[i + 1].p + line[i + 1].n * 0.05f, Pick::PassageLine, p.id);
    }
    for (const Chamber& c : layout_.chambers) {
      if (c.id != chamber_ && !show.chambers) continue;
      const std::vector<glm::vec2> outline = ChamberOutline(c);
      for (size_t i = 0; i < outline.size(); ++i)
        testSegment(FootprintToWorld(c, outline[i]) + c.up * 0.02f, FootprintToWorld(c, outline[(i + 1) % outline.size()]) + c.up * 0.02f,
                    Pick::ChamberOutline, c.id);
    }
  }
  const bool surfaces=ImGui::GetIO().KeyCtrl || (DiagnosticFor(app.view.mode) && !ImGui::GetIO().KeyAlt);
  if (surfaces) pick=Pick::None;
  if (pick == Pick::None) {
    // The cave surface, like clicking an object's mesh: the element whose
    // own shape holds the point just in front of the hit.
    if (const auto sdf = mesher_.LastSdf()) {
      glm::vec3 ro, rd;
      app.CursorRay(ro, rd);
      float t = 0.0f, tScene = 0.0f;
      uint32_t actorId=0;
      if (sdf->Raycast(ro, rd, app.camera.Orthographic()?app.camera.farZ:500.f, t) && !((surfaces || !app.view.show.lightIcons ? RaycastObjects(app.scene,ro,rd,tScene,actorId) : RaycastScene(app.scene,ro,rd,tScene)) && tScene < t) &&
          !(ImGui::IsMouseClicked(0) && PickActor(app.scene,app.actorAssets,ro,rd,t,actorId,surfaces))) {
        const uint32_t element = sdf->ElementAt(ro + rd * std::max(t - 0.15f, 0.0f));
        const Shape* layer = layout_.FindShape(element);
        if (element != 0 && !(element & kOtherSide) && (!layer || layer->Editable())) {
          pick = Pick::Surface;
          id = element;
          index = -1;
        }
      }
    }
  }
  return {pick, id, index};
}

// Under the cursor: a hand cursor and the element's name, so it is clear
// what a click would select.
void CarverEditor::HoverHint(App& app)
{
  hover_ = {};
  if (ImGui::GetIO().WantCaptureMouse || Im3d::GetActiveId() != Im3d::Id_Invalid || Im3d::GetHotId() != Im3d::Id_Invalid) return;
  hover_ = PickAt(app,true);
  if (hover_.pick == Pick::None || hover_.pick == Pick::Surface) return;  // surface: highlight only
  ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  std::string label;
  switch (hover_.pick) {
    case Pick::Chamber:
    case Pick::ChamberOutline:
      if (const Chamber* c = layout_.FindChamber(hover_.id)) label = (hover_.id == chamber_ ? "Chamber " : "Click: select chamber ") + c->name;
      break;
    case Pick::PassageLine:
    case Pick::PassagePoint:
      if (const Passage* p = layout_.FindPassage(hover_.id))
        label = (hover_.id == passage_ ? "Passage " : "Click: select passage ") + p->name +
                (hover_.pick == Pick::PassagePoint ? " (point " + std::to_string(hover_.index + 1) + ")" : "");
      break;
    case Pick::FootprintPoint: label = "Footprint point (drag to move, Del to remove)"; break;
    case Pick::PassageEnd: label = "Passage end (drag along the wall)"; break;
    case Pick::WallBase:
    case Pick::PassageWallBase: label = "Wall path"; break;
    case Pick::WallPoint:
    case Pick::PassageWallPoint: label = "Wall path point"; break;
    case Pick::ShapeOrigin:
      if (const Shape* s = layout_.FindShape(hover_.id))
        label = hover_.id != shape_ ? "Select " + s->name :
          s->IsTerrain() ? s->name+" (Shift-click adds a point)" :
          s->primitives.size()==1 ? s->name+" (Q faces, W move, E rotate, R scale)" : s->name+" (W move, E rotate, R scale)";
      break;
    case Pick::PathPoint:
      label = "Drag to move, Alt-drag to copy, W for axes, Esc to cancel";
      break;
    case Pick::ShapePrimitive:
      if (const Shape* s = layout_.FindShape(hover_.id); s && hover_.index < static_cast<int>(s->primitives.size()))
        label = std::string(boost::describe::enum_to_string(s->primitives[hover_.index].kind, "?")) +
                " (W move, E turn, R size; Del removes)";
      break;
    case Pick::PointWidth: label = "Width"; break;
    case Pick::PointHeight: label = "Height"; break;
    default: break;
  }
  if (!label.empty()) ImGui::SetTooltip("%s", label.c_str());
}

// Click a handle, a passage line or a chamber outline to select it (see
// PickAt). Shift+click on the selected chamber's outline inserts a footprint
// point there.
void CarverEditor::ClickPick(App& app)
{
  if (!app.CursorInView() || !ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::GetIO().WantCaptureMouse || app.clickConsumed ||
      Im3d::GetActiveId() != Im3d::Id_Invalid)
    return;

  // A middle point can coincide with the whole-path gizmo. Once a point
  // is selected its own axis gizmo keeps priority.
  const bool hot=Im3d::GetHotId()!=Im3d::Id_Invalid;
  if (hot && HasPoint()) return;
  const auto& io = ImGui::GetIO();
  if (io.KeyCtrl) return;  // level selection toggle
  if (!io.KeyShift && (PickPathPoint(app) || PickPassagePoint(app))) return;
  if (hot) return;
  if (io.KeyAlt) {
    if (SelectedPassage()) {
      if (AddPassageWallAtCursor(app, app.input.mousePixels)) {
        app.clickConsumed = true;
        app.focusOwner = this;
      }
      return;
    }
    Chamber* c = SelectedChamber();
    if (!c) return;
    glm::vec3 ro, rd;
    app.CursorRay(ro, rd);
    const glm::vec3 up = glm::normalize(c->up);
    const float denom = glm::dot(rd, up);
    if (std::abs(denom) < 1e-4f) return;
    const float t = glm::dot(c->pos - ro, up) / denom;
    if (t <= 0.0f) return;
    const glm::vec2 q = WorldToFootprint(*c, ro + rd * t);
    const std::vector<glm::vec2> outline = ChamberOutline(*c);
    glm::vec2 at, outward;
    const float s = OutlineParam(outline, q);
    OutlineAt(outline, s, at, outward);
    if (glm::distance(at, q) > 1.5f) return;  // not near the outline
    AddWallPathAt(*c, s);
    app.clickConsumed = true;
    app.focusOwner = this;
    return;
  }

  if (ImGui::GetIO().KeyShift) {
    if (auto* shape=SelectedShape(); shape && !shape->pathPoints.empty()) {
      // Away from the selected line, Shift belongs to multi-select. An
      // active endpoint can also extend an open trail into empty space.
      const int count = int(shape->pathPoints.size());
      bool near = !shape->closedPath && shape->terrain.kind!=TerrainKind::Landmass &&
                  (pathPoint_==0 || pathPoint_==count-1);
      const auto& frame = shapeView_[shape_].frame;
      bool closed = shape->closedPath || shape->terrain.kind == TerrainKind::Landmass;
      for (int i=0; !near && i<count-1+int(closed); ++i) {
        glm::vec2 a,b;
        if (!ToScreen(app,PointWorld(*shape,frame,i),a) ||
            !ToScreen(app,PointWorld(*shape,frame,(i+1)%count),b)) continue;
        const auto v=b-a, delta=app.input.mousePixels-a;
        const float t=glm::clamp(glm::dot(delta,v)/std::max(.0001f,glm::dot(v,v)),0.f,1.f);
        near = glm::length(delta-t*v) < Px(14.f);
      }
      if (near) {
        InsertTerrainPoint(app,*shape);
        app.clickConsumed=true;
      }
      return;
    }
    if (SelectedPassage()) {
      if (InsertPassagePointAtCursor(app)) {
        app.clickConsumed = true;
        app.focusOwner = this;
      }
      return;
    }
    Chamber* c = SelectedChamber();
    if (!c) return;
    glm::vec3 ro, rd;
    app.CursorRay(ro, rd);
    const glm::vec3 up = glm::normalize(c->up);
    const float denom = glm::dot(rd, up);
    if (std::abs(denom) < 1e-4f) return;
    const float t = glm::dot(c->pos - ro, up) / denom;
    if (t <= 0.0f) return;
    const glm::vec2 q = WorldToFootprint(*c, ro + rd * t);
    constexpr int kPerSpan = 8;
    const std::vector<glm::vec2> outline = SampleClosedCurve(c->footprint, kPerSpan);
    int best = -1;
    float bestD = 1.5f;  // metres from the outline
    for (int i = 0; i < static_cast<int>(outline.size()); ++i) {
      const float d = glm::distance(outline[i], q);
      if (d < bestD) {
        bestD = d;
        best = i;
      }
    }
    if (best < 0) return;
    if (c->footprint.size() < 3) FootprintToPoints(*c, 12);
    const int at = best / kPerSpan + 1;
    c->footprint.insert(c->footprint.begin() + at, q);
    footprintPoint_ = at;
    app.clickConsumed = true;
    app.focusOwner = this;
    return;
  }

  PickHit hit = PickAt(app,true);
  // Let the level picker depth-sort surface hits against actors and brushes.
  // Only actual sub-element handles should intercept this click.
  if (hit.pick == Pick::Surface) return;
  const Pick pick = hit.pick;
  const uint32_t id = hit.id;
  const int index = hit.index;
  if (pick == Pick::None) return;
  for (auto type:{LevelKind::Shape,LevelKind::Chamber,LevelKind::Passage})
    if (app.editorLocked.contains({type,id})) return;
  app.clickConsumed = true;
  app.focusOwner = this;
  if (pick == Pick::ShapeOrigin || pick == Pick::ShapePrimitive || pick == Pick::PathPoint) {
    SelectShape(id);
    primitive_ = pick == Pick::ShapePrimitive ? index : -1;
    pathPoint_ = pick == Pick::PathPoint ? index : -1;
    scrollToShape_ = true;
    return;
  }
  SelectShape(0);
  if (pick == Pick::PassageWallBase || pick == Pick::PassageWallPoint) {
    if (pick == Pick::PassageWallBase) passageWall_ = index;
    passageWallPoint_ = pick == Pick::PassageWallBase ? kWallBase : index;
    passagePoint_ = passageEnd_ = -1;
    passageSize_ = 0;
  } else if (pick == Pick::PassagePoint || pick == Pick::PassageEnd || pick == Pick::PointWidth || pick == Pick::PointHeight ||
             pick == Pick::PassageLine) {
    if (id != passage_) passageWall_ = -1;
    passageWallPoint_ = -1;
    passage_ = id;
    passagePoint_ = pick == Pick::PassageEnd || pick == Pick::PassageLine ? -1 : index;
    passageEnd_ = pick == Pick::PassageEnd ? index : -1;
    passageSize_ = pick == Pick::PointWidth ? 1 : pick == Pick::PointHeight ? 2 : 0;
    chamber_ = 0;
    footprintPoint_ = -1;
    wallPath_ = wallPoint_ = -1;
  } else if (pick == Pick::WallBase) {
    wallPath_ = index;
    wallPoint_ = kWallBase;
    footprintPoint_ = -1;
    scrollToWallPath_ = true;
  } else if (pick == Pick::WallPoint) {
    wallPoint_ = index;
    footprintPoint_ = -1;
    scrollToWallPath_ = true;
  } else {
    SelectChamber(id);
    footprintPoint_ = pick == Pick::FootprintPoint ? index : -1;
    if (pick == Pick::FootprintPoint || pick == Pick::Chamber) wallPoint_ = -1;
    passage_ = 0;
    passagePoint_ = -1;
  }
}

// Gizmos: a footprint point moves in its chamber's floor plane; a chamber
// moves (W) or turns (E) as a whole; a passage point moves freely.
void CarverEditor::Handles(App& app)
{
  if (pointGesture_.direct || app.pointerMode || multi_ || !HasPoint()) return;
  if (app.focusOwner != this) return;
  if (Shape* s = SelectedShape()) {
    ShapeHandles(app,*s);
  } else if (Chamber* c = SelectedChamber()) {
    const std::vector<glm::vec2> points = EditablePoints(*c);
    if (footprintPoint_ >= 0 && footprintPoint_ < static_cast<int>(points.size())) {
      glm::vec3 w = FootprintToWorld(*c, points[footprintPoint_]);
      if (Im3d::GizmoTranslation("carver_footprint", &w.x)) {
        if (c->footprint.empty()) FootprintToPoints(*c, 12);  // a circle becomes points on its first edit
        c->footprint[footprintPoint_] = WorldToFootprint(*c, w);
      }
    } else if (SelectedWallPath() && wallPoint_ != -1) {
      WallPathHandles(*c);
    } else {
      glm::mat3 frame = ChamberFrame(*c);
      if (Im3d::Gizmo("carver_chamber", &c->pos.x, &frame[0][0], nullptr)) {
        c->up = glm::normalize(frame[1]);
        glm::vec3 x0, z0;
        ChamberBasis(c->up, 0.0f, x0, z0);
        c->yawDeg = glm::degrees(std::atan2(glm::dot(frame[0], z0), glm::dot(frame[0], x0)));
      }
    }
  } else if (Passage* p = SelectedPassage()) {
    PassageHandles(*p);
  }
}

}  // namespace cave
