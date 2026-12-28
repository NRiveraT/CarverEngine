#include "RenderPreferences.h"
#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <engine/reflect/Reflect.h>
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace cave {
BOOST_DESCRIBE_STRUCT(RenderQuality,(),(divisor,maxSteps,croppedGlass,sunTexels,lampTexels,coloredSun,detail,detailPages,
    occlusion,displacement,tessellation,bloom,screenReflections,volumetricFog,specularAA,antialias,anisotropy,ambientOcclusion,contactShadows,contactLamps,textureMemory,plants,clusterError,water))
BOOST_DESCRIBE_STRUCT(RenderPathQuality,(),(camera,hiz,lod,shadows,lights,fastPCSS,importedClusters))
BOOST_DESCRIBE_STRUCT(LocalLightDistances,(),(lightEnd,shadowEnd,fade))
BOOST_DESCRIBE_STRUCT(RenderScale,(),(mode,percent,sharpness))
BOOST_DESCRIBE_STRUCT(RenderPreferences,(),(vsync,fpsLimit,quality,path,distances,scale))

namespace {
std::filesystem::path PreferenceFile(bool legacy) {
  if (!legacy) {
    const auto folder=LocalDataFolder();
    return folder.empty()?folder:folder/"render-settings.json";
  }
  char* folder=SDL_GetPrefPath("CarverEngine","CarverEngine");
  if (!folder) return {};
  std::filesystem::path dir(folder);
  SDL_free(folder);
  return dir/"render-quality-v1.txt";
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
  bool choseAntialias=false,choseAnisotropy=false,choseOcclusion=false,choseContact=false,choseTextures=false,choseSun=false,choseLamps=false,chosePlants=false,choseError=false,choseWater=false;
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
        choseSun=doc["quality"].contains("sunTexels");
        choseLamps=doc["quality"].contains("lampTexels");
        chosePlants=doc["quality"].contains("plants");
        choseWater=doc["quality"].contains("water");
        choseError=doc["quality"].contains("clusterError");
      }
      // Its place before it belonged to a preset. 1 was the default.
      if (const auto old=doc.contains("path") ? doc["path"].value("error",1.f) : 1.f; !choseError && old!=1.f) {
        result.quality.clusterError=old;
        choseError=true;
      }
    } catch (const json::exception&) {return {};}
  } else {
    // Import the old space-separated quality file without changing it.
    std::istringstream input{std::string(text)};
    auto& q=result.quality;
    auto& p=result.path;
    bool cascades=false; // had a switch once
    if (!(input>>q.divisor>>q.maxSteps>>q.croppedGlass>>cascades>>q.coloredSun>>q.detail)) return {};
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
    if (!choseSun) result.quality.sunTexels=laptop.sunTexels;
    if (!choseLamps) result.quality.lampTexels=laptop.lampTexels;
    if (!chosePlants) result.quality.plants=laptop.plants;
    if (!choseWater) result.quality.water=laptop.water;
    if (!choseError) result.quality.clusterError=laptop.clusterError;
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
