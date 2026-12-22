#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace cave {

// Unclamped wall-clock intervals. A hitch must survive the simulation's dt
// clamp. Sample percentiles are nearest ranks over the most recent frames.
struct FrameMeter {
  static constexpr int capacity=240;
  static constexpr float target=1000.f/30.f;
  struct Times {
    float frame=0, game=0, tools=0, sync=0, render=0, acquire=0, limiter=0;
  };
  struct Report {
    Times mean{};
    float p95=0, worst=0;
    int count=0, late=0;
  } report;
  std::array<Times,capacity> samples{};
  int next=0,count=0;
  float elapsed=0;

  void Record(Times t) {
    if (!(t.frame>0) || !std::isfinite(t.frame)) return;
    samples[next]=t;
    next=(next+1)%capacity;
    count=std::min(count+1,capacity);
    elapsed+=t.frame;
    if (elapsed>=250 || count==1) Refresh();
  }
  float Frame(int i) const { return samples[(next+capacity-count+i)%capacity].frame; }
  void Refresh() {
    elapsed=0;
    report={};
    if (!count) return;
    report.count=count;
    std::array<float,capacity> sorted;
    auto& m=report.mean;
    for(int i=0;i<count;++i) {
      const auto& t=samples[i];
      sorted[i]=t.frame;
      report.late+=t.frame>target;
      m.frame+=t.frame/count;
      m.game+=t.game/count;
      m.tools+=t.tools/count;
      m.sync+=t.sync/count;
      m.render+=t.render/count;
      m.acquire+=t.acquire/count;
      m.limiter+=t.limiter/count;
    }
    std::sort(sorted.begin(),sorted.begin()+count);
    report.p95=sorted[(95*count-1)/100];
    report.worst=sorted[count-1];
  }
};

} // namespace cave
