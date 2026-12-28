#include "GpuTimers.h"
#include "GpuTimingApi.h"

#include <cstring>

namespace cave {

void GpuTimers::Begin(SDL_GPUDevice* dev, SDL_GPUCommandBuffer* cmd, unsigned slot, bool enabled, bool comparison)
{
  if (!enabled || !cmd || !dev || slot>=slots || frames_[slot].pending || cmd_) return;
  if (!attempted_) {
    attempted_=true;
    api_=static_cast<const CarverGpuTimingApi*>(SDL_GetPointerProperty(
        SDL_GetGPUDeviceProperties(dev),CARVER_GPU_TIMING_API_V1,nullptr));
    if (!api_) {
      status_="No timestamp support in this SDL driver";
      return;
    }
    Uint32 bits=0;
    float period=0;
    queries_=api_->create(dev,slots*stride,&period,&bits);
    if (!queries_) {
      status_="GPU timestamp queries unavailable";
      return;
    }
    mask_=~Uint64(0)>>(64-bits);
    msPerTick_=double(period)*1e-6;
    status_="Waiting for GPU samples";
  }
  if (!queries_) return;

  slot_=slot;
  frames_[slot]={};
  frames_[slot].comparison=comparison;
  finished_=false;
  cmd_=cmd;
  // Reset must be outside a render pass. Subsequent timestamp writes can
  // mark individual draws, including consecutive phases in one render pass.
  api_->reset(queries_,cmd_,slot*stride,stride);
  api_->mark(queries_,cmd_,slot*stride);
}

void GpuTimers::EndPass(const char* label)
{
  if (!cmd_ || finished_) return;
  auto& frame=frames_[slot_];
  if (frame.count==maxPasses) {
    frame.discard=true;
    status_="GPU timestamp capacity reached";
    latest_={};
    return;
  }
  frame.labels[frame.count++]=label;
  api_->mark(queries_,cmd_,slot_*stride+frame.count);
}

void GpuTimers::Finish()
{
  if (cmd_) finished_=true;
}

void GpuTimers::Submitted(bool success)
{
  if (!cmd_) return;
  auto& frame=frames_[slot_];
  frame.pending=success;
  frame.discard|=!finished_ || !frame.count;
  cmd_=nullptr;
  if (!success) {
    latest_={};
    status_="GPU submission failed";
  }
}

void GpuTimers::Retire(unsigned slot)
{
  if (slot>=slots) return;
  auto& frame=frames_[slot];
  if (!frame.pending) return;
  frame.pending=false;
  if (frame.discard) return;

  Uint64 ticks[stride];
  if (!api_->read(queries_,slot*stride,frame.count+1,ticks)) {
    latest_={};
    status_="GPU timestamps unavailable";
    return;
  }
  // Mask after subtracting to account for wrapped sub-64-bit counters.
  // Bottom-to-bottom intervals measure elapsed queue time. Overlapped
  // work cannot be attributed independently to individual shader stages.
  Report report{};
  for (unsigned i=0;i<frame.count;++i) {
    const float ms=float(double((ticks[i+1]-ticks[i])&mask_)*msPerTick_);
    unsigned row=0;
    while (row<report.count && std::strcmp(report.passes[row].label,frame.labels[i])) ++row;
    if (row==report.count) report.passes[report.count++].label=frame.labels[i];
    report.passes[row].ms+=ms;
    report.totalMs+=ms;
  }
  report.serial=++serial_;
  report.comparison=frame.comparison;
  latest_=report;
  status_="GPU timestamps";
}

void GpuTimers::Reset()
{
  latest_={};
  for (auto& frame:frames_) frame.discard=true;
  if (queries_) status_="Waiting for GPU samples";
}

void GpuTimers::Shutdown()
{
  if (queries_) api_->destroy(queries_);
  queries_=nullptr;
  api_=nullptr;
  cmd_=nullptr;
  frames_={};
  latest_={};
  attempted_=false;
  status_="Off";
}

} // namespace cave
