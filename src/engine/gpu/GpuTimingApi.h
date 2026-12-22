// Private function table shared by SDL's Vulkan translation unit and the
// renderer. Keep Vulkan handles and SDL implementation types inside SDL.
#pragma once
#include <SDL3/SDL_gpu.h>

#define CARVER_GPU_TIMING_API_V1 "CarverEngine.vulkan.timestampQueries.v1"

typedef struct CarverGpuTimingApi {
    void *(SDLCALL *create)(SDL_GPUDevice *, Uint32 count, float *nsPerTick, Uint32 *validBits);
    void (SDLCALL *destroy)(void *);
    void (SDLCALL *reset)(void *, SDL_GPUCommandBuffer *, Uint32 first, Uint32 count);
    void (SDLCALL *mark)(void *, SDL_GPUCommandBuffer *, Uint32 index);
    bool (SDLCALL *read)(void *, Uint32 first, Uint32 count, Uint64 *ticks);
} CarverGpuTimingApi;
