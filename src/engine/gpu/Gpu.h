#pragma once
// Thin helpers over SDL3 GPU. SDL GPU already is the abstraction; this only
// removes repetition (shader loading, buffer upload, mesh creation).

#include <engine/scene/MeshData.h>
#include "MemoryBudget.h"
#include "Visibility.h"

#include <SDL3/SDL_gpu.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct SDL_Window;

namespace cave {

struct MeshPage;
struct ClusterRange;
struct GpuMesh {
  // Offsets are in indices. Bounds and face samples stay mesh-local.
  std::shared_ptr<MeshPage> page;
  uint32_t pageFirst=0;
  std::shared_ptr<const std::vector<ClusterRange>> clusters;
  SDL_GPUBuffer* vertexBuffer = nullptr;
  SDL_GPUBuffer* indexBuffer = nullptr;
  uint32_t indexCount = 0;
  uint64_t shadowRevision=0;
  FaceSamples occluders;
  glm::vec3 boundsMin{0.0f}, boundsMax{0.0f};
};

// Resources a shader stage uses; SDL needs the counts at creation.
struct ShaderResources {
  uint32_t samplers = 0;
  uint32_t storageTextures = 0;
  uint32_t storageBuffers = 0;
  uint32_t uniformBuffers = 0;
};

class Gpu {
public:
  MemoryBudget memory;
  void ReleaseBuffer(SDL_GPUBuffer* buffer);
  bool SetVSync(bool vsync);
  bool Init(SDL_Window* window, bool debug, bool vsync = true);
  void Shutdown();

  SDL_GPUDevice* Device() const { return device_; }
  SDL_Window* Window() const { return window_; }
  SDL_GPUTextureFormat SwapchainFormat() const { return swapchainFormat_; }
  SDL_GPUTextureFormat DepthFormat() const { return depthFormat_; }

  // Loads bin/shaders/<name>.<vert|frag>.spv (compiled from shaders/<name>.hlsl).
  SDL_GPUShader* LoadShader(const std::string& name, SDL_GPUShaderStage stage, const ShaderResources& res);

  SDL_GPUBuffer* CreateBuffer(SDL_GPUBufferUsageFlags usage, uint32_t size);
  bool UploadFailed() const { return uploadFailed_; }

  GpuMesh CreateMesh(const MeshData& mesh);
  // Many meshes in one transfer buffer, one copy pass and one submit.
  std::vector<GpuMesh> CreateMeshes(const std::vector<const MeshData*>& meshes,bool packStatic=false,const std::vector<uint8_t>& privateIndices={});
  void DestroyMesh(GpuMesh& mesh);

private:
  size_t packedBytes_=0;
  bool uploadFailed_ = false;
  SDL_GPUDevice* device_ = nullptr;
  SDL_Window* window_ = nullptr;
  SDL_GPUTextureFormat swapchainFormat_ = SDL_GPU_TEXTUREFORMAT_INVALID;
  SDL_GPUTextureFormat depthFormat_ = SDL_GPU_TEXTUREFORMAT_INVALID;
  std::string shaderDir_;
};

}  // namespace cave
