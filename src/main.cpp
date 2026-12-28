// Cave: entry point. Relative level paths are from the project root (engine/Paths.h).
//   Cave.exe [levels/<name>.scene.json] [--play] [--gpu-debug] [--no-vsync]
//   The cave layout is levels/<name>.carver.json next to the scene.
//            [--frames N [--screenshot out.bmp]] [--select <name>]   (automated checks)
//            [--hide-ui] [--offscreen [--offscreen-size WxH]] [--camera x,y,z,yawDeg,pitchDeg]
//            [--carver-drag-bench N] [--carver-debug bounds,tint,wire,raw,locked,bricks]
//            [--renderer vulkan|sdl]   Vulkan draws when none is named, and SDL's when Vulkan cannot start.
//                                      A named one draws or the start fails with the reason.
#include <engine/App.h>
#include <engine/core/Clock.h>
#include <engine/gpu/vk/VulkanGpu.h>
#include <carver/LevelFiles.h>
#include <land/LandFile.h>
#include <engine/core/Files.h>
#include <carver/WorldCheck.h>
#include <carver/CaveMesh.h>
#include <game/Gameplay.h>
#include <game/ModelDependencies.h>
#include <game/Person.h>
#include <carver/RegionCook.h>
#include <runtime/RegionPlayer.h>
#include <carver/Layout.h>
#include <engine/Paths.h>

#ifdef CAVE_TOOLS
#include <carver_ui/CarverEditor.h>
#include <live/LiveEditor.h>
#include <live/PlayerEditor.h>
#include <live/PeopleEditor.h>
#endif

#include <SDL3/SDL_main.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_messagebox.h>

#include "AutomationGuard.h"
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <cstdlib>
#include <cstring>

// The supervised Windows child has no inherited console. Keep the render
// path, guard diagnostics and most recent GPU sample next to its capture.
struct CaptureLog {
  std::FILE* stream=nullptr;
  static void SDLCALL Write(void* stream,int,SDL_LogPriority,const char* line) {
    auto* file=static_cast<std::FILE*>(stream);
    std::fprintf(file,"%s\n",line);
    std::fflush(file);
  }
  void Start(const std::string& path) {
    stream=std::fopen((path+".render.txt").c_str(),"w");
    if (stream) SDL_SetLogOutputFunction(Write,stream);
  }
  ~CaptureLog() {
    if (!stream) return;
    SDL_SetLogOutputFunction(nullptr,nullptr);
    std::fclose(stream);
  }
};

// --land levels/x.land.txt: solves the land of a text file and writes levels/x.land beside it. 0: all well, 1: written, but the
// land breaks a rule of nature (the report says which), 2: nothing written.
static int BuildLand(const std::string& path)
{
  const std::string ending = ".txt";
  const auto text = cave::ReadTextFile(path);
  if (!path.ends_with(".land.txt") || !text) {
    std::fprintf(stderr, "--land needs a file that ends in .land.txt. Cannot read %s.\n", path.c_str());
    return 2;
  }
  try {
    const auto plan = cave::land::LandPlan::Read(*text);
    cave::land::SolveOptions options;
    options.show = [](const char* step, const cave::land::Land& land) { std::printf("%s, %d x %d points\n", step, land.points, land.points); std::fflush(stdout); };
    const auto solved = cave::land::Solve(plan, options);
    const auto file = path.substr(0, path.size() - ending.size());
    cave::land::LandFile(solved->land, cave::land::Key(plan)).Write(file);
    std::printf("%sMade in %.1f s: %s\n", solved->check.Report().c_str(), solved->check.seconds, file.c_str());
    return solved->check.Problems().empty() ? 0 : 1;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s: %s\n", path.c_str(), e.what());
    return 2;
  }
}

int main(int argc, char** argv)
{
  if (argc == 3 && !std::strcmp(argv[1], "--land")) return BuildLand(argv[2]);
  cave::AppOptions options;
  bool cookRegions=false, checkWorld=false, streamRegions=false, gpuInfo=false;
  bool checkLaptop=false, checkLocalFog=false, ownLevel=false;
  std::string person;
  for (int i = 1; i < argc; ++i) options.bench|=!std::strcmp(argv[i],"--bench");
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--play")) options.startInPlay = true;
    else if (!std::strcmp(argv[i], "--bench")) {} // Read before the loop. It changes the --frames limit.
    else if (!std::strcmp(argv[i], "--check-world")) checkWorld=true;
    else if (!std::strcmp(argv[i], "--gpu-debug")) options.gpuDebug = true;
    else if (!std::strcmp(argv[i], "--gpu-info")) gpuInfo=true;
    else if (!std::strcmp(argv[i], "--renderer") && i + 1 < argc) {
      const std::string name=argv[++i];
      if (name!="vulkan" && name!="sdl") {
        std::fprintf(stderr,"--renderer is vulkan or sdl\n");
        return 2;
      }
      options.vulkan=name=="vulkan";
      options.rendererNamed=true;
    }
    else if (!std::strcmp(argv[i], "--aa") && i + 1 < argc) {
      const std::string name=argv[++i];
      const char* modes[]={"off","1x","t2x","filmic"};
      options.antialias=int(std::find(modes,modes+4,name)-modes);
      if (options.antialias>3) {
        std::fprintf(stderr,"--aa is off, 1x, t2x or filmic\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--auto-exposure")) options.autoExposure = true;
    else if (!std::strcmp(argv[i], "--no-water")) options.noWater = true;
    else if (!std::strcmp(argv[i], "--water-time") && i + 1 < argc) {
      const char* text=argv[++i];
      const auto r=std::from_chars(text,text+std::strlen(text),options.waterTime);
      if (r.ec!=std::errc{} || *r.ptr || !(options.waterTime>=0 && options.waterTime<=100000)) {
        std::fprintf(stderr,"--water-time is a number of seconds\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--quality") && i + 1 < argc) {
      const std::string name=argv[++i];
      const char* presets[]={"laptop","balanced","high"};
      options.quality=int(std::find(presets,presets+3,name)-presets);
      if (options.quality>2) {
        std::fprintf(stderr,"--quality is laptop, balanced or high\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--plants") && i + 1 < argc) {
      const char* text=argv[++i];
      const auto r=std::from_chars(text,text+std::strlen(text),options.plants);
      if (r.ec!=std::errc{} || *r.ptr || options.plants<0) {
        std::fprintf(stderr,"--plants is the number of plants the camera should see, 0 for none\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--plant-level") && i + 1 < argc) {
      options.plantLevel=float(std::atof(argv[++i]));
      if (!(options.plantLevel>=.02f && options.plantLevel<=40)) {
        std::fprintf(stderr,"--plant-level is 0.02 to 40, 1 hides the ground of a flat meadow\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--plant-depth")) options.plantDepth = true;
    else if (!std::strcmp(argv[i], "--plant-lists")) options.plantLists = true;
    else if (!std::strcmp(argv[i], "--plant-time") && i + 1 < argc) options.plantTime = std::atof(argv[++i]);
    else if (!std::strcmp(argv[i], "--plant-walk") && i + 1 < argc) {
      cave::AppOptions::Walk w;
      if (std::sscanf(argv[++i],"%f,%f,%f,%f,%f,%f",&w.from.x,&w.from.y,&w.to.x,&w.to.y,&w.start,&w.speed)!=6) {
        std::fprintf(stderr,"--plant-walk is x,z,x,z,start,speed\n");
        return 2;
      }
      options.plantWalk=w;
    }
    else if (!std::strcmp(argv[i], "--contact") && i + 1 < argc) {
      const std::string text=argv[++i];
      if (text!="on" && text!="off") {
        std::fprintf(stderr,"--contact is on or off\n");
        return 2;
      }
      options.contactShadows=text=="on";
    }
    else if (!std::strcmp(argv[i], "--texture-memory") && i + 1 < argc) {
      options.textureMemory=std::atoi(argv[++i]);
      if (options.textureMemory<16 || options.textureMemory>1024) {
        std::fprintf(stderr,"--texture-memory is 16 to 1024 MiB\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--no-texture-table")) options.textureTable = false;
    else if (!std::strcmp(argv[i], "--contact-lamps") && i + 1 < argc) {
      const char* text=argv[++i];
      if (text[0]<'0' || text[0]>'3' || text[1]) {
        std::fprintf(stderr,"--contact-lamps is 0 to 3\n");
        return 2;
      }
      options.contactLamps=text[0]-'0';
    }
    else if (!std::strcmp(argv[i], "--ao") && i + 1 < argc) {
      const char* text=argv[++i];
      if (text[0]<'0' || text[0]>'2' || text[1]) {
        std::fprintf(stderr,"--ao is 0 (off), 1 (half resolution) or 2 (full)\n");
        return 2;
      }
      options.ambientOcclusion=text[0]-'0';
    }
    else if (!std::strcmp(argv[i], "--anisotropy") && i + 1 < argc) {
      const char* text=argv[++i];
      const auto r=std::from_chars(text,text+std::strlen(text),options.anisotropy);
      if (r.ec!=std::errc{} || *r.ptr || options.anisotropy<1 || options.anisotropy>16) {
        std::fprintf(stderr,"--anisotropy is 1 to 16\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--no-vsync")) options.noVsync = true;
    else if (!std::strcmp(argv[i], "--hide-ui")) options.hideUi = true;
    else if (!std::strcmp(argv[i], "--offscreen")) options.offscreen = true;
    else if (!std::strcmp(argv[i], "--offscreen-size")) {
      if (++i>=argc) return 2;
      const auto* end=argv[i]+std::strlen(argv[i]);
      auto& size=options.offscreenSize;
      const auto width=std::from_chars(argv[i],end,size.x);
      if (width.ec!=std::errc{} || width.ptr==end || *width.ptr!='x') return 2;
      const auto height=std::from_chars(width.ptr+1,end,size.y);
      if (height.ec!=std::errc{} || height.ptr!=end || size.x<320 || size.y<180 ||
          size.x>3840 || size.y>2160) return 2;
    }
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
    else if (!std::strcmp(argv[i], "--cook-regions")) cookRegions=true;
    else if (!std::strcmp(argv[i], "--stream-regions")) streamRegions=true;
    else if (!std::strcmp(argv[i], "--check-laptop")) checkLaptop=true;
    else if (!std::strcmp(argv[i], "--check-local-fog")) checkLocalFog=true;
    else if (!std::strcmp(argv[i], "--check-culling")) options.checkCulling=true;
    else if (!std::strcmp(argv[i], "--static-probe-gi")) options.staticProbeGI=true;
    else if (!std::strcmp(argv[i],"--probe-cache")) options.probeCache=true;
    else if (!std::strcmp(argv[i],"--compare-cost")) {
      if(++i>=argc) return 2;
      options.compareCost=argv[i];
      const auto& feature=options.compareCost;
      if(feature!="gather" && feature!="local" && feature!="fog" && feature!="hiz" &&
         feature!="lod" && feature!="surface-lights" && feature!="fog-lights" &&
         feature!="shadow-filter" && feature!="height-shadows" && feature!="ssr" && feature!="probe-shader" && feature!="lit-shader" && feature!="multidraw" && feature!="two-phase" && feature!="anisotropy" && feature!="occlusion" && feature!="contact" && feature!="view-slices" && feature!="draw-counts" && feature!="lamp-contact" && feature!="lamp-mask" && feature!="lamp-shadows" && feature!="lamp-half" && feature!="water" && feature!="plants") return 2;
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
      const int most=options.bench ? cave::AutomationGuard::MaxBenchFrames : cave::AutomationGuard::MaxFrames;
      if (parsed.ec != std::errc{} || parsed.ptr != end || options.exitAfterFrames < 1 ||
          options.exitAfterFrames > most) {
        std::fprintf(stderr, "Automated frame count must be between 1 and %d.\n", most);
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) options.screenshotPath = argv[++i];
    else if (!std::strcmp(argv[i], "--select") && i + 1 < argc) options.selectName = argv[++i];
    else if (!std::strcmp(argv[i], "--play-keys") && i + 1 < argc) options.playKeys = argv[++i];
    else if (!std::strcmp(argv[i], "--script") && i + 1 < argc) {
      if (!options.script.Parse(argv[++i])) {
        std::fprintf(stderr, "--script is \"<frame> <action> [value]; ...\" (engine/InputScript.h): key, hold, release, text, move, down, up, click, dclick, rdown, rup, rclick, drag, rdrag, wheel, camera, wait, expect or close.\n");
        return 2;
      }
    }
    // The same as the script step "1 set name=value", for pictures of a level under another sun or sky.
    else if (!std::strcmp(argv[i], "--set") && i + 1 < argc) {
      if (!options.script.Parse(std::string("1 set ") + argv[++i])) {
        std::fprintf(stderr, "--set is name=value, a value of World Settings as the level file names it: sun.elevationDeg=12\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--layout") && i + 1 < argc) options.layoutPath = argv[++i];
    else if (!std::strcmp(argv[i], "--settle")) options.settle = true;
    else if (!std::strcmp(argv[i], "--step") && i + 1 < argc) {
      cave::Clock::step = std::atof(argv[++i]);
      if (!(cave::Clock::step >= 0.0005 && cave::Clock::step <= 0.1)) {
        std::fprintf(stderr, "--step is the length of a frame, 0.0005 to 0.1 seconds.\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--film") && i + 1 < argc) options.film.path = argv[++i];
    else if (!std::strcmp(argv[i], "--film-raw") && i + 1 < argc) options.film.raw = argv[++i];
    else if (!std::strcmp(argv[i], "--film-every") && i + 1 < argc) options.film.every = std::max(std::atoi(argv[++i]), 1);
    else if (!std::strcmp(argv[i], "--film-from") && i + 1 < argc) options.film.from = std::max(std::atoi(argv[++i]), 0);
    else if (!std::strcmp(argv[i], "--film-tile") && i + 1 < argc) options.film.tile = std::clamp(std::atoi(argv[++i]), 120, 1920);
    else if (!std::strcmp(argv[i], "--film-columns") && i + 1 < argc) options.film.columns = std::clamp(std::atoi(argv[++i]), 1, 12);
    else if (!std::strcmp(argv[i], "--film-at") && i + 1 < argc) {
      std::istringstream list(argv[++i]);
      for (std::string one; std::getline(list, one, ',');) options.film.at.push_back(std::atoi(one.c_str()));
    }
    else if (!std::strcmp(argv[i], "--film-crop") && i + 1 < argc) {
      auto& c = options.film.crop;
      if (std::sscanf(argv[++i], "%d,%d,%d,%d", &c.x, &c.y, &c.z, &c.w) != 4) {
        std::fprintf(stderr, "--film-crop is x,y,width,height in pixels.\n");
        return 2;
      }
    }
    else if (!std::strcmp(argv[i], "--peaks") && i + 1 < argc) options.peaks = std::filesystem::absolute(argv[++i]).string();
    else if (!std::strcmp(argv[i], "--person") && i + 1 < argc) person = argv[++i];
    else if (!std::strcmp(argv[i], "--people") && i + 1 < argc) options.people = argv[++i];
    else if (!std::strcmp(argv[i], "--player") && i + 1 < argc) options.playerPath = "assets/" + std::string(argv[++i]) + ".actor.json", options.usualPlayer = "no";
    else if (!std::strcmp(argv[i], "--recovery-dir") && i + 1 < argc) options.recoveryFolder = argv[++i];
    else if (!std::strncmp(argv[i], "--", 2)) {
      std::fprintf(stderr, "Invalid or incomplete option %s\n", argv[i]);
      return 2;
    }
    else { options.scenePath = argv[i]; ownLevel = true; }
  }

  if (gpuInfo) {
    const bool video=SDL_Init(SDL_INIT_VIDEO);
    std::printf("%s",video ? cave::vk::DescribeGpus().c_str() : SDL_GetError());
    SDL_Quit();
    return video ? 0 : 1;
  }
  if (cookRegions && checkWorld) return 2;
  if (streamRegions) {
    if (cookRegions || checkWorld || options.tileCheck>=0 || options.staticProbeGI) return 2;
    options.startInPlay=true;
  }
  if ((cookRegions || checkWorld) && (options.offscreen || options.startInPlay || options.exitAfterFrames ||
      options.tileCheck>=0 || !options.screenshotPath.empty())) return 2;
  if(options.probeCache && (!options.staticProbeGI || (options.tileCheck<0 && !options.ReadOnlyProbes()))) return 2;
  if(!options.compareCost.empty()) {
    if(options.offscreenSize.x) {
      if(options.screenshotPath.empty() || options.exitAfterFrames<16 || !options.hideUi) return 2;
      if(options.compareCost=="probe-shader" && !options.ReadOnlyProbes()) return 2;
    } else if(!options.staticProbeGI || options.tileCheck!=1 || !options.tileClusters ||
              options.compareCost=="shadow-filter" || options.compareCost=="height-shadows" ||
              options.compareCost=="ssr" || options.compareCost=="probe-shader" || options.compareCost=="lit-shader" || options.compareCost=="multidraw" || options.compareCost=="two-phase" || options.compareCost=="anisotropy" || options.compareCost=="occlusion" || options.compareCost=="contact" || options.compareCost=="view-slices" || options.compareCost=="draw-counts" || options.compareCost=="lamp-contact" || options.compareCost=="lamp-mask" || options.compareCost=="lamp-half" || options.compareCost=="plants") return 2;
  }
  if(options.staticProbeGI && options.tileCheck>=0 && options.tileCheck!=1 &&
     options.tileCheck!=7 && options.tileCheck!=8 && options.tileCheck!=9 && options.tileCheck!=12 && options.tileCheck!=17) return 2;
  if((checkLaptop && options.tileCheck<0) || (checkLocalFog && options.tileCheck!=1)) return 2;
  if((options.tileClusters && options.tileCheck<0) || ((options.tileCheck==13 || options.tileCheck>=16) && !options.tileClusters)) return 2;
  if(options.tileCheck>=0 && (!options.offscreen || !options.exitAfterFrames ||
      !options.hideUi || options.startInPlay || options.carverDragBench)) return 2;
  if (options.offscreenSize.x && (!options.offscreen || options.tileCheck>=0)) return 2;
  if (options.bench && (!options.offscreenSize.x || options.screenshotPath.empty())) return 2;
  if (options.checkCulling && (!options.offscreenSize.x || options.screenshotPath.empty() || options.bench ||
      !options.compareCost.empty())) return 2;
  cave::AutomationGuard guard;
  if (options.offscreen && !options.exitAfterFrames) {
    std::fprintf(stderr, "Offscreen rendering requires --frames.\n");
    return 2;
  }
  if (!options.exitAfterFrames && (!options.script.steps.empty() || !options.recoveryFolder.empty() || options.film.On() || cave::Clock::step > 0)) {
    std::fprintf(stderr, "--script, --film, --step and --recovery-dir require --frames.\n");
    return 2;
  }
  if (!options.layoutPath.empty() && (!options.offscreen || !std::filesystem::exists(options.layoutPath))) {
    std::fprintf(stderr, "--layout is a copy of an imgui.ini, for an --offscreen run.\n");
    return 2;
  }
  if (options.script.LastFrame() >= options.exitAfterFrames && !options.script.steps.empty()) {
    std::fprintf(stderr, "The script has a step at frame %d, but the run ends after %d frames.\n", options.script.LastFrame(), options.exitAfterFrames);
    return 2;
  }
  if (options.film.On()) {
    if (!options.offscreen || !options.offscreenSize.x) {
      std::fprintf(stderr, "--film requires --offscreen and --offscreen-size.\n");
      return 2;
    }
    options.settle = true;
    if (!(cave::Clock::step > 0)) cave::Clock::step = 1.0 / 30;
  }
  if (options.exitAfterFrames) {
    const int result = cave::AutomationGuard::Supervise();
    if (result != -1) return result;
    if (!guard.Start()) return 3;
  }

  CaptureLog captureLog;
  if (options.offscreenSize.x && (!options.screenshotPath.empty() || options.film.On())) {
    captureLog.Start(options.screenshotPath.empty() ? options.film.path : options.screenshotPath);
    SDL_Log("Offscreen check %d x %d, %d frames",options.offscreenSize.x,options.offscreenSize.y,options.exitAfterFrames);
  }

  // Relative level paths are from the project root, not the current directory.
  const std::filesystem::path root = cave::ProjectRoot();
  if ((!person.empty() || options.people) && !ownLevel) options.scenePath = "levels/People.scene.json";
  options.scenePath = cave::ResolveLevelPath(options.scenePath, root);
  if (!root.empty()) options.iniPath = (root / "imgui.ini").string();
  options.playerPath = cave::ResolveLevelPath(options.playerPath, root);
  // --player holds for whatever level is opened. Otherwise every level may name its own.
  if (!options.usualPlayer.empty()) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(options.playerPath, ec)) {
      std::fprintf(stderr, "There is no %s. A person becomes a player with --person.\n", options.playerPath.c_str());
      return 2;
    }
    options.usualPlayer.clear();
  } else options.usualPlayer = options.playerPath;
  // Automated runs copy and offer unsaved work only in a folder of their own.
  if (options.exitAfterFrames) options.recoverySeconds = 0.5;
  else if (const auto local = cave::LocalDataFolder(); !local.empty()) options.recoveryFolder = (local / "recovery").string();

  // levels/x.scene.json pairs with levels/x.carver.json.
  const std::string sceneSuffix = ".scene.json";
  options.carverPath = options.scenePath;
  if (options.carverPath.size() > sceneSuffix.size() &&
      options.carverPath.compare(options.carverPath.size() - sceneSuffix.size(), sceneSuffix.size(), sceneSuffix) == 0)
    options.carverPath.resize(options.carverPath.size() - sceneSuffix.size());
  options.carverPath += ".carver.json";

  // Read the two documents under one recovery guard. A bad authored level
  // must never silently turn into a default scene that Ctrl+S can overwrite.
  cave::Scene initialScene;
  cave::carver::Layout initialLayout;
  std::string levelMessage;
  if (checkWorld) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(options.scenePath,ec) || !std::filesystem::is_regular_file(options.carverPath,ec)) {
      std::fprintf(stderr,"World check needs a saved scene and matching Carver layout.\n");
      return 2;
    }
  }
  const cave::carver::LevelFiles levelFiles{options.scenePath, options.carverPath};
  if (!levelFiles.Load(initialScene, initialLayout, levelMessage, true)) {
    std::fprintf(stderr, "Cannot open level: %s\n", levelMessage.c_str());
    if (!options.offscreen && !options.exitAfterFrames && !checkWorld && !cookRegions)
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Cannot open level", levelMessage.c_str(), nullptr);
    return 1;
  }
  if (!levelMessage.empty()) SDL_Log("%s", levelMessage.c_str());
  if (!person.empty()) {
    // From the person file to somebody who walks: make her, and let the level use her.
    std::string error;
    if (!cave::MakePerson(person, error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 5;
    }
    initialScene.playerActor = person;
    cave::ActorAsset player;
    if (!cave::LoadPlayerAsset(cave::LevelPlayerPath(options.usualPlayer, initialScene), player, error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 5;
    }
    std::vector<cave::ActorAsset> none;
    cave::PreparePersons(initialScene, player, none);
    if (levelMessage.empty() && !cave::SaveScene(options.scenePath, initialScene, &error)) {
      std::fprintf(stderr, "Cannot save the level: %s\n", error.c_str());
      return 5;
    }
    std::printf("%s is the player of %s\n", person.c_str(), options.scenePath.c_str());
  }
  if (!options.usualPlayer.empty()) options.playerPath = cave::LevelPlayerPath(options.usualPlayer, initialScene);
  if (cookRegions) {
    std::error_code ec;
    if (!levelMessage.empty() || !std::filesystem::is_regular_file(options.scenePath,ec) ||
        !std::filesystem::is_regular_file(options.carverPath,ec)) {
      std::fprintf(stderr, "Save a complete scene and Carver layout before cooking regions.\n");
      return 6;
    }
    std::string report;
    const bool cooked = cave::carver::RegionCook::Cook(options.scenePath+".regions",
                                                      initialLayout,initialScene.rockPaint,report,&initialScene);
    std::fprintf(cooked ? stdout : stderr, "%s\n", report.c_str());
    return cooked ? 0 : 6;
  }

  if (checkWorld) {
    try {
      if (!levelMessage.empty()) {
        std::fprintf(stderr,"Save a complete level before checking it.\n");
        return 5;
      }
      cave::ActorAsset player;
      std::string error;
      if (!cave::LoadPlayerAsset(options.playerPath,player,error)) {
        std::fprintf(stderr,"Cannot read the player asset. %s\n",error.c_str());
        return 5;
      }
      int errors=0, warnings=0;
      auto actorError=[&](const std::string& message) {
        ++errors;
        std::fprintf(stderr,"Error %s\n",message.c_str());
      };
      std::vector<cave::ActorAsset> actors;
      for (const auto& issue:cave::LoadObjectActors(options.playerPath,initialScene,player,actors))
        actorError(issue);
      cave::PreparePersons(initialScene,player,actors);
      const auto dependency=cave::ModelDependencies::Resolve(initialScene,player,actors,{},true);
      if (!dependency.empty()) actorError(dependency);
      for (const auto& issue:cave::ValidateActors(initialScene,actors,&player)) actorError(issue.Text());
      const auto dims=cave::PlayerDimsOf(player);
      cave::carver::CaveMesher mesher;
      mesher.RequireTerrainBudget();
      mesher.Update(initialLayout,initialScene.rockPaint);
      const auto sdf=mesher.LastSdf();
      if (!mesher.Error().empty() || !sdf) {
        std::fprintf(stderr,"Cannot check terrain. %s\n",mesher.Error().c_str());
        return 5;
      }
      auto show=[&](const auto& issues) {
        for (const auto& i:issues) {
          using S=cave::carver::Severity;
          if (i.severity==S::Info) continue;
          if (i.severity==S::Error) ++errors; else ++warnings;
          std::fprintf(stderr,"%s (%.2f, %.2f, %.2f) %s\n",i.severity==S::Error?"Error":"Warning",
                       i.pos.x,i.pos.y,i.pos.z,i.text.c_str());
        }
      };
      show(cave::carver::CheckWorld(initialScene,initialLayout,sdf.get(),dims,&mesher.Chunks()));
      if (!initialLayout.chambers.empty() || !initialLayout.passages.empty())
        show(cave::carver::RunChecks({initialLayout,sdf,dims,initialScene.playerStart,{}}).issues);
      std::fprintf(stdout,"World check completed with %d errors and %d warnings across %zu terrain chunks.\n",
                   errors,warnings,mesher.Chunks().size());
      return errors?5:0;
    } catch (const std::exception& e) {
      std::fprintf(stderr,"World check failed. %s\n",e.what());
      return 5;
    }
  }

  std::unique_ptr<cave::ToolLayer> tools;
  std::unique_ptr<cave::RuntimeTerrain> terrain;
  if (streamRegions) {
    if (!levelMessage.empty()) {
      std::fprintf(stderr,"Save the recovered level and cook its terrain before streaming.\n");
      return 6;
    }
    terrain=cave::MakeRegionPlayer(std::move(initialLayout));
  }
#ifdef CAVE_TOOLS
  if (!streamRegions) {
    auto stack = std::make_unique<cave::ToolStack>();
    auto carver = std::make_unique<cave::CarverEditor>();
    carver->InitialLayout(std::move(initialLayout), std::move(levelMessage));
    auto live = std::make_unique<cave::LiveEditor>(*carver);
    stack->Add(std::move(carver));  // first: its handles get clicks first
    auto actors=std::make_unique<cave::PlayerEditor>(*live);
    auto people=std::make_unique<cave::PeopleEditor>(*live);
    stack->Add(std::move(live));
    stack->Add(std::move(actors));  // the Player window
    stack->Add(std::move(people));
    tools = std::move(stack);
  }
#else
  if (!streamRegions) terrain=cave::MakeLevelPlayer(std::move(initialLayout));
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
  if (!app.Init(options, std::move(tools), std::move(initialScene), std::move(terrain))) {
    if (!app.startError.empty()) {
      std::fprintf(stderr, "Carver cannot start: %s\n", app.startError.c_str());
      if (!options.offscreen && !options.exitAfterFrames && !checkWorld && !cookRegions)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Carver cannot start", app.startError.c_str(), nullptr);
    }
    app.Shutdown();
    return 1;
  }
  // Use the same preset and Lit inspection as the editor. Only available
  // to finite, supervised offscreen checks. Probe cache writes are opt-in.
  if(checkLaptop) app.renderer.quality=cave::RenderQuality::Laptop();
  if(options.tileCheck>=0) app.renderer.quality.antialias=0,app.renderer.quality.anisotropy=1,app.renderer.quality.ambientOcclusion=0,app.renderer.quality.contactShadows=false; // these checks compare exact pixels
  if(checkLocalFog) app.view.mode=cave::ViewMode::FogLocal;
  app.Run();
  if(checkLocalFog && (!app.renderer.fogDispatched || app.renderer.fogView!=3))
    app.tileCheckFailed=true;
  if (options.offscreenSize.x) {
    const auto& s=app.renderer.Stats();
    SDL_Log("Scene %dx%d, display %dx%d, %s, fog %s %dx%d, fog lights %d, culled %u lights / %u shadows",
            s.renderSize.x,s.renderSize.y,s.displaySize.x,s.displaySize.y,s.fsr ? "FSR 1" : "native",
            !app.renderer.fogDispatched ? "off" : app.renderer.screenFogActive ? "screen" : "froxel",
            s.screenRays.x,s.screenRays.y,app.renderer.fogLampCount,app.renderer.driven.stats.distanceCulled,
            app.renderer.driven.stats.shadowsCulled);
    const auto& path=app.renderer.driven.stats;
    SDL_Log("Draws %u, triangles %llu, clusters %u, GPU visibility %d, GPU light grid %d, %s",
            s.drawCalls,static_cast<unsigned long long>(s.triangles),path.clusters,int(path.cameraActive),int(path.lights),path.status);
    if (path.counted) SDL_Log("Culling: objects %u sent, %u in view, %u drawn. Clusters %u, %u, %u. Triangles %u, %u, %u",
                              path.sent.objects,path.inView.objects,path.kept.objects,path.sent.clusters,path.inView.clusters,path.kept.clusters,
                              path.sent.triangles,path.inView.triangles,path.kept.triangles);
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS memory{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory)))
      SDL_Log("Process memory %llu MiB, peak %llu MiB, streamed textures %u at %u px, %llu MiB",(unsigned long long)memory.PagefileUsage>>20,
              (unsigned long long)memory.PeakPagefileUsage>>20,s.textureDetails,s.detailSide,(unsigned long long)s.textureBytes>>20);
#endif
    if (app.renderer.plants.ground && !app.renderer.plants.ground->Empty()) {
      const auto& p=app.renderer.plants.stats;
      SDL_Log("Plants: %u drawn of %u asked about in view, %u planned, %u triangles. %s",p.Drawn(),p.asked,p.placed,p.Triangles(),p.status);
      SDL_Log("Plants by shape: %u near, %u middle, %u far, %u whole flowers. %u flowers in all",p.lists[0],p.lists[1],p.lists[2],p.lists[3],p.flowers);
      SDL_Log("Plant budget: level %.2f, blades at least %.2f pixels wide, last at %.0f m, in the depth pass %d",p.level,p.wide,p.reach,int(options.plantDepth));
      SDL_Log("Plant ground: %.0f square metres in %u squares, %u tiles near the camera, %u in view, %.0f KiB on the GPU. CPU %.3f ms a frame",
              p.area,p.pieces,p.tiles,p.seen,double(p.bytes)/1024,p.listMs+p.sendMs);
    }
    const auto& q=app.renderer.quality;
    const bool onVulkan=cave::SelectedGpuBackend()==cave::GpuBackend::Vulkan; // the one that draws, which may not be the one wished for
    SDL_Log("Renderer %s, quality %s: plants %.2f, sun maps %d, ambient occlusion %d, anisotropy %d, contact shadows %d",
            onVulkan ? "vulkan" : "sdl",q==cave::RenderQuality::Laptop() ? "laptop" : q==cave::RenderQuality::Balanced() ? "balanced" : q==cave::RenderQuality{} ? "high" : "own",
            q.plants,q.sunTexels,q.ambientOcclusion,q.anisotropy,int(q.contactShadows));
    SDL_Log("Multidraw calls %u for %u records, shadow draws %u, two-phase depth %d",path.multidraws,path.multidrawSlots,s.shadowDrawCalls,int(path.twoPhase));
    SDL_Log("Resident GI %d, reflection probes %d, sky %d, specialized batches %u",
            int(app.renderer.SurfaceReady()),int(app.renderer.ProbesResident()),int(bool(app.skyVolume)),s.probeLitBatches);
    // Solid surfaces must read the lamp shadow image, and every draw must go
    // through the scene table on this backend.
    if (onVulkan && options.compareCost.empty() && app.renderer.driven.options.lampMask && !app.renderer.SurfacesPending()) {
      SDL_Log("Solid draws that filter lamp shadows themselves: %u",s.filteredDraws);
      SDL_Log("Draws without a slot in the scene table: %u",path.unplaced);
      if (s.filteredDraws || path.unplaced) app.tileCheckFailed=true;
    }
    if (options.compareCost=="probe-shader" && !s.probeLitBatches) {
      SDL_Log("Comparison incomplete. No opaque static probe shader draws.");
      app.tileCheckFailed=true;
    }
    if (options.ReadOnlyProbes()) {
      if (!app.renderer.SurfaceReady()) {
        SDL_Log("Cannot profile the requested GI. No matching saved probes reached the GPU.");
        app.tileCheckFailed=true;
      }
      if (app.scene.render.skyOcclusion && !app.skyVolume) {
        SDL_Log("Missing matching sky visibility cache.");
        app.tileCheckFailed=true;
      }
      if (app.renderer.Captures() && !app.renderer.ProbesResident()) {
        SDL_Log("Reflection probes were not uploaded.");
        app.tileCheckFailed=true;
      }
    }
    SDL_Log("SMAA mode %d, %u moving draws, %u deforming",s.antialias,s.movers,s.deforming);
    if (s.antialiasWarning) SDL_Log("%s",s.antialiasWarning);
    if (s.upscaleWarning) SDL_Log("%s",s.upscaleWarning);
    if (s.screenFogWarning) SDL_Log("%s",s.screenFogWarning);
    const auto& report=app.renderer.gpuTimers.Latest();
    SDL_Log("GPU times %s, frame %llu, %.3f ms, local %llu MiB, shared %llu MiB",
            app.renderer.gpuTimers.Status(),static_cast<unsigned long long>(report.serial),report.totalMs,
            static_cast<unsigned long long>(app.gpu.memory.local.used/cave::MemoryBudget::MiB),
            static_cast<unsigned long long>(app.gpu.memory.shared.used/cave::MemoryBudget::MiB));
    SDL_Log("Refined chunks %u, extra triangles %u, displaced shadow draws %u",s.refinedChunks,s.extraTriangles,s.displacedShadowDraws);
    SDL_Log("Lamp shadow faces %d in %d x %d texels, last frame kept %d and redrew only moving casters in %d",
            s.localViews,s.lampAtlas.x,s.lampAtlas.y,int(s.reusedViews),int(s.staticHits));
  }
  const auto& guardError = app.gpu.memory.Failure();
  const bool failed = app.renderer.SubmissionFailed() || app.gpu.UploadFailed() || !guardError.empty();
  if (failed) SDL_Log("Rendering stopped: %s", guardError.empty() ? SDL_GetError() : guardError.c_str());
  app.Shutdown();
  return failed ? 4 : app.tileCheckFailed ? 5 : 0;
}
