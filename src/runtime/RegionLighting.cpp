#include "RegionLighting.h"
#include <carver/ProbeUpdates.h>
#include <carver/RegionLightingData.h>
#include <engine/App.h>
#include <game/Gameplay.h>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <utility>

namespace cave {

std::string RestoreRegionLighting(App& app,const std::vector<uint8_t>& metadata,const carver::CaveSdf* sdf)
{
  const auto& scene=app.scene;
  const auto& render=scene.render;
  if (!render.StaticProbes()) return {};
  app.surfelPreview.reset();
  app.skyVolume.reset();
  app.renderer.SetReflections(nullptr);
  if (app.options.offscreen || app.options.exitAfterFrames || app.options.tileCheck>=0)
    return "Saved lighting skipped for automation.";
  if (metadata.empty()) return "Cook regions again with static probes enabled.";

  try {
    const auto& path=app.options.scenePath;
    if (path.empty()) return "No saved level for static lighting.";
    auto exists=[](const std::string& file) {
      std::error_code ec;
      return std::filesystem::is_regular_file(file,ec);
    };
    const bool hasGI=exists(path+".probegi");
    const bool hasSky=render.skyOcclusion && exists(path+".lighting");
    if (!hasGI && !hasSky) return "No saved static lighting. Bake probes in the editor.";

    // Match the editor's settled, pre-play inputs. Moving lights and
    // skeletal geometry are excluded from the saved diffuse signature.
    std::vector<ActorDraw> actors;
    AppendBakeDraws(scene.actors,app.actorAssets,actors);
    std::erase_if(actors,[&](const ActorDraw& draw){return IsSkinned(scene,draw.modelAsset);});
    carver::SurfelLighting input;
    const Daylight day=LevelDaylight(render);
    input.sunDirection=day.toSun;
    input.sunlight=day.sun;
    input.skyTop=day.top;
    input.skyHorizon=day.horizon;
    input.ground=day.ground;
    app.Motion().AppendLights(scene.lights,input.lights,false);
    input.probeRays=render.probeRays;
    input.probeBounces=render.probeBounces;
    input.probeSpacingCm=render.probeSpacingCm;
    input.probeFireflyClamp=render.probeFireflyClamp;

    carver::ProbeUpdates captures;
    captures.Observe(render,0,true);
    const bool wantReflections=captures.HasCaptures();
    input.automatic=captures.automatic;
    input.reflectionGIIntensity=captures.intensity;
    input.captures=std::move(captures.probes);

    const auto result=carver::RegionLighting::Restore(scene,actors,metadata,sdf,std::move(input),path);
    app.skyVolume=result.sky;
    if (result.probes) {
      app.surfelPreview=result.probes->preview;
      app.renderer.SetReflections(result.probes->reflections);
    }
    std::string status=app.surfelPreview ? "Static GI loaded." :
                       hasGI ? "Static GI is stale or invalid." : "Static GI missing.";
    if (render.skyOcclusion)
      status+=app.skyVolume ? " Sky loaded." : hasSky ? " Sky is stale or invalid." : " Sky missing.";
    if (wantReflections) {
      if (!result.probes) status+=" Reflections need matching GI.";
      else if (result.probes->reflections) status+=" Reflections loaded.";
      else status+=exists(path+".probegi.reflections") ?
              " Reflections are stale or invalid." : " Reflections missing.";
    }
    return status;
  } catch (const std::exception& ex) {
    return std::string("Saved lighting unavailable. ")+ex.what();
  }
}
} // namespace cave
