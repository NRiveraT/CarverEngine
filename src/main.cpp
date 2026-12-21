// Cave: entry point. Relative level paths are from the project root (engine/Paths.h).
//   Cave.exe [levels/<name>.scene.json] [--play] [--gpu-debug] [--no-vsync]
//   The cave layout is levels/<name>.carver.json next to the scene.
//            [--frames N [--screenshot out.bmp]] [--select <name>]   (automated checks)
//            [--hide-ui] [--offscreen] [--camera x,y,z,yawDeg,pitchDeg]
//            [--carver-drag-bench N] [--carver-debug bounds,tint,wire,raw,locked,bricks]
#include <engine/App.h>
#include <engine/Paths.h>

#ifdef CAVE_TOOLS
#include <carver_ui/CarverEditor.h>
#include <live/LiveEditor.h>
#include <live/PlayerEditor.h>
#endif

#include <SDL3/SDL_main.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_log.h>

#include "AutomationGuard.h"
#include <charconv>
#include <chrono>
#include <fstream>
#include <cstdio>
#include <filesystem>
#include <cstdlib>
#include <cstring>

#ifdef CAVE_TOOLS
// Capture CPU state before shutdown can block on a lost device. Never
// overwrite authored files, and never save synthetic automation edits.
static void SaveRecovery(const std::filesystem::path& root, const cave::App& app,
                         const cave::CarverEditor& editor, const std::string& reason)
{
  try {
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    const auto folder = root / "Recovery" / std::to_string(stamp);
    if (!std::filesystem::create_directories(folder)) return;
    const bool scene = cave::SaveScene((folder / "Recovered.scene.json").string(), app.scene);
    const bool layout = cave::carver::SaveLayout((folder / "Recovered.carver.json").string(), editor.LayoutData());
    const bool player = cave::SaveActor((folder / "player.actor.json").string(), app.playerAsset);
    std::ofstream(folder / "failure.txt") << reason << "\nSource " << app.options.scenePath
      << "\nScene " << scene << "\nLayout " << layout << "\nPlayer " << player << "\n";
    SDL_Log("Recovery copies in %s (scene %d, layout %d, player %d)", folder.string().c_str(), scene, layout, player);
  } catch (const std::exception& e) {
    SDL_Log("Recovery failed: %s", e.what());
  }
}
#endif

int main(int argc, char** argv)
{
  cave::AppOptions options;
  bool checkLaptop=false, checkLocalFog=false;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--play")) options.startInPlay = true;
    else if (!std::strcmp(argv[i], "--gpu-debug")) options.gpuDebug = true;
    else if (!std::strcmp(argv[i], "--no-vsync")) options.noVsync = true;
    else if (!std::strcmp(argv[i], "--hide-ui")) options.hideUi = true;
    else if (!std::strcmp(argv[i], "--offscreen")) options.offscreen = true;
    else if (!std::strcmp(argv[i], "--carver-drag-bench")) {
      std::fprintf(stderr, "Drag benchmarks disabled pending safety validation.\n");
      return 2;
    }
    else if (!std::strcmp(argv[i], "--carver-debug") && i + 1 < argc) options.carverDebug = argv[++i];
    else if (!std::strcmp(argv[i], "--camera") && i + 1 < argc) {
      float c[5] = {};
      if (std::sscanf(argv[++i], "%f,%f,%f,%f,%f", &c[0], &c[1], &c[2], &c[3], &c[4]) == 5) {
        options.hasCamera = true;
        options.cameraPos = {c[0], c[1], c[2]};
        options.cameraYawPitch = {c[3], c[4]};
      }
    }
    else if (!std::strcmp(argv[i], "--check-laptop")) checkLaptop=true;
    else if (!std::strcmp(argv[i], "--check-local-fog")) checkLocalFog=true;
    else if (!std::strcmp(argv[i], "--static-probe-gi")) options.staticProbeGI=true;
    else if (!std::strcmp(argv[i],"--probe-cache")) options.probeCache=true;
    else if (!std::strcmp(argv[i],"--compare-cost")) {
      if(++i>=argc) return 2;
      options.compareCost=argv[i];
      const auto& feature=options.compareCost;
      if(feature!="gather" && feature!="local" && feature!="fog" && feature!="hiz" &&
         feature!="lod" && feature!="surface-lights" && feature!="fog-lights") return 2;
    }
    else if (!std::strcmp(argv[i],"--probe-rays") || !std::strcmp(argv[i],"--probe-bounces") ||
             !std::strcmp(argv[i],"--probe-spacing-cm")) {
      const auto* opt=argv[i];
      if(++i>=argc) return 2;
      int value=0;
      const auto end=argv[i]+std::strlen(argv[i]);
      const auto r=std::from_chars(argv[i],end,value);
      if(r.ec!=std::errc{} || r.ptr!=end) return 2;
      if(!std::strcmp(opt,"--probe-rays")) {
        if(value!=32 && value!=64 && value!=96 && value!=128 && value!=192) return 2;
        options.probeRays=value;
      } else if(!std::strcmp(opt,"--probe-bounces")) {
        if(value<1 || value>4) return 2;
        options.probeBounces=value;
      } else {
        if(value<25 || value>500) return 2;
        options.probeSpacingCm=value;
      }
    }
    else if (!std::strcmp(argv[i], "--tile-clusters")) options.tileClusters=true;
    else if (!std::strcmp(argv[i], "--tile-check")) {
      if(++i>=argc) return 2;
      const auto end=argv[i]+std::strlen(argv[i]);
      const auto r=std::from_chars(argv[i],end,options.tileCheck);
      if(r.ec!=std::errc{} || r.ptr!=end || options.tileCheck<0 || options.tileCheck>17 ||
          (options.tileCheck>1 && options.tileCheck<6)) return 2;
    }
    else if (!std::strcmp(argv[i], "--frames")) {
      if (++i >= argc) return 2;
      const char* end = argv[i] + std::strlen(argv[i]);
      const auto parsed = std::from_chars(argv[i], end, options.exitAfterFrames);
      if (parsed.ec != std::errc{} || parsed.ptr != end || options.exitAfterFrames < 1 ||
          options.exitAfterFrames > cave::AutomationGuard::MaxFrames) {
        std::fprintf(stderr, "Automated frame count must be between 1 and %d.\n", cave::AutomationGuard::MaxFrames);
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) options.screenshotPath = argv[++i];
    else if (!std::strcmp(argv[i], "--select") && i + 1 < argc) options.selectName = argv[++i];
    else if (!std::strcmp(argv[i], "--play-keys") && i + 1 < argc) options.playKeys = argv[++i];

    else if (!std::strncmp(argv[i], "--", 2)) {
      std::fprintf(stderr, "Invalid or incomplete option %s\n", argv[i]);
      return 2;
    }
    else options.scenePath = argv[i];
  }

  if(options.probeCache && (!options.staticProbeGI || options.tileCheck<0)) return 2;
  if(!options.compareCost.empty() && (!options.staticProbeGI || options.tileCheck!=1 || !options.tileClusters)) return 2;
  if(options.staticProbeGI && options.tileCheck>=0 && options.tileCheck!=1 &&
     options.tileCheck!=7 && options.tileCheck!=8 && options.tileCheck!=9 && options.tileCheck!=12 && options.tileCheck!=17) return 2;
  if((checkLaptop && options.tileCheck<0) || (checkLocalFog && options.tileCheck!=1)) return 2;
  if((options.tileClusters && options.tileCheck<0) || ((options.tileCheck==13 || options.tileCheck>=16) && !options.tileClusters)) return 2;
  if(options.tileCheck>=0 && (!options.offscreen || !options.exitAfterFrames ||
      !options.hideUi || options.startInPlay || options.carverDragBench)) return 2;
  cave::AutomationGuard guard;
  if (options.offscreen && !options.exitAfterFrames) {
    std::fprintf(stderr, "Offscreen rendering requires --frames.\n");
    return 2;
  }
  if (options.exitAfterFrames) {
    const int result = cave::AutomationGuard::Supervise();
    if (result != -1) return result;
    if (!guard.Start()) return 3;
  }

  // Relative level paths are from the project root, not the current directory.
  const std::filesystem::path root = cave::ProjectRoot();
  options.scenePath = cave::ResolveLevelPath(options.scenePath, root);
  if (!root.empty()) options.iniPath = (root / "imgui.ini").string();
  options.playerPath = cave::ResolveLevelPath(options.playerPath, root);

  // levels/x.scene.json pairs with levels/x.carver.json.
  const std::string sceneSuffix = ".scene.json";
  options.carverPath = options.scenePath;
  if (options.carverPath.size() > sceneSuffix.size() &&
      options.carverPath.compare(options.carverPath.size() - sceneSuffix.size(), sceneSuffix.size(), sceneSuffix) == 0)
    options.carverPath.resize(options.carverPath.size() - sceneSuffix.size());
  options.carverPath += ".carver.json";

  std::unique_ptr<cave::ToolLayer> tools;
#ifdef CAVE_TOOLS
  auto stack = std::make_unique<cave::ToolStack>();
  auto carver = std::make_unique<cave::CarverEditor>();
  auto live = std::make_unique<cave::LiveEditor>(*carver);
  const auto* recoverySource = carver.get();
  stack->Add(std::move(carver));  // first: its handles get clicks first
  auto actors=std::make_unique<cave::PlayerEditor>(*live);
  stack->Add(std::move(live));
  stack->Add(std::move(actors));  // the Player window
  tools = std::move(stack);
#endif

  cave::App app;
  // An older build run from build/<cfg>/bin saved its levels next to the exe.
  if (const char* base = SDL_GetBasePath()) {
    const std::filesystem::path stray = std::filesystem::path(base) / "levels";
    std::error_code ec;
    if (!root.empty() && std::filesystem::is_directory(stray, ec) &&
        !std::filesystem::equivalent(stray, root / "levels", ec))
      app.strayLevels = stray.lexically_normal().string();
  }
  if (!app.strayLevels.empty()) {
    SDL_Log("Warning: %s holds levels saved by a run from the build folder. They are not loaded; "
            "Cave uses %s.", app.strayLevels.c_str(), (root / "levels").string().c_str());
  }
  if (!app.Init(options, std::move(tools))) {
    app.Shutdown();
    return 1;
  }
  // Use the same preset and Lit inspection as the editor. Only available
  // to finite, supervised offscreen checks. Probe cache writes are opt-in.
  if(checkLaptop) app.renderer.quality=cave::RenderQuality::Laptop();
  if(checkLocalFog) app.view.mode=cave::ViewMode::FogLocal;
  app.Run();
  if(checkLocalFog && (!app.renderer.fogDispatched || app.renderer.fogView!=3))
    app.tileCheckFailed=true;
  const auto& guardError = app.gpu.memory.Failure();
  const bool failed = app.renderer.SubmissionFailed() || app.gpu.UploadFailed() || !guardError.empty();
  if (failed) {
    const std::string reason = guardError.empty() ? SDL_GetError() : guardError;
    SDL_Log("Rendering stopped: %s", reason.c_str());
#ifdef CAVE_TOOLS
    if (!options.exitAfterFrames) SaveRecovery(root, app, *recoverySource, reason);
#endif
  }
  app.Shutdown();
  return failed ? 4 : app.tileCheckFailed ? 5 : 0;
}
