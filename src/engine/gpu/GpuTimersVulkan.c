// Carver extension for the pinned SDL Vulkan driver. Compile SDL's original
// source once, wrapping only its bootstrap to publish an optional device
// property. No extra DLL exports or private struct layouts in engine code.
#define VulkanDriver CarverOriginalVulkanDriver
#include "SDL_gpu_vulkan.c"
#undef VulkanDriver

#ifdef SDL_GPU_VULKAN
#include "GpuTimingApi.h"

typedef struct CarverQueries {
    VkDevice device;
    VkQueryPool pool;
    PFN_vkDestroyQueryPool destroy;
    PFN_vkCmdResetQueryPool reset;
    PFN_vkCmdWriteTimestamp write;
    PFN_vkGetQueryPoolResults read;
} CarverQueries;

static void *SDLCALL Carver_CreateQueries(SDL_GPUDevice *device, Uint32 count, float *nsPerTick, Uint32 *validBits)
{
    VulkanRenderer *r = (VulkanRenderer *)device->driverData;
    Uint32 families = 0;
    r->vkGetPhysicalDeviceQueueFamilyProperties(r->physicalDevice, &families, NULL);
    if (r->queueFamilyIndex >= families || families > 4096) {
        return NULL;
    }
    VkQueueFamilyProperties *props = (VkQueueFamilyProperties *)SDL_malloc(sizeof(*props) * families);
    if (!props) {
        return NULL;
    }
    r->vkGetPhysicalDeviceQueueFamilyProperties(r->physicalDevice, &families, props);
    *validBits = r->queueFamilyIndex < families ? props[r->queueFamilyIndex].timestampValidBits : 0;
    SDL_free(props);
    *nsPerTick = r->physicalDeviceProperties.properties.limits.timestampPeriod;
    if (!(*nsPerTick > 0) || *validBits == 0 || *validBits > 64) {
        return NULL;
    }

    CarverQueries *q = (CarverQueries *)SDL_calloc(1, sizeof(*q));
    if (!q) {
        return NULL;
    }
    q->device = r->logicalDevice;
    PFN_vkCreateQueryPool create = (PFN_vkCreateQueryPool)r->vkGetDeviceProcAddr(q->device, "vkCreateQueryPool");
    q->destroy = (PFN_vkDestroyQueryPool)r->vkGetDeviceProcAddr(q->device, "vkDestroyQueryPool");
    q->reset = (PFN_vkCmdResetQueryPool)r->vkGetDeviceProcAddr(q->device, "vkCmdResetQueryPool");
    q->write = (PFN_vkCmdWriteTimestamp)r->vkGetDeviceProcAddr(q->device, "vkCmdWriteTimestamp");
    q->read = (PFN_vkGetQueryPoolResults)r->vkGetDeviceProcAddr(q->device, "vkGetQueryPoolResults");

    VkQueryPoolCreateInfo info;
    SDL_zero(info);
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = count;
    if (!create || !q->destroy || !q->reset || !q->write || !q->read ||
        create(q->device, &info, NULL, &q->pool) != VK_SUCCESS) {
        SDL_free(q);
        return NULL;
    }
    return q;
}

static void SDLCALL Carver_DestroyQueries(void *handle)
{
    CarverQueries *q = (CarverQueries *)handle;
    q->destroy(q->device, q->pool, NULL);
    SDL_free(q);
}

static void SDLCALL Carver_ResetQueries(void *handle, SDL_GPUCommandBuffer *cmd, Uint32 first, Uint32 count)
{
    CarverQueries *q = (CarverQueries *)handle;
    q->reset(((VulkanCommandBuffer *)cmd)->commandBuffer, q->pool, first, count);
}

static void SDLCALL Carver_MarkQuery(void *handle, SDL_GPUCommandBuffer *cmd, Uint32 index)
{
    CarverQueries *q = (CarverQueries *)handle;
    q->write(((VulkanCommandBuffer *)cmd)->commandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q->pool, index);
}

static bool SDLCALL Carver_ReadQueries(void *handle, Uint32 first, Uint32 count, Uint64 *ticks)
{
    CarverQueries *q = (CarverQueries *)handle;
    // No WAIT_BIT. The renderer has already retired this slot's submit fence.
    return q->read(q->device, q->pool, first, count, count * sizeof(*ticks), ticks,
                   sizeof(*ticks), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS;
}

static SDL_GPUDevice *Carver_CreateDevice(bool debug, bool lowPower, SDL_PropertiesID props)
{
    static CarverGpuTimingApi api = {
        Carver_CreateQueries, Carver_DestroyQueries, Carver_ResetQueries, Carver_MarkQuery, Carver_ReadQueries
    };
    SDL_GPUDevice *device = CarverOriginalVulkanDriver.CreateDevice(debug, lowPower, props);
    if (device) {
        SDL_SetPointerProperty(VULKAN_GetDeviceProperties(device), CARVER_GPU_TIMING_API_V1, &api);
    }
    return device;
}

SDL_GPUBootstrap VulkanDriver = { "vulkan", VULKAN_PrepareDriver, Carver_CreateDevice };
#endif
