#pragma once
// Keeps plants within their part of the frame: a third of what everything else leaves of 30 ms, so that
// a computer that is too slow for the chosen richness still holds 30 frames a second. It only ever takes
// away from what the quality asks for. Without GPU timers nothing changes.
#include "GpuTimers.h"
#include <algorithm>
#include <cmath>
#include <string_view>

namespace cave {

struct PlantPace {
  static constexpr float frame=30.f,part=1/3.f; // milliseconds, with a rest for what no timer sees
  static constexpr float least=.12f;
  static constexpr float down=.98f,up=1.002f;   // a frame: thinning is quick, growing back nobody notices
  float share=1;                                // of the chosen richness
  float spent=0,allowed=0;                      // milliseconds, of the last frame known

  static float Allowed(float rest) {return std::max((frame-rest)*part,.5f);}

  void Take(float total,float plants) {
    if (!(total>=0 && plants>=0 && plants<=total)) return;
    spent=plants;
    allowed=Allowed(total-plants);
    if (spent>allowed) share=std::max(share*std::max(down,allowed/spent),least);
    // A band without any change, so that it settles.
    else if (spent<.8f*allowed) share=std::min(share*up,1.f);
  }
  void Take(const GpuTimers::Report& r) {
    if (!r.serial || r.serial==serial_ || r.comparison) return;
    serial_=r.serial;
    float plants=0;
    for (unsigned k=0;k<r.count;++k)
      if (r.passes[k].label && std::string_view(r.passes[k].label).starts_with("Plants")) plants+=r.passes[k].ms;
    Take(r.totalMs,plants);
  }

private:
  uint64_t serial_=0;
};

} // namespace cave
