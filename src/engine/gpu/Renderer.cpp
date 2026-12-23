#include "Renderer.h"
#include <bit>
#include <cfloat>
#include "FogGrid.h"
#include "ForwardGrid.h"
#include "LightBudget.h"
#include "ClusterLod.h"
#include "../../../shaders/tile_depth.hlsli"
#include "DrawBatch.h"
#include "RockShell.h"
#include "TerrainRefinement.h"
#include "ShadowChanges.h"
#include <engine/core/Files.h>

#include <engine/gpu/Frustum.h>
#include <engine/gpu/LocalShadows.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>
#include <imgui_impl_sdlgpu3.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <thread>
#include <tuple>
#include <cmath>
#include <cstring>
#include <fstream>

namespace cave {

constexpr uint32_t kMaxLights = 256;

struct MeshBinding {
  const GpuMesh* last=nullptr;
  SDL_GPUBuffer *vertices=nullptr,*indices=nullptr;
  void Bind(SDL_GPURenderPass* pass,const GpuMesh* mesh) {
    // Pooled meshes share buffers. Callers clear last after a pipeline change.
    if (last && vertices==mesh->vertexBuffer && indices==mesh->indexBuffer) return;
    SDL_GPUBufferBinding vb{mesh->vertexBuffer,0},ib{mesh->indexBuffer,0};
    SDL_BindGPUVertexBuffers(pass,0,&vb,1);
    SDL_BindGPUIndexBuffer(pass,&ib,SDL_GPU_INDEXELEMENTSIZE_32BIT);
    last=mesh;
    vertices=mesh->vertexBuffer;
    indices=mesh->indexBuffer;
  }
};
#include "DrivenScene.inl"
#include "FogPass.inl"
#include "CloudPass.inl"
#include "StreamDetail.inl"
#include "TerrainDetail.inl"

// ---------------------------------------------------------------------------
// Camera
// ---------------------------------------------------------------------------
glm::vec3 Camera::Eye() const
{
  if (!Orthographic()) return position;
  // In an orthographic projection the near plane doubles as the section
  // plane. This also gives picking rays exactly the visible depth interval.
  return orthoCenter + Forward() * (sectionEnabled ? sectionOffset : -.5f*farZ);
}

glm::vec3 Camera::Forward() const
{
  if (projectionMode==CameraView::Top) return {0,-1,0};
  if (projectionMode==CameraView::Front) return {0,0,-1};
  if (projectionMode==CameraView::Side) return {-1,0,0};
  const float yaw = glm::radians(yawDeg), pitch = glm::radians(pitchDeg);
  return {-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
}

glm::vec3 Camera::Right() const
{
  if (projectionMode==CameraView::Side) return {0,0,-1};
  if (Orthographic()) return {1,0,0};
  const float yaw = glm::radians(yawDeg);
  return {std::cos(yaw), 0.0f, -std::sin(yaw)};
}

glm::vec3 Camera::Up() const
{
  return glm::cross(Right(),Forward());
}

glm::mat4 Camera::View() const
{
  if (Orthographic()) {
    const glm::vec3 eye=Eye();
    return glm::lookAtRH(eye,eye+Forward(),Up());
  }
  return glm::lookAtRH(position, position + Forward(), glm::vec3(0, 1, 0));
}

glm::mat4 Camera::Projection(float aspect) const
{
  if (Orthographic()) {
    const float y=.5f*orthoHeight, x=y*aspect;
    return glm::orthoRH_ZO(-x,x,-y,y,farZ,0.f);
  }
  return glm::perspectiveRH_ZO(glm::radians(fovDeg), aspect, farZ, nearZ);  // swapped: reverse-Z
}

glm::vec3 SunDirection(const SunSky& sun)
{
  const float az = glm::radians(sun.azimuthDeg), el = glm::radians(sun.elevationDeg);
  return glm::normalize(glm::vec3(std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)));
}

// ---------------------------------------------------------------------------
// Pipelines
// ---------------------------------------------------------------------------
namespace {

SDL_GPUColorTargetDescription ColorTarget(SDL_GPUTextureFormat format, bool alphaBlend)
{
  SDL_GPUColorTargetDescription d{};
  d.format = format;
  if (alphaBlend) {
    d.blend_state.enable_blend = true;
    d.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    d.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    d.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    d.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
  }
  return d;
}

}  // namespace

// The surface pipelines. A cold driver cache spends 5 to 10 seconds on each
// distinct pixel shader and nothing on the same shader with other fixed state,
// so a group shares one shader and builds on one thread. Carver's Vulkan
// backend builds in the background while the window already draws. SDL does not
// promise that pipelines can be created on another thread, so it builds here.
struct SurfaceBuilds {
  // More threads finish sooner but each compile needs up to 300 MB.
  static constexpr size_t threads=2;
  struct Job {
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUVertexBufferDescription stream;
    std::array<SDL_GPUVertexAttribute,3> attributes;
    SDL_GPUColorTargetDescription color;
    SDL_GPUGraphicsPipeline** out;
    SDL_GPUGraphicsPipeline* built=nullptr;
  };
  struct Group {
    std::vector<std::unique_ptr<Job>> jobs;
    std::atomic<bool> done{false};
    bool published=false;
  };
  SDL_GPUDevice* dev;
  std::vector<std::unique_ptr<Group>> groups; // in the order they are needed
  std::vector<SDL_GPUShader*> shaders;        // released after the last build
  std::atomic<size_t> next{0};
  std::atomic<bool> stop{false};
  std::vector<std::jthread> pool;

  explicit SurfaceBuilds(SDL_GPUDevice* device,size_t count):dev(device) {
    for (size_t i=0;i<count;++i) groups.push_back(std::make_unique<Group>());
  }
  ~SurfaceBuilds() {Finish(false);}
  // Copies everything that info points to.
  void Add(size_t group,const SDL_GPUGraphicsPipelineCreateInfo& info,SDL_GPUGraphicsPipeline*& out) {
    auto job=std::make_unique<Job>();
    job->info=info;
    job->stream=*info.vertex_input_state.vertex_buffer_descriptions;
    std::copy_n(info.vertex_input_state.vertex_attributes,info.vertex_input_state.num_vertex_attributes,job->attributes.begin());
    job->color=*info.target_info.color_target_descriptions;
    job->info.vertex_input_state.vertex_buffer_descriptions=&job->stream;
    job->info.vertex_input_state.vertex_attributes=job->attributes.data();
    job->info.target_info.color_target_descriptions=&job->color;
    job->out=&out;
    groups[group]->jobs.push_back(std::move(job));
  }
  void Work() {
    for (size_t i;!stop && (i=next++)<groups.size();) {
      for (auto& job:groups[i]->jobs) {
        job->built=SDL_CreateGPUGraphicsPipeline(dev,&job->info);
        if (!job->built) SDL_Log("Surface pipeline unavailable: %s",SDL_GetError());
      }
      groups[i]->done=true;
      groups[i]->done.notify_all();
    }
  }
  void Start(bool background) {
    if (!background) return Work();
    for (size_t i=0;i<threads;++i) pool.emplace_back([this] {Work();});
  }
  // Hands finished groups to the renderer, between frames.
  void Publish() {
    for (auto& group:groups) if (group->done && !group->published) {
      for (auto& job:group->jobs) *job->out=job->built;
      group->published=true;
    }
  }
  bool Ready(size_t group) const {return groups[group]->published;}
  size_t Count() const {return size_t(std::count_if(groups.begin(),groups.end(),[](auto& g) {return g->published;}));}
  // Without all, groups that have not started are dropped.
  void Finish(bool all) {
    if (!all) stop=true;
    pool.clear();
    Publish();
    for (auto* shader:shaders) SDL_ReleaseGPUShader(dev,shader);
    shaders.clear();
  }
};

#include "PostProcess.inl"
#include "FsrPass.inl"
#include "SmaaPass.inl"
#include "OcclusionPass.inl"
#include "ExposurePass.inl"

bool Renderer::Init(Gpu& gpu)
{
  gpu_ = &gpu;
  SDL_GPUDevice* dev = gpu.Device();

  if(!InitPost(gpu)) return false;
  // Sky: full-screen triangle, writes colour only.
  {
    SDL_GPUShader* vs = gpu.LoadShader("sky", SDL_GPU_SHADERSTAGE_VERTEX, {});
    SDL_GPUShader* fs = gpu.LoadShader("sky", SDL_GPU_SHADERSTAGE_FRAGMENT, {.samplers=2,.uniformBuffers = 2});
    if (!vs || !fs) return false;
    SDL_GPUColorTargetDescription color = ColorTarget(hdrFormat_, false);
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = gpu.DepthFormat();
    // Sky writes depth zero in reverse Z. Reject it behind prepass geometry.
    info.depth_stencil_state.enable_depth_test=true;
    info.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    skyPipeline_ = SDL_CreateGPUGraphicsPipeline(dev, &info);
    SDL_ReleaseGPUShader(dev, vs);
    SDL_ReleaseGPUShader(dev, fs);
  }

  // Opaque meshes: position + normal, reverse-Z depth.
  {
    SDL_GPUShader* vs = gpu.LoadShader("mesh", SDL_GPU_SHADERSTAGE_VERTEX, {.samplers=2,.uniformBuffers = 2});
    // Every surface shader reads the same layer numbers, so all use the table
    // or none does.
    textures_.on=useTextureTable && gpuApi.HasTextureTable && gpuApi.HasTextureTable(dev) &&
      SDL_GPUTextureSupportsFormat(dev,SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM,SDL_GPU_TEXTURETYPE_2D,SDL_GPU_TEXTUREUSAGE_SAMPLER);
    const ShaderResources surfaceBindings{.samplers=16,.storageBuffers=2,.uniformBuffers=4,.textureTable=textures_.on};
    const auto surfaceShader=[&](const char* name) {
      return gpu.LoadShader(std::string(name)+(textures_.on ? "_table" : ""),SDL_GPU_SHADERSTAGE_FRAGMENT,surfaceBindings);
    };
    SDL_GPUShader* fs = surfaceShader("mesh");
    if (!vs || !fs) return false;
    SDL_GPUVertexBufferDescription vb{};
    vb.slot = 0;
    vb.pitch = sizeof(Vertex);
    vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attrs[3]{};
    attrs[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, position)};
    attrs[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, normal)};
    attrs[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_HALF2, offsetof(Vertex, texcoord)};
    SDL_GPUColorTargetDescription color = ColorTarget(hdrFormat_, false);
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.vertex_input_state.vertex_buffer_descriptions = &vb;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attrs;
    info.vertex_input_state.num_vertex_attributes = 3;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = true;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = gpu.DepthFormat();
    // The general shader draws every view. The others are faster versions of
    // it, and draws fall back to it until they are ready.
    enum {General,Opaque,LitOpaque,ProbeOpaque,Lit,Probe,Groups};
    builds_=std::make_shared<SurfaceBuilds>(dev,Groups);
    auto& builds=*builds_;
    auto& forward=surfaces_.forward;
    auto& image=surfaces_.image;
    builds.Add(General,info,forward[SurfaceSet::Solid][SurfaceSet::Single][SurfaceSet::General]);
    // Either specialization may fall back to the general shader independently.
    auto* lit=surfaceShader("mesh_probe_lit");
    if (lit) {
      auto surface=info;
      surface.fragment_shader=lit;
      builds.Add(Probe,surface,forward[SurfaceSet::Solid][SurfaceSet::Single][SurfaceSet::Probe]);
    }
    auto* plain=surfaceShader("mesh_lit");
    if (plain) {
      auto surface=info;
      surface.fragment_shader=plain;
      builds.Add(Lit,surface,forward[SurfaceSet::Solid][SurfaceSet::Single][SurfaceSet::Lit]);
    }
    auto cutout=info;
    cutout.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE;
    builds.Add(General,cutout,forward[SurfaceSet::Cutout][SurfaceSet::Single][SurfaceSet::General]);
    auto glass=info;
    auto blend=ColorTarget(hdrFormat_,true);
    glass.target_info.color_target_descriptions=&blend;
    glass.depth_stencil_state.enable_depth_write=false;
    builds.Add(General,glass,forward[SurfaceSet::Glass][SurfaceSet::Single][SurfaceSet::General]);
    // Opaque fog depth uses a trivial fragment stage. Masks bind cutoutDepth_.
    if (SDL_GPUTextureSupportsFormat(dev,gpu.DepthFormat(),SDL_GPU_TEXTURETYPE_2D,
        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
      if (auto* empty=gpu.LoadShader("shadow",SDL_GPU_SHADERSTAGE_FRAGMENT,{})) {
        auto depthOnly=info;
        depthOnly.fragment_shader=empty;
        depthOnly.target_info.num_color_targets=0;
        depthOnly.target_info.color_target_descriptions=nullptr;
        fogDepthPipeline_=SDL_CreateGPUGraphicsPipeline(dev,&depthOnly);
        SDL_ReleaseGPUShader(dev,empty);
        sampleDepth_=fogDepthPipeline_!=nullptr;
      }
    }

    // Separate optional vertex layout. The reference path never requires
    // storage buffers or indirect drawing.
    if(auto* indirect=gpu.LoadShader("scene_mesh",SDL_GPU_SHADERSTAGE_VERTEX,{.samplers=2,.storageBuffers=2,.uniformBuffers=2})) {
      auto variant=info;
      variant.vertex_shader=indirect;
      builds.Add(General,variant,forward[SurfaceSet::Solid][SurfaceSet::Record][SurfaceSet::General]);
      if (lit) {
        variant.fragment_shader=lit;
        builds.Add(Probe,variant,forward[SurfaceSet::Solid][SurfaceSet::Record][SurfaceSet::Probe]);
      }
      if (plain) {
        variant.fragment_shader=plain;
        builds.Add(Lit,variant,forward[SurfaceSet::Solid][SurfaceSet::Record][SurfaceSet::Lit]);
      }
      if(sampleDepth_) if(auto* empty=gpu.LoadShader("shadow",SDL_GPU_SHADERSTAGE_FRAGMENT,{})) {
        variant.fragment_shader=empty;
        variant.target_info.num_color_targets=0;
        variant.target_info.color_target_descriptions=nullptr;
        driven.prepass=SDL_CreateGPUGraphicsPipeline(dev,&variant);
        if(auto* many=gpu.LoadShader("scene_multi",SDL_GPU_SHADERSTAGE_VERTEX,{.samplers=2,.storageBuffers=2,.uniformBuffers=2})) {
          variant.vertex_shader=many;
          driven.depthMulti=SDL_CreateGPUGraphicsPipeline(dev,&variant);
          // Colour over that depth. Nothing hidden is left to write.
          auto surface=info;
          surface.depth_stencil_state.enable_depth_write=false;
          const struct {const char* name; SurfaceSet::View view; int group;} versions[]={
            {"mesh_opaque",SurfaceSet::General,Opaque},{"mesh_lit_opaque",SurfaceSet::Lit,LitOpaque},
            {"mesh_probe_lit_opaque",SurfaceSet::Probe,ProbeOpaque}};
          for (const auto& version:versions) if (auto* shader=surfaceShader(version.name)) {
            surface.fragment_shader=shader;
            SDL_GPUShader* const sources[SurfaceSet::Sources]={vs,indirect,many};
            for (int source=0;source<SurfaceSet::Sources;++source) {
              surface.vertex_shader=sources[source];
              builds.Add(version.group,surface,image[SurfaceSet::Solid][source][version.view]);
            }
            builds.shaders.push_back(shader);
          }
          // Published with the general shader, so solids and cutouts change over together.
          if (auto* shader=surfaceShader("mesh_lit_cutout")) {
            auto leaf=cutout;
            leaf.fragment_shader=shader;
            leaf.depth_stencil_state.enable_depth_write=false;
            builds.Add(Opaque,leaf,image[SurfaceSet::Cutout][SurfaceSet::Single][SurfaceSet::Lit]);
            builds.shaders.push_back(shader);
          }
          builds.shaders.push_back(many);
        }
        SDL_ReleaseGPUShader(dev,empty);
      }
      builds.shaders.push_back(indirect);
    }

    // Debug wireframe: same shaders, lines, no depth writes, pulled towards
    // the camera (reverse-Z: a positive bias is closer) so it sits on the surface.
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_LINE;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    info.rasterizer_state.enable_depth_bias = true;
    info.rasterizer_state.depth_bias_constant_factor = 1.0f;
    info.rasterizer_state.depth_bias_slope_factor = 1.0f;
    info.depth_stencil_state.enable_depth_write = false;
    builds.Add(General,info,wirePipeline_);
    for (auto* shader:{lit,plain,vs,fs}) if (shader) builds.shaders.push_back(shader);
    builds.Start(SelectedGpuBackend()==GpuBackend::Vulkan);
  }

  // Sun shadow map: depth only, both faces, conventional depth (0 near).
  {
    SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if (!SDL_GPUTextureSupportsFormat(dev, format, SDL_GPU_TEXTURETYPE_2D, usage)) format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    if (!SDL_GPUTextureSupportsFormat(dev, format, SDL_GPU_TEXTURETYPE_2D, usage))
      return SDL_SetError("No sampleable shadow depth format");
    SDL_GPUShader* vs = gpu.LoadShader("shadow", SDL_GPU_SHADERSTAGE_VERTEX, {.uniformBuffers = 1});
    SDL_GPUShader* fs = gpu.LoadShader("shadow", SDL_GPU_SHADERSTAGE_FRAGMENT, {});
    if (!vs || !fs) return false;
    SDL_GPUVertexBufferDescription vb{};
    vb.slot = 0;
    vb.pitch = sizeof(Vertex);
    vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attrs[3]{};
    attrs[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, position)};
    attrs[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, normal)};
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.vertex_input_state.vertex_buffer_descriptions = &vb;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attrs;
    info.vertex_input_state.num_vertex_attributes = 2;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = true;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    info.target_info.num_color_targets = 0;
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = format;
    shadowPipeline_ = SDL_CreateGPUGraphicsPipeline(dev, &info);
    if (auto* many=gpu.LoadShader("scene_shadow",SDL_GPU_SHADERSTAGE_VERTEX,{.storageBuffers=1,.uniformBuffers=1})) {
      auto batch=info;
      batch.vertex_shader=many;
      driven.shadowMulti=SDL_CreateGPUGraphicsPipeline(dev,&batch);
      SDL_ReleaseGPUShader(dev,many);
    }
    // World-space terrain shares the depth format and bias with solid
    // casters. Its vertex shader reads the camera's resident height pages.
    if (auto* shellVS=gpu.LoadShader("rock_shadow",SDL_GPU_SHADERSTAGE_VERTEX,{.samplers=2,.uniformBuffers=2})) {
      auto rock=info;
      rock.vertex_shader=shellVS;
      rockShadowPipeline_=SDL_CreateGPUGraphicsPipeline(dev,&rock);
      SDL_ReleaseGPUShader(dev,shellVS);
    }
    if (!rockShadowPipeline_) SDL_Log("Displaced shadow casters unavailable. Using base geometry.");
    // Optional partial update path. The existing full redraw is the fallback.
    if (auto* clearVS=gpu.LoadShader("tile_clear",SDL_GPU_SHADERSTAGE_VERTEX,{})) {
      auto clear=info;
      clear.vertex_shader=clearVS;
      clear.vertex_input_state={};
      clear.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_ALWAYS;
      tileClear_=SDL_CreateGPUGraphicsPipeline(dev,&clear);
      if(auto* restore=gpu.LoadShader("tile_restore",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=1,.uniformBuffers=1})) {
        clear.fragment_shader=restore;
        restoreDepth_=SDL_CreateGPUGraphicsPipeline(dev,&clear);
        SDL_ReleaseGPUShader(dev,restore);
      }
      SDL_ReleaseGPUShader(dev,clearVS);
    }
    auto mask=info;
    attrs[2]={2,0,SDL_GPU_VERTEXELEMENTFORMAT_HALF2,offsetof(Vertex,texcoord)};
    mask.vertex_input_state.num_vertex_attributes=3;
    mask.vertex_shader=gpu.LoadShader("mask",SDL_GPU_SHADERSTAGE_VERTEX,{.uniformBuffers=1});
    mask.fragment_shader=gpu.LoadShader("mask",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=1,.uniformBuffers=1});
    if (mask.vertex_shader && mask.fragment_shader) {
      cutoutShadow_=SDL_CreateGPUGraphicsPipeline(dev,&mask);
      mask.target_info.depth_stencil_format=gpu.DepthFormat();
      mask.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
      cutoutDepth_=SDL_CreateGPUGraphicsPipeline(dev,&mask);
    }
    if (mask.vertex_shader) SDL_ReleaseGPUShader(dev,mask.vertex_shader);
    if (mask.fragment_shader) SDL_ReleaseGPUShader(dev,mask.fragment_shader);
    const auto tintFormat=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM;
    if (SDL_GPUTextureSupportsFormat(dev,tintFormat,SDL_GPU_TEXTURETYPE_2D,
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
      auto pane=info;
      auto color=ColorTarget(tintFormat,false);
      pane.vertex_input_state.num_vertex_attributes=3;
      pane.target_info.color_target_descriptions=&color;
      pane.target_info.num_color_targets=1;
      pane.vertex_shader=gpu.LoadShader("transmit",SDL_GPU_SHADERSTAGE_VERTEX,{.uniformBuffers=1});
      pane.fragment_shader=gpu.LoadShader("transmit",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=1,.uniformBuffers=1});
      if (pane.vertex_shader && pane.fragment_shader)
        transmissionPipeline_=SDL_CreateGPUGraphicsPipeline(dev,&pane);
      if (pane.vertex_shader) SDL_ReleaseGPUShader(dev,pane.vertex_shader);
      if (pane.fragment_shader) SDL_ReleaseGPUShader(dev,pane.fragment_shader);
    }
    if (!transmissionPipeline_) SDL_Log("Colored sun transmission unavailable");
    SDL_ReleaseGPUShader(dev, vs);
    SDL_ReleaseGPUShader(dev, fs);

    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = format;
    ti.usage = usage;
    ti.width = ti.height = kShadowSize;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    if (!gpu.memory.Allow(4ull * kShadowSize * kShadowSize)) return false;
    sunFormat_=format;
    shadowMap_ = SDL_CreateGPUTexture(dev, &ti);
    ti.width = ti.height = LocalShadows::Size;
    if (!shadowMap_ || !gpu.memory.Allow(4ull * ti.width * ti.height)) return false;
    depthUnit_ = format == SDL_GPU_TEXTUREFORMAT_D16_UNORM ? 1.f / 65535.f : 1.f / 16777216.f;
    localCache_.valid=false;
    localAtlas_ = SDL_CreateGPUTexture(dev, &ti);
    if (!localAtlas_) return false;

    SDL_GPUSamplerCreateInfo si{};
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    // Both sun and local PCSS compare raw depth at texel centres.
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_NEAREST;
    depthSampler_ = SDL_CreateGPUSampler(dev, &si);
    if (!depthSampler_) return false;
    // The sky visibility volume: trilinear, clamped.
    SDL_GPUSamplerCreateInfo volumeSampler{};
    volumeSampler.min_filter = volumeSampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    volumeSampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    volumeSampler.address_mode_u = volumeSampler.address_mode_v = volumeSampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    skySampler_ = SDL_CreateGPUSampler(dev, &volumeSampler);
    volumeSampler.address_mode_u = volumeSampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    volumeSampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    volumeSampler.max_lod = 9.f;
    materialSampler_ = SDL_CreateGPUSampler(dev, &volumeSampler);
    if (!materialSampler_) return false;
    if (!shadowPipeline_ || !shadowMap_ || !depthSampler_ || !skySampler_) {
      SDL_Log("Shadow map setup failed: %s", SDL_GetError());
      return false;
    }
  }

  // im3d: alpha-blended overlay, no depth; strips for points/lines, a list for triangles.
  {
    SDL_GPUShader* vs = gpu.LoadShader("im3d", SDL_GPU_SHADERSTAGE_VERTEX, {.storageBuffers = 1, .uniformBuffers = 1});
    SDL_GPUShader* fs = gpu.LoadShader("im3d", SDL_GPU_SHADERSTAGE_FRAGMENT, {});
    if (!vs || !fs) return false;
    SDL_GPUColorTargetDescription color = ColorTarget(gpu.SwapchainFormat(), true);
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
    im3dStripPipeline_ = SDL_CreateGPUGraphicsPipeline(dev, &info);
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    im3dListPipeline_ = SDL_CreateGPUGraphicsPipeline(dev, &info);
    SDL_ReleaseGPUShader(dev, vs);
    SDL_ReleaseGPUShader(dev, fs);
  }

  if (!shadowPipeline_ || !shadowMap_ || !depthSampler_ || !skySampler_ ||
      !cutoutDepth_ || !cutoutShadow_ || !skyPipeline_ || !im3dStripPipeline_ || !im3dListPipeline_) {
    SDL_Log("Pipeline creation failed: %s", SDL_GetError());
    return false;
  }
  lightBuffer_ = gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, kMaxLights * sizeof(GpuLight)+sizeof(ForwardGrid));
  static_assert(LocalShadows::Size==2048); // local_pcss.hlsli
  EnsureIm3dCapacity(64 * 1024);
  // A warm driver cache needs a moment. Wait for it instead of flashing an
  // empty scene.
  for (int i=0;i<30 && !SurfacesReady();++i) {
    builds_->Publish();
    if (!SurfacesReady()) SDL_Delay(10);
  }
  return lightBuffer_ && im3dBuffer_;
}


bool Renderer::SurfacesReady() const {return !builds_ || builds_->Ready(0);}

void Renderer::WaitForShaders()
{
  if (builds_) builds_->Finish(true);
}

glm::ivec2 Renderer::ShaderProgress() const
{
  return builds_ ? glm::ivec2(builds_->Count(),builds_->groups.size()) : glm::ivec2(0);
}

void Renderer::Shutdown()
{
  if (!gpu_) return;
  if (builds_) builds_->Finish(false);
  builds_.reset();
  SDL_GPUDevice* dev = gpu_->Device();
  SDL_WaitForGPUIdle(dev);
  gpuTimers.Shutdown();
  ReleaseFsr(true);
  ReleaseSmaa(true);
  ReleaseOcclusion(true);
  ReleaseExposure();
  ReleasePostTargets();
  if(ssrCopy_) SDL_ReleaseGPUGraphicsPipeline(dev,ssrCopy_);
  if(ssrHistory_) SDL_ReleaseGPUTexture(dev,ssrHistory_);
  ssrHistory_=nullptr;
  ssrCopy_=nullptr;
  if(post_) SDL_ReleaseGPUGraphicsPipeline(dev,post_);
  if(blur_) SDL_ReleaseGPUGraphicsPipeline(dev,blur_);
  if(bloomUp_) SDL_ReleaseGPUGraphicsPipeline(dev,bloomUp_);
  post_=blur_=bloomUp_=nullptr;
  driven.Release(*gpu_);
  if(terrainDetail_) {terrainDetail_->Release(*gpu_);terrainDetail_.reset();}
  if(staticDepth_) SDL_ReleaseGPUTexture(dev,staticDepth_);
  if(restoreDepth_) SDL_ReleaseGPUGraphicsPipeline(dev,restoreDepth_);
  staticDepth_=nullptr;
  restoreDepth_=nullptr;
  staticTiles_=StaticTiles{};
  staticFailed_=false;
  if(probeBuffer_) gpu_->ReleaseBuffer(probeBuffer_);
  probeBuffer_=nullptr;
  uploadedReflections_.reset();
  for (auto& fence : inFlight_) {
    if (fence) SDL_ReleaseGPUFence(dev, fence);
    fence = nullptr;
  }
  surfaces_.Each([&](SDL_GPUGraphicsPipeline* p) {SDL_ReleaseGPUGraphicsPipeline(dev,p);});
  surfaces_={};
  for (SDL_GPUGraphicsPipeline* p : {tileClear_,cutoutDepth_,cutoutShadow_,skyPipeline_, transmissionPipeline_, wirePipeline_, fogDepthPipeline_, im3dStripPipeline_, im3dListPipeline_, rockShadowPipeline_, shadowPipeline_})
    if (p) SDL_ReleaseGPUGraphicsPipeline(dev, p);
  ReleaseScreenFog();
  for (auto* pipeline:{screenMarch_,screenResolve_})
    if (pipeline) SDL_ReleaseGPUComputePipeline(dev,pipeline);
  ReleaseClouds();
  if (fogTexture_) SDL_ReleaseGPUTexture(dev,fogTexture_);
  for (auto* texture : fogHistory_) if (texture) SDL_ReleaseGPUTexture(dev,texture);
  if (fogIntegrate_) SDL_ReleaseGPUComputePipeline(dev,fogIntegrate_);
  if (fogPipeline_) SDL_ReleaseGPUComputePipeline(dev,fogPipeline_);
  if (depth_) SDL_ReleaseGPUTexture(dev, depth_);
  if (transmission_) SDL_ReleaseGPUTexture(dev,transmission_);
  if (transmissionDepth_) SDL_ReleaseGPUTexture(dev,transmissionDepth_);
  if (nearMap_) SDL_ReleaseGPUTexture(dev,nearMap_);
  if (fogLightsBuffer_) gpu_->ReleaseBuffer(fogLightsBuffer_);
  if (shadowMap_) SDL_ReleaseGPUTexture(dev, shadowMap_);
  if (localAtlas_) SDL_ReleaseGPUTexture(dev, localAtlas_);
  if (depthSampler_) SDL_ReleaseGPUSampler(dev, depthSampler_);
  if (detailRead_.valid()) detailRead_.wait();
  for (auto& read:textures_.reads) read.result.wait();
  textures_.Remap(nullptr,nullptr,[&](SDL_GPUTexture* t) {SDL_ReleaseGPUTexture(dev,t);});
  if (detailTexture_) SDL_ReleaseGPUTexture(dev,detailTexture_);
  if (detailColor_) SDL_ReleaseGPUTexture(dev,detailColor_);
  if (materialSampler_) SDL_ReleaseGPUSampler(dev,materialSampler_);
  if (surfaceSampler_) SDL_ReleaseGPUSampler(dev,surfaceSampler_);
  surfaceSampler_=nullptr;
  if (materialTexture_) SDL_ReleaseGPUTexture(dev,materialTexture_);
  if (skySampler_) SDL_ReleaseGPUSampler(dev, skySampler_);
  if (skyTexture_) SDL_ReleaseGPUTexture(dev, skyTexture_);
  if (surfaceTexture_) SDL_ReleaseGPUTexture(dev, surfaceTexture_);
  if (target_) SDL_ReleaseGPUTexture(dev, target_);
  if (lightBuffer_) gpu_->ReleaseBuffer(lightBuffer_);
  if (im3dBuffer_) gpu_->ReleaseBuffer(im3dBuffer_);
  if (upload_) SDL_ReleaseGPUTransferBuffer(dev, upload_);
  gpu_ = nullptr;
}


SDL_GPUTexture* Renderer::EnsureTarget(uint32_t w, uint32_t h)
{
  if (target_ && w == targetW_ && h == targetH_) return target_;
  if (!gpu_->memory.Allow(4ull * w * h)) return nullptr;
  if (target_) SDL_ReleaseGPUTexture(gpu_->Device(), target_);
  SDL_GPUTextureCreateInfo ci{};
  ci.type = SDL_GPU_TEXTURETYPE_2D;
  ci.format = gpu_->SwapchainFormat();
  ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  ci.width = w;
  ci.height = h;
  ci.layer_count_or_depth = 1;
  ci.num_levels = 1;
  target_ = SDL_CreateGPUTexture(gpu_->Device(), &ci);
  targetW_ = w;
  targetH_ = h;
  return target_;
}

bool Renderer::UploadReflections(SDL_GPUCommandBuffer* cmd)
{
  if(!uploadedReflections_ && probeBuffer_) {
    gpu_->ReleaseBuffer(probeBuffer_);
    probeBuffer_=nullptr;
  }
  if(!reflections_ || !reflections_->Valid() || uploadedReflections_==reflections_) return true;
  const uint32_t bytes=reflections_->UploadBytes();
  const bool replace=!uploadedReflections_ || bytes!=uploadedReflections_->UploadBytes();
  // The old field stays resident until the entire replacement, including
  // the lookup grid, fits alongside it and the staging allocation.
  if(bytes>ReflectionField::maxBytes ||
     !gpu_->memory.FitsOptional(bytes+(replace?bytes:0u)+8ull*MemoryBudget::MiB)) return true;
  ReflectionGrid grid;
  if(!grid.Build(*reflections_)) return true;
  auto* dev=gpu_->Device();
  if(!gpu_->memory.Allow(bytes)) return false;
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size=bytes;
  auto* staging=SDL_CreateGPUTransferBuffer(dev,&info);
  if(!staging) return false;
  auto* data=SDL_MapGPUTransferBuffer(dev,staging,false);
  if(!data) {SDL_ReleaseGPUTransferBuffer(dev,staging);return false;}
  const size_t payload=reflections_->data.size()*sizeof(glm::vec4);
  std::memcpy(data,reflections_->data.data(),payload);
  if(reflections_->UsesGrid()) {
    auto* out=static_cast<uint8_t*>(data)+payload;
    std::memcpy(out,&grid.origin,16);
    std::memcpy(out+16,&grid.scale,16);
    std::memcpy(out+32,grid.masks.data(),grid.masks.size()*sizeof(glm::uvec4));
  }
  SDL_UnmapGPUTransferBuffer(dev,staging);
  auto* next=replace ? gpu_->CreateBuffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,bytes) : probeBuffer_;
  auto* pass=next ? SDL_BeginGPUCopyPass(cmd) : nullptr;
  if(!pass) {
    if(replace) gpu_->ReleaseBuffer(next);
    SDL_ReleaseGPUTransferBuffer(dev,staging);
    return false;
  }
  SDL_GPUTransferBufferLocation src{staging,0};
  SDL_GPUBufferRegion dst{next,0,bytes};
  SDL_UploadToGPUBuffer(pass,&src,&dst,false);
  SDL_EndGPUCopyPass(pass);
  SDL_ReleaseGPUTransferBuffer(dev,staging);
  if(replace) gpu_->ReleaseBuffer(probeBuffer_);
  probeBuffer_=next;
  uploadedReflections_=reflections_;
  return true;
}

void Renderer::EnsureDepth(uint32_t w, uint32_t h)
{
  if (depth_ && w == depthW_ && h == depthH_) return;
  if (!gpu_->memory.Allow(4ull * w * h)) {
    submissionFailed_ = true;
    return;
  }
  if(!ResizePost(w,h)) {submissionFailed_=true;return;}
  if (depth_) SDL_ReleaseGPUTexture(gpu_->Device(), depth_);
  SDL_GPUTextureCreateInfo info{};
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = gpu_->DepthFormat();
  info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
  if (sampleDepth_) info.usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = w;
  info.height = h;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  depth_ = SDL_CreateGPUTexture(gpu_->Device(), &info);
  depthW_ = w;
  depthH_ = h;
}

void Renderer::EnsureIm3dCapacity(uint32_t bytes)
{
  if (bytes <= im3dCapacity_) return;
  uint32_t cap = std::max(im3dCapacity_ * 2, bytes);
  auto* next = gpu_->CreateBuffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, cap);
  if (!next) return;
  if (im3dBuffer_) gpu_->ReleaseBuffer(im3dBuffer_);
  im3dBuffer_ = next;
  im3dCapacity_ = cap;
}

// ---------------------------------------------------------------------------
// Sky visibility volume
// ---------------------------------------------------------------------------
// Immutable page snapshots. Allocate only when the map set changes and
// retain the previous binding until every replacement layer is recorded.
SDL_GPUSampler* Renderer::SurfaceSampler()
{
  // Half a level for two samples per pixel. FSR 1 wants the display's level.
  const float bias=stats_.antialias<RenderQuality::SmaaT2x ? 0.f :
    std::min(-.5f,std::log2(float(stats_.renderSize.y)/float(std::max(stats_.displaySize.y,1))));
  if (bias==0 && quality.anisotropy<=1) return materialSampler_;
  if (surfaceSampler_ && std::abs(bias-surfaceBias_)<.01f && surfaceAnisotropy_==quality.anisotropy) return surfaceSampler_;
  SDL_GPUSamplerCreateInfo info{};
  info.min_filter=info.mag_filter=SDL_GPU_FILTER_LINEAR;
  info.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
  info.address_mode_u=info.address_mode_v=SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
  info.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  info.max_lod=9.f;
  info.mip_lod_bias=bias;
  info.enable_anisotropy=quality.anisotropy>1;
  info.max_anisotropy=float(quality.anisotropy);
  auto* next=SDL_CreateGPUSampler(gpu_->Device(),&info);
  if (!next) return materialSampler_;
  if (surfaceSampler_) SDL_ReleaseGPUSampler(gpu_->Device(),surfaceSampler_);
  surfaceSampler_=next;
  surfaceBias_=bias;
  surfaceAnisotropy_=quality.anisotropy;
  return next;
}

bool Renderer::UploadMaterials(SDL_GPUCommandBuffer* cmd)
{
  const auto pages = materials_ ? materials_->Pages() : nullptr;
  if (materialTexture_ && uploadedPages_ == pages) return true;
  if (materialTexture_ && pages && uploadedPages_ && pages->names==uploadedPages_->names &&
      pages->hashes==uploadedPages_->hashes) {
    uploadedPages_=pages;
    return true;
  }
  const bool empty = !pages || pages->pixels.empty();
  const uint32_t layers = empty ? 1u : uint32_t(pages->names.size());
  const uint32_t side = empty ? 1u : TexturePages::side;
  const uint32_t stride = side*side*4;
  if (!layers || layers>TexturePages::limit || (!empty && pages->pixels.size()!=layers*stride)) return false;
  const uint32_t bytes = stride*layers;
  auto* dev = gpu_->Device();
  if (!gpu_->memory.Allow(bytes+bytes/2+65536) || !gpu_->memory.Allow(bytes)) return false;
  SDL_GPUTextureCreateInfo ti{};
  ti.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
  ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  if (!empty) ti.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  if (!SDL_GPUTextureSupportsFormat(dev,ti.format,ti.type,ti.usage)) return false;
  ti.width = ti.height = side;
  ti.layer_count_or_depth = layers;
  ti.num_levels = empty ? 1 : 8;
  auto* next = SDL_CreateGPUTexture(dev,&ti);
  if (!next) return false;
  SDL_GPUTransferBufferCreateInfo bi{};
  bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  bi.size = bytes;
  auto* staging = SDL_CreateGPUTransferBuffer(dev,&bi);
  auto fail = [&]() {
    if (staging) SDL_ReleaseGPUTransferBuffer(dev,staging);
    SDL_ReleaseGPUTexture(dev,next);
    return false;
  };
  if (!staging) return fail();
  void* dst = SDL_MapGPUTransferBuffer(dev,staging,false);
  if (!dst) return fail();
  if (empty) std::memset(dst,255,4);
  else std::memcpy(dst,pages->pixels.data(),bytes);
  SDL_UnmapGPUTransferBuffer(dev,staging);
  auto* copy = SDL_BeginGPUCopyPass(cmd);
  if (!copy) return fail();
  for (uint32_t i=0;i<layers;++i) {
    SDL_GPUTextureTransferInfo src{staging,i*stride,0,0};
    SDL_GPUTextureRegion region{};
    region.texture=next;
    region.layer=i;
    region.w=region.h=side;
    region.d=1;
    SDL_UploadToGPUTexture(copy,&src,&region,false);
  }
  SDL_EndGPUCopyPass(copy);
  if (!empty) SDL_GenerateMipmapsForGPUTexture(cmd,next);
  SDL_ReleaseGPUTransferBuffer(dev,staging);
  if (materialTexture_) SDL_ReleaseGPUTexture(dev,materialTexture_);
  materialTexture_=next;
  pendingDetail_=-1;
  detailPool_=DetailPool{};
  if (textures_.on) textures_.Remap(uploadedPages_.get(),pages.get(),[&](SDL_GPUTexture* t) {SDL_ReleaseGPUTexture(dev,t);});
  uploadedPages_=pages;
  return true;
}

// Keep the persisted records and the CPU inspector in their native order.
// Arrange distance moments for one hardware-filtered lookup at upload time.
// Write directly to the existing mapped buffer, with no extra volume.
static void PackProbeSampler(const SkyVolume& v, uint8_t* out) {
  const auto* src=v.texels.data();
  const auto g=v.probeGrid;
  if(g.x) {
    // One 4x4 tile per slot, growing backwards. Swizzle the forward
    // address/lobe stream through that same tile order, including its tail.
    const size_t points=size_t(g.x)*g.y*g.z, pixels=v.texels.size()/4;
    auto put=[&](size_t i,const uint8_t* p) {
      const size_t t=i/16;
      const size_t at=(t/64)*1024+(t%64)*4+(i%16/4)*256+i%4;
      std::memcpy(out+4*at,p,4);
    };
    for(size_t i=0;i<points;++i) put(i,src+4*i);
    for(size_t i=0;i<(pixels-points)/24;++i) {
      const auto* record=src+4*(points+i*24);
      for(int k=0;k<6;++k) put(points+i*8+k,record+4*k);
      for(int k=0;k<16;++k) put(pixels-16*(i+1)+k,record+4*(6+k));
    }
    return;
  }
  // Dense 4x4 tiles use two RGBA rows for four RG moment rows.
  // RG stores rows 0,1 and BA stores rows 3,2 in reverse order.
  const size_t width=v.dims.x;
  for(size_t start=0;start<v.texels.size()/4;start+=4*width)
    for(size_t x=0;x<width;x+=4) {
      auto at=[&](int k){return 4*(start+x+k%4+(k/4)*width);};
      for(int k=0;k<6;++k) std::memcpy(out+at(k),src+at(k),4);
      std::memcpy(out+at(6),src+at(14),4);
      for(int b=0;b<16;++b) {
        const int y=b/4;
        std::memcpy(out+at(8+(y<2?y:3-y)*4+b%4)+(y<2?0:2),
                    src+at(6+b/2)+2*(b%2),2);
      }
    }
}

void Renderer::UploadVolume(SDL_GPUCommandBuffer* cmd, std::shared_ptr<const SkyVolume> held,
                            std::shared_ptr<const SkyVolume>& uploaded, SDL_GPUTexture*& texture, bool surface)
{
  SDL_GPUDevice* dev = gpu_->Device();
  if (surface && (!held || !ValidSurfaceVolume(*held))) {
    if (texture) SDL_ReleaseGPUTexture(dev, texture);
    texture = nullptr;
    uploaded.reset();
    return;
  }
  if (texture && held == uploaded) return;
  const SkyVolume* v = held.get();
  bool layered = false;
  if (v && !surface) {
    const auto d = v->dims;
    const bool bounded = d.x > 0 && d.y > 0 && d.z > 0 && d.x <= 1024 && d.y <= 1024 && d.z <= 1024;
    const size_t cells = bounded ? size_t(d.x)*d.y*d.z : 0;
    layered = d.z <= 256 && v->texels.size() == cells * SkyVolume::worldStride;
    if (!cells || cells > 2000000 || (!layered && v->texels.size() != cells*4)) {
      held.reset();
      v = nullptr;
      if (texture && !uploaded) return;
    }
  }
  static const uint8_t kOpenSky[4] = {255, 255, 0, 255};
  glm::ivec3 dims = v ? v->dims : glm::ivec3(1);
  if (v && layered) dims.z *= 4;
  const uint8_t* data = v ? v->texels.data() : kOpenSky;
  const uint32_t bytes = static_cast<uint32_t>(dims.x) * dims.y * dims.z * 4;

  if (!gpu_->memory.Allow(bytes) || !gpu_->memory.Allow(bytes)) {
    submissionFailed_ = true;
    return;
  }
  SDL_GPUTextureCreateInfo ti{};
  ti.type = SDL_GPU_TEXTURETYPE_3D;
  ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  ti.width = static_cast<uint32_t>(dims.x);
  ti.height = static_cast<uint32_t>(dims.y);
  ti.layer_count_or_depth = static_cast<uint32_t>(dims.z);
  ti.num_levels = 1;
  auto* next = SDL_CreateGPUTexture(dev, &ti);
  SDL_GPUTransferBufferCreateInfo bi{};
  bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  bi.size = bytes;
  SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(dev, &bi);
  if (!next || !tb) {
    if (next) SDL_ReleaseGPUTexture(dev, next);
    submissionFailed_ = true;
    SDL_Log("Lighting volume upload failed: %s", SDL_GetError());
    if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
    return;
  }
  void* mapped = SDL_MapGPUTransferBuffer(dev, tb, false);
  if (!mapped) {
    SDL_ReleaseGPUTransferBuffer(dev, tb);
    SDL_ReleaseGPUTexture(dev, next);
    submissionFailed_ = true;
    return;
  }
  if(surface && v && v->layout==SurfaceLayout::StaticProbes) {
    std::memset(mapped,0,bytes);
    PackProbeSampler(*v,static_cast<uint8_t*>(mapped));
  } else std::memcpy(mapped, data, bytes);
  SDL_UnmapGPUTransferBuffer(dev, tb);
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  if (!copy) {
    SDL_ReleaseGPUTransferBuffer(dev, tb);
    SDL_ReleaseGPUTexture(dev, next);
    submissionFailed_ = true;
    return;
  }
  SDL_GPUTextureTransferInfo src{tb, 0, 0, 0};
  SDL_GPUTextureRegion dst{};
  dst.texture = next;
  dst.w = ti.width;
  dst.h = ti.height;
  dst.d = ti.layer_count_or_depth;
  SDL_UploadToGPUTexture(copy, &src, &dst, false);
  SDL_EndGPUCopyPass(copy);
  SDL_ReleaseGPUTransferBuffer(dev, tb);
  if (texture) SDL_ReleaseGPUTexture(dev, texture);
  texture = next;
  uploaded = std::move(held);
}

// ---------------------------------------------------------------------------
// Shadow maps
// ---------------------------------------------------------------------------
glm::vec4 Renderer::GlassTint(const DrawItem& item) const
{
  if (glassItems_.empty()) return glm::vec4(1);
  auto found=glassItems_.find(&item);
  return found==glassItems_.end() ? glm::vec4(1) : found->second;
}

// Cache only CPU page indices. Detail residency may change during StreamDetail.
// The draw list is immutable for one frame. Discard pointer keys every frame.
MaterialInstance Renderer::FrameMaterial(const DrawItem& item)
{
  if (!materials_ || !uploadedPages_ || item.wireframe) return {};
  if (auto it=frameMaterials_.find(&item);it!=frameMaterials_.end()) return it->second;
  auto surface=materials_->Resolve(item.materialName,item.albedo,item.projection,
                                   item.primitive,item.model,*uploadedPages_);
  if (!item.materialName.empty() && frameMaterials_.size()<8192)
    frameMaterials_.emplace(&item,surface);
  return surface;
}

void Renderer::ClassifyGlass(const std::vector<DrawItem>& items)
{
  glassItems_.clear();
  masks_.clear();
  if (!materials_ || std::none_of(materials_->entries.begin(),materials_->entries.end(),
      [](const auto& m){return m.opacity<1 || m.alphaMask || m.textureOpacity;})) return;
  for (const auto& item:items) {
    if (item.wireframe || item.materialName.empty() || !item.IndexCount()) continue;
    auto surface=FrameMaterial(item);
    const auto& p=surface.params;
    if (p.variation.w>=1) masks_.emplace(&item,surface);
    else if (p.tint.a<1 || p.variation.w<0) {
      auto tint=p.tint;
      if (p.variation.w<0) tint.a=std::min(tint.a,.99999f);
      glassItems_.emplace(&item,tint);
    }
  }
}

void Renderer::BindDepth(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const DrawItem& item,
                         const glm::mat4& vp,float push,bool fog,bool& bound)
{
  auto it=masks_.find(&item);
  bool masked=it!=masks_.end();
  if (masked!=bound) {
    SDL_BindGPUGraphicsPipeline(pass,masked ? (fog ? cutoutDepth_ : cutoutShadow_)
                                            : (fog ? fogDepthPipeline_ : shadowPipeline_));
    bound=masked;
  }
  if (!masked) return;
  const auto& m=it->second;
  struct {glm::mat4 vp,model,normal; glm::vec4 push;} u{vp,item.model,glm::mat4(glm::transpose(glm::inverse(glm::mat3(item.model)))),glm::vec4(push)};
  SDL_GPUTextureSamplerBinding page{materialTexture_,materialSampler_};
  SDL_BindGPUFragmentSamplers(pass,0,&page,1);
  SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
  SDL_PushGPUFragmentUniformData(cmd,0,&m,sizeof(m));
}

bool Renderer::CollectCasters(const std::vector<DrawItem>& items,float push,std::vector<ShadowKey>& keys,
                              DynamicShadowBounds* dynamicBounds) const
{
  for (auto& i:items) {
    if (!i.IndexCount() || i.wireframe || i.unlit || !i.castShadows || GlassTint(i).a<1) continue;
    if (!i.mesh->shadowRevision || keys.size()>=16384) return false;
    keys.push_back({i.mesh->shadowRevision,i.firstIndex,i.IndexCount(),i.model,i.solidBehind ? push : 0});
    keys.back().fixed=i.staticSurface;
    if (dynamicBounds && !i.staticSurface) dynamicBounds->Capture(i.mesh->boundsMin,i.mesh->boundsMax);
    if (auto it=masks_.find(&i);it!=masks_.end()) {
      const auto& p=it->second.params;
      auto& key=keys.back().coverage;
      key=p.layers.x<0 ? 1 : uploadedPages_->hashes[p.layers.x];
      for (auto b:std::bit_cast<std::array<unsigned char,sizeof(p)>>(p)) key=(key^b)*1099511628211ull;
    }
  }
  return true;
}

bool Renderer::RockCaster(const DrawItem& item) const
{
  if (!item.solidBehind || !item.staticSurface || item.model!=glm::mat4(1) ||
      !(rockFrame_.shell.Pad()>0)) return false;
  // Include entire published ranges, even a sub-run outside the fade.
  // The indirect command for a refined row indexes the replacement buffer.
  return rockFrame_.Near(item.BoundsMin(),item.BoundsMax()) ||
         (rockFrame_.generation && terrainDetail_->Find(item));
}

// Each light sees its own casters, including off-camera and camera-hidden
// geometry. Sort a fixed window at a time, independent of scene size.
void Renderer::DrawCasters(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,
                           const std::vector<DrawItem>& items,const glm::mat4& vp,
                           float push,bool local,bool cropXY,bool& maskBound,int indirectView,bool useRock,Casters subset)
{
  struct Caster { glm::mat4 lightModel; glm::vec4 offset; };
  Caster uniforms[instanceLimit];
  static_assert(sizeof(Caster)==80 && sizeof(uniforms)<=uniformSlotBytes);
  bool rockBound=false;
  auto endRock=[&]() {
    SDL_BindGPUGraphicsPipeline(pass,shadowPipeline_);
    rockBound=false;
  };
  std::array<const DrawItem*,256> pending;
  size_t size=0;
  MeshBinding binding;
  auto flush=[&]() {
    std::sort(pending.begin(),pending.begin()+size,[](auto a,auto b){return GeometryOrder(*a,*b);});
    for(size_t start=0;start<size;) {
      const auto& first=*pending[start];
      DrawBatch batch{&first,first.IndexCount()};
      size_t end=start+1;
      const bool rock=useRock && RockCaster(first);
      const auto* refined=rock && rockFrame_.generation ? terrainDetail_->Find(first) : nullptr;
      // An alternate range always owns a single scene row. Neither end
      // can be merged with an adjacent range from the original page.
      if (!rock && !masks_.contains(&first)) {
        while(end<size && !masks_.contains(pending[end])) {
          const auto& next=*pending[end];
          if(useRock && RockCaster(next)) break;
          if (indirectView>=0 && (driven.Span(first).count>1 || driven.Span(next).count>1)) break;
          if (!batch.AppendOpaque(next,true) && !batch.Instance(next,true)) break;
          ++end;
        }
      }
      if(rock) {
        if(!rockBound) {
          SDL_BindGPUGraphicsPipeline(pass,rockShadowPipeline_);
          SDL_GPUTextureSamplerBinding pages[]={{materialTexture_,materialSampler_},{materialTexture_,materialSampler_}};
          SDL_BindGPUVertexSamplers(pass,0,pages,2);
          SDL_PushGPUVertexUniformData(cmd,1,&rockFrame_.shell,sizeof(rockFrame_.shell));
          binding.last=nullptr;
          maskBound=false;
          rockBound=true;
        }
        ++stats_.displacedShadowDraws;
        if(refined) ++stats_.refinedShadowDraws;
      } else {
        if(rockBound) {endRock(); binding.last=nullptr;}
        const bool previous=maskBound;
        BindDepth(cmd,pass,first,vp,first.solidBehind ? push : 0,false,maskBound);
        if(previous!=maskBound) binding.last=nullptr;
      }
      if (!maskBound) {
        for(unsigned n=0;n<batch.instances;++n) {
          const auto& item=*pending[start+n];
          uniforms[n]={vp*item.model,glm::vec4(item.solidBehind ? push : 0,0,0,0)};
        }
        SDL_PushGPUVertexUniformData(cmd,0,uniforms,uint32_t(batch.instances*sizeof(Caster)));
      }
      binding.Bind(pass,refined ? &terrainDetail_->buffers : first.mesh);
      const auto span=driven.Span(first);
      if(indirectView>=0 && span.count && batch.instances==1 && batch.count==first.IndexCount()) {
        unsigned slot=unsigned(indirectView)*driven.Slots()+span.first;
        SDL_DrawGPUIndexedPrimitivesIndirect(pass,driven.storage.commands,slot*20,span.count);
        driven.stats.shadowCommands+=span.count;
        if(span.count==1) ++driven.stats.shadowSingles;
      } else if(refined) {
        const auto range=TerrainDetail::Remap(*refined,first);
        SDL_DrawGPUIndexedPrimitives(pass,range.y,1,range.x,0,0);
      } else SDL_DrawGPUIndexedPrimitives(pass,batch.count,batch.instances,FirstIndex(first),0,0);
      ++stats_.shadowDrawCalls;
      stats_.batches.shadowSaved+=unsigned(end-start-1);
      start=end;
    }
    size=0;
  };
  // Everything in a run costs one indirect call, however many casters it
  // holds. The loop below keeps cutouts, displaced rock and fallbacks.
  const bool runs=indirectView>=0 && driven.active && driven.options.multidraw && driven.shadowMulti && !driven.runs.empty();
  const auto frustum=Frustum::FromViewProjection(vp);
  if (runs) {
    bool begun=false;
    float pushed=0;
    for (const auto& run:driven.runs) {
      if (!frustum.Intersects(run.lo,run.hi)) continue;
      if (!run.casts || (useRock && run.shell) ||
          (subset!=Casters::All && run.fixed!=(subset==Casters::Static))) continue;
      const float amount=run.solid ? push : 0;
      if (!begun) {
        SDL_BindGPUGraphicsPipeline(pass,driven.shadowMulti);
        SDL_BindGPUVertexStorageBuffers(pass,0,&driven.storage.scene,1);
      }
      if (!begun || pushed!=amount) {
        const struct {glm::mat4 vp; glm::vec4 push;} u{vp,{amount,0,0,0}};
        SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
      }
      begun=true;
      pushed=amount;
      binding.Bind(pass,items[run.item].mesh);
      driven.DrawRange(pass,unsigned(indirectView)*driven.Slots()+run.first,run.count,
                       unsigned(indirectView),unsigned(&run-driven.runs.data()));
      ++driven.stats.multidraws;
      driven.stats.multidrawSlots+=run.count;
      ++stats_.shadowDrawCalls;
    }
    if (begun) {
      SDL_BindGPUGraphicsPipeline(pass,shadowPipeline_);
      maskBound=false;
      binding.last=nullptr;
    }
  }
  for (const auto& item:items) {
    if (runs) {
      const auto member=driven.member[size_t(&item-driven.base)];
      if ((member&DrivenScene::InRun) && !(useRock && (member&DrivenScene::Shell))) continue;
    }
    if (!item.IndexCount() || item.wireframe || item.unlit || !item.castShadows || GlassTint(item).a<1) continue;
    glm::vec3 lo,hi;
    if(subset!=Casters::All && item.staticSurface!=(subset==Casters::Static)) continue;
    const float pad=useRock && item.solidBehind ? rockFrame_.shell.Pad() : 0.f;
    if (local) {
      TransformAabb(item.model,item.BoundsMin()-pad,item.BoundsMax()+pad,lo,hi);
      if (!frustum.Intersects(lo,hi)) continue;
    } else if (cropXY) {
      TransformAabb(vp*item.model,item.BoundsMin()-pad,item.BoundsMax()+pad,lo,hi);
      if (lo.x>1 || lo.y>1 || hi.x<-1 || hi.y<-1) continue;
    }
    pending[size++]=&item;
    if (size==pending.size()) flush();
  }
  if (size) flush();
  if (rockBound) endRock(); // The next atlas face expects the ordinary or masked pipeline.
}

void Renderer::LocalShadowPass(SDL_GPUCommandBuffer* cmd, const LocalShadows& shadows,
                               const std::vector<DrawItem>& items)
{
  stats_.localViews = shadows.Count();
  stats_.skippedShadows = shadows.skipped;
  if (!shadows.Count()) return;

  std::vector<ShadowKey> keys;
  DynamicShadowBounds dynamicBounds;
  const bool reusable=CollectCasters(items,0,keys,&dynamicBounds);
  const auto& previous=localCache_.keys;
  ShadowChanges changes;
  changes.unknown=!reusable || !localCache_.valid || keys.size()!=previous.size();
  bool staticChanged=changes.unknown;
  if (!changes.unknown && keys!=previous) {
    // Count all previous dynamic keys, even unchanged ones. The current
    // frame may have changed mobility or replaced a caster in this slot.
    size_t index=0,oldDynamic=0;
    for (const auto& item:items) {
      if (!item.IndexCount() || item.wireframe || item.unlit || !item.castShadows || GlassTint(item).a<1) continue;
      if (index>=keys.size()) { changes.unknown=true; break; }
      const auto& old=previous[index];
      const auto& now=keys[index++];
      const size_t slot=oldDynamic;
      if (!old.fixed) ++oldDynamic;
      if (old==now) continue;
      const bool fixed=old.fixed || now.fixed;
      if (fixed) staticChanged=true;
      if (old.revision!=now.revision || old.first!=now.first || old.count!=now.count) {
        changes.IncludeRevision(cachedDynamicBounds_,slot,fixed,item.mesh->boundsMin,
                                item.mesh->boundsMax,old.model,now.model);
        if (changes.unknown) break;
      } else {
        changes.Include(item.mesh->boundsMin,item.mesh->boundsMax,old.model,now.model);
      }
    }
    if (index!=keys.size()) changes.unknown=true;
  }
  // The camera cut is independent of mesh revision. Limit invalidation
  // to the old and new footprints. A tile restored from the static tier
  // must never contain a camera-dependent shell from a different cut.
  static_assert(LocalShadows::Capacity<=64);
  const bool useRock=rockFrame_.shell.Pad()>0;
  uint64_t faces=0;
  if(useRock) for(int i=0;i<LocalShadows::Capacity;++i) {
    auto& face=shadows.faces[i];
    if(face.tile.z && rockBounds_.Touches(face.projection)) faces|=uint64_t(1)<<i;
  }
  const auto dirty=rockFrame_.DirtyFaces(localCache_.rock,cachedRockFaces_,faces);
  cachedRockFaces_=faces;
  localCache_.rock=rockFrame_;
  staticTiles_.busy.fill(false);
  for(auto& owner:staticTiles_.owner) {
    if(owner<0) continue;
    if(((faces|dirty)>>owner & 1u) || staticChanged || changes.unknown || !shadows.faces[owner].tile.z ||
       shadows.faces[owner]!=cachedLocalViews_.faces[owner]) owner=-1;
  }
  std::array<bool,LocalShadows::Capacity> clean{};
  for(int i=0;i<LocalShadows::Capacity;++i) {
    const auto& face=shadows.faces[i];
    clean[i]=face.tile.z && !(dirty>>i & 1u) && face==cachedLocalViews_.faces[i] && !changes.Touches(face.projection);
    if (clean[i]) {
      ++stats_.reusedViews;
      stats_.tileState[i]=1;
    }
  }
  if (stats_.reusedViews==shadows.Count()) {
    localCache_.keys=std::move(keys);
    cachedDynamicBounds_=dynamicBounds;
    cachedLocalViews_=shadows;
    return;
  }
  const bool partial=tileClear_ && stats_.reusedViews>0;
  if (!partial) stats_.reusedViews=0;
  std::array<int,LocalShadows::Capacity> slots;
  slots.fill(-1);
  std::array<bool,LocalShadows::Capacity> fill{};
  // Admit only stationary views dirtied by moving casters, never a
  // moving flashlight. A changed static key invalidates all base layers.
  if(!staticChanged && !changes.unknown && changes.changed && restoreDepth_ && tileClear_ &&
     !staticFailed_ && std::any_of(keys.begin(),keys.end(),[](auto& k){return k.fixed;})) {
    for(bool hit:{true,false}) for(int i=0;i<LocalShadows::Capacity;++i) {
      const auto& face=shadows.faces[i];
      if(!face.tile.z || clean[i] || (faces>>i & 1u) || slots[i]>=0 || face!=cachedLocalViews_.faces[i]) continue;
      if(!staticDepth_) {
        constexpr unsigned bytes=4*StaticTiles::side*StaticTiles::side;
        if(!gpu_->memory.FitsOptional(bytes+16*MemoryBudget::MiB)) continue;
        if(!gpu_->memory.Allow(bytes)) {submissionFailed_=true;return;}
        SDL_GPUTextureCreateInfo desc{};
        desc.type=SDL_GPU_TEXTURETYPE_2D;
        desc.usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
        desc.format=sunFormat_;
        desc.width=desc.height=StaticTiles::side;
        desc.layer_count_or_depth=desc.num_levels=1;
        staticDepth_=SDL_CreateGPUTexture(gpu_->Device(),&desc);
        if(!staticDepth_) {staticFailed_=true;break;}
      }
      slots[i]=staticTiles_.Reserve(i,hit);
      if(slots[i]<0) continue;
      fill[i]=!hit;
      if(hit) ++stats_.staticHits;
      else ++stats_.staticFills;
    }
  }
  localCache_.valid=false;
  std::array<int,LocalShadows::Capacity> views;
  views.fill(-1);
  // Cache hits need only dynamic geometry. Reserve the limited indirect
  // regions for full or newly populated static views, largest tiles first.
  // Every remaining view is still rendered this frame via direct draws.
  std::array<int,LocalShadows::Capacity> schedule{};
  int jobs=0;
  for(bool restore:{false,true}) for(int i=0;i<LocalShadows::Capacity;++i) {
    if(!shadows.faces[i].tile.z || (partial && clean[i])) continue;
    if(restore!=(slots[i]>=0 && !fill[i])) continue;
    if(!restore) views[i]=driven.ShadowView(cmd,shadows.faces[i].projection,useRock);
    schedule[jobs++]=i;
  }
  if(driven.failed && driven.active) {submissionFailed_=true;return;}

  SDL_GPUDepthStencilTargetInfo depth{};
  if(stats_.staticFills) {
    depth.texture=staticDepth_;
    depth.load_op=stats_.staticHits ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
    depth.clear_depth=1;
    depth.store_op=SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
    auto* base=SDL_BeginGPURenderPass(cmd,nullptr,0,&depth);
    if(!base) {submissionFailed_=true;return;}
    for(int i=0;i<LocalShadows::Capacity;++i) if(fill[i]) {
      auto origin=StaticTiles::Origin(slots[i]);
      const auto& face=shadows.faces[i];
      float size=face.tile.z;
      SDL_GPUViewport vp{float(origin.x),float(origin.y),size,size,0,1};
      SDL_Rect rect{origin.x,origin.y,int(size),int(size)};
      SDL_SetGPUViewport(base,&vp);
      SDL_SetGPUScissor(base,&rect);
      SDL_BindGPUGraphicsPipeline(base,tileClear_);
      SDL_DrawGPUPrimitives(base,3,1,0,0);
      SDL_BindGPUGraphicsPipeline(base,shadowPipeline_);
      bool masked=false;
      DrawCasters(cmd,base,items,face.projection,0,true,false,masked,views[i],useRock,Casters::Static);
    }
    SDL_EndGPURenderPass(base);
    if(!stats_.staticHits)
      for(int s=0;s<StaticTiles::count;++s) if(!staticTiles_.busy[s]) staticTiles_.owner[s]=-1;
  }
  depth.texture = localAtlas_;
  depth.clear_depth = 1;
  depth.load_op = partial ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_STORE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.cycle = false;
  auto* pass = SDL_BeginGPURenderPass(cmd, nullptr, 0, &depth);
  if (!pass) {
    submissionFailed_ = true;
    return;
  }
  SDL_BindGPUGraphicsPipeline(pass, shadowPipeline_);
  bool maskBound=false;
  for(int job=0;job<jobs;++job) {
    const int i=schedule[job];
    const auto& face=shadows.faces[i];
    const auto tile = face.tile;
    if (!tile.z) continue;
    stats_.tileState[i]=2;
    const SDL_GPUViewport viewport{tile.x, tile.y, tile.z, tile.z, 0, 1};
    const SDL_Rect scissor{int(tile.x), int(tile.y), int(tile.z), int(tile.z)};
    SDL_SetGPUViewport(pass, &viewport);
    SDL_SetGPUScissor(pass, &scissor);
    if(slots[i]>=0) {
      SDL_BindGPUGraphicsPipeline(pass,restoreDepth_);
      SDL_GPUTextureSamplerBinding src{staticDepth_,depthSampler_};
      SDL_BindGPUFragmentSamplers(pass,0,&src,1);
      glm::ivec4 delta(StaticTiles::Origin(slots[i])-glm::ivec2(tile),0,0);
      SDL_PushGPUFragmentUniformData(cmd,0,&delta,sizeof(delta));
      SDL_DrawGPUPrimitives(pass,3,1,0,0);
      SDL_BindGPUGraphicsPipeline(pass,shadowPipeline_);
      maskBound=false;
    } else if (partial) {
      SDL_BindGPUGraphicsPipeline(pass,tileClear_);
      SDL_DrawGPUPrimitives(pass,3,1,0,0);
      SDL_BindGPUGraphicsPipeline(pass,shadowPipeline_);
      maskBound=false;
    }
    DrawCasters(cmd,pass,items,face.projection,0,true,false,maskBound,views[i],useRock,slots[i]>=0 ? Casters::Dynamic : Casters::All);
  }
  SDL_EndGPURenderPass(pass);
  localCache_.keys=std::move(keys);
  cachedDynamicBounds_=dynamicBounds;
  cachedLocalViews_=shadows;
  localCache_.valid=reusable;
}

void Renderer::TransmissionPass(SDL_GPUCommandBuffer* cmd,const std::vector<DrawItem>& items,FrameUniforms& fu)
{
  // Share depth coordinates with the opaque maps. Only the outer and
  // innermost projections need color. Reuse both textures across frames.
  std::vector<std::pair<const DrawItem*,glm::vec4>> panes;
  for (auto& item:items) if (item.IndexCount()) {
    const auto tint=GlassTint(item);
    if (item.castShadows && tint.a>0 && tint.a<1) panes.emplace_back(&item,tint);
  }
  if (panes.empty()) return;
  constexpr int size=sun::tintSize;
  if (!transmission_) {
    // Leave room for the full fog allocation before reserving optional color.
    const auto& budget=gpu_->memory;
    if (budget.Available() && budget.local.used+sun::tintBytes+36*MemoryBudget::MiB >=
        budget.local.budget-budget.local.budget/10) return;
    if (!gpu_->memory.Allow(sun::tintBytes)) {submissionFailed_=true;return;}
    SDL_GPUTextureCreateInfo desc{};
    desc.type=SDL_GPU_TEXTURETYPE_2D;
    desc.width=2*size;
    desc.height=size;
    desc.num_levels=desc.layer_count_or_depth=1;
    desc.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM;
    desc.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    transmission_=SDL_CreateGPUTexture(gpu_->Device(),&desc);
    desc.format=sunFormat_;
    desc.usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    transmissionDepth_=SDL_CreateGPUTexture(gpu_->Device(),&desc);
  }
  if (!transmission_ || !transmissionDepth_) {submissionFailed_=true;return;}
  SDL_GPUColorTargetInfo color{};
  color.texture=transmission_;
  color.load_op=SDL_GPU_LOADOP_CLEAR;
  color.clear_color={1,1,1,1};
  color.store_op=SDL_GPU_STOREOP_STORE;
  SDL_GPUDepthStencilTargetInfo depth{};
  depth.texture=transmissionDepth_;
  depth.load_op=SDL_GPU_LOADOP_CLEAR;
  depth.clear_depth=1;
  depth.store_op=SDL_GPU_STOREOP_DONT_CARE;
  depth.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
  auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,&depth);
  if (!pass) {submissionFailed_=true;return;}
  SDL_BindGPUGraphicsPipeline(pass,transmissionPipeline_);
  for (int tile=0;tile<(fu.nearParams.x>0 ? 2 : 1);++tile) {
    const auto& vp=tile ? fu.nearVP : fu.lightViewProj;
    SDL_GPUViewport view{float(tile*size),0,float(size),float(size),0,1};
    SDL_Rect rect{tile*size,0,size,size};
    SDL_SetGPUViewport(pass,&view);
    SDL_SetGPUScissor(pass,&rect);
    for (auto& [item,tint]:panes) {
      auto model=vp*item->model;
      glm::vec3 lo,hi;
      TransformAabb(model,item->BoundsMin(),item->BoundsMax(),lo,hi);
      if (lo.x>1 || lo.y>1 || hi.x<-1 || hi.y<-1) continue;
      if (!materials_ || !uploadedPages_) continue;
      auto m=FrameMaterial(*item);
      struct {glm::mat4 vp,model,normal; glm::vec4 push;} u{vp,item->model,
          glm::mat4(glm::transpose(glm::inverse(glm::mat3(item->model)))),glm::vec4(0)};
      SDL_GPUTextureSamplerBinding page{materialTexture_,materialSampler_};
      SDL_BindGPUFragmentSamplers(pass,0,&page,1);
      SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
      SDL_PushGPUFragmentUniformData(cmd,0,&m,sizeof(m));
      SDL_GPUBufferBinding vb{item->mesh->vertexBuffer,0},ib{item->mesh->indexBuffer,0};
      SDL_BindGPUVertexBuffers(pass,0,&vb,1);
      SDL_BindGPUIndexBuffer(pass,&ib,SDL_GPU_INDEXELEMENTSIZE_32BIT);
      SDL_DrawGPUIndexedPrimitives(pass,item->IndexCount(),1,FirstIndex(*item),0,0);
      ++stats_.shadowDrawCalls;
    }
  }
  SDL_EndGPURenderPass(pass);
  fu.transmit={float(size),std::max(fu.shadow.y,2.f/65535),0,0};
}

void Renderer::ShadowPass(SDL_GPUCommandBuffer* cmd, const RenderSettings& rs, bool debugView, const std::vector<DrawItem>& items,
                          FrameUniforms& fu)
{
  fu.shadow = glm::vec4(0.0f);
  if (!rs.sunShadows || rs.sun.sunIntensity <= 0.0f) return;
  auto casts = [&](const DrawItem& i) { return i.IndexCount() && !i.wireframe && !i.unlit && i.castShadows && GlassTint(i).a>=1; };

  // Fit: the light-space box around every caster's world bounds.
  const glm::vec3 L = SunDirection(rs.sun);
  glm::vec3 lo(1e30f), hi(-1e30f);
  for (const DrawItem& i : items)
    if (casts(i)) {
      glm::vec3 a, b;
      TransformAabb(i.model, i.BoundsMin(), i.BoundsMax(), a, b);
      lo = glm::min(lo, a);
      hi = glm::max(hi, b);
    }
  if (lo.x > hi.x) return;
  const glm::vec3 center = 0.5f * (lo + hi);
  const float radius = 0.5f * glm::length(hi - lo) + 1.0f;
  const glm::vec3 up = std::abs(L.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
  const glm::mat4 view = glm::lookAtRH(center + L * radius, center, up);
  glm::vec3 vlo(1e30f), vhi(-1e30f);
  for (const DrawItem& i : items)
    if (casts(i)) {
      glm::vec3 a, b;
      TransformAabb(view * i.model, i.BoundsMin(), i.BoundsMax(), a, b);
      vlo = glm::min(vlo, a);
      vhi = glm::max(vhi, b);
    }
  constexpr float kMargin = 0.5f;
  const float nearZ = -vhi.z - kMargin, farZ = -vlo.z + kMargin;  // view looks down -z
  const glm::mat4 proj = glm::orthoRH_ZO(vlo.x - kMargin, vhi.x + kMargin, vlo.y - kMargin, vhi.y + kMargin, nearZ, farZ);
  fu.lightViewProj = proj * view;
  const glm::vec2 metresPerTexel = (glm::vec2(vhi - vlo) + 2.0f * kMargin) / static_cast<float>(kShadowSize);
  const float texel = std::max(metresPerTexel.x, metresPerTexel.y);
  const float sunRadius = glm::radians(glm::clamp(rs.sunAngularDiameter, 0.f, 5.f) * 0.5f);
  fu.sunFilter = glm::vec4(metresPerTexel, farZ - nearZ, glm::tan(sunRadius));
  // Legacy scenes can request tens of centimetres of bias. With receiver
  // plane correction that can erase an entire wall. Bound all three offsets.
  const float bias = std::clamp(rs.shadowBias,0.f,std::min(0.01f,texel*0.5f));
  const float normalOffset = std::clamp(rs.shadowNormalBias,0.f,0.5f)*texel;
  const float shellOffset = std::clamp(rs.shadowPush,0.f,1.f)*std::min(texel,0.02f);
  fu.shadow = glm::vec4(1.f, std::max(depthUnit_, bias / (farZ - nearZ)), normalOffset, debugView ? 1.f : 0.f);

  auto drawMap=[&](SDL_GPUTexture* map,const glm::mat4& matrix,float push,bool nearby) {
    const auto rock=nearby ? rockFrame_ : RockShadowState{};
    const bool useRock=rock.shell.Pad()>0;
    const bool atlas=map==nearMap_;
    auto& cache=atlas ? detailCache_ : farCache_;
    std::vector<ShadowKey> keys;
    const bool reusable=CollectCasters(items,push,keys);
    if (reusable && cache.valid && cache.projection==matrix && cache.middle==fu.middleXY && cache.rock==rock && cache.keys==keys) return;
    cache={std::move(keys),matrix,fu.middleXY,reusable,rock};
    const int tiles=atlas && fu.middleXY.w>0 ? 2 : 1;
    glm::mat4 matrices[2]={matrix,matrix};
    int views[2]={-1,-1};
    if(tiles==2) for(int col=0;col<4;++col) for(int axis=0;axis<2;++axis)
      matrices[1][col][axis]=matrix[col][axis]*fu.middleXY.z+matrix[col][3]*fu.middleXY[axis];
    for(int tile=0;tile<tiles;++tile) views[tile]=driven.ShadowView(cmd,matrices[tile],useRock);
    if(driven.failed && driven.active) {submissionFailed_=true;return;}
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = map;
    depth.clear_depth = 1.0f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = false;  // Reuse the same allocation in queue order.
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, nullptr, 0, &depth);
    if (!pass) {
      submissionFailed_ = true;
      return;
    }
    SDL_BindGPUGraphicsPipeline(pass, shadowPipeline_);
    bool maskBound=false;
    for (int tile=0;tile<tiles;++tile) {
      const auto& vp=matrices[tile];
      if (atlas) {
        SDL_GPUViewport region{float(tile*nearSize),0,float(nearSize),float(nearSize),0,1};
        SDL_Rect rect{int(tile*nearSize),0,int(nearSize),int(nearSize)};
        SDL_SetGPUViewport(pass,&region);
        SDL_SetGPUScissor(pass,&rect);
      }
      DrawCasters(cmd,pass,items,vp,tile ? fu.middleParams.z : push,false,map==nearMap_,maskBound,views[tile],useRock);
    }
    SDL_EndGPURenderPass(pass);
  };
  // With the near atlas, even the start of its 84% fade is beyond
  // the 12 m shell. The distant map can stay cached across camera cuts.
  static_assert(.84f*sun::inner>12.1f);
  auto singleMap=[&](){drawMap(shadowMap_,fu.lightViewProj,shellOffset,true);};
  // The near projection shares the far map's depth range and axes, so
  // off-camera roofs still cast shadows. Snap XY to whole shadow texels.
  constexpr float half=sun::inner, step=2*half/nearSize;
  if (submissionFailed_) return;
  if (!quality.nearSun || !rs.nearSunShadows || texel<=step) return singleMap();
  if (!nearMap_) {
    SDL_GPUTextureCreateInfo info{};
    info.type=SDL_GPU_TEXTURETYPE_2D;
    info.usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.format=sunFormat_;
    info.width=2*nearSize; info.height=nearSize;
    info.layer_count_or_depth=info.num_levels=1;
    const auto& budget=gpu_->memory;
    if (budget.Available() && budget.local.used+8ull*nearSize*nearSize+36*MemoryBudget::MiB >=
        budget.local.budget-budget.local.budget/10) return singleMap();
    if (!gpu_->memory.Allow(8ull*nearSize*nearSize)) {submissionFailed_=true;return;}
    if (!(nearMap_=SDL_CreateGPUTexture(gpu_->Device(),&info))) { submissionFailed_=true; return; }
  }
  drawMap(shadowMap_,fu.lightViewProj,shellOffset,false);
  if(submissionFailed_) return;
  const glm::vec2 eye(view*glm::vec4(glm::vec3(fu.cameraPos),1));
  const glm::vec2 xy(sun::Snap(eye.x,half),sun::Snap(eye.y,half));
  const glm::vec2 mid(sun::Snap(eye.x,sun::middle),sun::Snap(eye.y,sun::middle));
  constexpr float pitch=2*sun::middle/nearSize;
  fu.middleXY={(xy-mid)/sun::middle,half/sun::middle,texel>pitch ? 1.f : 0.f};
  fu.middleParams={pitch,normalOffset*pitch/texel,
    std::clamp(rs.shadowPush,0.f,1.f)*std::min(pitch,.02f),
    std::max(depthUnit_,std::min(bias,pitch*.5f)/(farZ-nearZ))};
  fu.nearVP=glm::orthoRH_ZO(xy.x-half,xy.x+half,xy.y-half,xy.y+half,nearZ,farZ)*view;
  fu.nearParams={float(nearSize),step,normalOffset*step/texel,
    std::max(depthUnit_,std::min(bias,step*.5f)/(farZ-nearZ))};
  drawMap(nearMap_,fu.nearVP,std::clamp(rs.shadowPush,0.f,1.f)*step,true);
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------
void Renderer::RenderFrame(const Camera& camera, const RenderSettings& rs, const RenderDebug& debug,
                           const std::vector<Light>& lights, const std::vector<DrawItem>& sceneItems, bool drawIm3d, ImDrawData* imgui)
{
  if (builds_) {
    builds_->Publish();
    if (SurfacesReady() && !surfaces_.ForwardReady()) {
      SDL_Log("Pipeline creation failed. The scene cannot be drawn.");
      submissionFailed_=true;
      return;
    }
    if (builds_->Count()==builds_->groups.size()) {
      builds_->Finish(true);
      builds_.reset();
    }
  }
  static const std::vector<DrawItem> nothing;
  const auto& items=surfaces_.ForwardReady() ? sceneItems : nothing;
  SDL_GPUDevice* dev = gpu_->Device();
  stats_ = {};
  driven.stats={};
  driven.active=false;
  driven.nextView=1;
  driven.counting=false;
  auto& mode=driven.options;
  auto mark=SDL_GetTicksNS();
  auto stage=[&](unsigned index) {
    auto now=SDL_GetTicksNS();
    stageMs[index]=float(now-mark)*1e-6f;
    mark=now;
  };
  quality.Sanitize();
  scale.Sanitize();
  panesThisFrame_={};
  // SDL 3.4.16 skips submit cleanup for a claimed window without a
  // swapchain request. Waiting also retires completed command buffers.
  // Polling a signaled fence alone leaves their resources referenced.
  auto& oldest = inFlight_[inFlightNext_];
  if (oldest) {
    if (!SDL_WaitForGPUFences(dev, true, &oldest, 1)) {
      submissionFailed_ = true;
      return;
    }
    gpuTimers.Retire(inFlightNext_);
    ReadExposure(inFlightNext_);
    SDL_ReleaseGPUFence(dev, oldest);
    oldest = nullptr;
  }
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
  if (!cmd) {
    submissionFailed_ = true;
    return;
  }
  SDL_GPUTexture* swapchain = nullptr;
  uint32_t w = 0, h = 0;
  if (offscreen_) {
    // Hidden window (automated runs): no swapchain; render at the window's size.
    int iw = 0, ih = 0;
    SDL_GetWindowSizeInPixels(gpu_->Window(), &iw, &ih);
    w = static_cast<uint32_t>(std::max(iw, 1));
    h = static_cast<uint32_t>(std::max(ih, 1));
  } else if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, gpu_->Window(), &swapchain, &w, &h)) {
    submissionFailed_ = true;
    SDL_CancelGPUCommandBuffer(cmd);
    return;
  } else if (!swapchain) {
    if (!SDL_SubmitGPUCommandBuffer(cmd)) submissionFailed_ = true;
    return;
  }
  stats_.acquireMs=float(SDL_GetTicksNS()-mark)*1e-6f;
  // Never query captures or reset a range before its submit fence has retired.
  gpuTimers.Begin(dev,cmd,inFlightNext_,measureGPU && capturePath_.empty(),debug.comparisonFrame);
  auto abandonFrame = [&] {
    gpuTimers.Submitted(false);
    cloudNoiseReady_=false;
    localCache_.valid=farCache_.valid=detailCache_.valid=false;
    submissionFailed_ = true;
    fogValid_=false;
    smaa_.valid=false;
    if (swapchain) {
      if(!SDL_SubmitGPUCommandBuffer(cmd)) uploadedReflections_.reset();
    } else {
      SDL_CancelGPUCommandBuffer(cmd);
      uploadedReflections_.reset();
    }
  };
  // Offscreen frames and captures render into a texture; a capture is then
  // blitted to the swapchain (when there is one) and downloaded.
  SDL_GPUTexture* target = swapchain;
  SDL_GPUTexture* captureTexture = nullptr;
  if (!capturePath_.empty() || offscreen_) {
    captureTexture = EnsureTarget(w, h);
    if (!captureTexture) return abandonFrame();
    target = captureTexture;
  }

  // The 3D view's rectangle in the target.
  SDL_GPUViewport view3d{0, 0, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
  if (viewRect_.z >= 1.0f && viewRect_.w >= 1.0f) {
    view3d.x = std::clamp(std::floor(viewRect_.x), 0.0f, static_cast<float>(w) - 1.0f);
    view3d.y = std::clamp(std::floor(viewRect_.y), 0.0f, static_cast<float>(h) - 1.0f);
    view3d.w = std::clamp(std::floor(viewRect_.z), 1.0f, static_cast<float>(w) - view3d.x);
    view3d.h = std::clamp(std::floor(viewRect_.w), 1.0f, static_cast<float>(h) - view3d.y);
  }
  const auto displayView=view3d;
  const SDL_Rect displayRect{int(view3d.x),int(view3d.y),int(view3d.w),int(view3d.h)};
  stats_.displaySize={displayRect.w,displayRect.h};
  stats_.renderSize=stats_.displaySize;
  const glm::ivec2 windowSize{int(w),int(h)};
  auto internal=windowSize;
  if (scale.mode!=RenderScale::Native) {
    const auto scaled=scale.Input(int(w),int(h));
    stats_.fsr=PrepareFsr(scaled,windowSize);
    if (stats_.fsr) {
      internal=scaled;
      stats_.renderSize=scale.Input(displayRect.w,displayRect.h);
      // Only the scene uses internal pixels. The final composite, Im3d,
      // ImGui, picking and screenshots all keep the original viewport.
      view3d={0,0,float(stats_.renderSize.x),float(stats_.renderSize.y),0,1};
    }
  }
  if (!stats_.fsr && fsr_.input) ReleaseFsr(false);
  if (!gpu_->memory.Failure().empty()) return abandonFrame();
  if (int(depthW_)!=internal.x || int(depthH_)!=internal.y)
    fogValid_=glassValid_=ssrValid_=false;
  EnsureDepth(internal.x,internal.y);
  if (submissionFailed_ || !depth_) return abandonFrame();
  const SDL_Rect scissor3d{int(view3d.x),int(view3d.y),int(view3d.w),int(view3d.h)};

  // Frame constants.
  const glm::mat4 view = camera.View();
  const glm::mat4 proj = camera.Projection(displayView.w / displayView.h);
  FrameUniforms fu{};
  const glm::mat4 steadyVP=proj*view;
  // Diagnostic colours are exact values. Never blend or move them.
  const bool plain=adaptiveView || mode.clusterView || mode.lightView || fogView || reflectionView ||
    debug.rawSunShadow || debug.bakedSun || debug.shadowDiagnostic || debug.sunVisibility ||
    debug.skyVisibility || debug.surfelLighting || debug.probeLighting;
  stats_.antialias=PrepareSmaa(cmd,plain ? 0 : camera.Orthographic() ? std::min(quality.antialias,int(RenderQuality::Smaa1x)) : quality.antialias,internal);
  gpu_->keepPoses=stats_.antialias>=RenderQuality::SmaaT2x;
  const bool screenLight=(!plain || reflectionView==12) && sampleDepth_ && !camera.Orthographic();
  int occlusionScale=screenLight && rs.ambientOcclusion && quality.ambientOcclusion ? 3-quality.ambientOcclusion : 0;
  const bool contacts=screenLight && rs.contactShadows && quality.contactShadows;
  const bool sunContact=contacts && rs.sunShadows && rs.sun.sunIntensity>0;
  const bool lampContact=contacts && quality.contactLamps>0 && !mode.isolateLocal && !mode.skipMaps &&
    std::any_of(lights.begin(),lights.end(),[](const Light& l) {return l.enabled && l.castShadows && l.intensity>0;});
  bool contactShadows=sunContact || lampContact;
  // Shadow maps of the strongest lamps get their own pass. Inspection views
  // count the work in the surface shader, so they keep it there.
  const auto casters=mode.skipMaps || mode.skipFilter || mode.isolateLocal ? 0 :
    std::count_if(lights.begin(),lights.end(),[](const Light& l) {return l.enabled && l.castShadows && l.intensity>0;});
  int lampMask=casters && sampleDepth_ && !camera.Orthographic() && !mode.lightView && mode.lampMask ?
    int(std::min<ptrdiff_t>((casters+3)/4,LightBudget::maskLayers)) : 0;
  PrepareOcclusion(occlusionScale,contactShadows,lampMask,internal);
  const bool traceOcclusion=occlusionScale || contactShadows;
  stats_.occlusionScale=occlusionScale;
  glm::vec3 jitter(0);
  if (gpu_->keepPoses) {
    // The camera moves a quarter pixel right and down, so the picture moves left
    // and up, then the reverse. The area table undoes exactly this shift.
    const float side=smaa_.frame&1 ? .5f : -.5f;
    jitter={side/view3d.w,-side/view3d.h,0};
    smaa_.vp=glm::dmat4(proj)*glm::dmat4(view);
  }
  fu.viewProj = glm::translate(glm::mat4(1),jitter)*steadyVP;
  fu.invViewProj = glm::inverse(fu.viewProj);
  fu.cameraPos = glm::vec4(camera.Eye(), static_cast<float>(SDL_GetTicks()) * 0.001f);
  fu.sunDir = glm::vec4(SunDirection(rs.sun), rs.sun.sunIntensity);
  fu.sunColor = glm::vec4(rs.sun.sunColor.rgb, camera.Orthographic() ? -1.f : 1.f);
  const auto& aa=rs.specularAA;
  fu.skyTop = glm::vec4(rs.sun.skyTop.rgb,quality.specularAA && aa.enabled && !camera.Orthographic() ? std::clamp(aa.variance,0.f,1.f) : 0.f);
  fu.skyHorizon = glm::vec4(rs.sun.skyHorizon.rgb,std::clamp(aa.threshold,0.f,1.f));
  fu.ground = glm::vec4(rs.sun.ground.rgb, 1);
  fu.fog = glm::vec4(rs.fogColor.rgb, glm::clamp(rs.fogDensity,0.f,100.f));
  fu.fogHeight = glm::vec4(glm::clamp(rs.fogBaseHeight,-100000.f,100000.f),
      glm::clamp(rs.fogFalloff,0.f,10.f),glm::clamp(rs.fogStart,0.f,100000.f),
      glm::clamp(rs.fogSkyDistance,0.f,100000.f));
  sealedView_=rs.sunContainment && std::any_of(items.begin(),items.end(),
      [](const DrawItem& item){return item.sealedView;});
  const SunCover* activeCover=nullptr;
  if (rs.sunContainment) for (const auto& item:items) if (item.cover) {
    activeCover=item.cover.get();
    fu.coverGrid=activeCover->grid;
    std::copy_n(activeCover->openings,2*SunCover::capacity,fu.coverOpenings);
    break;
  }

  // Lights.
  LocalShadows local;
  std::vector<GpuLight> gpuLights,fogLights;
  const glm::vec3 gridEye(fu.cameraPos);
  glm::vec3 lightMin(FLT_MAX),lightMax(-FLT_MAX);
  SubmittedLights submitted;
  unsigned sourceIndex=0;
  lightDistances.Sanitize();
  const bool useDistance=lightDistances.lightEnd>0 || lightDistances.shadowEnd>0;
  std::vector<const Light*> enabled;
  std::vector<float> fades;
  for (const Light& l:lights) if (l.enabled) {
    enabled.push_back(&l);
    fades.push_back(lightDistances.Evaluate(useDistance ? glm::distance(gridEye,l.position) : 0.f).light);
  }
  // Only a level with too many lamps pays for choosing.
  std::vector<bool> chosen;
  if (enabled.size()>kMaxLights)
    chosen=LightBudget::Choose(enabled,fades,debug.playerLights,kMaxLights,gridEye,Frustum::FromViewProjection(steadyVP),driven.stats.overBudget);
  float lightReach=0;
  std::vector<float> contactValues; // per submitted lamp, 0 for none
  std::vector<float> maskValues;
  const auto lampView=Frustum::FromViewProjection(steadyVP);
  for (const Light* source : enabled) {
    const Light& l=*source;
    if (mode.isolateLocal) break;
    const unsigned original=sourceIndex++;
    const auto fade=lightDistances.Evaluate(useDistance ? glm::distance(gridEye,l.position) : 0.f);
    if (fade.light<=0) {++driven.stats.distanceCulled; continue;}
    if (!chosen.empty() && !chosen[original]) continue;
    const bool player=submitted.Keep(original,debug.playerLights,debug.sceneLightBegin,debug.sceneLightEnd);
    GpuLight g{};
    g.positionRange = glm::vec4(l.position, std::max(l.range, 0.01f));
    g.colorIntensity = glm::vec4(l.color.rgb, l.intensity*fade.light);
    if (l.type == LightType::Spot) {
      const float outer = glm::radians(std::clamp(l.spotAngleDeg, 1.f, LightSettings::maxSpotAngle) * 0.5f);
      const float inner = outer * (1.0f - glm::clamp(l.spotSoftness, 0.0f, 1.0f));
      g.direction = glm::vec4(RotationMatrix(l.rotationDeg) * glm::vec3(0, 0, -1), std::cos(outer));
      g.extra = glm::vec4(std::cos(inner) + 1e-4f, 0, 0, 0);
    } else {
      g.direction = glm::vec4(0, -1, 0, -2.0f);
    }
    const bool activeLamp=l.intensity>0 && l.range>0 && glm::any(glm::greaterThan(glm::vec3(g.colorIntensity),glm::vec3(0)));
    if (!activeLamp) g.colorIntensity.w=0;
    else {
      lightMin=glm::min(lightMin,l.position-g.positionRange.w);
      lightMax=glm::max(lightMax,l.position+g.positionRange.w);
      lightReach=std::max(lightReach,glm::distance(gridEye,l.position)+g.positionRange.w);
      ++driven.stats.lamps;
      if (l.castShadows && fade.shadow<=0) ++driven.stats.shadowsCulled;
      if(l.type==LightType::Spot) ++driven.stats.spots;
      else ++driven.stats.points;
    }
    const bool shadowed=l.castShadows && !mode.skipMaps && fade.shadow>0;
    const int first=activeLamp && shadowed ? local.Add(l) : 0;
    maskValues.push_back(activeLamp && shadowed ? LightBudget::Importance(l,gridEye,lampView)*fade.shadow : 0.f);
    // A lamp carried at the eye hides its contact shadows behind their casters.
    contactValues.push_back(lampContact && activeLamp && shadowed && glm::distance(gridEye,l.position)>.5f ?
                            LightBudget::Importance(l,gridEye,lampView)*fade.shadow : 0.f);
    g.extra.y=SubmittedLights::ShadowAddress(first,fade.shadow);
    g.extra.z = depthUnit_;
    g.extra.w = std::clamp(l.emitterRadius, 0.f, .5f);
    gpuLights.push_back(g);
    // Depth precision is always positive. Only the surface copy uses its
    // sign for the relief flag. Fog keeps the unmodified precision.
    if (l.heightFieldShadows && fade.shadow>0) gpuLights.back().extra.z=-depthUnit_;
    // Keep order so the player priority boundary survives disabled lamps.
    g.colorIntensity.w*=l.lightsFog && !mode.isolateFog ? std::clamp(l.fogScattering,0.f,5.f) : 0.f;
    // Negative means deliberately unshadowed. Keep the fractional fade
    // even when no face fits. Fog fades from occluded to unshadowed.
    if (!shadowed) g.extra.y=-1;
    const float gain=player ? rs.flashlightShafts : rs.localShafts;
    g.colorIntensity.w*=std::clamp(gain,0.f,5.f);
    fogLights.push_back(g);
  }
  const auto contactLamps=LightBudget::ChooseContacts(contactValues,quality.contactLamps);
  if (!sunContact && !contactLamps.lamps.w) contactShadows=false;
  const auto lightDomain=DistantLightDomain::Fit(lightMin,lightMax);
  fu.params = glm::vec4(rs.exposure, rs.ambient, static_cast<float>(gpuLights.size()), debug.grid ? 1.0f : 0.0f);
  fu.localDebug=glm::vec4(mode.skipDirect,mode.skipBounce,mode.skipFilter,mode.fastPCSS);
  frameMaterials_.clear();
  if (!UploadMaterials(cmd)) {
    submissionFailed_ = true;
    SDL_Log("Material upload stopped by allocation or device guard");
    return abandonFrame();
  }
  UploadVolume(cmd, skyVolume_, skyUploaded_, skyTexture_, false);
  if (submissionFailed_) return abandonFrame();
  UploadVolume(cmd, surfaceVolume_, surfaceUploaded_, surfaceTexture_, true);
  if (submissionFailed_) return abandonFrame();
  if (surfaceUploaded_) {
    const auto& v = *surfaceUploaded_;
    const auto logical = v.dims / glm::ivec3(3,2,2);
    const auto extent = glm::vec3(logical)*v.cell;
    fu.surfaceMin = glm::vec4(v.origin,v.fineDepthBands ? 6.f : TileDetailSlots(v) ? 5.25f : 1.f + float(v.layout));
    if(v.preciseBounce) fu.surfaceMin.w+=.125f;
    // Codes 5 through 6.125 belong to surface tiles. Probes never bind
    // vertex lighting and have their own pixel shader decode.
    if(v.layout==SurfaceLayout::StaticProbes) fu.surfaceMin.w=7.f;
    fu.surfaceScale = glm::vec4(1.f/extent,glm::clamp(rs.indirectIntensity,0.f,4.f));
    if (v.layout != SurfaceLayout::Dense)
      fu.surfaceScale = glm::vec4(1.f/v.cell, float(v.pageCount), float(v.dims.z), fu.surfaceScale.w);
    if(v.layout==SurfaceLayout::StaticProbes && v.probeGrid.x) {
      // Negative Y marks a compact field. Two ten-bit dimensions fit exactly.
      fu.surfaceScale.y=-float(v.probeGrid.x+1024*v.probeGrid.y);
      fu.surfaceScale.z=float(v.probeGrid.z);
    }
    fu.transport = glm::vec4(glm::clamp(rs.firstBounce,0.f,4.f),glm::clamp(rs.secondBounce,0.f,4.f),
                             float(submitted.sceneBegin),float(submitted.sceneEnd));
  }
  if (skyUploaded_ && (rs.skyOcclusion || debug.probeLighting || debug.bakedSun)) {
    const SkyVolume& v = *skyUploaded_;
    const glm::vec3 size = glm::vec3(v.dims) * v.cell;
    const bool layered = v.texels.size() == size_t(v.dims.x) * v.dims.y * v.dims.z * SkyVolume::worldStride;
    fu.skyVolumeMin = glm::vec4(v.origin, layered ? 4.f : 1.f);
    fu.skyVolumeScale = glm::vec4(1.0f / size, rs.skyBounce);
  }
  fu.skyParams = glm::vec4(glm::clamp(rs.skyAmbientFloor, 0.0f, 1.0f), rs.skyOcclusion ? 1.0f : 0.0f, debug.skyVisibility ? 1.0f : 0.0f,
                           skyUploaded_ ? std::min(0.5f, 0.55f * skyUploaded_->cell) : 0.0f);

  // Diagnostic modes share the existing volume binding and exposure.
  if (debug.surfelLighting || debug.probeLighting) {
    fu.params.x *= debug.indirectGain;
    fu.skyParams.z = debug.surfelLighting ? 2.f : debug.includeProbeSky ? 4.f : 3.f;
    if (debug.surfelLighting && debug.surfaceDiagnostic &&
        (debug.surfaceDiagnostic<=5 || debug.surfaceDiagnostic>=12 || fu.surfaceMin.w>4.5f))
      fu.skyParams.z = 4.f + float(debug.surfaceDiagnostic);
  }

  // im3d vertex data: all draw lists packed into one storage buffer.
  struct Im3dDraw {
    uint32_t mode, base, count;
  };
  std::vector<Im3dDraw> im3dDraws;
  uint32_t im3dBytes = 0;
  if (drawIm3d) {
    for (uint32_t i = 0; i < Im3d::GetDrawListCount(); ++i) {
      const Im3d::DrawList& dl = Im3d::GetDrawLists()[i];
      const uint32_t mode = dl.m_primType == Im3d::DrawPrimitive_Triangles ? 0u
                            : dl.m_primType == Im3d::DrawPrimitive_Lines   ? 1u
                                                                           : 2u;
      constexpr uint32_t maxBytes=256u*1024*1024-kMaxLights*sizeof(GpuLight);
      if (dl.m_vertexCount>(maxBytes-im3dBytes)/sizeof(Im3d::VertexData)) return abandonFrame();
      im3dDraws.push_back({mode, im3dBytes / static_cast<uint32_t>(sizeof(Im3d::VertexData)), dl.m_vertexCount});
      im3dBytes += dl.m_vertexCount * static_cast<uint32_t>(sizeof(Im3d::VertexData));
    }
    EnsureIm3dCapacity(im3dBytes);
    if (!im3dBuffer_ || im3dBytes > im3dCapacity_) return abandonFrame();
  }

  // Upload lights + im3d vertices in one copy pass.
  const uint32_t lightBytes = static_cast<uint32_t>(gpuLights.size() * sizeof(GpuLight));
  static_assert(sizeof(GpuLight)==64 && kMaxLights==256);
  constexpr uint32_t lampBytes=kMaxLights*sizeof(GpuLight);
  constexpr uint32_t gridBytes=lampBytes+sizeof(FogGrid);
  const ActiveFogZones activeZones(rs);
  const bool fogUpload=quality.volumetricFog && rs.volumetricFog && (fu.fog.a>0 || activeZones.count>0);
  screenFogActive=!mode.clusterView && rs.screenSpaceFog && fogUpload && sampleDepth_ &&
    fogView!=6 && !debug.sunVisibility && !debug.rawSunShadow &&
    !debug.bakedSun && !debug.shadowDiagnostic && fu.skyParams.z==0;
  if (screenFogActive) screenFogActive=PrepareScreenFog(quality.ScreenSize(scissor3d.w,scissor3d.h));
  if (screenRaw_ && (!fogUpload || !rs.screenSpaceFog)) ReleaseScreenFog();
  if (fogUpload && !fogLightsBuffer_) {
    fogLightsBuffer_=gpu_->CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,gridBytes);
    if (!fogLightsBuffer_) return abandonFrame();
  }
  const bool liveView=!captureTexture || deviceCheck_;
  const bool experimental=(mode.camera || mode.shadows || (mode.lights && gpuLights.size()>ForwardGrid::threshold)) && (liveView || tileClusters_);
  driven.stats.largeView=!DrivenSettings::FitsPyramid(view3d.w,view3d.h);
  const bool gpuReady=experimental && !driven.failed && driven.Init(*gpu_);
  if(mode.Enabled()) driven.stats.status=gpuReady ? "GPU path ready" :
    experimental ? "CPU fallback: optional GPU resources unavailable" :
    !mode.camera && !mode.shadows && gpuLights.size()<=ForwardGrid::threshold ?
      "Direct loop: up to two lights" : "CPU fallback: capture";
  if (!gpu_->memory.Failure().empty()) return abandonFrame();
  const bool gpuGrid=gpuReady && mode.lights && gpuLights.size()>ForwardGrid::threshold;
  const bool clustered=gpuLights.size()>ForwardGrid::threshold && !gpuGrid;
  const uint32_t forwardBytes=lightBytes+(clustered ? sizeof(ForwardGrid) : 0);
  const uint32_t gridOffset=forwardBytes+im3dBytes;
  const uint32_t uploadBytes=gridOffset+(fogUpload ? gridBytes : 0);
  if (uploadBytes > 0) {
    if (uploadBytes > uploadCapacity_) {
      if (!gpu_->memory.Allow(std::max(uploadBytes, uploadCapacity_ * 2))) return abandonFrame();
      SDL_GPUTransferBufferCreateInfo ti{};
      ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
      ti.size = std::max(uploadBytes, uploadCapacity_ * 2);
      auto* next = SDL_CreateGPUTransferBuffer(dev, &ti);
      if (!next) return abandonFrame();
      if (upload_) SDL_ReleaseGPUTransferBuffer(dev, upload_);
      upload_ = next;
      uploadCapacity_ = ti.size;
    }
    auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev, upload_, true));
    if (!mapped) return abandonFrame();
    if (lightBytes) std::memcpy(mapped, gpuLights.data(), lightBytes);
    if (clustered) {
      static thread_local ForwardGrid clusters;
      std::memset(&clusters,0,sizeof(clusters));
      for(unsigned i=0;i<gpuLights.size();++i) {
        auto sphere=gpuLights[i].positionRange;
        if(gpuLights[i].colorIntensity.w>0) {
          clusters.Insert(glm::vec3(sphere)-gridEye,sphere.w,i,gpuLights[i].direction);
          clusters.InsertDistant(lightDomain,sphere,i);
        }
      }
      std::memcpy(mapped+lightBytes,&clusters,sizeof(clusters));
    }
    uint32_t offset = forwardBytes;
    if (drawIm3d) {
      for (uint32_t i = 0; i < Im3d::GetDrawListCount(); ++i) {
        const Im3d::DrawList& dl = Im3d::GetDrawLists()[i];
        const uint32_t bytes = dl.m_vertexCount * static_cast<uint32_t>(sizeof(Im3d::VertexData));
        std::memcpy(mapped + offset, dl.m_vertexData, bytes);
        offset += bytes;
      }
    }
    if (fogUpload) {
      const float reach=activeZones.GridReach(std::clamp(rs.fogReach,2.f,150.f),fu.fogHeight.z,screenFogActive);
      const float scale=FogGrid::Side/(2.f*reach);
      fu.fogGrid=glm::vec4(glm::vec3(fu.cameraPos)-reach,scale);
      // Player first, then strongest estimated contribution at the camera.
      auto priority=[&](const GpuLight& l) {
        const auto d=glm::vec3(l.positionRange-fu.cameraPos);
        return l.colorIntensity.w/(1.f+glm::dot(d,d));
      };
      const size_t players=std::min<size_t>(submitted.players,fogLights.size());
      std::stable_sort(fogLights.begin()+players,fogLights.end(),
        [&](const auto& a,const auto& b){return priority(a)>priority(b);});
      FogGrid grid{};
      for (uint32_t i=0;i<fogLights.size();++i) {
        const auto& lamp=fogLights[i];
        if (lamp.extra.y==0 || lamp.colorIntensity.w<=0) continue;
        stats_.droppedFogLights+=grid.Insert((glm::vec3(lamp.positionRange)-glm::vec3(fu.fogGrid))*scale,
                                             lamp.positionRange.w*scale,i,lamp.direction);
      }
      if (lightBytes) std::memcpy(mapped+gridOffset,fogLights.data(),lightBytes);
      std::memset(mapped+gridOffset+lightBytes,0,lampBytes-lightBytes);
      if(mode.lightView || mode.showTiles)
        for(size_t i=0;i<grid.cells.size();++i) stats_.fogCounts[i]=static_cast<unsigned char>(grid.cells[i].x);
      std::memcpy(mapped+gridOffset+lampBytes,&grid,sizeof(grid));
    }
    SDL_UnmapGPUTransferBuffer(dev, upload_);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) return abandonFrame();
    if (lightBytes) {
      SDL_GPUTransferBufferLocation src{upload_, 0};
      SDL_GPUBufferRegion dst{lightBuffer_, 0, forwardBytes};
      SDL_UploadToGPUBuffer(copy, &src, &dst, true);
    }
    if (fogUpload) {
      SDL_GPUTransferBufferLocation src{upload_,gridOffset};
      SDL_GPUBufferRegion dst{fogLightsBuffer_,0,gridBytes};
      SDL_UploadToGPUBuffer(copy,&src,&dst,false);
    }
    if (im3dBytes) {
      SDL_GPUTransferBufferLocation src{upload_, forwardBytes};
      SDL_GPUBufferRegion dst{im3dBuffer_, 0, im3dBytes};
      SDL_UploadToGPUBuffer(copy, &src, &dst, true);
    }
    SDL_EndGPUCopyPass(copy);
  }
  ViewSlices viewSlices;
  if(gpuGrid) {
    gpuTimers.EndPass("Uploads");
    if (mode.viewSlices && !camera.Orthographic())
      viewSlices=ViewSlices::Fit(view,glm::translate(glm::mat4(1),jitter)*proj,lightReach);
    driven.Lights(cmd,lightBuffer_,gridEye,unsigned(gpuLights.size()),lightDomain,viewSlices);
    if(!driven.stats.lights) return abandonFrame();
    gpuTimers.EndPass("Light clusters");
  }
  auto* forwardLights=driven.stats.lights ? driven.grid : lightBuffer_;
  if(!UploadReflections(cmd)) return abandonFrame();
  SDL_GPUBuffer* shadingBuffers[]={forwardLights,probeBuffer_ ? probeBuffer_ : forwardLights};
  if (imgui) ImGui_ImplSDLGPU3_PrepareDrawData(imgui, cmd);
  auto start = SDL_GetTicksNS();
  auto finishPass = [&](unsigned index) {
    const auto now = SDL_GetTicksNS();
    cpuPassMs[index] = float(now - start) * 1e-6f;
    start = now;
  };
  ClassifyGlass(items);
  stage(0);
  const bool gpuCamera=gpuReady && mode.camera && surfaces_.forward[SurfaceSet::Solid][SurfaceSet::Record][SurfaceSet::General] && (!sampleDepth_ || driven.prepass);
  if(mode.camera && gpuReady && !gpuCamera) driven.stats.status="CPU fallback: vertex pipeline unavailable";
  fu.fogViewport={view3d.x,view3d.y,1.f/view3d.w,1.f/view3d.h};
  LocalProjections projections{};
  for (size_t i=0;i<local.faces.size();++i) {
    projections[i]=local.faces[i].projection;
    fu.localTiles[i]=local.faces[i].tile;
  }
  static const SunCover emptyCover{};
  const auto& cover=activeCover ? *activeCover : emptyCover;
  // Share the exact visible ranges and order between depth and colour.
  const bool freeze=mode.clusterView && mode.freezeClusters;
  const float liveScale=std::abs(proj[1][1])*view3d.h*.5f;
  if (freeze && !driven.frozen) {
    driven.frozenVP=fu.viewProj;
    driven.frozenScale=liveScale;
  }
  driven.frozen=freeze;
  const auto& cullVP=freeze ? driven.frozenVP : fu.viewProj;
  const auto frustum=Frustum::FromViewProjection(cullVP);
  // Current depth and blockers are invalid for a frozen camera.
  const bool occlusion=quality.occlusion && !freeze;
  using Candidate=DrawCandidate;
  std::vector<Candidate> solid,panes;
  std::vector<const DrawItem*> wires;
  const bool wantHierarchy=!freeze && gpuCamera && mode.hiz && sampleDepth_ && !driven.stats.largeView;
  bool reuseDepth=screenFogActive || wantHierarchy || traceOcclusion;
  const auto snow = materials_ && uploadedPages_ ? materials_->ResolveSnow(*uploadedPages_) : SnowLayer{};
  const auto cliff = materials_ && uploadedPages_ ? materials_->ResolveCliff(*uploadedPages_) : CliffLayer{};
  const bool reliefView=quality.ReliefActive() && !camera.Orthographic() && !mode.clusterView;
  RockShellUniforms shell;
  // Cutouts have a different camera depth VS. If a terrain run uses that
  // path, keep the entire terrain on its original vertices, including the
  // opaque neighbour. Ordinary cutout props do not affect terrain.
  const auto terrainRun=[](const auto& entry) {return entry.first->solidBehind;};
  if (reliefView && materials_ && uploadedPages_ &&
      std::none_of(masks_.begin(),masks_.end(),terrainRun) &&
      std::none_of(glassItems_.begin(),glassItems_.end(),terrainRun)) {
    const auto base=materials_->TerrainCoat(materials_->rock,*uploadedPages_);
    shell=RockShellUniforms::Make(glm::vec3(fu.cameraPos),base.params,cliff,snow);
  }
  const auto shellPad=[&](const DrawItem& item) {
    return shell.Pad()>0 && item.solidBehind && item.staticSurface && item.model==glm::mat4(1) ?
           shell.Pad() : 0.f;
  };
  const auto cameraBounds=[&](const DrawItem& item,glm::vec3& lo,glm::vec3& hi) {
    TransformAabb(item.model,item.BoundsMin(),item.BoundsMax(),lo,hi);
    const float pad=shellPad(item);
    lo-=pad;
    hi+=pad;
  };
  // Virtual pages and fixed tiles need the original surface owner for each lookup.
  const bool ownerPages=(fu.surfaceMin.w>=2.5f && fu.surfaceMin.w<=3.5f) ||
                        (fu.surfaceMin.w>4.5f && fu.surfaceMin.w<7.f);
  // Camera depth, colour and nearby shadows share one immutable cut.
  // Draw items, bake receivers and collision retain their base mesh.
  TerrainDetail* detail=nullptr;
  if(quality.SubdivisionActive() && shell.Pad()>0 && !ownerPages) {
    if(!terrainDetail_) terrainDetail_=std::make_shared<TerrainDetail>();
    TerrainRefinement::View view{glm::vec3(fu.cameraPos),camera.Forward(),fu.viewProj,
                                       liveScale,shell.Pad(),quality.detailPages<=6};
    terrainDetail_->Bounds(view,shell,*uploadedPages_);
    if(terrainDetail_->Update(*gpu_,cmd,view,items)) {
      detail=terrainDetail_.get();
      stats_.refinedChunks=unsigned(detail->ranges.size());
      stats_.extraTriangles=detail->added;
    }
  }
  const auto refinement=[&](const DrawItem& item) {
    return detail ? detail->Find(item) : nullptr;
  };
  const auto cameraMesh=[&](const DrawItem& item) {
    return refinement(item) ? &detail->buffers : item.mesh;
  };
  const auto* atlas=surfaceUploaded_.get();
  const unsigned terrainSize=atlas ? TerrainCount(*atlas):0;
  const unsigned terrainBase=terrainSize ? TerrainStart(*atlas):0;
  // The regular and GPU-driven vertex shaders must both unpack the two
  // bands before interpolation. Preserve the existing atlas and bindings.
  static_assert(60u*14400u<=TILE_STRIDE_MASK);
  const unsigned terrainStride=terrainSize ?
      (14400u*((atlas->dims.z-8)/2) | TileTransfer(atlas->preciseBounce,fu.skyParams.z)) : 0u;
  auto terrainCode=[&](const DrawItem& item)->unsigned {
    if(!terrainSize || item.terrainVolume!=atlas || !item.staticSurface || (!item.solidBehind && !item.staticImport && !item.mappedBrush) ||
       !item.terrainCount || item.terrainCount!=item.mesh->vertexCount || item.terrainFirst>=terrainSize ||
       item.terrainCount>terrainSize-item.terrainFirst || item.mesh->pageVertexFirst>=SceneTable::vertexBias) return 0;
    return SceneTable::TerrainCode(item.terrainFirst,item.mesh->pageVertexFirst);
  };
  // One table of scene records feeds the camera and every shadow view.
  const bool tabled=gpuReady && (gpuCamera || mode.shadows);
  // Colour can follow the culled runs once the depth prepass has settled
  // visibility. Its shader leaves lamp shadows to RunLampMask. Inspection views count or recolour
  // single draws, so those keep the per-draw path.
  const bool direct=tabled && wantHierarchy && mode.multidraw && driven.depthMulti && surfaces_.ImageReady() &&
      (lampMask || !casters) && !mode.clusterView && !adaptiveView;
  auto& memory=sceneMemory_;
  bool keep=false;
  if(tabled) {
    auto& table=driven.table;
    driven.base=items.data();
    const RecordKey key{atlas,terrainBase,terrainSize,detail ? detail->generation+1 : 0,shell.Pad(),
        atlas ? atlas->cell : 0.f,mode.error,
        surfaceUploaded_ && surfaceUploaded_->layout==SurfaceLayout::BakedTiles,
        atlas && atlas->preciseBounce,mode.importedClusters};
    keep=direct && memory.valid && memory.records==key && memory.items.size()==items.size();
    memory.valid=false; // until this frame's rows are on their way
    memory.records=key;
    memory.items.resize(items.size());
    memory.bounds.resize(items.size());
    memory.changed.clear();
    // Opaque first. A cutout or sorted pane uses one culling-only
    // record and retains its original material and vertex pipeline.
    std::vector<uint8_t> categories(items.size());
    unsigned remaining=0;
    for(unsigned i=0;i<items.size();++i) {
      const auto& item=items[i];
      uint8_t kind=3,flags=0;
      // Tiny, fragmented paint strokes use ordinary draws instead of
      // consuming one scene record each with the entire chunk's bounds.
      if(item.IndexCount() && !item.wireframe && item.firstIndex%3==0 && item.IndexCount()%3==0 &&
         !(item.solidBehind && item.IndexCount()<48 && item.IndexCount()!=item.mesh->indexCount)) {
        kind=GlassTint(item).a<1 ? 2 : masks_.contains(&item) ? 1 : 0;
        if(kind==2 && !gpuCamera) kind=3;
      }
      if(kind==0) {
        if(shellPad(item)>0) flags|=DrivenScene::Shell;
        if(refinement(item)) flags|=DrivenScene::Refined;
      }
      categories[i]=kind;
      if(kind<3) ++remaining;
      bool fresh=true;
      if(direct) {
        const auto change=keep ? memory.items[i].Compare(item,kind,flags,activeCover) : ItemMemory::Change::Shape;
        if(change==ItemMemory::Change::Shape) keep=false;
        fresh=change!=ItemMemory::Change::None;
        if(fresh) {
          memory.items[i].Store(item,kind,flags,activeCover);
          memory.changed.push_back(i);
        }
      }
      if(fresh && item.IndexCount()) cameraBounds(item,memory.bounds[i].first,memory.bounds[i].second);
    }
    const auto clustersOf=[&](unsigned i) {
      std::span<const ClusterRange> clusters;
      const auto& item=items[i];
      if(!categories[i] && !refinement(item) && ClusterCandidate(item,mode.importedClusters))
        clusters=ClusterLod::Match(*item.mesh->clusters,item.firstIndex,item.IndexCount());
      return clusters;
    };
    const auto writeRows=[&](unsigned i,std::span<const ClusterRange> clusters) {
      const auto& item=items[i];
      const auto* refined=refinement(item);
      const auto span=table.spans[i];
      const auto normal=glm::mat4(glm::transpose(glm::inverse(glm::mat3(item.model))));
      const auto stretch=item.staticImport && !clusters.empty()?ClusterLod::ErrorScale(item.model):1.f;
      for(unsigned j=0;j<span.count;++j) {
        auto& row=table.records[span.first+j];
        row.model=item.model;
        row.normal=normal;
        row.group={1,0,item.surfaceOwner,terrainCode(item)<<2};
        if(!clusters.empty()) {
          const auto& r=clusters[j];
          auto lo=r.lo,hi=r.hi;
          if(item.staticImport) ClusterLod::WorldBounds(r,item.model,lo,hi);
          row.group.w|=SceneTable::ClusterFlags(item.staticSurface,key.tiled,row.group.w!=0 && item.terrainLod);
          // A mapped parent must not replace the leaf until the texture
          // has faded to its vertex samples. Keep geometric cuts elsewhere.
          float error=r.error*stretch;
          if(r.depth && item.terrainLod && terrainCode(item) && atlas->preciseBounce) {
            error=std::max(error,atlas->cell*std::clamp(mode.error,.25f,3.f)/TILE_LOD_PITCH);
            if(item.solidBehind)
              error=std::max(error,r.lighting ? r.lighting->error:TerrainProxy::reject);
          }
          const float pad=shellPad(item);
          row.lo={lo-pad,error};
          row.hi={hi+pad,float(1+r.depth)};
          row.group.y=r.parent?span.first+r.parent:0;
          row.draw={item.mesh->pageFirst+r.first,r.count,item.mesh->pageFirst+r.coarseFirst,r.coarseCount};
        } else {
          row.lo={memory.bounds[i].first,0}; row.hi={memory.bounds[i].second,0};
          // Camera and nearby shadow views use the same refined range.
          // Retain the original address for the distant sun map.
          auto alt=refined ? TerrainDetail::Remap(*refined,item) : glm::uvec2(0);
          row.draw={FirstIndex(item),item.IndexCount(),alt.x,alt.y};
        }
        // With colour in runs only these still draw from the single slots.
        if(direct && (categories[i] || refined)) row.group.w|=SceneTable::linked;
      }
    };
    auto& runs=driven.runs;
    if(keep) {
      driven.stats.clusters=memory.built.clusters;
      driven.stats.parents=memory.built.parents;
      driven.stats.alternates=memory.built.alternates;
      driven.stats.declined=memory.built.declined;
      driven.stats.unplaced=memory.built.unplaced;
      driven.dirty.clear();
      for(unsigned i:memory.changed) {
        const auto span=table.spans[i];
        if(!span.count) continue;
        auto clusters=clustersOf(i);
        if(clusters.size()!=span.count) clusters={};
        writeRows(i,clusters);
        driven.dirty.push_back({span.first,span.first+span.count});
      }
      std::sort(driven.dirty.begin(),driven.dirty.end());
      if(!driven.dirty.empty()) for(auto& run:runs) {
        run.lo=glm::vec3(1e30f);
        run.hi=glm::vec3(-1e30f);
        for(unsigned n=0;n<run.members;++n) {
          const auto& box=memory.bounds[driven.order[run.order+n]];
          run.lo=glm::min(run.lo,box.first);
          run.hi=glm::max(run.hi,box.second);
        }
      }
    } else {
      size_t wanted=0;
      for(unsigned i=0;i<items.size();++i)
        if(categories[i]<3) wanted+=std::max<size_t>(1,clustersOf(i).size());
      driven.Grow(*gpu_,wanted);
      table.Begin(items.size());
      runs.clear();
      driven.member.assign(items.size(),0);
      // Opaque records sort by everything a pass has to decide on the
      // CPU, so each pass can submit long runs of slots at once.
      auto& order=driven.order;
      order.clear();
      for(unsigned i=0;i<items.size();++i) {
        if(categories[i]!=0) continue;
        order.push_back(i);
        if(shellPad(items[i])>0) driven.member[i]|=DrivenScene::Shell;
        if(refinement(items[i])) driven.member[i]|=DrivenScene::Refined;
      }
      // Shared buffers no longer separate distant meshes, so place does. Passes
      // skip whole runs by their bounds. Smaller cells cost more draw calls.
      constexpr float cellSize=64;
      const auto cellOf=[&](unsigned i) {
        const auto [lo,hi]=memory.bounds[i];
        const auto p=glm::clamp(glm::floor((lo+hi)*.5f/cellSize),glm::vec3(-1e6f),glm::vec3(1e6f));
        return std::tuple(int(p.x),int(p.z),int(p.y));
      };
      const auto casts=[](const DrawItem& item) {return item.castShadows && !item.unlit;};
      const auto runKey=[&](unsigned i) {
        const auto& item=items[i];
        return std::tuple(driven.member[i]&(DrivenScene::Shell|DrivenScene::Refined),item.solidBehind,
                          item.staticSurface,casts(item),uintptr_t(item.mesh->vertexBuffer),cellOf(i));
      };
      // Within a run, equal materials sit together and share a colour draw.
      std::stable_sort(order.begin(),order.end(),[&](unsigned a,unsigned b) {
        const auto x=runKey(a),y=runKey(b);
        if(x!=y) return x<y;
        const auto look=[&](unsigned i) {
          const auto& item=items[i];
          return std::tie(item.materialName,item.unlit,item.grid,item.albedo.x,item.albedo.y,item.albedo.z);
        };
        return look(a)<look(b);
      });
      const size_t opaque=order.size();
      for(int kind=1;kind<3;++kind) for(unsigned i=0;i<items.size();++i) if(categories[i]==kind) order.push_back(i);
      for(size_t at=0;at<order.size();++at) {
        const unsigned i=order[at];
        --remaining;
        const auto& item=items[i];
        auto clusters=clustersOf(i);
        const unsigned count=clusters.empty()?1:unsigned(clusters.size());
        const auto accepted=table.ReserveDraw(i,count,remaining);
        if(!accepted) {++driven.stats.declined; ++driven.stats.unplaced; continue;}
        if(accepted<count) {
          ++driven.stats.declined;
          clusters={};
        }
        writeRows(i,clusters);
        driven.stats.clusters+=unsigned(clusters.size());
        for(const auto& r:clusters) {
          if(r.depth) ++driven.stats.parents;
          if(r.coarseCount) ++driven.stats.alternates;
        }
        if(at>=opaque) continue;
        const auto span=table.spans[i];
        const auto [lo,hi]=memory.bounds[i];
        if(!runs.empty() && runs.back().first+runs.back().count==span.first &&
           runs.back().count+span.count<=DrivenScene::runLimit && runKey(runs.back().item)==runKey(i)) {
          auto& run=runs.back();
          run.count+=span.count;
          run.lo=glm::min(run.lo,lo);
          run.hi=glm::max(run.hi,hi);
          run.members=unsigned(at)-run.order+1;
          run.indices+=item.IndexCount();
        } else runs.push_back({i,span.first,span.count,item.staticSurface,casts(item),item.solidBehind,
                               (driven.member[i]&DrivenScene::Shell)!=0,(driven.member[i]&DrivenScene::Refined)!=0,
                               lo,hi,unsigned(at),1,item.IndexCount()});
        driven.member[i]|=DrivenScene::InRun;
      }
      memory.built=driven.stats;
      driven.dirty.assign(1,{0,table.used});
    }
    driven.active=table.used>0;
  }
  if(driven.stats.unplaced) driven.stats.status="Scene table full: surplus draws go one by one";
  const auto inRuns=[&](const DrawItem& item) {
    if(!direct || !driven.active) return false;
    const auto member=driven.member[size_t(&item-items.data())];
    return (member&DrivenScene::InRun) && !(member&DrivenScene::Refined);
  };
  std::vector<Candidate> covered;
  for (const auto& item:items) {
    if (!item.IndexCount() || (item.wireframe && !wirePipeline_)) continue;
    glm::vec3 lo,hi;
    if(tabled) std::tie(lo,hi)=memory.bounds[size_t(&item-items.data())];
    else cameraBounds(item,lo,hi);
    if (!frustum.Intersects(lo,hi)) { ++stats_.culled; continue; }
    if (item.wireframe) { wires.push_back(&item); continue; }
    float alpha=GlassTint(item).a;
    if (alpha<=0) continue;
    if (alpha<1) {
      // Orthographic clip W is constant. Keep transparent surfaces back to front.
      float z=camera.Orthographic() ? glm::dot((lo+hi)*.5f-camera.Eye(),camera.Forward())
                                    : (fu.viewProj*glm::vec4((lo+hi)*.5f,1)).w;
      panes.push_back({std::isfinite(z) ? z : 0.f,&item});
    } else {
      auto eye=glm::vec3(fu.cameraPos);
      auto delta=glm::clamp(eye,lo,hi)-eye;
      float d=glm::dot(delta,delta);
      (inRuns(item) ? covered : solid).push_back({std::isfinite(d) ? d : 0.f,&item,masks_.contains(&item),refinement(item)!=nullptr});
    }
  }
  // The GPU decides visibility for items in runs. The CPU only ranks their
  // textures, which can lag a few frames while the camera moves. Panes still
  // need every blocker, since a visible one adds a fog pass.
  const bool scan=!direct || !liveView || !panes.empty() || memory.scan==0 || memory.shading.pages!=uploadedPages_;
  memory.scan=scan ? 3 : memory.scan-1;
  stats_.batches.visible+=unsigned(covered.size());
  if(scan) solid.insert(solid.end(),covered.begin(),covered.end());
  std::stable_sort(solid.begin(),solid.end(),[](auto& a,auto& b){return a.distance<b.distance;});
  std::stable_sort(panes.begin(),panes.end(),[](auto& a,auto& b){return a.distance>b.distance;});
  // Camera visibility never removes a caster from any light pass.
  // Process blockers near-to-far before considering the transparent list.
  Visibility visibility(view3d.w,view3d.h);
  TextureDemand demand;
  // Reuse a coat across material runs and mesh chunks. Keep unmodified
  // page numbers here since detail residency changes after demand collection.
  std::unordered_map<std::string,MaterialParams> coats;
  const auto coat=[&](const std::string& name) {
    if (auto it=coats.find(name);it!=coats.end()) return it->second;
    const auto p=materials_->TerrainCoat(name,*uploadedPages_).params;
    if (coats.size()<TexturePages::limit) coats.emplace(name,p);
    return p;
  };
  auto requestMaps = [&](const glm::ivec4& layers,float score) {
    demand.Add(layers.x,false,score);
    demand.Add(layers.y,true,score);
    demand.Add(layers.z,false,score*.55f);
    demand.Add(layers.w,false,score*.7f);
  };
  const auto hasRelief=[&](const DrawItem& item) {
    return reliefView && item.solidBehind && !item.unlit && !item.wireframe &&
           item.model==glm::mat4(1) && !masks_.contains(&item) && GlassTint(item).a>=1 &&
           ((item.terrainBase && cliff.Enabled() && cliff.surface.params.emission.w<0) ||
            FrameMaterial(item).params.emission.w<0);
  };
  auto filter=[&](std::vector<Candidate>& list,bool opaque) {
    std::erase_if(list,[&](const Candidate& candidate) {
      const auto& item=*candidate.item;
      const bool steep=item.terrainBase && cliff.Enabled();
      const float drift=steep ? .48f*cliff.limits.z*(snow.limits.y-snow.limits.x) : 0;
      const bool snowy=item.terrainBase && snow.Enabled() && item.BoundsMax().y+drift>snow.limits.x;
      const bool wantsDetail=quality.detail && (!item.materialName.empty() || snowy || steep || item.terrainCoats);
      if (!occlusion && !wantsDetail) return false;
      glm::vec3 lo,hi;
      cameraBounds(item,lo,hi);
      auto bounds=ScreenBounds::Project(fu.viewProj,lo,hi);
      if (occlusion && visibility.Hidden(bounds)) {
        ++stats_.occluded;
        return true;
      }
      const float area=bounds.Coverage();
      if (occlusion && opaque && area>.001f && !masks_.contains(&item) && shellPad(item)==0 &&
          !(gpuCamera && mode.lod && ClusterCandidate(item,mode.importedClusters)))
        visibility.Add(item.mesh->occluders,fu.viewProj*item.model,item.firstIndex,item.IndexCount());
      if (wantsDetail && area>0) {
        const auto eye=glm::vec3(fu.cameraPos);
        const float distance=glm::distance(eye,glm::clamp(eye,lo,hi));
        const float score=std::sqrt(area)/(1+.08f*distance);
        if (score>.003f) {
          requestMaps(FrameMaterial(item).params.layers,score);
          if (steep) requestMaps(cliff.surface.params.layers,score);
          if (snowy) requestMaps(snow.surface.params.layers,score);
          if (item.terrainCoats && materials_ && uploadedPages_)
            for (const auto& name:*item.terrainCoats) if (!name.empty()) requestMaps(coat(name).layers,score);
        }
      }
      return false;
    });
  };
  filter(solid,true);
  filter(panes,false);
  if(scan) memory.demand=demand;
  else demand=memory.demand;
  if(direct) std::erase_if(solid,[&](auto& entry) {return inRuns(*entry.item);});
  stats_.blockers=visibility.Count();
  if (!StreamDetail(cmd,demand)) {
    submissionFailed_=true;
    SDL_Log("Detail upload stopped by allocation or device guard");
    return abandonFrame();
  }
  if(adaptiveView && !detail) {
    if(!quality.displacement) stats_.refinementHint="Displacement is off in Render Settings.";
    else if(!quality.detail) stats_.refinementHint="Enable detailed textures in Render Settings.";
    else if(!quality.tessellation) stats_.refinementHint="Tessellation is off. Displacement uses the original triangles.";
    else if(camera.Orthographic()) stats_.refinementHint="Switch to perspective to see displacement.";
    else if(std::any_of(masks_.begin(),masks_.end(),terrainRun) ||
            std::any_of(glassItems_.begin(),glassItems_.end(),terrainRun))
      stats_.refinementHint="Transparent or cutout terrain keeps its original outline.";
    else if(!(shell.Pad()>0)) stats_.refinementHint="Enable material displacement and set a depth on a terrain height map.";
    else if(ownerPages || std::any_of(items.begin(),items.end(),[](auto& i){return i.solidBehind && i.terrainVolume;}))
      stats_.refinementHint="This lighting bake needs the original terrain mesh.";
    else if(std::none_of(solid.begin(),solid.end(),[](auto& c){return c.item->solidBehind;}))
      stats_.refinementHint="No terrain in view.";
    else if(std::any_of(items.begin(),items.end(),[](auto& i){return i.solidBehind && !i.terrainSource;}))
      stats_.refinementHint="Terrain preview is using the original mesh.";
    else if(!gpu_->memory.Available()) stats_.refinementHint="GPU memory tracking unavailable. Refinement paused.";
    else if(terrainDetail_->retryAt>SDL_GetTicks()) stats_.refinementHint="Refinement paused. Waiting to retry.";
    else if(terrainDetail_->job.valid()) stats_.refinementHint="Updating nearby triangles...";
    else stats_.refinementHint="No extra triangles in this view. Move closer to the terrain.";
  }
  std::vector<DrawBatch> ordered;
  ordered.reserve(solid.size()+panes.size()+wires.size());
  PlanVisible(solid,ordered,stats_.batches,ownerPages,gpuCamera,mode.importedClusters);
  const size_t glassStart=ordered.size();
  for (auto& entry:panes) {
    const auto& pane=*entry.item;
    if (screenFogActive && quality.croppedGlass) {
      glm::vec3 lo,hi;
      TransformAabb(pane.model,pane.BoundsMin(),pane.BoundsMax(),lo,hi);
      panesThisFrame_.Include(fu.viewProj,lo,hi);
    }
    ordered.push_back({&pane,pane.IndexCount()});
  }
  for (auto* item:wires) ordered.push_back({item,item->IndexCount()});
  // The same visible list drives depth and colour. A singleton (including
  // glass and wire overlays) only uploads one record at array index zero.
  struct MeshInstance { glm::mat4 model,normal; glm::uvec4 identity; };
  struct ObjectBlock { glm::mat4 vp; MeshInstance entries[instanceLimit]; };
  static_assert(sizeof(MeshInstance)==144 && sizeof(ObjectBlock)<=uniformSlotBytes);
  ObjectBlock objects;
  objects.vp=fu.viewProj;
  SDL_GPUTextureSamplerBinding terrainBindings[]={
    {surfaceTexture_ ? surfaceTexture_ : skyTexture_,skySampler_},{materialTexture_,materialSampler_}};
  static_assert(sizeof(shell)<=uniformSlotBytes);
  // The two high bits are per-draw flags and are stripped before TerrainLight.
  constexpr unsigned shellFlag=0x40000000u;
  auto pushObjects=[&](const DrawBatch& batch,bool depthOnly,bool coarse=false,bool edges=false) {
    for (unsigned n=0;n<batch.instances;++n) {
      const auto& item=n ? *solid[batch.start+n].item : *batch.first;
      auto& dst=objects.entries[n];
      dst.model=item.model;
      dst.normal=depthOnly ? glm::mat4(1) : glm::mat4(glm::transpose(glm::inverse(glm::mat3(item.model))));
      dst.identity=glm::uvec4(item.surfaceOwner,depthOnly?0u:terrainCode(item),terrainBase,
                              terrainStride | (shellPad(item)>0 ? shellFlag:0u) | (coarse ? 0x80000000u:0u));
      if(edges) {
        // The wire VS uses the first new vertex ID instead of an owner.
        // UINT32_MAX is outside every atlas and code zero disables lighting.
        const auto* range=refinement(item);
        dst.identity={range ? range->firstAdded : UINT32_MAX,0u,UINT32_MAX,dst.identity.w&shellFlag};
      }
    }
    SDL_PushGPUVertexUniformData(cmd,0,&objects,uint32_t(sizeof(glm::mat4)+batch.instances*sizeof(MeshInstance)));
  };
  const bool visibleGlass=!panes.empty();
  auto resident = [&](glm::ivec4& layers) {
    for (int k=0;k<4;++k) {
      int& layer=layers[k];
      if (!quality.detail || layer<0) continue;
      if (textures_.on) {
        if (const int map=textures_.Slot(2*layer+int(k==1));map>=0) layer=256+map;
        continue;
      }
      int slot=detailPool_.Slot(2*layer+int(k==1));
      if (slot>=0) {
        const int split=int(TextureDetail::linearSlots);
        layer=detailColor_ && slot>=split ? 512+slot-split : 256+slot;
      }
    }
  };
  const auto shadeItem=[&](const DrawItem& item) {
    SceneShading out{};
    // Lighting follows the live camera footprint, including singletons,
    // full-detail neighbours and fallback draws. Freezing the cull or
    // changing the submission path must never change a leaf's irradiance.
    const bool mappedRock=item.solidBehind && terrainCode(item) && atlas->preciseBounce;
    out.albedo=glm::vec4(item.albedo,mappedRock ? liveScale*atlas->cell : 0.f);
    if (auto mask=masks_.find(&item);mask!=masks_.end()) out.surface=mask->second;
    else out.surface=FrameMaterial(item);
    const int basePage=out.surface.params.layers.x;
    resident(out.surface.params.layers);
    const bool blendCliff=item.terrainBase && cliff.Enabled();
    const bool blendSnow=item.terrainBase && snow.Enabled();
    out.snowLimits=blendSnow ? snow.limits : glm::vec4(0);
    const bool hasCoats=item.terrainCoats && materials_ && uploadedPages_;
    if (hasCoats) {
      const auto& names=*item.terrainCoats;
      out.coat0=coat(names[0]);
      resident(out.coat0.layers);
      if (!names[1].empty()) {
        out.coat1=coat(names[1]);
        resident(out.coat1.layers);
      }
    }
    out.owner=glm::uvec4(item.surfaceOwner,item.sealedRock ? 1u : 0u,(activeCover && item.cover.get()==activeCover ? 1u : 0u) |
                         (item.projection==Projection::Dominant ? 2u : 0u) | (blendCliff?4u:0u) | (hasCoats?8u:0u) |
                         (hasRelief(item) ? 16u:0u) | (shellPad(item)>0 ? (rockShadowPipeline_ ? 64u : 128u) : 0u),
                         unsigned(basePage+1));
    out.flags=glm::vec4(item.grid ? 1.0f : 0.0f, item.unlit ? 1.0f : 0.0f, item.solidBehind ? 1.0f : 0.0f, item.staticSurface ? 1.f : 0.f);
    return out;
  };
  if(driven.active) {
    if(driven.active && gpuCamera && !direct) {
      // Link only surviving instances. Each group owns a disjoint 16-ID
      // output region. Shadow dispatches ignore the camera links.
      for(size_t i=0;i<glassStart+panes.size();++i) {
        const auto& batch=ordered[i];
        auto head=driven.Span(*batch.first);
        if(!head.count || batch.count!=batch.first->IndexCount()) continue;
        if(batch.instances>1) {
          unsigned members[instanceLimit]{};
          bool valid=true;
          for(unsigned n=0;n<batch.instances;++n) {
            auto next=driven.Span(*solid[batch.start+n].item);
            if(next.count!=1) {valid=false;break;}
            members[n]=next.first;
          }
          if(!valid || !driven.table.Link(members,batch.instances)) {
            ++driven.stats.declined;
            continue; // Leave this head inactive. Its batch stays direct.
          }
          ++driven.stats.groups;
        }
        for(unsigned j=0;j<head.count;++j) driven.table.records[head.first+j].group.w|=SceneTable::linked;
      }
    }
    if(!driven.Upload(*gpu_,cmd,inFlightNext_)) return abandonFrame();
    if(direct) {
      const MaterialLibrary none;
      const auto& library=materials_ ? *materials_ : none;
      const bool edited=!(memory.materials==library);
      if(edited) memory.materials=library;
      ShadingKey look{atlas,activeCover,uploadedPages_,detailPool_.pages,snow.limits,cliff.limits,
          atlas && atlas->preciseBounce ? liveScale*atlas->cell : 0.f,shell.Pad(),
          quality.detail,detailColor_!=nullptr,reliefView,rockShadowPipeline_!=nullptr,textures_.version};
      const bool every=!keep || edited || !memory.shaded || !(memory.shading==look);
      memory.shading=std::move(look);
      memory.shaded=false;
      driven.shading.resize(items.size());
      const auto shade=[&](unsigned i) {
        if(!inRuns(items[i])) return;
        auto& row=driven.shading[i]=shadeItem(items[i]);
        // The opaque shaders read neither, so neither may split a draw.
        row.owner.x=0;
        row.surface.inverseModel=glm::mat4(1);
      };
      if(every) for(unsigned i=0;i<items.size();++i) shade(i);
      else for(unsigned i:memory.changed) shade(i);
      if(every || !memory.changed.empty()) driven.Split();
      memory.shaded=memory.valid=true;
    }
    if(!driven.PrepareCounts(*gpu_,cmd,inFlightNext_)) return abandonFrame();
  }
  gpuTimers.EndPass("Uploads");
  stage(1);
  const bool gpuCasters=driven.active && mode.shadows && driven.table.used;
  if(gpuCasters!=driven.shadowPath) {
    localCache_.valid=farCache_.valid=detailCache_.valid=false;
    driven.shadowPath=gpuCasters;
  }
  rockFrame_={};
  rockBounds_={};
  if(rockShadowPipeline_ && shell.Pad()>0) {
    const auto heightHash=[&](glm::vec4 info)->uint64_t {
      return info.x>0 && size_t(info.z)<uploadedPages_->hashes.size() ? uploadedPages_->hashes[size_t(info.z)] : 0;
    };
    rockFrame_={shell,heightHash(shell.baseInfo),heightHash(shell.cliffInfo),detail ? detail->generation : 0};
    // Include off-camera casters. A triangle with only one endpoint in
    // the fade may cover pixels outside a simple eye-centred sphere.
    for(const auto& item:items) {
      if(!item.IndexCount() || !item.castShadows || item.wireframe || item.unlit || !RockCaster(item)) continue;
      rockBounds_.IncludeBox(item.BoundsMin()-shell.Pad(),item.BoundsMax()+shell.Pad(),item.model);
    }
    if(!rockBounds_.changed && !rockBounds_.unknown) rockFrame_={};
  }
  if(!mode.isolateSun) ShadowPass(cmd,rs,debug.sunVisibility,items,fu);
  else fu.shadow=glm::vec4(0);
  gpuTimers.EndPass("Sun shadows");
  if (!submissionFailed_ && quality.coloredSun && rs.coloredSun && fu.shadow.x>0 && transmissionPipeline_) {
    TransmissionPass(cmd,items,fu);
    gpuTimers.EndPass("Transmission");
  }
  if (debug.rawSunShadow) fu.shadow.w=2.f;
  if (debug.bakedSun) fu.shadow.w=3.f;
  if (debug.shadowDiagnostic) fu.shadow.w=float(debug.shadowDiagnostic);
  if (submissionFailed_) return abandonFrame();
  stage(2);
  if(local.Count()) {
    LocalReceivers receivers;
    // SkyLight can reconstruct a donor up to three cells from the
    // normal-offset lookup. Keep this even for probe-only debug modes.
    const float donor=fu.skyVolumeMin.w>=4 && skyUploaded_ ?
      3.01f*skyUploaded_->cell+fu.skyParams.w : 0.f;
    auto include=[&](const GpuLight& lamp,glm::vec3 lo,glm::vec3 hi,float pad) {
      receivers.Include(int(lamp.extra.y)-1,lamp.direction.w<-1,lamp.positionRange,lo,hi,pad);
    };
    if(fogUpload && fu.fogGrid.w>0) {
      glm::vec3 origin(fu.fogGrid);
      for(const auto& lamp:fogLights)
        if(lamp.colorIntensity.w>0) include(lamp,origin,origin+float(FogGrid::Side)/fu.fogGrid.w,0);
    }
    for(const auto& item:items) {
      if(!item.IndexCount() || item.unlit) continue;
      glm::vec3 lo,hi;
      cameraBounds(item,lo,hi);
      if(!frustum.Intersects(lo,hi)) continue;
      for(const auto& lamp:gpuLights) if(lamp.extra.y>=1) include(lamp,lo,hi,donor);
    }
    // A broad fog grid or a single level-sized mesh can cover all faces.
    // Tighten against the camera sides, never the near/far planes (fog
    // starts at the eye and can extend beyond the camera depth range).
    for(const auto& lamp:gpuLights) {
      if(lamp.extra.y<1) continue;
      const int first=int(lamp.extra.y)-1;
      const bool cube=lamp.direction.w<-1;
      const glm::vec3 center(lamp.positionRange);
      const float range=lamp.positionRange.w;
      const float margin=donor+.1f+.08f*(range+.05f);
      for(int face=0;face<(cube?6:1);++face) {
        auto& used=receivers.needed[first+face];
        if(!used) continue;
        glm::vec3 lo=center-range,hi=center+range;
        if(cube) {
          // On a dominant-axis cube face each transverse component
          // is bounded by range / sqrt(2). Pad for PCSS and donors.
          lo=hi=center;
          for(int axis=0;axis<3;++axis) {
            if(axis!=face/2) {lo[axis]-=.708f*range; hi[axis]+=.708f*range;}
            else if(face%2) lo[axis]-=range;
            else hi[axis]+=range;
          }
        }
        for(int side=0;side<4;++side) {
          const glm::vec4 plane=frustum.planes[side];
          const glm::vec3 n(plane);
          const auto extreme=glm::mix(lo,hi,glm::greaterThan(n,glm::vec3(0)));
          if(glm::dot(extreme,n)+plane.w < -margin) {used=false;break;}
        }
      }
    }
    stats_.unusedFaces=receivers.Prune(local);
  }
  LocalShadowPass(cmd,local,items);
  gpuTimers.EndPass("Local shadows");
  const bool displacementColors=adaptiveView && adaptiveHeat;
  const bool displacementEdges=adaptiveView && adaptiveEdges && wirePipeline_;
  fu.lightAudit=glm::vec4(displacementColors ? 9 : mode.clusterView ? (mode.clusterColors?8:7) : mode.lightView,0,
      uploadedReflections_ ? uploadedReflections_->count : 0,0);
  if (submissionFailed_) return abandonFrame();
  stage(3);
  const bool indirect=gpuCamera && driven.active;
  driven.stats.cameraActive=indirect;
  if (mode.clusterView && gpuCamera && !driven.active && !driven.table.used)
    driven.stats.status="No eligible geometry draws";
  const float projectionScale=freeze ? driven.frozenScale : liveScale;
  const bool twoPhase=indirect && wantHierarchy && reuseDepth && mode.twoPhase && mode.multidraw && driven.depthMulti;
  driven.stats.twoPhase=twoPhase;
  if(indirect) {
    driven.Cull(cmd,cullVP,0,view3d,projectionScale,twoPhase ? DrivenScene::Early : DrivenScene::Whole);
    gpuTimers.EndPass("Camera culling");
  }
  if(driven.failed && driven.active) return abandonFrame();
  auto commandsFor=[&](const DrawBatch& b) {
    if(!indirect || b.count!=b.first->IndexCount()) return SceneSpan{};
    auto span=driven.Span(*b.first);
    if(!span.count || !(driven.table.records[span.first].group.w&SceneTable::linked)) return SceneSpan{};
    return span;
  };
  auto bindInstances=[&](SDL_GPURenderPass* pass,SceneSpan span,const DrawItem& item,bool depthOnly=false) {
    SDL_GPUBuffer* data[]={driven.storage.scene,driven.storage.ids};
    SDL_BindGPUVertexStorageBuffers(pass,0,data,2);
    struct {glm::mat4 vp;glm::uvec4 slot;} u{fu.viewProj,{span.first,terrainBase,depthOnly?0u:terrainStride,shellPad(item)>0 ? 1u:0u}};
    SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
  };
  auto submitBatch=[&](SDL_GPURenderPass* pass,const DrawBatch& b,SceneSpan span,bool countTriangles=true) {
    const auto* refined=refinement(*b.first);
    auto range=refined ? TerrainDetail::Remap(*refined,*b.first) : glm::uvec2(FirstIndex(*b.first),b.count);
    if(span.count) {
      SDL_DrawGPUIndexedPrimitivesIndirect(pass,driven.storage.commands,span.first*20,span.count);
      driven.stats.commands+=span.count;
    } else SDL_DrawGPUIndexedPrimitives(pass,range.y,b.instances,range.x,0,0);
    ++stats_.drawCalls;
    if(countTriangles) stats_.triangles+=range.y/3*b.instances; // upper bound for indirect commands
  };
  // The scene records' depth. View is the command range in driven.storage.multi.
  auto drawRuns=[&](SDL_GPURenderPass* pass,MeshBinding& binding,unsigned view) {
    SDL_PushGPUVertexUniformData(cmd,1,&shell,sizeof(shell));
    SDL_BindGPUGraphicsPipeline(pass,driven.depthMulti);
    SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
    SDL_GPUBuffer* data[]={driven.storage.scene,driven.storage.ids};
    SDL_BindGPUVertexStorageBuffers(pass,0,data,2);
    int displaced=-1;
    for (const auto& run:driven.runs) {
      if (run.refined || !frustum.Intersects(run.lo,run.hi)) continue;
      if (displaced!=int(run.shell)) {
        displaced=run.shell;
        const struct {glm::mat4 vp;glm::uvec4 slot;} u{fu.viewProj,{0,terrainBase,0,unsigned(run.shell)}};
        SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
      }
      binding.Bind(pass,items[run.item].mesh);
      driven.DrawRange(pass,view*driven.Slots()+run.first,run.count,view,unsigned(&run-driven.runs.data()));
      ++driven.stats.multidraws;
      driven.stats.multidrawSlots+=run.count;
      ++stats_.drawCalls;
    }
  };
  if (screenFogActive || traceOcclusion || (indirect && wantHierarchy && reuseDepth)) {
    SDL_GPUDepthStencilTargetInfo z{};
    z.texture=depth_;
    z.load_op=SDL_GPU_LOADOP_CLEAR;
    z.store_op=SDL_GPU_STOREOP_STORE;
    z.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
    z.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
    auto* pass=SDL_BeginGPURenderPass(cmd,nullptr,0,&z);
    if (!pass) return abandonFrame();
    SDL_SetGPUViewport(pass,&view3d);
    SDL_SetGPUScissor(pass,&scissor3d);
    SDL_BindGPUGraphicsPipeline(pass,fogDepthPipeline_);
    SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
    SDL_PushGPUVertexUniformData(cmd,1,&shell,sizeof(shell));
    bool maskBound=false;
    MeshBinding binding;
    const bool runs=indirect && !freeze && mode.multidraw && driven.depthMulti;
    if (runs) {
      drawRuns(pass,binding,0);
      SDL_BindGPUGraphicsPipeline(pass,fogDepthPipeline_);
      SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
      binding.last=nullptr;
    }
    const auto covered=[&](size_t index) {
      const size_t end=index+1<glassStart ? ordered[index+1].start : solid.size();
      for (size_t n=ordered[index].start;n<end;++n) {
        const auto member=driven.member[size_t(solid[n].item-driven.base)];
        if (!(member&DrivenScene::InRun) || (member&DrivenScene::Refined)) return false;
      }
      return true;
    };
    for (size_t index=0;index<glassStart;++index) {
      if (runs && covered(index)) continue;
      const auto& item=*ordered[index].first;
      auto span=commandsFor(ordered[index]);
      if(span.count==1 && !masks_.contains(&item)) {
        SDL_BindGPUGraphicsPipeline(pass,driven.prepass);
        SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
        bindInstances(pass,span,item,true);
        binding.last=nullptr;
        binding.Bind(pass,cameraMesh(item));
        submitBatch(pass,ordered[index],span);
        SDL_BindGPUGraphicsPipeline(pass,fogDepthPipeline_);
        SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
        binding.last=nullptr;
        maskBound=false;
        continue;
      }
      const bool previousMask=maskBound;
      BindDepth(cmd,pass,item,fu.viewProj,0,true,maskBound);
      if (previousMask!=maskBound) {
        binding.last=nullptr;
        if(!maskBound) SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
      }
      if (!maskBound) pushObjects(ordered[index],true);
      binding.Bind(pass,cameraMesh(item));
      submitBatch(pass,ordered[index],span);
    }
    SDL_EndGPURenderPass(pass);
    gpuTimers.EndPass("Depth prepass");
  }
  else reuseDepth=false;
  if(indirect && wantHierarchy && reuseDepth) {
    driven.Pyramid(cmd,depth_,depthSampler_,view3d);
    driven.Cull(cmd,cullVP,0,view3d,projectionScale,DrivenScene::Recull);
    if(driven.failed) return abandonFrame();
    gpuTimers.EndPass("Hi-Z + recull");
    if (twoPhase) {
      SDL_GPUDepthStencilTargetInfo z{};
      z.texture=depth_;
      z.load_op=SDL_GPU_LOADOP_LOAD;
      z.store_op=SDL_GPU_STOREOP_STORE;
      z.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
      z.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
      auto* pass=SDL_BeginGPURenderPass(cmd,nullptr,0,&z);
      if (!pass) return abandonFrame();
      SDL_SetGPUViewport(pass,&view3d);
      SDL_SetGPUScissor(pass,&scissor3d);
      MeshBinding binding;
      drawRuns(pass,binding,DrivenScene::views);
      SDL_EndGPURenderPass(pass);
      gpuTimers.EndPass("Late depth");
    }
  }
  LightBudget::Masked maskedLamps;
  maskedLamps.fill(glm::ivec4(-1));
  // Only draws that follow the complete depth pass read this image.
  if (lampMask && direct && indirect && reuseDepth) {
    maskedLamps=LightBudget::Strongest(maskValues);
    if (maskedLamps[0].x>=0 && !RunLampMask(cmd,maskedLamps,gpuLights,local,camera,glm::translate(glm::mat4(1),jitter)*proj,view3d)) return abandonFrame();
  }
  if (traceOcclusion && !RunOcclusion(cmd,occlusionScale,contactShadows,sunContact,contactLamps,gpuLights,rs,camera,glm::translate(glm::mat4(1),jitter)*proj,view3d)) return abandonFrame();
  stage(4);
  // High ends its ray at opaque depth. Only visible translucent draws
  // need the integrated froxel grid in addition to that image. Reuse
  // Medium storage, preserving separate temporal indices and signatures.
  FrameUniforms paneFrame=fu;
  SDL_GPUTexture* paneFog=nullptr;
  if (visibleGlass && screenFogActive) {
    const auto vp=fogPreviousVP_;
    const auto eye=fogPreviousEye_;
    const auto forward=fogPreviousForward_;
    auto swapHistory=[&] {
      std::swap(glassFrame_,fogFrame_);
      std::swap(glassSignature_,fogSignature_);
      std::swap(glassLampSignature_,fogLampSignature_);
      std::swap(glassValid_,fogValid_);
    };
    swapHistory();
    screenFogActive=false;
    const auto region=panesThisFrame_.Rect();
    stats_.paneCells=glm::ivec2(region.z-region.x,region.w-region.y);
    const bool ok=FogPass(cmd,paneFrame,rs,activeZones,projections,cover,fogLights);
    // If only the glass grid was declined, bind its analytic frame.
    // A pane cannot use the opaque depth where the screen ray ended.
    if (ok) paneFog=paneFrame.fogVolume.x>0 ? fogResult_ : skyTexture_;
    screenFogActive=true;
    swapHistory();
    fogPreviousVP_=vp;
    fogPreviousEye_=eye;
    fogPreviousForward_=forward;
    if (!ok) return abandonFrame();
  } else glassValid_=false;
  panesThisFrame_=PaneRegion::Full();
  if (!FogPass(cmd,fu,rs,activeZones,projections,cover,fogLights)) {
    submissionFailed_=true;
    SDL_Log("Fog setup or dispatch failed: %s",SDL_GetError());
    return abandonFrame();
  }
  stage(5);
  finishPass(0);

  const bool diagnostic=displacementColors || mode.clusterView || fu.shadow.w>0 || fu.skyParams.z>0 || mode.lightView || (fogView && fu.fogVolume.x>0);
  // Never feed a false-color or mirror frame back into lit reflections.
  // An isolated probe-coverage check needs the same shader branch as Lit.
  // Only the explicit device checks use live SSR in finite captures.
  const int inspection=diagnostic || (!liveView && !(tileClusters_ && reflectionView==1)) ? 0 : reflectionView;
  const bool record=quality.screenReflections && rs.screenReflections && !diagnostic && !displacementEdges && liveView &&
                    (inspection==0 || inspection==2) && PrepareHistory();
  const float historyWidth=std::min(960.f,std::ceil(view3d.w*.5f));
  const float historyHeight=std::min(540.f,std::ceil(view3d.h*.5f));
  auto historyViewport=fu.fogViewport;
  if(inspection==2) historyViewport.x=-1.f-historyViewport.x;
  const bool reproject=record && ssrValid_ && lastViewport_==historyViewport &&
    glm::distance(camera.position,lastEye_)<1.5f && glm::dot(camera.Forward(),lastForward_)>.96f;
  ssrStatus=!quality.screenReflections ? "Off in Render Settings" : !rs.screenReflections ? "Off" : diagnostic || displacementEdges || (inspection && inspection!=2) ? "Paused in diagnostic view" :
    !liveView ? "Paused during capture" : !sampleDepth_ ? "Depth sampling unavailable" :
    !ssrCopy_ ? "History format unavailable" : !record ? "History allocation unavailable or memory budget reached" :
    !reproject ? "Waiting for stable camera history" : "Tracing smooth surfaces (roughness below 0.38)";
  if(inspection) fu.lightAudit.x=paneFrame.lightAudit.x=-float(inspection);
  ssrValid_=false;
  fu.lightAudit.w=paneFrame.lightAudit.w=reproject?1.f:0.f;
  const auto clouds=CloudPass(cmd,fu,rs.clouds,!diagnostic && !inspection);
  if (clouds.layer.z>0) gpuTimers.EndPass("Clouds");
  // Pass 1: sky, opaque meshes, sorted translucent surfaces, then wires.
  {
    SDL_GPUColorTargetInfo color{};
    color.texture = sceneColor_;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    color.clear_color = {0, 0, 0, 1};
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_;
    depth.clear_depth = 0.0f;  // reverse-Z: far = 0
    depth.load_op = reuseDepth ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
    depth.store_op = record || stats_.antialias ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = false;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, &depth);
    if (!pass) return abandonFrame();
    SDL_SetGPUViewport(pass, &view3d);
    SDL_SetGPUScissor(pass, &scissor3d);

    SDL_PushGPUFragmentUniformData(cmd, 0, &fu, sizeof(fu));
    SDL_BindGPUGraphicsPipeline(pass, skyPipeline_);
    const SDL_GPUTextureSamplerBinding fogBinding{fu.fogVolume.x>0 ? fogResult_ : skyTexture_,skySampler_};
    const SDL_GPUTextureSamplerBinding cloudBinding{clouds.layer.z>0 ? cloudField_ : skyTexture_,skySampler_};
    const SDL_GPUTextureSamplerBinding skyBindings[]={fogBinding,cloudBinding};
    SDL_PushGPUFragmentUniformData(cmd,1,&clouds,sizeof(clouds));
    SDL_BindGPUFragmentSamplers(pass,0,skyBindings,2);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    ++stats_.drawCalls;
    gpuTimers.EndPass("Sky");

    auto* pageSampler=SurfaceSampler();
    SDL_GPUTextureSamplerBinding shadowBinding[16] = {
        {shadowMap_, depthSampler_}, {skyTexture_, skySampler_}, {localAtlas_, depthSampler_},
        {surfaceTexture_ ? surfaceTexture_ : skyTexture_, skySampler_}, {materialTexture_,pageSampler},fogBinding,
        {detailTexture_ ? detailTexture_ : materialTexture_,pageSampler},{fu.nearParams.x>0 ? nearMap_ : shadowMap_,depthSampler_},
        {fu.transmit.x>0 ? transmission_ : shadowMap_,depthSampler_},
        {reproject ? ssrHistory_ : shadowMap_,depthSampler_},cloudBinding,
        {clouds.layer.z>0 ? cloudSun_ : shadowMap_,clouds.layer.z>0 ? skySampler_ : depthSampler_},
        {detailColor_ ? detailColor_ : materialTexture_,pageSampler},
        {occlusionScale ? occlusion_.targets[1] : shadowMap_,depthSampler_},
        {contactShadows ? occlusion_.contact : shadowMap_,depthSampler_},
        {maskedLamps[0].x>=0 ? occlusion_.lamps : materialTexture_,depthSampler_}};
    struct LocalMaps {
      LocalProjections faces;
      glm::mat4 previous;
      CloudView clouds;
      DistantLightDomain distant;
      glm::vec4 occlusionRect,occlusionView,viewSlices;
      LightBudget::Contacts contact;
      LightBudget::Masked masked;
    } maps{projections,lastVP_,clouds,lightDomain};
    maps.masked=maskedLamps;
    maps.viewSlices=viewSlices.slices;
    if (occlusionScale) {
      const int s=occlusionScale;
      maps.occlusionRect=glm::vec4(int(view3d.x)/s,int(view3d.y)/s,(int(view3d.x+view3d.w)-1)/s,(int(view3d.y+view3d.h)-1)/s);
      maps.occlusionView={float(s),camera.nearZ,camera.farZ,0};
    }
    maps.occlusionView.w=contactShadows ? 1.f : 0.f;
    if (contactShadows) maps.contact=contactLamps;
    static_assert(sizeof(maps)<=uniformSlotBytes);
    SDL_PushGPUFragmentUniformData(cmd,2,&maps,sizeof(maps));
    SDL_PushGPUFragmentUniformData(cmd, 3, cover.ground, sizeof(cover.ground));
    // Select on the final uniforms after diagnostic and reflection overrides.
    const bool probeView=fu.ProbeLitView() && !debug.generalProbeShader;
    const bool litView=fu.LitView() && !debug.generalProbeShader;
    const auto shading=probeView ? SurfaceSet::Probe : litView ? SurfaceSet::Lit : SurfaceSet::General;
    // RunLampMask ran under the same condition.
    const bool imageReady=direct && indirect && reuseDepth;
    const auto pick=[&](SurfaceSet::Kind kind,SurfaceSet::Source source) {return surfaces_.Pick(imageReady,kind,source,shading);};
    auto* first=pick(SurfaceSet::Solid,SurfaceSet::Single).pipeline;
    SDL_BindGPUGraphicsPipeline(pass,first);
    SDL_BindGPUFragmentSamplers(pass, 0, shadowBinding, 16);
    SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
    SDL_PushGPUVertexUniformData(cmd,1,&shell,sizeof(shell));
    SDL_BindGPUFragmentStorageBuffers(pass, 0, shadingBuffers, 2);
    struct DrawMaterial {
      glm::vec4 albedo, flags;
      glm::uvec4 owner;
      MaterialInstance surface;
      glm::vec4 snowLimits;
      MaterialParams snow;
      glm::vec4 cliffLimits;
      MaterialParams cliff;
      glm::vec4 terrainControl;
      MaterialParams coat0,coat1;
    } material{};
    static_assert(offsetof(DrawMaterial,snow)==256 && offsetof(DrawMaterial,cliffLimits)==384 &&
                  offsetof(DrawMaterial,cliff)==400 && offsetof(DrawMaterial,coat0)==544 &&
                  offsetof(DrawMaterial,coat1)==672 && sizeof(material)==800 && sizeof(material)<=uniformSlotBytes);
    material.terrainControl=glm::vec4(materials_ ? glm::clamp(materials_->terrainContrast,0.f,1.f) : 0.f,liveScale,0,0);
    material.snow=snow.surface.params;
    if (snow.Enabled()) resident(material.snow.layers);
    material.cliffLimits=cliff.limits;
    material.cliff=cliff.surface.params;
    if (cliff.Enabled()) resident(material.cliff.layers);
    const auto pushMaterial=[&](const SceneShading& look) {
      material.albedo=look.albedo;
      material.flags=look.flags;
      if(displacementColors) material.flags.x=1000.f/std::clamp(adaptiveRangeMm,.25f,30.f);
      material.owner=look.owner;
      material.surface=look.surface;
      material.snowLimits=look.snowLimits;
      const bool layered=look.snowLimits!=glm::vec4(0) || (look.owner.z&(4u|16u))!=0;
      const bool coats=(look.owner.z&8u)!=0;
      if(coats) {
        material.coat0=look.coat0;
        material.coat1=look.coat1;
      }
      SDL_PushGPUFragmentUniformData(cmd,1,&material,coats ? sizeof(material) :
                                     layered ? offsetof(DrawMaterial,coat0) : offsetof(DrawMaterial,snow));
    };
    MeshBinding binding;
    auto* bound=first;
    if(imageReady && !driven.runs.empty()) {
      // One call per material and buffer. The GPU already dropped hidden
      // records, and the prepass leaves nothing to overwrite.
      const auto choice=pick(SurfaceSet::Solid,SurfaceSet::Run);
      SDL_BindGPUGraphicsPipeline(pass,choice.pipeline);
      SDL_BindGPUFragmentSamplers(pass,0,shadowBinding,16);
      SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
      SDL_BindGPUFragmentStorageBuffers(pass,0,shadingBuffers,2);
      SDL_GPUBuffer* geometry[]={driven.storage.scene,driven.storage.ids};
      SDL_BindGPUVertexStorageBuffers(pass,0,geometry,2);
      int displaced=-1;
      unsigned last=UINT_MAX;
      bool shown=false;
      for(const auto& segment:driven.segments) {
        const auto& run=driven.runs[segment.run];
        if(segment.run!=last) {
          last=segment.run;
          shown=frustum.Intersects(run.lo,run.hi);
          if(shown) binding.Bind(pass,items[run.item].mesh);
          if(shown && displaced!=int(run.shell)) {
            displaced=run.shell;
            const struct {glm::mat4 vp;glm::uvec4 slot;} u{fu.viewProj,{0,terrainBase,terrainStride,unsigned(run.shell)}};
            SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
          }
        }
        if(!shown) continue;
        pushMaterial(driven.shading[segment.item]);
        driven.DrawRange(pass,segment.first,segment.count,DrivenScene::views+1,unsigned(&segment-driven.segments.data()));
        ++driven.stats.multidraws;
        driven.stats.multidrawSlots+=segment.count;
        ++stats_.drawCalls;
        if(choice.probe) ++stats_.probeLitBatches;
      }
      for(const auto& run:driven.runs) if(!run.refined && frustum.Intersects(run.lo,run.hi)) stats_.triangles+=run.indices/3;
      bound=nullptr;
      binding.last=nullptr;
    }
    for (size_t index=0;index<ordered.size();++index) {
      if (index && index==glassStart) gpuTimers.EndPass("Opaque");
      const DrawItem& item=*ordered[index].first;
      const bool pane=!item.wireframe && index>=glassStart;
      auto span=commandsFor(ordered[index]);
      const bool masked=masks_.contains(&item);
      // Cutout and glass shaders consume the regular singleton uniform.
      // The indirect command controls visibility only, preserving sort order.
      const bool compact=!pane && !masked && span.UsesRemap(mode.clusterView);
      if(span.count && pane) ++driven.stats.glassCommands;
      if(span.count && masked) ++driven.stats.maskedCommands;
      if (mode.clusterView && (item.solidBehind || item.projection==Projection::Authored)) {
        auto& audit=driven.stats;
        if (item.unlit || item.wireframe || pane || masks_.contains(&item)) ++audit.excluded;
        else if (span.count && driven.table.records[span.first].hi.w>0) audit.drawnRanges+=span.count;
        else if (item.firstIndex || item.IndexCount()!=item.mesh->indexCount) ++audit.partial;
        else if (!item.staticImport && (!item.staticSurface || item.model!=glm::mat4(1))) ++audit.transformed;
        else if (!item.mesh->clusters) ++audit.noClusters;
        else if (span.count) ++audit.noClusters;
        else ++audit.batched;
      }
      const auto choice=item.wireframe ? SurfaceSet::Choice{wirePipeline_} :
        pick(pane ? SurfaceSet::Glass : masked ? SurfaceSet::Cutout : SurfaceSet::Solid,compact ? SurfaceSet::Record : SurfaceSet::Single);
      auto* pipeline=choice.pipeline;
      if (choice.probe) ++stats_.probeLitBatches;
      if (choice.filters && !pane && casters && litView) ++stats_.filteredDraws;
      if (bound!=pipeline) {
        binding.last=nullptr;
        bound=pipeline;
        SDL_BindGPUGraphicsPipeline(pass,pipeline);
        if (pane && traceOcclusion) {
          // Both images hold the opaque surface behind the glass.
          maps.occlusionView=glm::vec4(0);
          maps.contact={};
          SDL_PushGPUFragmentUniformData(cmd,2,&maps,sizeof(maps));
        }
        if (paneFog) {
          shadowBinding[5].texture=pane ? paneFog : fogBinding.texture;
          SDL_PushGPUFragmentUniformData(cmd,0,pane ? &paneFrame : &fu,sizeof(fu));
        }
        SDL_BindGPUFragmentSamplers(pass, 0, shadowBinding, 16);
        SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
        SDL_BindGPUFragmentStorageBuffers(pass, 0, shadingBuffers, 2);
      }
      pushMaterial(shadeItem(item));
      binding.Bind(pass,cameraMesh(item));
      if (span.PerRange(mode.clusterView)) {
        // Each indirect command still uses the GPU-selected index range
        // and instance count (zero when culled). No readback or extra IDs.
        for (unsigned j=0;j<span.count;++j) {
          const auto one=span.Range(j);
          bindInstances(pass,one,item);
          auto batch=ordered[index];
          batch.count=driven.table.records[one.first].draw.y;
          submitBatch(pass,batch,one);
        }
      } else {
        const auto cut=(!compact && item.terrainLod && terrainCode(item)) ?
            driven.table.TerrainSplit(span,mode.lod) : 0u;
        if(cut) {
          // Same GPU visibility decisions and indices as the depth pass.
          // Parent surfaces can depart from the original projection planes.
          pushObjects(ordered[index],false);
          submitBatch(pass,ordered[index],{span.first,cut});
          pushObjects(ordered[index],false,true);
          submitBatch(pass,ordered[index],{span.first+cut,span.count-cut},false);
          ++driven.stats.terrainSplits;
        } else {
          if (compact) bindInstances(pass,span,item);
          else pushObjects(ordered[index],false);
          submitBatch(pass,ordered[index],span);
        }
      }
      // Replay only opaque terrain, with the final depth buffer in place
      // and before glass. The same packed mesh, GPU index ranges and HiZ
      // results feed both draws. No extra scene rows or readback.
      if(displacementEdges && index+1==glassStart) {
        bound=wirePipeline_;
        SDL_BindGPUGraphicsPipeline(pass,bound);
        SDL_BindGPUFragmentSamplers(pass,0,shadowBinding,16);
        SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
        SDL_BindGPUFragmentStorageBuffers(pass,0,shadingBuffers,2);
        DrawMaterial edges{};
        edges.owner.z=32u;
        SDL_PushGPUFragmentUniformData(cmd,1,&edges,offsetof(DrawMaterial,snow));
        binding.last=nullptr;
        for(size_t k=0;k<glassStart;++k) {
          const auto& batch=ordered[k];
          const auto& rock=*batch.first;
          if(!rock.solidBehind || masks_.contains(&rock)) continue;
          pushObjects(batch,true,false,true);
          binding.Bind(pass,cameraMesh(rock));
          submitBatch(pass,batch,commandsFor(batch),false);
        }
      }
    }
    SDL_EndGPURenderPass(pass);
    gpuTimers.EndPass(glassStart<ordered.size() ? "Glass" : "Opaque");
    finishPass(1);
  }

  // Resolve HDR into the presentation target before drawing either UI layer.
  const bool radianceView=inspection>=4 && inspection<=6;
  PostParams params(rs,depthW_,depthH_,view3d,diagnostic || (inspection && !radianceView));
  if(radianceView) params.grade={1,1,0,0}; // Exposure and display mapping only.
  // An inspection view must not steer the picture.
  const bool metered=!diagnostic && !inspection;
  const float gain=ExposureGain(rs,metered);
  if (params.settings.w>=0) params.settings.w*=gain;
  stats_.exposureStops=std::log2(gain);
  // A saved frame waits for its own fence and never comes back to this slot.
  if (metered && rs.autoExposure && capturePath_.empty() && !MeasureExposure(cmd,view3d,inFlightNext_)) return abandonFrame();
  if(record) {
    SDL_GPUColorTargetInfo dst{};
    dst.texture=ssrHistory_;
    dst.load_op=SDL_GPU_LOADOP_DONT_CARE;
    dst.store_op=SDL_GPU_STOREOP_STORE;
    auto* save=SDL_BeginGPURenderPass(cmd,&dst,1,nullptr);
    if(!save) return abandonFrame();
    SDL_GPUViewport halfView{0,0,historyWidth,historyHeight,0,1};
    SDL_SetGPUViewport(save,&halfView);
    auto history=params;
    history.extent={view3d.w/historyWidth,view3d.h/historyHeight,0,0};
    history.settings={camera.nearZ,camera.farZ,4,0};
    DrawPost(cmd,save,ssrCopy_,sceneColor_,depth_,depthSampler_,history);
    SDL_EndGPURenderPass(save);
    gpuTimers.EndPass("SSR history");
    lastVP_=fu.viewProj;
    lastEye_=camera.position;
    lastForward_=camera.Forward();
    lastViewport_=historyViewport;
    ssrValid_=true;
  }
  if(!quality.bloom) params.grade.w=0;
  if(!RenderBloom(cmd,params)) return abandonFrame();
  if(params.grade.w>0) gpuTimers.EndPass("Bloom");
  // settings.x was the bloom threshold. Only the final pass needs gamma.
  params.settings.x=displayGamma;
  params.settings.z=0;
  if (stats_.antialias && !RunSmaa(cmd,params,view3d,camera,items,fu.viewProj)) return abandonFrame();
  ++gpu_->frame;
  auto* smooth=stats_.antialias ? smaa_.result : nullptr;
  if (stats_.fsr && !Upscale(cmd,params,displayView,smooth)) return abandonFrame();
  {
    SDL_GPUColorTargetInfo color{};
    color.texture = target;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.clear_color={0,0,0,1};
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
    if (!pass) return abandonFrame();
    SDL_SetGPUViewport(pass,&displayView);
    SDL_SetGPUScissor(pass,&displayRect);
    if (stats_.fsr) PresentUpscale(cmd,pass,displayView,params.settings.w>=0);
    else if (smooth) {
      const SDL_GPUTextureSamplerBinding image{smooth,depthSampler_};
      SDL_BindGPUGraphicsPipeline(pass,smaa_.present);
      SDL_BindGPUFragmentSamplers(pass,0,&image,1);
      SDL_DrawGPUPrimitives(pass,3,1,0,0);
      gpuTimers.EndPass("SMAA present");
    } else {
      DrawPost(cmd,pass,post_,sceneColor_,params.grade.w>0 ? bloom_[0] : sceneColor_,skySampler_,params);
      gpuTimers.EndPass("Display");
    }
    if (!im3dDraws.empty()) {
      struct {
        glm::mat4 viewProj;
        glm::vec2 viewport;
        uint32_t mode, baseVertex;
      } u{};
      u.viewProj = steadyVP;
      u.viewport = glm::vec2(displayView.w,displayView.h);
      SDL_BindGPUVertexStorageBuffers(pass, 0, &im3dBuffer_, 1);
      for (const Im3dDraw& d : im3dDraws) {
        u.mode = d.mode;
        u.baseVertex = d.base;
        SDL_PushGPUVertexUniformData(cmd, 0, &u, sizeof(u));
        if (d.mode == 0) {
          SDL_BindGPUGraphicsPipeline(pass, im3dListPipeline_);
          SDL_DrawGPUPrimitives(pass, d.count, 1, 0, 0);
        } else {
          SDL_BindGPUGraphicsPipeline(pass, im3dStripPipeline_);
          SDL_DrawGPUPrimitives(pass, 4, d.mode == 1 ? d.count / 2 : d.count, 0, 0);
        }
        ++stats_.drawCalls;
      }
    }
    const SDL_GPUViewport full{0, 0, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    const SDL_Rect fullScissor{0, 0, static_cast<int>(w), static_cast<int>(h)};
    SDL_SetGPUViewport(pass, &full);
    SDL_SetGPUScissor(pass, &fullScissor);
    if (imgui) ImGui_ImplSDLGPU3_RenderDrawData(imgui, cmd, pass);
    SDL_EndGPURenderPass(pass);
  }

  gpuTimers.EndPass("UI + guides");
  gpuTimers.Finish();
  finishPass(2);
  if ((offscreen_ || driven.active || gpuTimers.Recording() || exposure_.pending[inFlightNext_]) && capturePath_.empty()) {
    oldest = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    gpuTimers.Submitted(oldest!=nullptr);
    if (!oldest) { submissionFailed_ = true; uploadedReflections_.reset(); }
    inFlightNext_ = (inFlightNext_ + 1) % kFramesInFlight;
    return;
  }
  if (!captureTexture) {
    if (!SDL_SubmitGPUCommandBuffer(cmd)) { submissionFailed_ = true; uploadedReflections_.reset(); }
    return;
  }

  // Show the frame (when there is a swapchain).
  if (swapchain) {
    SDL_GPUBlitInfo blit{};
    blit.source = {captureTexture, 0, 0, 0, 0, w, h};
    blit.destination = {swapchain, 0, 0, 0, 0, w, h};
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(cmd, &blit);
  }

  // Capture: download, wait, save.

  SDL_GPUTransferBufferCreateInfo ti{};
  ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  // Only the final offscreen cluster check reads the camera commands.
  // Reuse the screenshot's transfer and fence. Region zero is the camera.
  const bool inspect=tileClusters_ && indirect;
  const auto slots=inspect ? driven.table.used : 0u;
  if(inspect && (!driven.storage.commands || driven.stats.unplaced || !slots ||
      slots>driven.Slots() || slots>driven.table.records.size())) return abandonFrame();
  const uint64_t bytes=uint64_t(slots)*sizeof(SDL_GPUIndexedIndirectDrawCommand);
  if(bytes>driven.Size().ViewBytes() || !w || !h ||
     uint64_t(w)*h>(UINT32_MAX-bytes)/4) return abandonFrame();
  ti.size=uint32_t(4ull*w*h+bytes);
  if(!gpu_->memory.Allow(ti.size)) return abandonFrame();
  SDL_GPUTransferBuffer* download = SDL_CreateGPUTransferBuffer(dev, &ti);
  if (!download) return abandonFrame();
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
  if (!copy) {
    SDL_ReleaseGPUTransferBuffer(dev, download);
    return abandonFrame();
  }
  SDL_GPUTextureRegion src{};
  src.texture = captureTexture;
  src.w = w;
  src.h = h;
  src.d = 1;
  SDL_GPUTextureTransferInfo dst{};
  dst.transfer_buffer = download;
  SDL_DownloadFromGPUTexture(copy, &src, &dst);
  if(inspect) {
    SDL_GPUBufferRegion region{driven.storage.commands,0,uint32_t(bytes)};
    SDL_GPUTransferBufferLocation args{download,4*w*h};
    SDL_DownloadFromGPUBuffer(copy,&region,&args);
  }
  SDL_EndGPUCopyPass(copy);
  SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  if (!fence || !SDL_WaitForGPUFences(dev, true, &fence, 1)) {
    if (fence) SDL_ReleaseGPUFence(dev, fence);
    else uploadedReflections_.reset();
    SDL_ReleaseGPUTransferBuffer(dev, download);
    submissionFailed_ = true;
    return;
  }
  SDL_ReleaseGPUFence(dev, fence);
  SaveCapture(download, w, h);
  SDL_ReleaseGPUTransferBuffer(dev, download);
  capturePath_.clear();
}

void Renderer::SaveCapture(SDL_GPUTransferBuffer* download, uint32_t w, uint32_t h)
{
  SDL_GPUDevice* dev = gpu_->Device();
  const SDL_PixelFormat format = gpu_->SwapchainFormat() == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ? SDL_PIXELFORMAT_BGRA32
                                                                                                 : SDL_PIXELFORMAT_RGBA32;
  void* pixels = SDL_MapGPUTransferBuffer(dev, download, false);
  if (!pixels) {
    submissionFailed_ = true;
    return;
  }
  if(tileClusters_ && driven.stats.cameraActive) {
    // Only linked clusters are submitted. Parent and child records overlap,
    // so only leaves contribute to the pre-LOD source triangle count.
    const auto* data=static_cast<const uint8_t*>(pixels)+4ull*w*h;
    uint64_t source=0,drawn=0,other=0;
    unsigned leaves=0,parents=0,liveLeaves=0,liveParents=0,locked=0;
    for(unsigned i=0;i<driven.table.used;++i) {
      const auto& row=driven.table.records[i];
      if(!(row.group.w&SceneTable::linked)) continue;
      SDL_GPUIndexedIndirectDrawCommand arg{};
      std::memcpy(&arg,data+i*sizeof(arg),sizeof(arg));
      if(row.hi.w==0) {
        other+=uint64_t(arg.num_indices/3)*arg.num_instances;
        continue;
      }
      const bool parent=row.hi.w>1;
      if(parent) ++parents;
      else {
        ++leaves;
        source+=row.draw.y/3;
        if(row.group.w&SceneTable::keepLeaves) ++locked;
      }
      if(!arg.num_instances) continue;
      if(arg.num_instances!=1 || arg.num_indices%3 ||
         arg.num_indices!=(parent ? row.draw.w : row.draw.y) ||
         arg.first_index!=(parent ? row.draw.z : row.draw.x)) {
        submissionFailed_=true;
        break;
      }
      ++(parent ? liveParents : liveLeaves);
      drawn+=arg.num_indices/3;
    }
    std::ofstream out(capturePath_+".clusters.txt");
    out<<"Camera clusters after culling, HiZ "<<driven.stats.hiz<<" LOD "<<driven.options.lod
       <<" declined "<<driven.stats.declined<<" invalid "<<submissionFailed_<<"\n"
       <<"Linked leaves "<<leaves<<" locked "<<locked<<" parents "<<parents
       <<" live leaves "<<liveLeaves<<" live parents "<<liveParents<<"\n"
       <<"Source cluster triangles "<<source<<" drawn cluster triangles "<<drawn
       <<" other indirect triangles "<<other<<"\n";
    out.close();
    if(!out) submissionFailed_=true;
  }
  SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(w), static_cast<int>(h), format, pixels, static_cast<int>(w * 4));
  SDL_Surface* rgb = surface ? SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGB24) : nullptr;  // drop alpha
  if (rgb && SDL_SaveBMP(rgb, capturePath_.c_str())) SDL_Log("Saved capture %s", capturePath_.c_str());
  else SDL_Log("Capture failed: %s", SDL_GetError());
  SDL_DestroySurface(rgb);
  SDL_DestroySurface(surface);
  SDL_UnmapGPUTransferBuffer(dev, download);
}

}  // namespace cave
