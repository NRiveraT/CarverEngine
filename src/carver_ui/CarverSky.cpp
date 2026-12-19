// Publish a bake only if it still represents the entire static world.
#include "CarverEditor.h"
#include <live/Inspector.h>
#include <carver/WorldLighting.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <filesystem>
#include <stdexcept>

namespace cave {
using namespace carver;

namespace {
bool SameEmitter(const Light& a, const Light& b)
{
  return a.enabled == b.enabled && a.type == b.type && a.position == b.position &&
         a.rotationDeg == b.rotationDeg && a.color.rgb == b.color.rgb &&
         a.intensity == b.intensity && a.range == b.range && a.spotAngleDeg == b.spotAngleDeg &&
         a.spotSoftness == b.spotSoftness && a.castShadows == b.castShadows;
}

bool SameOccluder(const Object& a, const Object& b)
{
  return a.id == b.id && a.model==b.model && inspect::Same(a.overrides,b.overrides) && inspect::Same(a.faceMaterials,b.faceMaterials) && a.material == b.material && a.albedo.rgb == b.albedo.rgb && a.shape == b.shape && a.brushType == b.brushType &&
         a.transform.position == b.transform.position && a.transform.scale == b.transform.scale &&
         a.transform.rotationDeg == b.transform.rotationDeg;
}
}  // namespace

std::string CarverEditor::BakeStatus() const
{
  if (skyJob_) return "Baking world probes";
  if (skyKey_!=skyRevision_) return "Waiting for stable world geometry";
  if (!skyError_.empty()) return skyError_;
  if (surfelJob_.valid()) {
    if(refreshingProbes_) return "Updating reflection probes";
    unsigned p=traceProgress_->load();
    if (tracingPreview_) return "Large scene preview   "+std::to_string(p)+"%";
    return p==100 ? "Filtering and packing surface lighting" :
      "Tracing surface lighting   "+std::to_string(p)+"%";
  }
  if (!surfelError_.empty()) return surfelError_;
  if(probeUpdates_.Pending()) return "Reflection update queued";
  if (!Surfels()) return "Waiting for surface lighting";
  return "Probes ready. Surface passes completed   "+std::to_string(Surfels()->completedPasses);
}

void CarverEditor::UpdateSkyVolume(App& app)
{
  const auto sun = SunDirection(app.scene.render.sun);
  const auto now = SDL_GetTicks();
  const auto& objects = app.scene.objects;
  const auto pages = app.scene.materials.Pages();
  const bool repaint=skyBuild_!=buildCount_ || !inspect::Same(skyPaint_,app.scene.rockPaint);
  if (repaint) {
    skyPaint_=app.scene.rockPaint;
    PaintField field;
    for (auto& stamp:skyPaint_) if (!field.Add(stamp)) break;
    paintRuns_.clear();
    paintedTriangles=0;
    if (!skyPaint_.empty()) for (auto& [key,chunk]:mesher_.Chunks()) {
      auto runs=PaintRuns(chunk.mesh,field);
      for (auto& run:runs) if (!run.slot.empty()) paintedTriangles+=run.count/3;
      if (!runs.empty()) paintRuns_.emplace(key,std::move(runs));
    }
  }
  if (repaint || !skyRevision_ || !inspect::Same(skyModels_,app.scene.models) || skyMaterials_.cached != pages || !inspect::Same(skyMaterials_,app.scene.materials) || skyScene_ != app.options.scenePath || skyBuild_ != buildCount_ ||
      skySun_ != sun || !std::equal(objects.begin(), objects.end(), skyObjects_.begin(), skyObjects_.end(), SameOccluder)) {
    skyObjects_ = objects;
    skyMaterials_ = app.scene.materials;
    skyModels_=app.scene.models;
    for (auto& m:skyModels_) m.mesh.reset();
    skySun_ = sun;
    skyScene_ = app.options.scenePath;
    skyBuild_ = buildCount_;
    skySettleAt_ = now + 120;
    ++skyRevision_;
  }
  const bool settled = now >= skySettleAt_ && now >= settleAt_ && !mesher_.Busy() &&
                       layoutRevision_ == requestedRevision_;
  if (settled && app.scene.render.volumetricFog && !app.scene.render.fogZones.empty()) {
    const auto& zones=app.scene.render.fogZones;
    if (!inspect::Same(floorZones_,zones)) {
      floorZones_=zones;
      floorSettleAt_=now+120;
    }
    if (now>=floorSettleAt_) app.renderer.fogFloors.Update(skyRevision_,app.scene,mesher_.Chunks());
  }
  UpdateSurfels(app, settled);
  // Keep the last complete atlas resident through a lighting-only edit.
  // An obsolete geometry snapshot must never shade newly placed surfaces.
  app.surfelPreview = settled && surfels_ && publishedGeometry_ == skyRevision_ ? surfels_->preview : nullptr;
  if(!app.surfelPreview || !app.scene.render.hybridLighting) app.renderer.SetReflections(nullptr);
  else if(!probeUpdates_.Pending()) app.renderer.SetReflections(surfels_->reflections);
  if (skyJob_) {
    if (!settled || skyJob_->key != skyRevision_) skyJob_->cancel->store(true);
    if (skyJob_->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    auto job = std::move(skyJob_);
    try {
      auto volume = job->result.get();
      if (!job->cancel->load()) {
        app.skyVolume = std::move(volume);
        skyCache_ = job->update->next;
        forceBake_=false;
        skyKey_ = job->key;
        skyStats_ = *job->stats;
        if (skyStats_.writeFailed) SDL_Log("World lighting cache write failed for %s", skyScene_.c_str());
      }
    } catch (const std::exception& e) {
      skyError_=e.what();
      SDL_Log("World lighting failed: %s", e.what());
      skyKey_ = job->key; // retry after the next edit
    }
  }
  if (!settled || skyKey_ == skyRevision_ || surfelJob_.valid()) return;

  auto job = std::make_unique<SkyJob>();
  job->key = skyRevision_;
  job->cancel = std::make_shared<std::atomic<bool>>(false);
  job->stats = std::make_shared<SkyVisibilityStats>();
  job->update = std::make_shared<SkyUpdate>();
  job->update->previous = skyCache_;
  std::string path;
  skyError_.clear();
  if (!forceBake_ && !skyScene_.empty() && !app.options.exitAfterFrames)
    path = skyScene_ + ".lighting";
  WorldLighting snapshot(app.scene, mesher_.Chunks());
  job->result = std::async(std::launch::async,
      [world = std::move(snapshot), path, sun, update = job->update, cancel = job->cancel, stats = job->stats]() mutable {
        SkyVisibilitySettings settings;
        settings.cell = 0.5f;
        settings.maxCells = 500000;
        return world.Bake(sun, settings, cancel.get(), *stats, *update, path);
      });
  skyJob_ = std::move(job);
}

void CarverEditor::UpdateSurfels(App& app, bool settled)
{
  // Keep a completed solve while comparing with probes. Opening the probe
  // view alone should never schedule a surfel solve.
  const bool comparing = app.view.mode == ViewMode::ProbeLighting && (surfels_ || surfelJob_.valid());
  const bool active = app.scene.render.hybridLighting || (app.CurrentMode() == Mode::Edit &&
      (app.view.mode == ViewMode::Surfels || app.view.mode == ViewMode::SurfelLighting || comparing));
  // Lighting-only edits invalidate transport without invalidating the volume
  // or discarding reusable geometry. Never publish a superseded job.
  if (active) {
    const auto& scene = app.scene;
    const auto& sun = scene.render.sun;
    const auto sunlight = sun.sunColor.rgb * sun.sunIntensity;
    const auto top = sun.skyTop.rgb * scene.render.ambient;
    const auto horizon = sun.skyHorizon.rgb * scene.render.ambient;
    const auto ground = sun.ground.rgb * scene.render.ambient;
    const auto layout = static_cast<SurfaceLayout>(std::clamp(scene.render.surfaceLayout,0,3));
    const float spacing = std::clamp(scene.render.surfelSpacing,0.05f,0.5f);
    if (layout != surfelLayout_) {
      surfelLayout_ = layout;
      // Repack only if the immutable solve still represents this scene.
      if (Surfels()) surfelRepack_ = true;
      if (surfelCancel_) surfelCancel_->store(true);
      surfelKey_ = 0;
    }
    const auto& old = surfelInput_.lights;
    const float smoothing = std::clamp(scene.render.bounceSmoothing,0.f,1.f);
    const bool adaptive = scene.render.adaptiveLighting && layout == SurfaceLayout::Continuous;
    const unsigned capturePass=1u<<std::clamp(scene.render.refinementLevel,0,3);
    if(probeUpdates_.Observe(scene.render,SDL_GetTicks())) {
      surfelInput_.automatic=probeUpdates_.automatic;
      surfelInput_.captures=probeUpdates_.probes;
      // Do not throw away a lighting solve when a probe is dragged.
      if(refreshingProbes_ && surfelCancel_) surfelCancel_->store(true);
    }
    const bool lightingChanged=capturePass!=surfelInput_.capturePass ||
        adaptive != surfelInput_.adaptive || smoothing != surfelInput_.smoothing || spacing != surfelSpacing_ || surfelInput_.sunDirection != skySun_ || surfelInput_.sunlight != sunlight ||
        surfelInput_.skyTop != top || surfelInput_.skyHorizon != horizon || surfelInput_.ground != ground ||
        !std::equal(old.begin(), old.end(), scene.lights.begin(), scene.lights.end(), SameEmitter);
    if(lightingChanged) {
      publishedPreview_=false;
      surfelSpacing_ = spacing;
      surfelRepack_ = false;
      surfelInput_ = {skySun_, sunlight, top, horizon, scene.lights, smoothing, adaptive,scene.render.autoReflections,scene.render.reflectionProbes,capturePass,false,ground};
      if (surfelCancel_) surfelCancel_->store(true);
      surfelKey_ = 0;
      surfelSettleAt_ = SDL_GetTicks() + 120;
    }
  }
  if (!active) {
    surfels_.reset();
    surfelKey_ = 0;
    surfelError_.clear();
    surfelRepack_ = false;
  }
  const unsigned target = 1u << std::clamp(app.scene.render.refinementLevel,0,3);
  if (Surfels() && surfels_->completedPasses > target) {
    // A lower target is also useful for comparing against the preview.
    if (surfelCancel_) surfelCancel_->store(true);
    surfelKey_ = 0;
    surfelSettleAt_ = SDL_GetTicks() + 120;
  }
  if (surfelJob_.valid()) {
    if (!refreshingProbes_ && Surfels() && (surfels_->completedPasses >= target || app.CurrentMode() != Mode::Edit))
      surfelCancel_->store(true);
    if (!active || !settled || surfelPending_ != skyRevision_) surfelCancel_->store(true);
    if (surfelJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
      auto data = surfelJob_.get();
      if (!surfelCancel_->load() && data) {
        if(!repacking_) probeUpdates_.Publish();
        publishedPreview_=tracingPreview_;
        publishedGeometry_ = surfelPending_;
        surfels_ = std::move(data);
        surfelSettleAt_ = SDL_GetTicks() + 750;
        // A preview is display-only. It never advances the pass counter.
        surfelKey_ = tracingPreview_ ? 0 : surfelPending_;
      }
    } catch (const std::exception& e) {
      if (!surfelCancel_->load()) {
        if (tracingPreview_ && !refreshingProbes_) {
          SDL_Log("Coarse lighting unavailable, continuing at requested resolution: %s",e.what());
          return;
        }
        surfelError_ = e.what();
        surfelKey_ = surfelPending_;
        if (publishedGeometry_ != skyRevision_ || !surfels_ || surfels_->completedPasses > target) surfels_.reset();
      }
    }
  }
  // Serialize snapshots with the lighting worker to bound transient memory.
  if (!active || !settled || skyJob_ || skyKey_ != skyRevision_) return;
  const auto now=SDL_GetTicks();
  // A coarse preview is a valid capture source at its own spacing.
  const bool refresh=probeUpdates_.Pending() && surfels_ && publishedGeometry_==skyRevision_ &&
      (Surfels() || publishedPreview_) && !surfelRepack_ && surfelError_.empty();
  if(refresh ? !probeUpdates_.Ready(now) : now<surfelSettleAt_) return;
  const bool refine = !refresh && surfelKey_ == skyRevision_;
  if (refine && (!surfels_ || !surfels_->completedPasses || surfels_->completedPasses >= target ||
                 app.CurrentMode() != Mode::Edit || !surfelError_.empty())) return;
  surfelError_.clear();
  const bool repack = surfelRepack_ && surfels_ && surfelPending_ == skyRevision_;
  surfelRepack_ = false;
  refreshingProbes_=refresh;
  repacking_=repack;
  probeUpdates_.Begin();
  surfelPending_ = skyRevision_;
  surfelCancel_ = std::make_shared<std::atomic<bool>>(false);
  traceProgress_=std::make_shared<std::atomic<unsigned>>(repack?100u:0u);
  tracingPreview_=false;
  if (repack) {
    surfelJob_ = std::async(std::launch::async,
        [prior = surfels_, cancel = surfelCancel_, layout = surfelLayout_]() -> std::shared_ptr<const SurfelSet> {
          auto updated = std::make_shared<SurfelSet>(*prior);
          updated->preview = PackSurfacePages(*prior,layout,cancel.get());
          if (!updated->preview && !cancel->load()) throw std::runtime_error("Surface page budget exhausted");
          return updated;
        });
    return;
  }
  WorldLighting snapshot(app.scene, mesher_.Chunks());
  float spacing=refresh ? surfels_->targetSpacing : surfelSpacing_;
  if (surfelLayout_==SurfaceLayout::Continuous && !refine && previewRevision_!=skyRevision_ &&
      publishedGeometry_!=skyRevision_) {
    spacing=snapshot.PreviewSpacing(spacing);
    tracingPreview_=spacing>surfelSpacing_;
    if (tracingPreview_) previewRevision_=skyRevision_;
  }
  surfelInput_.capturesOnly=refresh;
  if(refresh) tracingPreview_=publishedPreview_;
  auto prior=surfels_;
  if (!refresh && (tracingPreview_ || (prior && prior->targetSpacing!=spacing))) prior.reset();
  surfelJob_ = std::async(std::launch::async,
      [world = std::move(snapshot), prior = std::move(prior), cancel = surfelCancel_, input = surfelInput_,
       spacing, layout = surfelLayout_, refine, progress=traceProgress_]() mutable {
        return world.SolveSurfels(spacing,input,prior.get(),cancel.get(),layout,refine,progress.get());
      });
}
}  // namespace cave
