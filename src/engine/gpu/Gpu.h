#pragma once
// Thin helpers over SDL3 GPU. SDL GPU already is the abstraction; this only
// removes repetition (shader loading, buffer upload, mesh creation).

#include <engine/scene/MeshData.h>
#include "MemoryBudget.h"
#include "Visibility.h"

#include "GpuApi.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct SDL_Window;

namespace cave {

struct ModelAsset;
// Largest vertex address in a shared mesh buffer.
constexpr uint32_t MeshPoolVertices=1u<<24;
struct MeshPage;
struct MeshSlice;
struct ClusterRange;
struct ClusterLod;
struct GpuMesh {
  // Offsets are in indices. Bounds and face samples stay mesh-local.
  std::shared_ptr<MeshPage> page;
  std::shared_ptr<MeshSlice> slice; // returns pooled space with the last copy
  uint32_t pageFirst=0;
  uint32_t pageVertexFirst=0,vertexCount=0;
  std::shared_ptr<const std::vector<ClusterRange>> clusters;
  SDL_GPUBuffer* vertexBuffer = nullptr;
  SDL_GPUBuffer* indexBuffer = nullptr;
  uint32_t indexCount = 0;
  SDL_GPUBuffer *skinSource=nullptr,*skinPalette=nullptr;
  // Last frame's vertices, valid when skinFrame is the current frame.
  SDL_GPUBuffer *skinPrevious=nullptr,*skinPreviousPalette=nullptr;
  uint64_t skinFrame=UINT64_MAX;
  std::vector<glm::mat4> skinPose;
  uint32_t skinBytes=0,skinCount=0,skinBones=0;
  float skinRadius=0;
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
  bool textureTable = false; // GpuApi::SetTableTexture
};

class Gpu {
public:
  MemoryBudget memory;
  uint64_t frame=0;     // rendered frames
  bool keepPoses=false; // the renderer wants last frame's vertices for motion
  void ReleaseBuffer(SDL_GPUBuffer* buffer);
  bool SetVSync(bool vsync);
  bool VSync() const {return vsync_;}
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

  SDL_GPUTexture* PosePreview(int frame,const ModelAsset&,const std::vector<glm::mat4>&,
                              glm::mat4 vp,glm::mat4 normal,glm::vec4 tint);
  bool DispatchSkin(GpuMesh&,const Skeleton&,const std::vector<glm::mat4>&);
  bool UpdateSkin(GpuMesh& mesh,const std::vector<Vertex>& vertices);
  GpuMesh CreateMesh(const MeshData& mesh);
  // Pooled meshes share a few large buffers, so one indirect call can draw many
  // of them. Never pool a mesh whose vertices change after upload.
  // Many meshes in one transfer buffer, one copy pass and one submit.
  std::vector<GpuMesh> CreateMeshes(const std::vector<const MeshData*>& meshes,bool packStatic=false,const std::vector<uint8_t>& privateIndices={},
                                    std::span<const ClusterLod> imports={}, std::span<const Object* const> brushes={},bool pooled=false);
  void DestroyMesh(GpuMesh& mesh);

private:
  std::shared_ptr<MeshSlice> TakeSlice(uint32_t vertices,uint32_t indices,uint32_t batchVertices,uint32_t batchIndices);
  std::vector<std::weak_ptr<MeshPage>> pool_;
  size_t poolBytes_=0;
  SDL_GPUGraphicsPipeline* previewPipeline_=nullptr;
  SDL_GPUTexture *previewColor_=nullptr,*previewDepth_=nullptr;
  GpuMesh previewMesh_;
  std::string previewRevision_;
  int previewFrame_=-1;
  bool previewFailed_=false;
  SDL_GPUComputePipeline* skinPipeline_=nullptr;
  bool skinAttempted_=false;
  size_t skinBytes_=0;
  size_t packedBytes_=0;
  bool uploadFailed_ = false;
  SDL_GPUDevice* device_ = nullptr;
  bool vsync_=true;
  SDL_Window* window_ = nullptr;
  SDL_GPUTextureFormat swapchainFormat_ = SDL_GPU_TEXTUREFORMAT_INVALID;
  SDL_GPUTextureFormat depthFormat_ = SDL_GPU_TEXTUREFORMAT_INVALID;
  std::string shaderDir_;
};

}  // namespace cave
