#pragma once

#include "gpu/GpuTimers.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace cave {

// The GPU completes frames after the CPU overlay has already advanced.
// Count each completed frame once. A cached or skipped pass costs zero
// on that frame, even when it appears elsewhere in the same interval.
class GpuPassMeter {
public:
  struct Cost {
    const char* label=nullptr;
    float mean=0,peak=0;
    void Add(float time) { mean+=time; peak=std::max(peak,time); }
  };
  struct Summary {
    Cost total{"GPU frame"};
    std::array<Cost,GpuTimers::maxPasses> passes{};
    unsigned rows=0,frames=0;
  } report;

  void Record(const GpuTimers::Report& sample,float elapsedMs) {
    if (!Accumulate(sample)) return;
    elapsed_+=elapsedMs;
    if (elapsed_>=500 || !report.frames) Publish();
  }

  // A supervised capture uses one interval after warmup. No extra waits.
  bool Accumulate(const GpuTimers::Report& sample) {
    if (!sample.count || sample.serial==serial_) return false;
    serial_=sample.serial;
    ++next_.frames;
    next_.total.Add(sample.totalMs);
    for (unsigned i=0;i<sample.count;++i) {
      const auto& p=sample.passes[i];
      unsigned row=0;
      while (row<next_.rows && std::strcmp(next_.passes[row].label,p.label)) ++row;
      if (row==next_.passes.size()) continue;
      if (row==next_.rows) next_.passes[next_.rows++].label=p.label;
      next_.passes[row].Add(p.ms);
    }
    return true;
  }

  void Publish() {
    if (!next_.frames) return;
    report=next_;
    next_={};
    elapsed_=0;
    report.total.mean/=report.frames;
    for (unsigned i=0;i<report.rows;++i) report.passes[i].mean/=report.frames;
    std::sort(report.passes.begin(),report.passes.begin()+report.rows,
              [](const Cost& a,const Cost& b){return a.mean>b.mean;});
  }

private:
  Summary next_;
  uint64_t serial_=0;
  float elapsed_=0;
};

} // namespace cave
