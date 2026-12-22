#pragma once
#include <SDL3/SDL_gpu.h>
#include <array>
#include <cstdint>

struct CarverGpuTimingApi;

namespace cave {

// One disjoint query range per existing renderer fence. No separate command
// buffer, queue submission, device wait or per-frame heap allocation.
class GpuTimers {
public:
  static constexpr unsigned slots=2, maxPasses=96;
  struct Pass {
    const char* label=nullptr;
    float ms=0;
  };
  struct Report {
    std::array<Pass,maxPasses> passes{};
    unsigned count=0;
    float totalMs=0;
    uint64_t serial=0;
    bool comparison=false;
  };

  GpuTimers()=default;
  GpuTimers(const GpuTimers&)=delete;
  GpuTimers& operator=(const GpuTimers&)=delete;
  void Retire(unsigned slot); // only after its SDL submit fence has signaled
  void Begin(SDL_GPUDevice*,SDL_GPUCommandBuffer*,unsigned slot,bool enabled,bool comparison=false);
  void EndPass(const char* label); // static text, repeated segments are combined
  void Finish();
  bool Recording() const { return cmd_!=nullptr; }
  void Submitted(bool success);
  void Reset();
  void Shutdown(); // after the renderer waits for device idle
  const Report& Latest() const {return latest_;}
  const char* Status() const {return status_;}

private:
  static constexpr unsigned stride=maxPasses+1;
  struct Frame {
    std::array<const char*,maxPasses> labels{};
    unsigned count=0;
    bool pending=false,discard=false,comparison=false;
  };
  std::array<Frame,slots> frames_{};
  Report latest_{};
  const CarverGpuTimingApi* api_=nullptr;
  void* queries_=nullptr;
  SDL_GPUCommandBuffer* cmd_=nullptr;
  Uint64 mask_=0;
  double msPerTick_=0;
  unsigned slot_=0;
  uint64_t serial_=0;
  bool attempted_=false,finished_=false;
  const char* status_="Off";
};

} // namespace cave
