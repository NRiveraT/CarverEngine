#include "RenderPreferences.h"
#include <engine/core/Files.h>
#include <engine/reflect/Reflect.h>
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace cave {
BOOST_DESCRIBE_STRUCT(RenderQuality,(),(divisor,maxSteps,croppedGlass,nearSun,coloredSun,detail,detailPages,
    occlusion,displacement,tessellation,bloom,screenReflections,volumetricFog,specularAA,antialias,anisotropy,ambientOcclusion,contactShadows,contactLamps,textureMemory))
BOOST_DESCRIBE_STRUCT(RenderPathQuality,(),(camera,hiz,lod,shadows,lights,error,fastPCSS,importedClusters))
BOOST_DESCRIBE_STRUCT(LocalLightDistances,(),(lightEnd,shadowEnd,fade))
BOOST_DESCRIBE_STRUCT(RenderScale,(),(mode,percent,sharpness))
BOOST_DESCRIBE_STRUCT(RenderPreferences,(),(vsync,fpsLimit,quality,path,distances,scale))

namespace {
std::filesystem::path PreferenceFile(bool legacy) {
#ifdef _WIN32
  // Keep machine-dependent quality out of Windows roaming profiles.
  if (!legacy) {
    const char* local=SDL_getenv("LOCALAPPDATA");
    if (local && *local) return std::filesystem::path(local)/"CarverEngine"/"render-settings.json";
  }
#endif
  char* folder=SDL_GetPrefPath("CarverEngine","CarverEngine");
  if (!folder) return {};
  std::filesystem::path dir(folder);
  SDL_free(folder);
  return dir/(legacy ? "render-quality-v1.txt" : "render-settings.json");
}
constexpr size_t maxPreferenceBytes=16384;
}

std::string RenderPreferences::Serialize() const {
  auto clean=*this;
  clean.Sanitize();
  json doc=clean;
  doc["version"]=1;
  return doc.dump(2)+"\n";
}

RenderPreferences RenderPreferences::Parse(std::string_view text) {
  RenderPreferences result;
  bool choseAntialias=false,choseAnisotropy=false,choseOcclusion=false,choseContact=false,choseTextures=false;
  const auto first=text.find_first_not_of(" \t\r\n");
  if (first==text.npos || text.size()>maxPreferenceBytes) return {};
  if (text[first]=='{') {
    try {
      auto doc=json::parse(text);
      if (doc.value("version",0)!=1) return {};
      doc.get_to(result);
      if (doc.contains("quality")) {
        choseAntialias=doc["quality"].contains("antialias");
        choseAnisotropy=doc["quality"].contains("anisotropy");
        choseOcclusion=doc["quality"].contains("ambientOcclusion");
        choseContact=doc["quality"].contains("contactShadows");
        choseTextures=doc["quality"].contains("textureMemory");
      }
    } catch (const json::exception&) {return {};}
  } else {
    // Import the old space-separated quality file without changing it.
    std::istringstream input{std::string(text)};
    auto& q=result.quality;
    auto& p=result.path;
    if (!(input>>q.divisor>>q.maxSteps>>q.croppedGlass>>q.nearSun>>q.coloredSun>>q.detail)) return {};
    bool fast=false,lod=false;
    int version=0;
    if (input>>q.detailPages>>q.occlusion>>fast>>lod>>version) {
      if (version>=25) p.fastPCSS=fast;
      if (version>=26) {
        p.lod=lod;
        if (!(input>>p.camera>>p.hiz>>p.shadows>>p.lights)) return {};
        if (version>=27 && !(input>>p.importedClusters)) return {};
      }
    }
  }
  // Settings saved before these choices existed. Short, coarse fog marks the
  // Laptop preset, which must not wake up with the heaviest modes.
  if (const auto laptop=RenderQuality::Laptop(); result.quality.divisor>=laptop.divisor && result.quality.maxSteps<=laptop.maxSteps) {
    if (!choseAntialias) result.quality.antialias=laptop.antialias;
    if (!choseAnisotropy) result.quality.anisotropy=laptop.anisotropy;
    if (!choseOcclusion) result.quality.ambientOcclusion=laptop.ambientOcclusion;
    if (!choseTextures) result.quality.textureMemory=laptop.textureMemory;
    if (!choseContact) {
      result.quality.contactShadows=laptop.contactShadows;
      result.quality.contactLamps=laptop.contactLamps;
    }
  }
  result.Sanitize();
  return result;
}

RenderPreferences RenderPreferences::Load() {
  for (bool legacy:{false,true}) {
    const auto path=PreferenceFile(legacy);
    if (path.empty()) continue;
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if (!file) continue;
    const auto bytes=file.tellg();
    if (bytes<=0 || bytes>std::streamoff(maxPreferenceBytes)) return {};
    std::string text(size_t(bytes),'\0');
    if (!file.seekg(0).read(text.data(),std::streamsize(text.size()))) return {};
    return Parse(text);
  }
  return {};
}

bool RenderPreferences::Save() const {
  const auto path=PreferenceFile(false);
  return !path.empty() && WriteFileAtomic(path.string(),Serialize());
}
} // namespace cave
