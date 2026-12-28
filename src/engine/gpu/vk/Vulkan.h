#pragma once
// The one include for Vulkan code. volk loads the entry points at run time, so
// the program still starts, and falls back to SDL, without a Vulkan 1.3 driver.
#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#ifdef _MSC_VER
#pragma warning(push,0)
#endif
#include <vk_mem_alloc.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif
