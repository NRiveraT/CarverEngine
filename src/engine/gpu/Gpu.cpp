#include "Gpu.h"
#include <engine/scene/Skeleton.h>
#include <engine/scene/Model.h>
#include "StaticLayout.h"
#include "RangeHeap.h"
#include "ClusterLod.h"

#include <engine/core/Files.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>

namespace cave {

bool Gpu::SetVSync(bool vsync)
{
  SDL_GPUPresentMode present = SDL_GPU_PRESENTMODE_VSYNC;
  if (!vsync) {  // for measuring frame cost
    if (SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_IMMEDIATE)) present = SDL_GPU_PRESENTMODE_IMMEDIATE;
    else if (SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_MAILBOX)) present = SDL_GPU_PRESENTMODE_MAILBOX;
  }
  if (!vsync && present == SDL_GPU_PRESENTMODE_VSYNC) return false;
  if (!SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, present)) return false;
  vsync_=vsync;
  SDL_Log("Presentation mode: %s",present==SDL_GPU_PRESENTMODE_VSYNC ? "vsync" :
          present==SDL_GPU_PRESENTMODE_MAILBOX ? "mailbox" : "immediate");
  return true;
}

bool Gpu::Init(SDL_Window* window, bool debug, bool vsync)
{
  window_ = window;
  device_ = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, debug, nullptr);
  if (!device_) {
    SDL_Log("SDL_CreateGPUDevice failed: %s", SDL_GetError());
    return false;
  }
  SDL_Log("GPU driver: %s (%s)", SDL_GetGPUDeviceDriver(device_),
          SelectedGpuBackend()==GpuBackend::Vulkan ? "Carver backend" : "SDL backend");
#ifdef SDL_PROP_GPU_DEVICE_NAME_STRING
  SDL_Log("GPU adapter: %s", SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device_),
                                                  SDL_PROP_GPU_DEVICE_NAME_STRING,"unknown"));
#endif
  if (!SDL_ClaimWindowForGPUDevice(device_, window_)) {
    SDL_Log("SDL_ClaimWindowForGPUDevice failed: %s", SDL_GetError());
    SDL_DestroyGPUDevice(device_);
    device_ = nullptr;
    return false;
  }
  if (!SetVSync(vsync) && !vsync)
    SDL_Log("VSync off unavailable on this display. Using synchronized presentation.");
  swapchainFormat_ = SDL_GetGPUSwapchainTextureFormat(device_, window_);

  depthFormat_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
  if (!SDL_GPUTextureSupportsFormat(device_, depthFormat_, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
    depthFormat_ = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
  if (!SDL_GPUTextureSupportsFormat(device_, depthFormat_, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
    return SDL_SetError("No supported scene depth format");

  shaderDir_ = std::string(SDL_GetBasePath()) + "shaders/";
  return true;
}

void Gpu::Shutdown()
{
  if (device_) {
    SDL_WaitForGPUIdle(device_);
    DestroyMesh(previewMesh_);
    if (previewPipeline_) SDL_ReleaseGPUGraphicsPipeline(device_,previewPipeline_);
    if (previewColor_) SDL_ReleaseGPUTexture(device_,previewColor_);
    if (previewDepth_) SDL_ReleaseGPUTexture(device_,previewDepth_);
    previewPipeline_=nullptr;
    previewColor_=previewDepth_=nullptr;
    previewRevision_.clear();
    previewFailed_=false;
    if (skinPipeline_) SDL_ReleaseGPUComputePipeline(device_,skinPipeline_);
    skinPipeline_=nullptr;
    skinAttempted_=false;
    SDL_ReleaseWindowFromGPUDevice(device_, window_);
    SDL_DestroyGPUDevice(device_);
  }
  device_ = nullptr;
}

SDL_GPUShader* Gpu::LoadShader(const std::string& name, SDL_GPUShaderStage stage, const ShaderResources& res)
{
  if (res.samplers>16 || res.storageTextures>8 || res.storageBuffers>8 || res.uniformBuffers>4) {
    SDL_Log("Shader exceeds SDL stage binding limits: %s",name.c_str());
    return nullptr;
  }
  const bool vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
  const std::string path = shaderDir_ + name + (vertex ? ".vert.spv" : ".frag.spv");
  auto code = ReadBinaryFile(path);
  if (!code) {
    SDL_Log("Shader not found: %s", path.c_str());
    return nullptr;
  }
  SDL_GPUShaderCreateInfo info{};
  info.code = code->data();
  info.code_size = code->size();
  info.entrypoint = vertex ? "VSMain" : "PSMain";
  info.format = SDL_GPU_SHADERFORMAT_SPIRV;
  info.stage = stage;
  info.num_samplers = res.samplers;
  info.num_storage_textures = res.storageTextures;
  info.num_storage_buffers = res.storageBuffers;
  info.num_uniform_buffers = res.uniformBuffers;
  if (res.textureTable) {
    info.props = SDL_CreateProperties();
    SDL_SetBooleanProperty(info.props, textureTableProperty, true);
  }
  SDL_GPUShader* shader = SDL_CreateGPUShader(device_, &info);
  if (info.props) SDL_DestroyProperties(info.props);
  if (!shader) SDL_Log("SDL_CreateGPUShader(%s) failed: %s", path.c_str(), SDL_GetError());
  return shader;
}

SDL_GPUBuffer* Gpu::CreateBuffer(SDL_GPUBufferUsageFlags usage, uint32_t size)
{
  SDL_GPUBufferCreateInfo info{};
  info.usage = usage;
  info.size = std::max<uint32_t>(size, 16);
  if (!memory.Allow(info.size)) return nullptr;
  auto* buffer = SDL_CreateGPUBuffer(device_, &info);
  if (buffer) {
    ++memory.liveBuffers;
    ++memory.buffersCreated;
  }
  return buffer;
}

void Gpu::ReleaseBuffer(SDL_GPUBuffer* buffer)
{
  if (!buffer) return;
  SDL_ReleaseGPUBuffer(device_, buffer);
  --memory.liveBuffers;
}

GpuMesh Gpu::CreateMesh(const MeshData& mesh)
{
  return CreateMeshes({&mesh}).front();
}
// Only meshes uploaded together can share storage. A surviving chunk may
// retain its neighbours' bytes, so cap all shared pages together at 8 MiB.
struct MeshPage {
  Gpu* gpu;
  size_t* live;
  uint32_t bytes;
  SDL_GPUBuffer *vertices=nullptr,*indices=nullptr;
  RangeHeap freeVertices,freeIndices; // pool blocks only
  MeshPage(Gpu& owner,size_t& counter,uint32_t size)
    :gpu(&owner),live(&counter),bytes(size) {counter+=size;}
  ~MeshPage() {
    if (vertices) gpu->ReleaseBuffer(vertices);
    if (indices) gpu->ReleaseBuffer(indices);
    *live-=bytes;
  }
};

struct MeshSlice {
  std::shared_ptr<MeshPage> page;
  uint32_t vertex=0,vertices=0,index=0,indices=0;
  ~MeshSlice() {
    page->freeVertices.Give(vertex,vertices);
    page->freeIndices.Give(index,indices);
  }
};

// A freed range can be written again at once. Uploads run on the graphics
// queue behind a barrier, after every earlier frame has read the old data.
std::shared_ptr<MeshSlice> Gpu::TakeSlice(uint32_t vertices,uint32_t indices,uint32_t batchVertices,uint32_t batchIndices)
{
  const auto take=[&](const std::shared_ptr<MeshPage>& page)->std::shared_ptr<MeshSlice> {
    const auto v=page->freeVertices.Take(vertices);
    if (!v) return nullptr;
    const auto i=page->freeIndices.Take(indices);
    if (!i) {page->freeVertices.Give(*v,vertices); return nullptr;}
    auto slice=std::make_shared<MeshSlice>();
    slice->page=page;
    slice->vertex=*v; slice->vertices=vertices;
    slice->index=*i; slice->indices=indices;
    return slice;
  };
  std::erase_if(pool_,[](auto& block) {return block.expired();});
  for (const auto& block:pool_) if (auto slice=take(block.lock())) return slice;
  // One block for the rest of this batch, or a small one for later edits.
  constexpr uint32_t vertexBlock=32*1024,indexBlock=128*1024;
  for (bool batch:{true,false}) {
    const uint64_t v=std::max(batch ? batchVertices : vertices,vertexBlock);
    const uint64_t t=std::max(batch ? batchIndices : indices,indexBlock);
    const uint64_t bytes=v*sizeof(Vertex)+t*sizeof(uint32_t);
    // Vertex addresses must stay below the bias in SceneTable::TerrainCode.
    if (v>MeshPoolVertices || !memory.FitsOptional(bytes+8*MemoryBudget::MiB)) continue;
    auto page=std::make_shared<MeshPage>(*this,poolBytes_,uint32_t(bytes));
    page->vertices=CreateBuffer(SDL_GPU_BUFFERUSAGE_VERTEX,uint32_t(v*sizeof(Vertex)));
    page->indices=CreateBuffer(SDL_GPU_BUFFERUSAGE_INDEX,uint32_t(t*sizeof(uint32_t)));
    if (!page->vertices || !page->indices) return nullptr;
    page->freeVertices=RangeHeap(uint32_t(v));
    page->freeIndices=RangeHeap(uint32_t(t));
    pool_.push_back(page);
    return take(page);
  }
  return nullptr;
}

std::vector<GpuMesh> Gpu::CreateMeshes(const std::vector<const MeshData*>& meshes,bool packStatic,const std::vector<uint8_t>& privateIndices,
                                       std::span<const ClusterLod> imports, std::span<const Object* const> brushes,bool pooled)
{
  std::vector<GpuMesh> out(meshes.size());
  if (uploadFailed_) return out;
  uint32_t total = 0;
  // Rigid imports own private buffers. Stage only the suffix, without a
  // second copy of the source vertex stream or a second transfer buffer.
  const auto suffix=[&](size_t i)->size_t {
    return !packStatic && imports.size()==meshes.size() ? imports[i].extra.size() : 0;
  };
  for (size_t i=0;i<meshes.size();++i) {
    const auto* mesh=meshes[i];
    const auto bytes = mesh->vertices.size() * sizeof(Vertex) + (mesh->indices.size()+suffix(i))*sizeof(uint32_t);
    if (bytes > UINT32_MAX - total) {
      SDL_SetError("Mesh upload exceeds the transfer buffer size limit");
      uploadFailed_ = true;
      return out;
    }
    total += static_cast<uint32_t>(bytes);
  }
  if (total == 0) return out;

  StaticLayout layout(meshes,packStatic && !pooled,packedBytes_,privateIndices);
  SDL_GPUTransferBufferCreateInfo tinfo{};
  tinfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  tinfo.size = total;
  if (!memory.Allow(total)) {
    uploadFailed_ = true;
    return out;
  }
  SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device_, &tinfo);
  auto fail = [&] {
    uploadFailed_ = true;
    if (transfer) SDL_ReleaseGPUTransferBuffer(device_, transfer);
    for (auto& mesh : out) DestroyMesh(mesh);
    return std::move(out);
  };
  if (!transfer) return fail();
  if (pooled) {
    // Anything the pool cannot hold falls back to private buffers.
    const auto fits=[&](size_t i) {
      return !meshes[i]->vertices.empty() && !meshes[i]->indices.empty() && (meshes[i]->indices.size()+suffix(i))%3==0;
    };
    uint32_t vertices=0,indices=0;
    for (size_t i=0;i<meshes.size();++i) if (fits(i)) {
      vertices+=uint32_t(meshes[i]->vertices.size());
      indices+=uint32_t(meshes[i]->indices.size()+suffix(i));
    }
    for (size_t i=0;i<meshes.size();++i) if (fits(i)) {
      const auto v=uint32_t(meshes[i]->vertices.size()),t=uint32_t(meshes[i]->indices.size()+suffix(i));
      out[i].slice=TakeSlice(v,t,vertices,indices);
      vertices-=v;
      indices-=t;
    }
  }
  // Copy every mesh into the transfer buffer, then record the uploads.
  auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, transfer, false));
  if (!mapped) return fail();
  std::vector<uint32_t> offsets(meshes.size(), 0);
  uint32_t offset = 0;
  for (size_t i = 0; i < meshes.size(); ++i) {
    const MeshData& mesh = *meshes[i];
    if (mesh.indices.empty()) continue;
    const uint32_t vbytes = static_cast<uint32_t>(mesh.vertices.size() * sizeof(Vertex));
    const uint32_t ibytes = static_cast<uint32_t>(mesh.indices.size() * sizeof(uint32_t));
    if (brushes.size()==meshes.size() && brushes[i])
      CopyBrushVertices(mapped+offset, mesh, *brushes[i]);
    else std::memcpy(mapped + offset, mesh.vertices.data(), vbytes);
    auto* dst=reinterpret_cast<uint32_t*>(mapped+offset+vbytes);
    if (const auto& slice=out[i].slice) {
      const auto rebase=[&](std::span<const uint32_t> from) {
        for (auto index:from) {
          if (index>=mesh.vertices.size()) return false;
          *dst++=index+slice->vertex;
        }
        return true;
      };
      if (!rebase(mesh.indices) || (suffix(i) && !rebase(imports[i].extra))) {
        SDL_UnmapGPUTransferBuffer(device_,transfer);
        SDL_SetError("Pooled index exceeds source mesh bounds");
        return fail();
      }
    }
    else if (!layout.parts[i].vSize) std::memcpy(dst,mesh.indices.data(),ibytes);
    else if (!layout.Rebase(i,mesh,dst)) {
      SDL_UnmapGPUTransferBuffer(device_,transfer);
      SDL_SetError("Static index exceeds source mesh bounds");
      return fail();
    }
    if(suffix(i) && !out[i].slice) std::memcpy(dst+mesh.indices.size(),imports[i].extra.data(),suffix(i)*4);
    offsets[i] = offset;
    offset += vbytes + ibytes + uint32_t(suffix(i)*4);
  }
  SDL_UnmapGPUTransferBuffer(device_, transfer);

  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
  if (!cmd) return fail();
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  if (!copy) {
    SDL_CancelGPUCommandBuffer(cmd);
    return fail();
  }
  for (size_t position=0;position<layout.order.size();++position) {
    const size_t i=layout.order[position];
    const MeshData& mesh = *meshes[i];
    if (mesh.indices.empty()) continue;
    GpuMesh& m = out[i];
    const uint32_t vbytes = static_cast<uint32_t>(mesh.vertices.size() * sizeof(Vertex));
    const uint32_t ibytes = static_cast<uint32_t>((mesh.indices.size()+suffix(i))*sizeof(uint32_t));
    auto part=layout.parts[i];
    if (m.slice) {
      part.vStart=m.slice->vertex*uint32_t(sizeof(Vertex));
      part.iStart=m.slice->index*uint32_t(sizeof(uint32_t));
    }
    m.pageVertexFirst=part.vStart/sizeof(Vertex);
    m.vertexCount=uint32_t(mesh.vertices.size());
    if (m.slice) {
      m.page=m.slice->page;
      m.vertexBuffer=m.page->vertices;
      m.indexBuffer=m.page->indices;
      m.pageFirst=m.slice->index;
    } else if (part.vSize) {
      if (!part.vStart) {
        m.page=std::make_shared<MeshPage>(*this,packedBytes_,part.vSize+part.iSize);
        m.page->vertices=CreateBuffer(SDL_GPU_BUFFERUSAGE_VERTEX,part.vSize);
        m.page->indices=CreateBuffer(SDL_GPU_BUFFERUSAGE_INDEX,part.iSize);
      } else m.page=out[layout.order[position-1]].page;
      m.vertexBuffer=m.page->vertices;
      m.indexBuffer=m.page->indices;
      m.pageFirst=part.iStart/sizeof(uint32_t);
    } else {
      m.vertexBuffer = CreateBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, vbytes);
      m.indexBuffer = CreateBuffer(SDL_GPU_BUFFERUSAGE_INDEX, ibytes);
    }
    if (!m.vertexBuffer || !m.indexBuffer) {
      SDL_EndGPUCopyPass(copy);
      SDL_CancelGPUCommandBuffer(cmd);
      return fail();
    }
    static uint64_t revision=0; // uploads run on the render thread
    m.shadowRevision=++revision;
    m.occluders.Build(mesh);
    m.indexCount = static_cast<uint32_t>(mesh.indices.size());
    SDL_GPUTransferBufferLocation vsrc{transfer, offsets[i]}, isrc{transfer, offsets[i] + vbytes};
    SDL_GPUBufferRegion vdst{m.vertexBuffer, part.vStart, vbytes}, idst{m.indexBuffer, part.iStart, ibytes};
    SDL_UploadToGPUBuffer(copy, &vsrc, &vdst, false);
    SDL_UploadToGPUBuffer(copy, &isrc, &idst, false);
    m.boundsMin = glm::vec3(1e30f);
    m.boundsMax = glm::vec3(-1e30f);
    for (const Vertex& v : mesh.vertices) {
      m.boundsMin = glm::min(m.boundsMin, v.position);
      m.boundsMax = glm::max(m.boundsMax, v.position);
    }
  }
  SDL_EndGPUCopyPass(copy);
  if (!SDL_SubmitGPUCommandBuffer(cmd)) return fail();
  SDL_ReleaseGPUTransferBuffer(device_, transfer);
  return out;
}

// Animated meshes own private buffers. Preserve topology and cycle only
// the vertex stream so a pending frame can finish using its old pose.
#include "SkinCompute.inl"
#include "PosePreview.inl"

bool Gpu::UpdateSkin(GpuMesh& mesh,const std::vector<Vertex>& vertices)
{
  if (mesh.page || !mesh.vertexBuffer || vertices.empty() || vertices.size()>160000 || uploadFailed_) return false;
  const auto bytes=uint32_t(vertices.size()*sizeof(Vertex));
  if (!memory.FitsOptional(3ull*bytes+8*1024*1024)) return false;
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size=bytes;
  auto* staging=SDL_CreateGPUTransferBuffer(device_,&info);
  if (!staging) return false;
  auto* mapped=SDL_MapGPUTransferBuffer(device_,staging,false);
  if (!mapped) { SDL_ReleaseGPUTransferBuffer(device_,staging); return false; }
  std::memcpy(mapped,vertices.data(),bytes);
  SDL_UnmapGPUTransferBuffer(device_,staging);
  auto* cmd=SDL_AcquireGPUCommandBuffer(device_);
  auto* copy=cmd ? SDL_BeginGPUCopyPass(cmd) : nullptr;
  if (!copy) {
    if (cmd) SDL_CancelGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device_,staging);
    return false;
  }
  SDL_GPUTransferBufferLocation src{staging,0};
  SDL_GPUBufferRegion dst{mesh.vertexBuffer,0,bytes};
  SDL_UploadToGPUBuffer(copy,&src,&dst,true);
  SDL_EndGPUCopyPass(copy);
  bool ok=SDL_SubmitGPUCommandBuffer(cmd);
  SDL_ReleaseGPUTransferBuffer(device_,staging);
  if (!ok) { uploadFailed_=true; return false; }
  mesh.boundsMin=mesh.boundsMax=vertices.front().position;
  for (const auto& v:vertices) {
    mesh.boundsMin=glm::min(mesh.boundsMin,v.position);
    mesh.boundsMax=glm::max(mesh.boundsMax,v.position);
  }
  mesh.occluders={};
  static uint64_t revision=uint64_t(1)<<63;
  mesh.shadowRevision=++revision;
  return true;
}

void Gpu::DestroyMesh(GpuMesh& mesh)
{
  if (mesh.page) {mesh={}; return;}
  if (mesh.skinSource) ReleaseBuffer(mesh.skinSource);
  if (mesh.skinPalette) ReleaseBuffer(mesh.skinPalette);
  if (mesh.skinPrevious) ReleaseBuffer(mesh.skinPrevious);
  if (mesh.skinPreviousPalette) ReleaseBuffer(mesh.skinPreviousPalette);
  skinBytes_-=mesh.skinBytes;
  if (mesh.vertexBuffer) ReleaseBuffer(mesh.vertexBuffer);
  if (mesh.indexBuffer) ReleaseBuffer(mesh.indexBuffer);
  mesh = {};
}

}  // namespace cave
