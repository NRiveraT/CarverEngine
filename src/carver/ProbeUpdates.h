#pragma once
#include <engine/scene/RenderSettings.h>
#include <algorithm>

namespace cave::carver {
// Only the editor thread changes this queue. A worker owns a frozen copy
// of the input. An older GI pass can finish without consuming newer edits.
struct ProbeUpdates {
  uint64_t requested=0, running=0, published=0, due=0;
  bool automatic=false, force=false;
  void RequestAll() {++requested;due=0;force=true;}
  std::vector<ReflectionProbe> probes;

  bool Observe(const RenderSettings& settings,uint64_t now) {
    auto same=[](const ReflectionProbe& a,const ReflectionProbe& b) {
      return a.id==b.id && a.enabled==b.enabled &&
             a.transform.position==b.transform.position &&
             a.transform.rotationDeg==b.transform.rotationDeg &&
             a.transform.scale==b.transform.scale;
    };
    const auto& list=settings.reflectionProbes;
    if(automatic==settings.autoReflections &&
       std::equal(probes.begin(),probes.end(),list.begin(),list.end(),same)) return false;
    automatic=settings.autoReflections;
    probes=list;
    ++requested;
    due=now+120;
    return true;
  }
  bool Pending() const {return requested!=published;}
  bool Ready(uint64_t now) const {return Pending() && now>=due;}
  void Begin() {running=requested;}
  bool Publish() {
    if(running!=requested) return false;
    published=running;
    force=false;
    return true;
  }
};
} // namespace cave::carver
