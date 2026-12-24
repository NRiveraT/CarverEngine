// Publish a bake only if it still represents the entire static world.
#include "CarverEditor.h"
#include <live/Inspector.h>
#include <carver/WorldLighting.h>
#include <carver/LightTiles.h>
#include <engine/scene/BakeFile.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace cave {
using namespace carver;

namespace {
// Hardware checks only use private copies of the lighting caches.
std::string CheckPrefix(const std::string& scene) {
  return "build/Release/"+std::filesystem::path(scene).filename().stem().stem().string();
}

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
         a.booleanScope == b.booleanScope && a.profile == b.profile &&
         a.bevels == b.bevels && a.cutBevels == b.cutBevels &&
         a.transform.position == b.transform.position && a.transform.scale == b.transform.scale &&
         a.transform.rotationDeg == b.transform.rotationDeg;
}
}  // namespace

std::string CarverEditor::BakeStatus() const
{
  if(probeSchedule_.paused && !forceStaticBake_) {
    if((skyJob_ && skyJob_->cancel->load()) ||
       (surfelJob_.valid() && surfelCancel_->load())) return "Stopping bake";
    if(probeUpdates_.force && Surfels()) return "Updating reflection probes";
    if(skyJob_ || surfelJob_.valid() || probeSchedule_.load!=ProbeBakeSchedule::Load::None)
      return "Checking saved probes";
    if(!surfelError_.empty()) return surfelError_;
    if(!Surfels()) return surfels_ ? "Showing the last bake. Bake Now to update." :
                                     "No matching bake. Choose Bake Now.";
    if(probeUpdates_.Pending()) return "Reflections need an update.";
    if(skyKey_!=skyRevision_) return "Sky lighting needs a bake.";
    return "Static probes ready";
  }
  if (skyJob_) return "Preparing lighting for moving objects";
  if (skyKey_!=skyRevision_) return "Waiting for level changes";
  if (!skyError_.empty()) return skyError_;
  if (finalQueued_) return "Waiting to bake";
  if (finalRunning_) {
    if(surfelCancel_->load()) return "Stopping bake";
    if(restoring_) return "Loading lighting";
    if(estimating_) return "Checking memory";
    auto percent=traceProgress_->load();
    if(percent>=98) return "Finishing bake";
    return "Baking   "+std::to_string(percent)+"%";
  }
  if (surfelJob_.valid()) {
    if(pathMode_ && !finalRunning_) return "Updating reflections";
    if(refreshingProbes_) return "Updating reflection probes";
    unsigned p=traceProgress_->load();
    if (tracingPreview_) return "Preparing preview   "+std::to_string(p)+"%";
    return p==100 ? "Finishing preview" :
      "Updating preview   "+std::to_string(p)+"%";
  }
  if (!surfelError_.empty()) return surfelError_;
  if(pathMode_) {
    if(auto* result=Surfels();result && result->tiles)
      return result->tiles->restored ? "Saved lighting loaded" : "Lighting baked and saved";
    return missingTiles_.empty() ? "Checking saved lighting" : missingTiles_;
  }
  if(probeUpdates_.Pending()) return "Reflection update queued";
  if (surfelInput_.standalone && Surfels()) return "Reflections ready";
  if (!Surfels()) return "Preparing preview";
  return probeMode_ ? "Static probes ready" : "Approximate lighting ready";
}

void CarverEditor::SelectTileView(App& app)
{
  const int mode=app.view.mode==ViewMode::BakeLoss ? 15 : app.view.mode==ViewMode::SurfelLighting ? app.surfaceDiagnostic:0;
  if(!app.surfelPreview || !surfels_ || !surfels_->tiles || (mode!=6 && mode!=7 && mode!=11 && mode!=15)) {
    diagnosticSource_.reset();
    app.tileView.reset();
    app.tileViewMode=0;
    return;
  }
  if(app.tileViewMode==mode && diagnosticSource_.lock()==surfels_) return;
  app.tileView.reset();
  diagnosticSource_=surfels_;
  app.tileViewMode=mode;
  try {
    app.tileView=TileDiagnostic(*surfels_,mode);
  } catch(const std::exception& e) {
    SDL_Log("Lighting diagnostic unavailable: %s",e.what());
  }
}

void CarverEditor::UpdateSkyVolume(App& app)
{
  const bool opening=skyScene_!=app.options.scenePath || !skyRevision_;
  if(opening && skyRevision_) ResetLevelLighting(app);
  const auto sun = SunDirection(app.scene.render.sun);
  const auto now = SDL_GetTicks();
  const auto& objects = app.scene.objects;
  const auto pages = app.scene.materials.Pages();
  // Draw only committed geometry and paint together. Reclassifying an
  // old mesh with a new gesture would flash hard faces before publication.
  const bool repaint=opening || skyBuild_!=buildCount_;
  if (repaint) {
    paintRuns_.clear();
    const auto& stamps=mesher_.PublishedPaint();
    if (!stamps.empty()) {
      PaintField field;
      for (const auto& [key,chunk]:mesher_.Chunks()) {
        if (chunk.palette.Active()) continue;
        const auto box=ChunkBounds(key,builtLayout_.params.voxelSize).Inflated(2*builtLayout_.params.voxelSize+.125f);
        if (std::none_of(stamps.begin(),stamps.end(),[&](const auto& s){return box.Distance(s.center)<=s.radius;})) continue;
        if (field.Stamps().empty()) for (const auto& s:stamps) if (!field.Add(s)) break;
        auto runs=PaintRuns(chunk.mesh,field,chunk.terrainSlots);
        if (!runs.empty()) paintRuns_.emplace(key,std::move(runs));
      }
    }
  }
  AppendBakeDraws(app.scene.actors,app.actorAssets,pendingActors_);
  std::erase_if(pendingActors_,[&](const ActorDraw& a){return IsSkinned(app.scene,a.modelAsset);});
  auto contributes=[&](const Object& o){ return o.Baked() && !IsSkinned(app.scene,o.model); };
  auto previous=skyObjects_.begin();
  bool changed=false, captureChanged=false;
  for (const auto& o:objects) if (contributes(o)) {
    if (previous==skyObjects_.end() || o.affectsGI!=previous->affectsGI ||
        !SameOccluder(o,*previous)) { changed=true; break; }
    captureChanged|=o.visibleInReflectionProbes!=previous->visibleInReflectionProbes;
    previous->visibleInReflectionProbes=o.visibleInReflectionProbes;
    ++previous;
  }
  // A shadow-map switch has no effect on the frozen lighting geometry.
  if (pendingActors_.size()==skyActors_.size()) for(size_t i=0;i<skyActors_.size();++i) {
    auto& old=skyActors_[i];
    const auto& next=pendingActors_[i];
    old.castShadows=next.castShadows;
    captureChanged|=old.visibleInReflectionProbes!=next.visibleInReflectionProbes;
    old.visibleInReflectionProbes=next.visibleInReflectionProbes;
  }
  if (captureChanged) {
    if (!app.scene.render.StaticProbes()) changed=true;
    else if (probeUpdates_.HasCaptures()) {
      ++probeUpdates_.requested;
      probeUpdates_.due=now+120;
      if (refreshingProbes_ && surfelCancel_) surfelCancel_->store(true);
    }
  }
  // Clip imports change immutable model revisions, never baked geometry.
  auto bakeModel=[](const ModelAsset& asset) {
    const auto* mesh=asset.Geometry();
    return !mesh || !mesh->skin;
  };
  auto priorModel=skyModels_.begin();
  for (const auto& asset:app.scene.models) if (bakeModel(asset)) {
    if (priorModel==skyModels_.end() || !inspect::Same(*priorModel++,asset)) {
      changed=true;
      break;
    }
  }
  if (changed || previous!=skyObjects_.end() || pendingActors_!=skyActors_ ||
      repaint || !skyRevision_ || priorModel!=skyModels_.end() || skyMaterials_.cached != pages || !inspect::Same(skyMaterials_,app.scene.materials) || skyScene_ != app.options.scenePath || skyBuild_ != buildCount_ ||
      skySun_ != sun) {
    skyObjects_.clear();
    std::copy_if(objects.begin(),objects.end(),std::back_inserter(skyObjects_),contributes);
    skyActors_=pendingActors_;
    skyMaterials_ = app.scene.materials;
    skyModels_.clear();
    std::copy_if(app.scene.models.begin(),app.scene.models.end(),std::back_inserter(skyModels_),bakeModel);
    for (auto& m:skyModels_) m.mesh.reset();
    skySun_ = sun;
    skyScene_ = app.options.scenePath;
    skyBuild_ = buildCount_;
    skySettleAt_ = now + 120;
    ++skyRevision_;
    finalError_.clear();
  }
  const bool paused=app.options.tileCheck<0 && app.scene.render.StaticProbes() &&
                    (!app.scene.render.autoBakeProbes || app.options.ReadOnlyProbes());
  const bool canRead=!skyScene_.empty() && (!app.options.exitAfterFrames || app.options.ReadOnlyProbes());
  if(probeSchedule_.Update(paused,(opening || !probeMode_) && canRead,skyKey_!=skyRevision_)) {
    // Drain old workers through the normal publication path. A pause
    // cancels automatic work without discarding the last displayed set.
    if(skyJob_) skyJob_->cancel->store(true);
    if(surfelCancel_) surfelCancel_->store(true);
    forceBake_=forceStaticBake_=false;
    probeUpdates_.force=false;
  }
  const bool settled = !paintGesture_.field && now >= skySettleAt_ && now >= settleAt_ && (!mesher_.Busy() || mesher_.Previewing()) &&
                       layoutRevision_ == requestedRevision_;
  if (settled && app.scene.render.volumetricFog && !app.scene.render.fogZones.empty()) {
    const auto& zones=app.scene.render.fogZones;
    if (!inspect::Same(floorZones_,zones)) {
      floorZones_=zones;
      floorSettleAt_=now+120;
    }
    if (now>=floorSettleAt_) app.renderer.fogFloors.Update(skyRevision_,app.scene,mesher_.Chunks());
  }
  if(app.options.tileCheck>=0) {
    // No background preview, sky bake or capture jobs compete with
    // measured frames. Stage any cache writes outside the author's scene.
    if(!settled || app.tileCheckReady || app.tileCheckFailed) return;
    try {
      // A static imported scene can have no terrain at all. Its world
      // signature and both checksums are still required below.
      if(!mesher_.Error().empty()) throw std::runtime_error(mesher_.Error());
      if(skyKey_!=skyRevision_) {
        WorldLighting world(app.scene,mesher_.Chunks(),skyActors_);
        SkyVisibilitySettings settings;
        settings.cell=.5f;
        settings.maxCells=500000;
        SkyUpdate update;
        app.skyVolume=world.Bake(sun,settings,nullptr,skyStats_,update,CheckPrefix(skyScene_)+".lighting",true);
        if(!app.skyVolume || !skyStats_.diskHit) throw std::runtime_error("Missing matching sky probe cache");
        skyKey_=skyRevision_;
      }
      // Exercise normal editor scheduling and publication. Static probes
      // run in memory unless testing a private copy of the probe cache.
      UpdateSurfels(app,settled);
      if(surfelJob_.valid()) return;
      if(app.scene.render.StaticProbes()) {
        if(!surfelError_.empty()) throw std::runtime_error(surfelError_);
        if(!Surfels() || probeUpdates_.Pending()) return;
        if(!surfels_->preview || surfels_->preview->layout!=SurfaceLayout::StaticProbes)
          throw std::runtime_error("Static probes unavailable");
      } else if(!Surfels() || !surfels_->tiles || !surfels_->tiles->restored)
        throw std::runtime_error(missingTiles_.empty() ? "Automatic tile restore failed" : missingTiles_);
      if(app.options.tileCheck!=0) app.surfelPreview=surfels_->preview;
      if(app.options.tileCheck>=16) {
        const auto& f=surfels_->reflections;
        if(!f || !f->Valid()) throw std::runtime_error("No reflection captures");
        app.renderer.SetReflections(f);
        // Check 17 exercises the same Lit composition as the editor, including probes.
        if(app.options.tileCheck==16) app.view.mode=ViewMode::ReflectionCoverage;
        if(!app.renderer.ProbesResident()) return;
      } else if(app.scene.render.StaticProbes() && app.options.tileCheck==8) {
        app.view.mode=ViewMode::Surfels;
      } else if(app.options.tileCheck==13) {
        app.view.mode=ViewMode::ClusterLod;
        app.renderer.driven.options.clusterColors=false;
      } else if(app.options.tileCheck>=6) {
        app.view.mode=app.options.tileCheck==12 ? ViewMode::BakeReconstruction :
                      app.options.tileCheck==14 ? ViewMode::BakePrecision :
                      app.options.tileCheck==15 ? ViewMode::BakeLoss : ViewMode::SurfelLighting;
        app.surfaceDiagnostic=app.options.tileCheck<12 ? app.options.tileCheck:0;
        app.indirectGain=2.f;
        SelectTileView(app);
      }
      app.view.show.grid=false;
      app.tileCheckReady=true;
      if(app.scene.render.StaticProbes()) {
        auto status=[](ProbeCacheState state) {
          switch(state) {
            case ProbeCacheState::Saved: return "saved";
            case ProbeCacheState::Loaded: return "loaded";
            case ProbeCacheState::WriteFailed: return "write failed";
            default: return "memory";
          }
        };
        app.probeCacheReport=std::string("Probe cache GI ")+status(surfels_->probeCacheState)+
                             " reflections "+status(surfels_->reflectionCacheState);
        SDL_Log("%s",app.probeCacheReport.c_str());
      } else SDL_Log("Validated %.0f cm, %u paths, %u tiles, %zu placed triangles",
              100*surfels_->targetSpacing,surfels_->pathSamples,surfels_->preview->pageCount,skyStats_.triangles);
    } catch(const std::exception& e) {
      SDL_Log("Tile validation failed: %s",e.what());
      // The supervised process has no console. Keep the failed check
      // next to the requested capture without touching authoring data.
      if(!app.options.screenshotPath.empty())
        std::ofstream(app.options.screenshotPath+".timing.txt")<<"Tile validation failed. "<<e.what()<<"\n";
      app.tileCheckFailed=true;
      app.RequestQuit();
    }
    return;
  }
  UpdateSurfels(app, settled);
  // In manual mode the previous field stays visible through same-level
  // edits. Surfels() still rejects it as a source for a new capture.
  const bool show=surfels_ && (paused || (settled && publishedGeometry_==skyRevision_));
  app.surfelPreview=show ? surfels_->preview : nullptr;
  SelectTileView(app);
  if(!show ||
     (!app.scene.render.StaticProbes() && !app.scene.render.UsesSurfaces() && !surfelInput_.standalone)) app.renderer.SetReflections(nullptr);
  else if(!probeUpdates_.Pending()) app.renderer.SetReflections(surfels_->reflections);
  if (skyJob_) {
    if (!settled || skyJob_->key != skyRevision_) {
      if(paused && !skyJob_->cancel->load()) forceBake_=forceStaticBake_=false;
      skyJob_->cancel->store(true);
    }
    if (skyJob_->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    auto job = std::move(skyJob_);
    try {
      auto volume = job->result.get();
      if (!job->cancel->load() && (!job->cacheOnly || volume)) {
        app.skyVolume = std::move(volume);
        skyCache_ = job->update->next;
        forceBake_=false;
        skyKey_ = job->key;
        skyStats_ = *job->stats;
        if (skyStats_.writeFailed) SDL_Log("World lighting cache write failed for %s", skyScene_.c_str());
      }
    } catch (const std::exception& e) {
      if(job->cancel->load() || job->cacheOnly) return;
      forceStaticBake_=false;
      skyError_=e.what();
      SDL_Log("World lighting failed: %s", e.what());
      skyKey_ = job->key; // retry after the next edit
    }
  }
  if (!settled || skyKey_ == skyRevision_ || surfelJob_.valid() ||
      !probeSchedule_.AllowSky(forceStaticBake_)) return;

  const bool cacheOnly=app.options.ReadOnlyProbes() || (paused && !forceStaticBake_);
  probeSchedule_.BeginSky();
  try {
    auto job = std::make_unique<SkyJob>();
    job->key = skyRevision_;
    job->cacheOnly=cacheOnly;
    job->cancel = std::make_shared<std::atomic<bool>>(false);
    job->stats = std::make_shared<SkyVisibilityStats>();
    job->update = std::make_shared<SkyUpdate>();
    job->update->previous = skyCache_;
    std::string path;
    skyError_.clear();
    if (canRead)
      path = skyScene_ + ".lighting";
    WorldLighting snapshot(app.scene, mesher_.Chunks(), skyActors_);
    bakeCounts_=snapshot.Counts();
    job->result = std::async(std::launch::async,
        [world = std::move(snapshot), path, sun, cacheOnly, force=forceBake_, update = job->update, cancel = job->cancel, stats = job->stats]() mutable {
          SkyVisibilitySettings settings;
          settings.cell = 0.5f;
          settings.maxCells = 500000;
          return world.Bake(sun, settings, cancel.get(), *stats, *update, path,cacheOnly,force && !cacheOnly);
        });
    skyJob_ = std::move(job);
  } catch(const std::exception& e) {
    bakeCounts_={};
    if(cacheOnly) return;
    forceStaticBake_=false;
    skyError_=e.what();
    skyKey_=skyRevision_;
  }
}

void CarverEditor::UpdateSurfels(App& app, bool settled)
{
  const auto& render=app.scene.render;
  const bool check=app.options.tileCheck>=0;
  const bool probes=render.StaticProbes();
  const bool paused=probeSchedule_.paused;
  const bool path=!probes && (check || render.PathTraced());
  const bool switching=path!=pathMode_ || probes!=probeMode_;
  const bool edited=path && requestedBake_!=render.pathBake;
  if(switching || edited) {
    // Drain the old future before starting another snapshot. A completed
    // preview is never a valid path result, or vice versa.
    if(surfelCancel_) surfelCancel_->store(true);
    pathMode_=path;
    probeMode_=probes;
    if(!probes) forceStaticBake_=false;
    requestedBake_=render.pathBake;
    tileEstimate.clear();
    missingTiles_.clear();
    finalError_.clear();
    surfelError_.clear();
    restoreAttempt_=0;
    ++lightingRevision_;
    surfelSettleAt_=SDL_GetTicks()+120;
    if(switching || !Surfels() || !surfels_->tiles) {
      surfels_.reset();
      surfelKey_=publishedGeometry_=0;
      surfelRepack_=publishedPreview_=false;
    } else {
      // The inspector edits the NEXT bake. Keep showing a valid result
      // while the author tries different settings or checks memory.
      restoreAttempt_=skyRevision_;
      restoreLight_=lightingRevision_;
    }
  }
  if(publishedGeometry_!=skyRevision_ && restoreAttempt_!=skyRevision_) tileEstimate.clear();
  // Keep a completed solve while comparing with probes. Opening the probe
  // view alone should never schedule a surfel solve.
  const bool comparing = app.view.mode == ViewMode::ProbeLighting && (surfels_ || surfelJob_.valid());
  const bool standalone=!probes && !path && !render.UsesSurfaces() && std::any_of(
      app.scene.render.reflectionProbes.begin(),app.scene.render.reflectionProbes.end(),
      [](const ReflectionProbe& p){ return p.enabled; });
  const bool active = probes || path || standalone || render.UsesSurfaces() || (app.CurrentMode() == Mode::Edit &&
      (app.view.mode == ViewMode::Surfels || app.view.mode == ViewMode::SurfelLighting || comparing));
  // Lighting-only edits invalidate transport without invalidating the volume
  // or discarding reusable geometry. Never publish a superseded job.
  if (active) {
    const auto& scene = app.scene;
    const auto& sun = scene.render.sun;
    if (standalone!=surfelInput_.standalone) {
      if (surfelCancel_) surfelCancel_->store(true);
      surfels_.reset();
      surfelKey_=publishedGeometry_=0;
      surfelRepack_=false;
      surfelError_.clear();
    }
    const auto sunlight = sun.sunColor.rgb * sun.sunIntensity;
    const auto top = sun.skyTop.rgb * scene.render.ambient;
    const auto horizon = sun.skyHorizon.rgb * scene.render.ambient;
    const auto ground = sun.ground.rgb * scene.render.ambient;
    const auto layout = static_cast<SurfaceLayout>(std::clamp(scene.render.surfaceLayout,0,3));
    const float spacing = (probes || standalone || path) ? .35f : std::clamp(scene.render.surfelSpacing,0.05f,0.5f);
    if (!probes && !path && !standalone && layout != surfelLayout_) {
      surfelLayout_ = layout;
      // Repack only if the immutable solve still represents this scene.
      surfelRepack_=Surfels() && !surfels_->pathSamples;
      ++lightingRevision_;
      if (surfelCancel_) surfelCancel_->store(true);
      surfelKey_ = 0;
    }
    // Keep moving emitters out of both the bake key and the bake itself.
    std::vector<Light> baked;
    app.Motion().AppendLights(scene.lights,baked,false);
    const auto& old = surfelInput_.lights;
    // Path filtering is an authoring parameter applied only by the next job.
    const float smoothing = (probes || path) ? 1.f : std::clamp(scene.render.bounceSmoothing,0.f,1.f);
    const bool adaptive = !probes && !path && !standalone && scene.render.adaptiveLighting && layout == SurfaceLayout::Continuous;
    const unsigned capturePass=(probes || standalone || path) ? 1u : 1u<<std::clamp(scene.render.refinementLevel,0,3);
    if(probeUpdates_.Observe(scene.render,SDL_GetTicks(),probes)) {
      // Do not throw away a lighting solve when a probe is dragged.
      if(refreshingProbes_ && surfelJob_.valid()) {
        if(paused) probeUpdates_.force=false;
        surfelCancel_->store(true);
      }
    }
    const bool changedProbes=probes && (render.probeRays!=surfelInput_.probeRays ||
        render.probeBounces!=surfelInput_.probeBounces || render.probeSpacingCm!=surfelInput_.probeSpacingCm ||
        render.probeFireflyClamp!=surfelInput_.probeFireflyClamp);
    const bool lightingChanged=switching || changedProbes || standalone!=surfelInput_.standalone || capturePass!=surfelInput_.capturePass ||
        adaptive != surfelInput_.adaptive || smoothing != surfelInput_.smoothing || spacing != surfelSpacing_ || surfelInput_.sunDirection != skySun_ || surfelInput_.sunlight != sunlight ||
        surfelInput_.skyTop != top || surfelInput_.skyHorizon != horizon || surfelInput_.ground != ground ||
        !std::equal(old.begin(), old.end(), baked.begin(), baked.end(), SameEmitter);
    if(lightingChanged) {
      if(path || (probes && !paused)) {
        surfels_.reset();
        publishedGeometry_=0;
        missingTiles_.clear();
        tileEstimate.clear();
      }
      ++lightingRevision_;
      finalError_.clear();
      publishedPreview_=false;
      surfelSpacing_ = spacing;
      surfelRepack_ = false;
      surfelInput_ = {skySun_, sunlight, top, horizon, std::move(baked), smoothing, adaptive,false,{},capturePass,false,ground,standalone};
      surfelInput_.probeRays=render.probeRays;
      surfelInput_.probeBounces=render.probeBounces;
      surfelInput_.probeSpacingCm=render.probeSpacingCm;
      surfelInput_.probeFireflyClamp=render.probeFireflyClamp;
      if(paused && surfelJob_.valid() && !surfelCancel_->load()) forceStaticBake_=false;
      if (surfelCancel_) surfelCancel_->store(true);
      surfelKey_ = 0;
      surfelSettleAt_ = SDL_GetTicks() + 120;
    }
  }
  if(!path) CancelFinal();
  if (!skyError_.empty()) finalQueued_=false;
  if (!active) {
    restoreAttempt_=0;
    surfelInput_.standalone=false;
    surfels_.reset();
    surfelKey_ = 0;
    surfelError_.clear();
    surfelRepack_ = false;
  }
  const unsigned target = (probes || standalone || path) ? 1u : 1u << std::clamp(app.scene.render.refinementLevel,0,3);
  if (Surfels() && surfels_->completedPasses > target) {
    // A lower target is also useful for comparing against the preview.
    if (surfelCancel_) surfelCancel_->store(true);
    surfelKey_ = 0;
    surfelSettleAt_ = SDL_GetTicks() + 120;
  }
  if (surfelJob_.valid()) {
    if (!finalRunning_ && !refreshingProbes_ && Surfels() && (surfels_->completedPasses >= target || app.CurrentMode() != Mode::Edit))
      surfelCancel_->store(true);
    if (!active || !settled || surfelPending_ != skyRevision_ || pendingLight_!=lightingRevision_) {
      if(paused && !surfelCancel_->load()) forceStaticBake_=false;
      surfelCancel_->store(true);
    }
    // A read-only probe check rebuilds the captures after loading the
    // diffuse cache. Yield to the worker during unmeasured startup only.
    // Interactive frames never wait. The process and frame guards still apply.
    const auto wait=std::chrono::milliseconds(app.options.tileCheck>=16 || (check && probes) ? 175 : 0);
    if (surfelJob_.wait_for(wait) != std::future_status::ready) return;
    const bool wasFinal=finalRunning_,wasEstimate=estimating_,wasRestore=restoring_;
    restoring_=estimating_=false;
    finalRunning_=false;
    try {
      auto data = surfelJob_.get();
      if(paused && !surfelCancel_->load() && !data && (forceStaticBake_ || refreshingProbes_)) {
        forceStaticBake_=probeUpdates_.force=false;
        surfelError_="No usable probes. Check the static geometry.";
      }
      if (!surfelCancel_->load() && data) {
        if(wasFinal && (!path || skyRevision_!=surfelPending_ ||
                        pendingLight_!=lightingRevision_)) return;
        if(wasEstimate) {
          const auto percent=(100*data->preview->pageCount+8639)/8640;
          tileEstimate="Uses "+std::to_string(percent)+"% of the lighting map.";
          if(data->tiles && data->tiles->projectedChunks)
            tileEstimate+=" Some terrain will use lower detail lighting. Curved surfaces may show seams.";
          return;
        }
        if(wasFinal) missingTiles_.clear();
        if(path && data->preview && !data->tiles) {
          finalError_="Cannot use this surface lighting. Bake again.";
          return;
        }
        // A newer probe request can arrive while the diffuse bake finishes.
        // Keep its GI, but leave the newer capture request pending.
        // A matching diffuse sidecar can outlive the cubes. Resume will
        // refresh missing captures without retrying the GI solve.
        const bool missingCubes=paused && !forceStaticBake_ && !refreshingProbes_ &&
                                probeUpdates_.HasCaptures() && !data->reflections;
        if(app.options.ReadOnlyProbes() && missingCubes) {
          SDL_Log("Missing matching reflection probe cache.");
          app.tileCheckFailed=true;
          app.RequestQuit();
          return;
        }
        if(!repacking_) probeUpdates_.Publish(!missingCubes);
        if(probes && !refreshingProbes_) forceStaticBake_=false;
        if(wasFinal) { finalError_.clear(); surfelError_.clear(); }
        publishedPreview_=tracingPreview_;
        publishedGeometry_ = surfelPending_;
        surfels_ = std::move(data);
        surfelSettleAt_ = SDL_GetTicks() + 750;
        // A preview is display-only. It never advances the pass counter.
        surfelKey_ = tracingPreview_ ? 0 : surfelPending_;
      }
    } catch (const std::exception& e) {
      if (!surfelCancel_->load()) {
        if(wasRestore) {
          missingTiles_=e.what();
          return;
        }
        if(wasFinal) {
          finalError_=e.what();
          return;
        }
        if (tracingPreview_ && !refreshingProbes_) {
          SDL_Log("Coarse lighting unavailable, continuing at requested resolution: %s",e.what());
          return;
        }
        surfelError_ = e.what();
        if(paused) {
          forceStaticBake_=false;
          probeUpdates_.force=false;
          return;
        }
        surfelKey_ = surfelPending_;
        if (publishedGeometry_ != skyRevision_ || !surfels_ || surfels_->completedPasses > target) surfels_.reset();
      }
    }
  }
  // Serialize snapshots with the lighting worker to bound transient memory.
  if (!active || !settled || skyJob_) return;
  if((!paused || forceStaticBake_) && (skyKey_!=skyRevision_ || !skyError_.empty())) return;
  if(paused && !Surfels()) probeUpdates_.force=false;
  const auto now=SDL_GetTicks();
  auto tilePath=[&] {return (check?CheckPrefix(skyScene_):skyScene_)+".lighttiles";};
  bool restore=false;
  if(!finalQueued_ && path && (!app.options.exitAfterFrames || check) &&
      (restoreAttempt_!=skyRevision_ || restoreLight_!=lightingRevision_)) {
    if(!check && now<surfelSettleAt_) return;
    restoreAttempt_=skyRevision_;
    restoreLight_=lightingRevision_;
    std::error_code ec;
    restore=!skyScene_.empty() && std::filesystem::is_regular_file(tilePath(),ec);
    if(!restore) missingTiles_="No saved bake. Choose Bake lighting.";
    if(restore) {
      finalQueued_=true;
      estimateQueued_=false;
    }
  }
  if(check && !probes && !restore) return;
  // A missing or invalid path bake never starts the interactive solver.
  // Direct-only reflection captures may still run independently.
  const bool directOnly=path && !finalQueued_ && (!Surfels() || !surfels_->tiles);
  if(directOnly) {
    if(!probeUpdates_.automatic && probeUpdates_.probes.empty()) return;
    if(surfelKey_==skyRevision_ && (!probeUpdates_.Pending() || !surfelError_.empty())) return;
  }
  const bool refresh=!directOnly && !finalQueued_ && probeUpdates_.Pending() && surfels_ && publishedGeometry_==skyRevision_ &&
      (Surfels() || publishedPreview_) && !surfelRepack_ && surfelError_.empty();
  if(!probeSchedule_.AllowField(forceStaticBake_,refresh && probeUpdates_.force)) return;
  if(!finalQueued_ && !refresh && Surfels() && surfels_->pathSamples) return;
  if(!restore && !(probes && check) && (refresh ? !probeUpdates_.Ready(now) : now<surfelSettleAt_)) return;
  const bool refine = !path && !finalQueued_ && !refresh && surfelKey_ == skyRevision_;
  if (refine && (!surfels_ || !surfels_->completedPasses || surfels_->completedPasses >= target ||
                 app.CurrentMode() != Mode::Edit || !surfelError_.empty())) return;
  const bool cacheOnly=app.options.ReadOnlyProbes() || (paused && !forceStaticBake_ && !refresh);
  probeSchedule_.FinishRestore();
  surfelError_.clear();
  const bool repack = !finalQueued_ && surfelRepack_ && surfels_ && surfelPending_ == skyRevision_;
  surfelRepack_ = false;
  refreshingProbes_=refresh;
  repacking_=repack;
  probeUpdates_.Begin();
  surfelPending_ = skyRevision_;
  pendingLight_=lightingRevision_;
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
  finalRunning_=finalQueued_;
  restoring_=restore;
  estimating_=finalRunning_ && !restore && estimateQueued_;
  if(finalRunning_ && !estimating_) {
    restoreAttempt_=skyRevision_;
    restoreLight_=lightingRevision_;
    if(!Surfels() || !surfels_->tiles) missingTiles_="No active bake. Choose Bake lighting.";
  }
  finalQueued_=false;
  try {
    WorldLighting snapshot(app.scene, mesher_.Chunks(), skyActors_);
    float spacing=refresh ? surfels_->targetSpacing : surfelSpacing_;
    if(finalRunning_) spacing=std::clamp(requestedBake_.spacingCm,5,1000)*.01f;
    if (!probes && !path && !finalRunning_ && !standalone && surfelLayout_==SurfaceLayout::Continuous && !refine && previewRevision_!=skyRevision_ &&
        publishedGeometry_!=skyRevision_) {
      spacing=snapshot.PreviewSpacing(spacing);
      tracingPreview_=spacing>surfelSpacing_;
      if (tracingPreview_) previewRevision_=skyRevision_;
    }
    if(refresh) tracingPreview_=publishedPreview_;
    auto input=surfelInput_;
    input.automatic=!standalone && probeUpdates_.automatic;
    input.captures=probeUpdates_.probes;
    input.capturesOnly=refresh;
    input.forceCaptures=probeUpdates_.force;
    input.reflectionGIIntensity=probeUpdates_.intensity;
    std::string probePath;
    if(probes && !skyScene_.empty()) {
      if(check && app.options.probeCache) probePath=CheckPrefix(skyScene_)+".probegi";
      else if(!check && (!app.options.exitAfterFrames || app.options.ReadOnlyProbes())) probePath=skyScene_+".probegi";
    }
    if(probes && check && app.options.tileCheck<16) {
      input.automatic=false;
      input.captures.clear();
    }
    if(finalRunning_) {
      bakefile::Header header{};
      const bool mappedMeshes=!restore || (bakefile::ReadHeader(tilePath(),header) && header.version>=bakefile::precise);
      snapshot.CaptureTerrain(mesher_.Chunks(),mappedMeshes ? &app.scene:nullptr,restore ? header.spacing:spacing,
                              mesher_.LastSdf().get(),restore ? header.version:bakefile::current);
      input.pathSamples=std::clamp(requestedBake_.samples,1,4096);
      input.pathDepth=std::clamp(requestedBake_.bounces,1,12);
      input.smoothing=std::clamp(requestedBake_.smoothing,0.f,1.f);
      if(skyScene_.empty() || (app.options.exitAfterFrames && !check))
        throw std::runtime_error("Save the level before baking.");
      input.tiles=std::make_shared<TileRequest>(TileRequest{tilePath(),restore,estimating_,!check});
      if(check && app.options.tileCheck<16) {input.automatic=false;input.captures.clear();}
    } else if(directOnly) input.standalone=true;
    // Placement must see the same routes during a capture-only refresh,
    // interactive solve, new bake and cache restore.
    if(input.automatic && !estimating_) snapshot.CapturePassages(mesher_.LastSdf().get());
    auto prior=surfels_;
    if(directOnly || finalRunning_ || (!refresh && prior && prior->pathSamples)) prior.reset();
    if (!refresh && (tracingPreview_ || (prior && prior->targetSpacing!=spacing))) prior.reset();
    surfelJob_ = std::async(std::launch::async,
        [world = std::move(snapshot), prior = std::move(prior), cancel = surfelCancel_, input = std::move(input),
         probePath=std::move(probePath), force=forceStaticBake_, probes, spacing, cacheOnly,
         layout = surfelLayout_, refine, progress=traceProgress_]() mutable -> std::shared_ptr<const SurfelSet> {
          if(probes)
            return world.SolveStaticLighting(std::move(input),prior.get(),cancel.get(),progress.get(),probePath,force,cacheOnly);
          return world.SolveSurfels(spacing,input,prior.get(),cancel.get(),layout,refine,progress.get());
        });
  } catch(const std::exception& e) {
    if(finalRunning_) {
      finalRunning_=false;
      finalError_=e.what();
      if(restore) missingTiles_="Lighting unavailable.";
      return;
    }
    surfelError_=e.what();
    if(paused) {
      forceStaticBake_=false;
      probeUpdates_.force=false;
      return;
    }
    surfelKey_=surfelPending_;
  }
}
}  // namespace cave
