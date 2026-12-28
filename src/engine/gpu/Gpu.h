#pragma once
// Thin helpers over SDL3 GPU. SDL GPU already is the abstraction; this only
// removes repetition (shader loading, buffer upload, mesh creation).

#include <engine/scene/MeshData.h>
#include <engine/scene/SkinLevels.h>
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

class Gpu;
struct ModelAsset;
// Largest vertex address in a shared mesh buffer.
constexpr uint32_t MeshPoolVertices=1u<<24;
struct MeshPage;
struct MeshSlice;
struct ClusterSet;
// The points of a body as it was made, with bones and weights, for the compute pass that bends it. Every person who
// has this body reads the same ones.
struct SkinPoints {
  Gpu* gpu=nullptr;
  SDL_GPUBuffer* buffer=nullptr;
  uint32_t vertices=0;
  size_t bytes=0;
  ~SkinPoints();
};
struct GpuMesh {
  // Offsets are in indices. Bounds and face samples stay mesh-local.
  std::shared_ptr<MeshPage> page;
  std::shared_ptr<MeshSlice> slice; // returns pooled space with the last copy
  uint32_t pageFirst=0;
  uint32_t pageVertexFirst=0,vertexCount=0;
  std::shared_ptr<const ClusterSet> clusters; // see ClusterTree.h
  SDL_GPUBuffer* vertexBuffer = nullptr;
  SDL_GPUBuffer* indexBuffer = nullptr;
  uint32_t indexCount = 0;
  // A body that bends lies in a page of bodies. The points of the frame before stand at the same places of another
  // buffer, valid when skinFrame is the current frame.
  std::shared_ptr<const SkinPoints> skin;
  SDL_GPUBuffer* skinPrevious=nullptr;
  uint64_t skinFrame=UINT64_MAX;
  std::vector<glm::mat4> skinPose;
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
  // Bodies that bend. LoadSkin once for a body and each of its simpler copies, PlaceSkin for every person, Bend when
  // the pose changes, and BendAll once before the frame is drawn: all bodies in one upload and one compute pass.
  // Each of them says no only where memory is short.
  std::shared_ptr<const SkinPoints> LoadSkin(std::span<const Vertex> points,std::span<const Skeleton::Influence> influences);
  GpuMesh PlaceSkin(std::shared_ptr<const SkinPoints> skin,std::span<const uint32_t> indices);
  bool Bend(GpuMesh& mesh,const Skeleton& rig,std::span<const JointBox> boxes,const std::vector<glm::mat4>& palette);
  bool BendAll();
  struct SkinStats {unsigned bodies=0,points=0; size_t bytes=0;} skins; // bent in this frame, memory of all
  GpuMesh CreateMesh(const MeshData& mesh);
  // Pooled meshes share a few large buffers, so one indirect call can draw many
  // of them. Never pool a mesh whose vertices change after upload.
  // Many meshes in one transfer buffer, one copy pass and one submit.
  // "extra" holds more indices for every mesh, behind its own. Clusters name them. They need
  // pooled meshes or ones that are not packed.
  std::vector<GpuMesh> CreateMeshes(const std::vector<const MeshData*>& meshes,bool packStatic=false,
                                    std::span<const std::span<const uint32_t>> extra={}, std::span<const Object* const> brushes={},bool pooled=false);
  void DestroyMesh(GpuMesh& mesh);

private:
  std::shared_ptr<MeshSlice> TakeSlice(uint32_t vertices,uint32_t indices,uint32_t batchVertices,uint32_t batchIndices,bool bends=false);
  std::vector<std::weak_ptr<MeshPage>> pool_;
  size_t poolBytes_=0;
  SDL_GPUGraphicsPipeline* previewPipeline_=nullptr;
  SDL_GPUTexture *previewColor_=nullptr,*previewDepth_=nullptr;
  GpuMesh previewMesh_;
  std::vector<JointBox> previewBoxes_;
  std::string previewRevision_;
  int previewFrame_=-1;
  bool previewFailed_=false;
  SDL_GPUComputePipeline* skinPipeline_=nullptr;
  bool skinAttempted_=false;
  std::vector<std::weak_ptr<MeshPage>> skinPool_;
  struct Bending {std::shared_ptr<MeshPage> page; std::shared_ptr<const SkinPoints> skin; uint32_t vertex=0,bone=0,bones=0; float scale=1; bool previous=false;};
  struct Placing {std::shared_ptr<MeshPage> page; uint32_t index=0,first=0,count=0;};
  std::vector<Bending> bending_;
  std::vector<Placing> placing_;
  std::vector<glm::mat4> palettes_;
  std::vector<uint32_t> placed_;
  SDL_GPUBuffer* paletteBuffer_=nullptr;
  SDL_GPUTransferBuffer* skinStaging_=nullptr;
  uint32_t paletteBytes_=0,skinStagingBytes_=0;
  bool SkinReady();
  bool SkinUpload(uint32_t bytes);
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
