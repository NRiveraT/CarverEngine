#pragma once
#include <engine/scene/RenderSettings.h>
#include <algorithm>

namespace cave::carver {
// A paused level gets one read-only pass on open, in the same order as
// a full bake. Edits never restart that pass. A manual rebuild supersedes it.
struct ProbeBakeSchedule {
  enum class Load { None, Sky, Field };
  Load load=Load::None;
  bool paused=false;
  bool Update(bool manual,bool opening,bool needSky) {
    const bool stop=manual && !paused;
    paused=manual;
    if(!manual) load=Load::None;
    else if(opening) load=needSky ? Load::Sky : Load::Field;
    return stop;
  }
  bool AllowSky(bool rebuild) const {return !paused || rebuild || load==Load::Sky;}
  bool AllowField(bool rebuild,bool manualRefresh) const {
    return !paused || rebuild || manualRefresh || load==Load::Field;
  }
  void BeginSky() {if(load==Load::Sky) load=Load::Field;}
  void FinishRestore() {load=Load::None;}
};

// Only the editor thread changes this queue. A worker owns a frozen copy
// of the input. An older GI pass can finish without consuming newer edits.
struct ProbeUpdates {
  uint64_t requested=0, running=0, published=0, due=0;
  bool automatic=false, force=false;
  float intensity=1.f;
  void RequestAll() {++requested;due=0;force=true;}
  std::vector<ReflectionProbe> probes;

  bool Observe(const RenderSettings& settings,uint64_t now,bool staticGI=false) {
    auto same=[](const ReflectionProbe& a,const ReflectionProbe& b) {
      return a.id==b.id && a.enabled==b.enabled &&
             a.transform.position==b.transform.position &&
             a.transform.rotationDeg==b.transform.rotationDeg &&
             a.transform.scale==b.transform.scale;
    };
    const auto& list=settings.reflectionProbes;
    // Brightness scales the packed GI at display time. Recapture the
    // reflected radiance without invalidating the diffuse field.
    const bool captures=settings.autoReflections || std::any_of(list.begin(),list.end(),
        [](const auto& p){return p.enabled;});
    const float gain=staticGI && captures ? std::clamp(settings.indirectIntensity,0.f,4.f) : 1.f;
    if(automatic==settings.autoReflections && intensity==gain &&
       std::equal(probes.begin(),probes.end(),list.begin(),list.end(),same)) return false;
    automatic=settings.autoReflections;
    intensity=gain;
    probes=list;
    ++requested;
    due=now+120;
    return true;
  }
  bool HasCaptures() const {
    return automatic || std::any_of(probes.begin(),probes.end(),[](const auto& p){return p.enabled;});
  }
  bool Pending() const {return requested!=published;}
  bool Ready(uint64_t now) const {return Pending() && now>=due;}
  void Begin() {running=requested;}
  bool Publish(bool complete=true) {
    if(running!=requested) return false;
    if(!complete) {
      if(!Pending()) ++requested;
      return false;
    }
    published=running;
    force=false;
    return true;
  }
};
} // namespace cave::carver
