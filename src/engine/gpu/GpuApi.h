#pragma once
// Selects who executes the renderer's GPU calls at run time: SDL's own GPU
// driver, or Carver's Vulkan 1.3 backend in vk/. Both take the same arguments,
// so the two can be compared frame for frame in one binary. SDL's names are
// redirected through a table; types and constants stay SDL's.
//
// Include this (Gpu.h does) instead of <SDL3/SDL_gpu.h>. A call that SDL has
// but the list below lacks goes straight to SDL and must not be used.
#include <SDL3/SDL_gpu.h>

#define CARVER_GPU_CALLS(X) \
  X(SDL_CreateGPUDevice) \
  X(SDL_DestroyGPUDevice) \
  X(SDL_GetGPUDeviceDriver) \
  X(SDL_GetGPUShaderFormats) \
  X(SDL_GetGPUDeviceProperties) \
  X(SDL_CreateGPUComputePipeline) \
  X(SDL_CreateGPUGraphicsPipeline) \
  X(SDL_CreateGPUSampler) \
  X(SDL_CreateGPUShader) \
  X(SDL_CreateGPUTexture) \
  X(SDL_CreateGPUBuffer) \
  X(SDL_CreateGPUTransferBuffer) \
  X(SDL_ReleaseGPUTexture) \
  X(SDL_ReleaseGPUSampler) \
  X(SDL_ReleaseGPUBuffer) \
  X(SDL_ReleaseGPUTransferBuffer) \
  X(SDL_ReleaseGPUComputePipeline) \
  X(SDL_ReleaseGPUShader) \
  X(SDL_ReleaseGPUGraphicsPipeline) \
  X(SDL_AcquireGPUCommandBuffer) \
  X(SDL_PushGPUVertexUniformData) \
  X(SDL_PushGPUFragmentUniformData) \
  X(SDL_PushGPUComputeUniformData) \
  X(SDL_BeginGPURenderPass) \
  X(SDL_BindGPUGraphicsPipeline) \
  X(SDL_SetGPUViewport) \
  X(SDL_SetGPUScissor) \
  X(SDL_BindGPUVertexBuffers) \
  X(SDL_BindGPUIndexBuffer) \
  X(SDL_BindGPUVertexSamplers) \
  X(SDL_BindGPUVertexStorageBuffers) \
  X(SDL_BindGPUFragmentSamplers) \
  X(SDL_BindGPUFragmentStorageBuffers) \
  X(SDL_DrawGPUIndexedPrimitives) \
  X(SDL_DrawGPUPrimitives) \
  X(SDL_DrawGPUIndexedPrimitivesIndirect) \
  X(SDL_EndGPURenderPass) \
  X(SDL_BeginGPUComputePass) \
  X(SDL_BindGPUComputePipeline) \
  X(SDL_BindGPUComputeSamplers) \
  X(SDL_BindGPUComputeStorageBuffers) \
  X(SDL_DispatchGPUCompute) \
  X(SDL_EndGPUComputePass) \
  X(SDL_MapGPUTransferBuffer) \
  X(SDL_UnmapGPUTransferBuffer) \
  X(SDL_BeginGPUCopyPass) \
  X(SDL_UploadToGPUTexture) \
  X(SDL_UploadToGPUBuffer) \
  X(SDL_DownloadFromGPUTexture) \
  X(SDL_DownloadFromGPUBuffer) \
  X(SDL_EndGPUCopyPass) \
  X(SDL_GenerateMipmapsForGPUTexture) \
  X(SDL_BlitGPUTexture) \
  X(SDL_WindowSupportsGPUPresentMode) \
  X(SDL_ClaimWindowForGPUDevice) \
  X(SDL_ReleaseWindowFromGPUDevice) \
  X(SDL_SetGPUSwapchainParameters) \
  X(SDL_GetGPUSwapchainTextureFormat) \
  X(SDL_AcquireGPUSwapchainTexture) \
  X(SDL_WaitAndAcquireGPUSwapchainTexture) \
  X(SDL_SubmitGPUCommandBuffer) \
  X(SDL_SubmitGPUCommandBufferAndAcquireFence) \
  X(SDL_CancelGPUCommandBuffer) \
  X(SDL_WaitForGPUIdle) \
  X(SDL_WaitForGPUFences) \
  X(SDL_ReleaseGPUFence) \
  X(SDL_GPUTextureSupportsFormat)

namespace cave {

struct GpuApi {
#define X(name) decltype(&::name) name##_;
  CARVER_GPU_CALLS(X)
#undef X
  // Not in SDL: an indirect draw whose number of commands also comes from a
  // buffer. Null on SDL's backend, so callers need a plain indirect draw too.
  void (SDLCALL* DrawIndirectCount)(SDL_GPURenderPass* pass,SDL_GPUBuffer* commands,Uint32 offset,
                                    SDL_GPUBuffer* counts,Uint32 countOffset,Uint32 most);
  // Also not in SDL: a table of 1024 2D textures that a fragment shader
  // indexes freely, at set 4. Shaders that use it carry the property below.
  // Null, or false for the device, means there is none. Never change an entry
  // that a frame in flight may read.
  bool (SDLCALL* HasTextureTable)(SDL_GPUDevice* device);
  void (SDLCALL* SetTableTexture)(SDL_GPUDevice* device,Uint32 slot,SDL_GPUTexture* texture);
};

constexpr const char* textureTableProperty="carver.shader.texture_table";

enum class GpuBackend {SDL,Vulkan};

extern GpuApi gpuApi; // SDL until SelectGpuBackend. Change it only while no device exists.
void SelectGpuBackend(GpuBackend backend);
GpuBackend SelectedGpuBackend();

} // namespace cave

// The two implementations need the real names.
#ifndef CARVER_GPU_API_RAW
#define SDL_CreateGPUDevice (::cave::gpuApi.SDL_CreateGPUDevice_)
#define SDL_DestroyGPUDevice (::cave::gpuApi.SDL_DestroyGPUDevice_)
#define SDL_GetGPUDeviceDriver (::cave::gpuApi.SDL_GetGPUDeviceDriver_)
#define SDL_GetGPUShaderFormats (::cave::gpuApi.SDL_GetGPUShaderFormats_)
#define SDL_GetGPUDeviceProperties (::cave::gpuApi.SDL_GetGPUDeviceProperties_)
#define SDL_CreateGPUComputePipeline (::cave::gpuApi.SDL_CreateGPUComputePipeline_)
#define SDL_CreateGPUGraphicsPipeline (::cave::gpuApi.SDL_CreateGPUGraphicsPipeline_)
#define SDL_CreateGPUSampler (::cave::gpuApi.SDL_CreateGPUSampler_)
#define SDL_CreateGPUShader (::cave::gpuApi.SDL_CreateGPUShader_)
#define SDL_CreateGPUTexture (::cave::gpuApi.SDL_CreateGPUTexture_)
#define SDL_CreateGPUBuffer (::cave::gpuApi.SDL_CreateGPUBuffer_)
#define SDL_CreateGPUTransferBuffer (::cave::gpuApi.SDL_CreateGPUTransferBuffer_)
#define SDL_ReleaseGPUTexture (::cave::gpuApi.SDL_ReleaseGPUTexture_)
#define SDL_ReleaseGPUSampler (::cave::gpuApi.SDL_ReleaseGPUSampler_)
#define SDL_ReleaseGPUBuffer (::cave::gpuApi.SDL_ReleaseGPUBuffer_)
#define SDL_ReleaseGPUTransferBuffer (::cave::gpuApi.SDL_ReleaseGPUTransferBuffer_)
#define SDL_ReleaseGPUComputePipeline (::cave::gpuApi.SDL_ReleaseGPUComputePipeline_)
#define SDL_ReleaseGPUShader (::cave::gpuApi.SDL_ReleaseGPUShader_)
#define SDL_ReleaseGPUGraphicsPipeline (::cave::gpuApi.SDL_ReleaseGPUGraphicsPipeline_)
#define SDL_AcquireGPUCommandBuffer (::cave::gpuApi.SDL_AcquireGPUCommandBuffer_)
#define SDL_PushGPUVertexUniformData (::cave::gpuApi.SDL_PushGPUVertexUniformData_)
#define SDL_PushGPUFragmentUniformData (::cave::gpuApi.SDL_PushGPUFragmentUniformData_)
#define SDL_PushGPUComputeUniformData (::cave::gpuApi.SDL_PushGPUComputeUniformData_)
#define SDL_BeginGPURenderPass (::cave::gpuApi.SDL_BeginGPURenderPass_)
#define SDL_BindGPUGraphicsPipeline (::cave::gpuApi.SDL_BindGPUGraphicsPipeline_)
#define SDL_SetGPUViewport (::cave::gpuApi.SDL_SetGPUViewport_)
#define SDL_SetGPUScissor (::cave::gpuApi.SDL_SetGPUScissor_)
#define SDL_BindGPUVertexBuffers (::cave::gpuApi.SDL_BindGPUVertexBuffers_)
#define SDL_BindGPUIndexBuffer (::cave::gpuApi.SDL_BindGPUIndexBuffer_)
#define SDL_BindGPUVertexSamplers (::cave::gpuApi.SDL_BindGPUVertexSamplers_)
#define SDL_BindGPUVertexStorageBuffers (::cave::gpuApi.SDL_BindGPUVertexStorageBuffers_)
#define SDL_BindGPUFragmentSamplers (::cave::gpuApi.SDL_BindGPUFragmentSamplers_)
#define SDL_BindGPUFragmentStorageBuffers (::cave::gpuApi.SDL_BindGPUFragmentStorageBuffers_)
#define SDL_DrawGPUIndexedPrimitives (::cave::gpuApi.SDL_DrawGPUIndexedPrimitives_)
#define SDL_DrawGPUPrimitives (::cave::gpuApi.SDL_DrawGPUPrimitives_)
#define SDL_DrawGPUIndexedPrimitivesIndirect (::cave::gpuApi.SDL_DrawGPUIndexedPrimitivesIndirect_)
#define SDL_EndGPURenderPass (::cave::gpuApi.SDL_EndGPURenderPass_)
#define SDL_BeginGPUComputePass (::cave::gpuApi.SDL_BeginGPUComputePass_)
#define SDL_BindGPUComputePipeline (::cave::gpuApi.SDL_BindGPUComputePipeline_)
#define SDL_BindGPUComputeSamplers (::cave::gpuApi.SDL_BindGPUComputeSamplers_)
#define SDL_BindGPUComputeStorageBuffers (::cave::gpuApi.SDL_BindGPUComputeStorageBuffers_)
#define SDL_DispatchGPUCompute (::cave::gpuApi.SDL_DispatchGPUCompute_)
#define SDL_EndGPUComputePass (::cave::gpuApi.SDL_EndGPUComputePass_)
#define SDL_MapGPUTransferBuffer (::cave::gpuApi.SDL_MapGPUTransferBuffer_)
#define SDL_UnmapGPUTransferBuffer (::cave::gpuApi.SDL_UnmapGPUTransferBuffer_)
#define SDL_BeginGPUCopyPass (::cave::gpuApi.SDL_BeginGPUCopyPass_)
#define SDL_UploadToGPUTexture (::cave::gpuApi.SDL_UploadToGPUTexture_)
#define SDL_UploadToGPUBuffer (::cave::gpuApi.SDL_UploadToGPUBuffer_)
#define SDL_DownloadFromGPUTexture (::cave::gpuApi.SDL_DownloadFromGPUTexture_)
#define SDL_DownloadFromGPUBuffer (::cave::gpuApi.SDL_DownloadFromGPUBuffer_)
#define SDL_EndGPUCopyPass (::cave::gpuApi.SDL_EndGPUCopyPass_)
#define SDL_GenerateMipmapsForGPUTexture (::cave::gpuApi.SDL_GenerateMipmapsForGPUTexture_)
#define SDL_BlitGPUTexture (::cave::gpuApi.SDL_BlitGPUTexture_)
#define SDL_WindowSupportsGPUPresentMode (::cave::gpuApi.SDL_WindowSupportsGPUPresentMode_)
#define SDL_ClaimWindowForGPUDevice (::cave::gpuApi.SDL_ClaimWindowForGPUDevice_)
#define SDL_ReleaseWindowFromGPUDevice (::cave::gpuApi.SDL_ReleaseWindowFromGPUDevice_)
#define SDL_SetGPUSwapchainParameters (::cave::gpuApi.SDL_SetGPUSwapchainParameters_)
#define SDL_GetGPUSwapchainTextureFormat (::cave::gpuApi.SDL_GetGPUSwapchainTextureFormat_)
#define SDL_AcquireGPUSwapchainTexture (::cave::gpuApi.SDL_AcquireGPUSwapchainTexture_)
#define SDL_WaitAndAcquireGPUSwapchainTexture (::cave::gpuApi.SDL_WaitAndAcquireGPUSwapchainTexture_)
#define SDL_SubmitGPUCommandBuffer (::cave::gpuApi.SDL_SubmitGPUCommandBuffer_)
#define SDL_SubmitGPUCommandBufferAndAcquireFence (::cave::gpuApi.SDL_SubmitGPUCommandBufferAndAcquireFence_)
#define SDL_CancelGPUCommandBuffer (::cave::gpuApi.SDL_CancelGPUCommandBuffer_)
#define SDL_WaitForGPUIdle (::cave::gpuApi.SDL_WaitForGPUIdle_)
#define SDL_WaitForGPUFences (::cave::gpuApi.SDL_WaitForGPUFences_)
#define SDL_ReleaseGPUFence (::cave::gpuApi.SDL_ReleaseGPUFence_)
#define SDL_GPUTextureSupportsFormat (::cave::gpuApi.SDL_GPUTextureSupportsFormat_)
#endif
