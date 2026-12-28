#pragma once
// Carver's own Vulkan 1.3 backend. It implements the SDL GPU calls listed in
// GpuApi.h with the same argument meaning, resource binding layout and flipped
// viewport, so the renderer and its shaders run on it unchanged.
#include "../GpuApi.h"

#include <string>

namespace cave::vk {

GpuApi Api();

// Text for --gpu-info: every GPU, whether this backend can use it, and the
// optional features later work depends on. Needs SDL video, not a window.
std::string DescribeGpus();
// For trying what happens on a computer whose GPUs cannot run this backend (--carver-debug novulkan):
// while on, a start finds no GPU and fails the way it does there.
void PretendNoGpu(bool on);

} // namespace cave::vk
