#include "MemoryBudget.h"
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_timer.h>
#ifdef _WIN32
#include <windows.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#endif

namespace cave {
struct MemoryBudget::Adapter {
#ifdef _WIN32
  Microsoft::WRL::ComPtr<IDXGIAdapter3> device;
#endif
};

bool MemoryBudget::Stop(const char* message)
{
  if (failure_.empty()) {
    failure_ = message;
    SDL_Log("GPU guard: %s", message);
  }
  return false;
}

bool MemoryBudget::Init(const char* deviceName, bool automated)
{
  automated_ = automated;
#ifdef _WIN32
  // SDL exposes a device name, not a LUID. Refuse ambiguous matches.
  Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
  if (deviceName && *deviceName && SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    for (UINT index = 0; ; ++index) {
      Microsoft::WRL::ComPtr<IDXGIAdapter1> candidate;
      const auto hr = factory->EnumAdapters1(index, &candidate);
      if (hr == DXGI_ERROR_NOT_FOUND) break;
      if (FAILED(hr)) { adapter_.reset(); break; }
      DXGI_ADAPTER_DESC1 desc{};
      if (FAILED(candidate->GetDesc1(&desc))) { adapter_.reset(); break; }
      char name[512]{};
      if (!WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr)
          || std::string(name) != deviceName) continue;
      if (adapter_) { adapter_.reset(); break; }
      adapter_ = std::make_shared<Adapter>();
      if (FAILED(candidate.As(&adapter_->device))) { adapter_.reset(); break; }
    }
  }
#endif
  return Sample(true);
}

bool MemoryBudget::Sample(bool force)
{
  if (!failure_.empty()) return false;
  const auto now = SDL_GetTicks();
  if (!force && !automated_ && now < nextSample_) return true;
  nextSample_ = now + 250;
  reserved_ = 0;
  available_ = false;
#ifdef _WIN32
  if (adapter_) {
    DXGI_QUERY_VIDEO_MEMORY_INFO a{}, b{};
    auto* gpu = adapter_->device.Get();
    if (SUCCEEDED(gpu->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &a)) &&
        SUCCEEDED(gpu->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &b)) && a.Budget) {
      local = {a.CurrentUsage, a.Budget};
      shared = {b.CurrentUsage, b.Budget};
      available_ = true;
    }
  }
#endif
  if (!available_) {
    if (automated_ || baseline_) return Stop("Video memory telemetry unavailable or lost");
    return true; // interactive editor can start on unsupported hardware
  }
  localHistory[cursor] = float(local.used) / MiB;
  sharedHistory[cursor] = float(shared.used) / MiB;
  cursor = (cursor + 1) % int(localHistory.size());
  const auto usage = local.used + shared.used;
  if (!baseline_) { initial_ = usage; baseline_ = true; }
  if (automated_ && usage > initial_ + automatedGrowth) return Stop("Automated GPU memory growth exceeded 384 MiB");
  const auto pressured = [](Segment s) { return s.budget && s.used >= s.budget - s.budget / 10; };
  if (pressured(local) || pressured(shared)) return Stop("Video memory usage reached 90 percent of budget");
  return true;
}

bool MemoryBudget::Allow(uint64_t bytes)
{
  if (!failure_.empty()) return false;
  // Charge explicit requests conservatively until the next sample. Driver
  // allocations and SDL cycling are visible only through subsequent queries.
  if (bytes > 256 * MiB) return Stop("Single GPU request exceeds 256 MiB");
  const auto limit = available_ ? local.budget - local.budget / 10 - local.used : 256 * MiB;
  if (reserved_ > limit || bytes > limit - reserved_) return Stop("GPU allocation would exceed headroom");
  reserved_ += bytes;
  return true;
}
}  // namespace cave
