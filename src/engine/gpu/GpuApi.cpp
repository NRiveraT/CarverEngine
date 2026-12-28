#define CARVER_GPU_API_RAW
#include "GpuApi.h"
#include "vk/VulkanGpu.h"

namespace cave {
namespace {

GpuApi SdlApi()
{
  GpuApi api{};
#define X(name) api.name##_=&::name;
  CARVER_GPU_CALLS(X)
#undef X
  return api;
}

GpuBackend selected=GpuBackend::SDL;

} // namespace

GpuApi gpuApi=SdlApi();

void SelectGpuBackend(GpuBackend backend)
{
  gpuApi=backend==GpuBackend::Vulkan ? vk::Api() : SdlApi();
  selected=backend;
}

GpuBackend SelectedGpuBackend() { return selected; }

} // namespace cave
