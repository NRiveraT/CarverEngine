#pragma once
#include "RenderQuality.h"
#include <string>
#include <string_view>

namespace cave {

// Camera distance to the light origin, in metres. Zero keeps unlimited
// range. A light can outlive its shadow, but not the other way around.
struct LocalLightDistances {
  float lightEnd=0,shadowEnd=0,fade=10;
  bool operator==(const LocalLightDistances&) const = default;
  void Sanitize() {
    auto end=[](float value) {return std::isfinite(value) ? std::clamp(value,0.f,10000.f) : 0.f;};
    lightEnd=end(lightEnd);
    shadowEnd=end(shadowEnd);
    fade=std::isfinite(fade) ? std::clamp(fade,.1f,10000.f) : 10.f;
  }
  struct Weights {float light,shadow;};
  Weights Evaluate(float distance) const {
    auto weight=[&](float end) {
      if (end<=0) return 1.f;
      if (distance>=end) return 0.f;
      const float t=std::clamp((end-distance)/std::min(fade,end),0.f,1.f);
      return t*t*(3.f-2.f*t);
    };
    return {weight(lightEnd),weight(shadowEnd)};
  }
};

// Remap the boundaries after dropping lights. The remaining order stays
// player, dynamic actors, baked scene, editor. Never rebounce a baked light.
struct SubmittedLights {
  unsigned players=0,sceneBegin=0,sceneEnd=0;
  bool Keep(unsigned index,unsigned playerCount,unsigned firstStatic,unsigned afterStatic) {
    players+=index<playerCount;
    sceneBegin+=index<firstStatic;
    sceneEnd+=index<afterStatic;
    return index<playerCount;
  }
  // The integer portion still addresses the same face. A zero fraction
  // preserves full opacity and leaves old non-fading light records intact.
  static float ShadowAddress(int first,float strength) {
    return float(first)+.5f*(1.f-strength);
  }
};

struct RenderPreferences {
  bool vsync=true;
  int fpsLimit=0;
  RenderQuality quality;
  RenderPathQuality path;
  LocalLightDistances distances;
  RenderScale scale;
  bool operator==(const RenderPreferences&) const = default;
  void Sanitize() {
    fpsLimit=std::clamp(fpsLimit,0,240);
    quality.Sanitize();
    path.error=std::isfinite(path.error) ? std::clamp(path.error,.25f,3.f) : 1.f;
    distances.Sanitize();
    scale.Sanitize();
  }
  std::string Serialize() const;
  static RenderPreferences Parse(std::string_view text);
  static RenderPreferences Load();
  bool Save() const;
};
} // namespace cave
