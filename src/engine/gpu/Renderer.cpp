#include "Renderer.h"
#include <bit>
#include <cfloat>
#include "FogGrid.h"
#include "ForwardGrid.h"
#include "LightBudget.h"
#include <engine/scene/ClusterTree.h>
#include "../../../shaders/tile_depth.hlsli"
#include "DrawBatch.h"
#include "RockShell.h"
#include "TerrainRefinement.h"
#include "ShadowChanges.h"
#include <engine/core/Clock.h>
#include <engine/core/Files.h>

#include <engine/gpu/Frustum.h>
#include <engine/gpu/LocalShadows.h>
#include <engine/scene/WaterField.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>
#include <imgui_impl_sdlgpu3.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <ranges>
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
#include "ClusterScene.inl"
#include "FogPass.inl"
#include "CloudPass.inl"
#include "AirPass.inl"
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
#include "SunPass.inl"
#include "LampPass.inl"
#include "ExposurePass.inl"
#include "WaterPass.inl"
#include "Plants.inl"
#include "PlantCover.inl"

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
      std::ranges::all_of(pageFormats,[&](auto& kind) {
        return SDL_GPUTextureSupportsFormat(dev,kind.separate,SDL_GPU_TEXTURETYPE_2D,SDL_GPU_TEXTUREUSAGE_SAMPLER);
      });
    const ShaderResources surfaceBindings{.samplers=16,.storageBuffers=4,.uniformBuffers=4,.textureTable=textures_.on};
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

  // Shadow maps: depth only, both faces, conventional depth (0 near).
  {
    const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    const auto supports=[&](SDL_GPUTextureFormat format) {return SDL_GPUTextureSupportsFormat(dev,format,SDL_GPU_TEXTURETYPE_2D,usage);};
    const bool fine=supports(SDL_GPU_TEXTUREFORMAT_D32_FLOAT);
    if (!fine && !supports(SDL_GPU_TEXTUREFORMAT_D16_UNORM)) return SDL_SetError("No sampleable shadow depth format");
    // The sun's rays are parallel and its depth steps are even, millimetres apart in
    // most levels. A lamp's are bunched up right in front of it and need every bit.
    sunMaps_.format=supports(SDL_GPU_TEXTUREFORMAT_D16_UNORM) ? SDL_GPU_TEXTUREFORMAT_D16_UNORM : SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    lampMaps_.format=fine ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT : SDL_GPU_TEXTUREFORMAT_D16_UNORM;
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
    attrs[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_HALF2, offsetof(Vertex, texcoord)};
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
    auto runs=info;
    runs.vertex_shader=gpu.LoadShader("scene_shadow",SDL_GPU_SHADERSTAGE_VERTEX,{.storageBuffers=1,.uniformBuffers=1});
    // World-space terrain. Its vertex shader reads the camera's resident height pages.
    auto rock=info;
    rock.vertex_shader=gpu.LoadShader("rock_shadow",SDL_GPU_SHADERSTAGE_VERTEX,{.samplers=2,.uniformBuffers=2});
    auto mask=info;
    mask.vertex_input_state.num_vertex_attributes=3;
    mask.vertex_shader=gpu.LoadShader("mask",SDL_GPU_SHADERSTAGE_VERTEX,{.uniformBuffers=1});
    mask.fragment_shader=gpu.LoadShader("mask",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=1,.uniformBuffers=1});
    const auto make=[&](auto& state,SDL_GPUTextureFormat format) -> SDL_GPUGraphicsPipeline* {
      state.target_info.depth_stencil_format=format;
      return state.vertex_shader && state.fragment_shader ? SDL_CreateGPUGraphicsPipeline(dev,&state) : nullptr;
    };
    for (auto* maps:{&sunMaps_,&lampMaps_}) {
      maps->unit=maps->format==SDL_GPU_TEXTUREFORMAT_D16_UNORM ? 1.f/65535 : 1.f/16777216;
      maps->solid=make(info,maps->format);
      maps->runs=make(runs,maps->format);
      maps->rock=make(rock,maps->format);
      maps->cutout=make(mask,maps->format);
    }
    if (!sunMaps_.rock || !lampMaps_.rock) SDL_Log("Displaced shadow casters unavailable. Using base geometry.");
    mask.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    cutoutDepth_=make(mask,gpu.DepthFormat());
    for (auto* shader:{runs.vertex_shader,rock.vertex_shader,mask.vertex_shader,mask.fragment_shader})
      if (shader) SDL_ReleaseGPUShader(dev,shader);
    // Optional partial update path for the lamps. The full redraw is the fallback.
    if (auto* clearVS=gpu.LoadShader("tile_clear",SDL_GPU_SHADERSTAGE_VERTEX,{})) {
      auto clear=info;
      clear.vertex_shader=clearVS;
      clear.vertex_input_state={};
      clear.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_ALWAYS;
      tileClear_=make(clear,lampMaps_.format);
      if(auto* restore=gpu.LoadShader("tile_restore",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=1,.uniformBuffers=1})) {
        clear.fragment_shader=restore;
        restoreDepth_=make(clear,lampMaps_.format);
        SDL_ReleaseGPUShader(dev,restore);
      }
      SDL_ReleaseGPUShader(dev,clearVS);
    }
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
      transmissionPipeline_=make(pane,sunMaps_.format);
      if (pane.vertex_shader) SDL_ReleaseGPUShader(dev,pane.vertex_shader);
      if (pane.fragment_shader) SDL_ReleaseGPUShader(dev,pane.fragment_shader);
    }
    if (!transmissionPipeline_) SDL_Log("Colored sun transmission unavailable");
    SDL_ReleaseGPUShader(dev, vs);
    SDL_ReleaseGPUShader(dev, fs);

    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = lampMaps_.format;
    ti.usage = usage;
    ti.num_levels = 1;
    // Stand-ins until something casts its first shadow, so the shaders always have
    // maps to bind. PrepareSunMaps and PrepareLampMaps replace them.
    sun_={};
    lampCells_=0;
    ti.width = ti.height = 1;
    ti.layer_count_or_depth = 1;
    localAtlas_ = SDL_CreateGPUTexture(dev, &ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    ti.format = sunMaps_.format;
    ti.layer_count_or_depth = 2;
    sun_.map = SDL_CreateGPUTexture(dev, &ti);
    if (!localAtlas_ || !sun_.map) return false;
    localCache_.valid=false;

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
    if (!sunMaps_.solid || !lampMaps_.solid || !depthSampler_ || !skySampler_) {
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

  if (!sunMaps_.solid || !lampMaps_.solid || !depthSampler_ || !skySampler_ ||
      !cutoutDepth_ || !sunMaps_.cutout || !lampMaps_.cutout || !skyPipeline_ || !im3dStripPipeline_ || !im3dListPipeline_) {
    SDL_Log("Pipeline creation failed: %s", SDL_GetError());
    return false;
  }
  lightBuffer_ = gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, kMaxLights * sizeof(GpuLight)+sizeof(ForwardGrid));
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
  ReleaseOcclusion();
  ReleaseExposure();
  ReleaseWater();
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
  plants.Release(*gpu_);
  if(terrainDetail_) {terrainDetail_->Release(*gpu_);terrainDetail_.reset();}
  if(staticDepth_) SDL_ReleaseGPUTexture(dev,staticDepth_);
  if(restoreDepth_) SDL_ReleaseGPUGraphicsPipeline(dev,restoreDepth_);
  staticDepth_=nullptr;
  restoreDepth_=nullptr;
  staticTiles_=StaticTiles{};
  if(probeBuffer_) gpu_->ReleaseBuffer(probeBuffer_);
  probeBuffer_=nullptr;
  uploadedReflections_.reset();
  for (auto& fence : inFlight_) {
    if (fence) SDL_ReleaseGPUFence(dev, fence);
    fence = nullptr;
  }
  surfaces_.Each([&](SDL_GPUGraphicsPipeline* p) {SDL_ReleaseGPUGraphicsPipeline(dev,p);});
  surfaces_={};
  for (SDL_GPUGraphicsPipeline* p : {tileClear_,cutoutDepth_,skyPipeline_, transmissionPipeline_, wirePipeline_, fogDepthPipeline_, im3dStripPipeline_, im3dListPipeline_,
                                     sunMaps_.solid,sunMaps_.runs,sunMaps_.rock,sunMaps_.cutout,lampMaps_.solid,lampMaps_.runs,lampMaps_.rock,lampMaps_.cutout})
    if (p) SDL_ReleaseGPUGraphicsPipeline(dev, p);
  ReleaseScreenFog();
  for (auto* pipeline:{screenMarch_,screenResolve_})
    if (pipeline) SDL_ReleaseGPUComputePipeline(dev,pipeline);
  ReleaseClouds();
  ReleaseAir();
  if (cloudField_) SDL_ReleaseGPUTexture(dev,cloudField_);
  cloudField_=nullptr;
  if (fogTexture_) SDL_ReleaseGPUTexture(dev,fogTexture_);
  for (auto* texture : fogHistory_) if (texture) SDL_ReleaseGPUTexture(dev,texture);
  if (fogIntegrate_) SDL_ReleaseGPUComputePipeline(dev,fogIntegrate_);
  if (fogPipeline_) SDL_ReleaseGPUComputePipeline(dev,fogPipeline_);
  if (depth_) SDL_ReleaseGPUTexture(dev, depth_);
  if (transmission_) SDL_ReleaseGPUTexture(dev,transmission_);
  if (transmissionDepth_) SDL_ReleaseGPUTexture(dev,transmissionDepth_);
  if (fogLightsBuffer_) gpu_->ReleaseBuffer(fogLightsBuffer_);
  if (sun_.map) SDL_ReleaseGPUTexture(dev, sun_.map);
  if (localAtlas_) SDL_ReleaseGPUTexture(dev, localAtlas_);
  if (depthSampler_) SDL_ReleaseGPUSampler(dev, depthSampler_);
  if (detailRead_.valid()) detailRead_.wait();
  for (auto& read:textures_.reads) read.result.wait();
  textures_.Remap(nullptr,nullptr,[&](SDL_GPUTexture* t) {SDL_ReleaseGPUTexture(dev,t);});
  ReleaseDetail();
  if (materialSampler_) SDL_ReleaseGPUSampler(dev,materialSampler_);
  if (surfaceSampler_) SDL_ReleaseGPUSampler(dev,surfaceSampler_);
  surfaceSampler_=nullptr;
  for (auto* texture:previews_) if (texture) SDL_ReleaseGPUTexture(dev,texture);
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

// The previews of one kind. White stands in where there are none.
static SDL_GPUTexture* UploadPreviews(Gpu& gpu,SDL_GPUCommandBuffer* cmd,const std::vector<const uint8_t*>& previews,
                                      SDL_GPUTextureFormat format)
{
  const bool empty = previews.empty();
  const uint32_t layers = empty ? 1u : uint32_t(previews.size());
  const uint32_t side = empty ? 1u : TexturePages::side;
  const uint32_t stride = side*side*4;
  const uint32_t bytes = stride*layers;
  auto* dev = gpu.Device();
  if (!gpu.memory.Allow(bytes+bytes/2+65536) || !gpu.memory.Allow(bytes)) return nullptr;
  SDL_GPUTextureCreateInfo ti{};
  ti.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
  ti.format = format;
  ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  if (!empty) ti.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  if (!SDL_GPUTextureSupportsFormat(dev,ti.format,ti.type,ti.usage)) return nullptr;
  ti.width = ti.height = side;
  ti.layer_count_or_depth = layers;
  ti.num_levels = empty ? 1 : 8;
  auto* next = SDL_CreateGPUTexture(dev,&ti);
  if (!next) return nullptr;
  SDL_GPUTransferBufferCreateInfo bi{};
  bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  bi.size = bytes;
  auto* staging = SDL_CreateGPUTransferBuffer(dev,&bi);
  auto fail = [&]() -> SDL_GPUTexture* {
    if (staging) SDL_ReleaseGPUTransferBuffer(dev,staging);
    SDL_ReleaseGPUTexture(dev,next);
    return nullptr;
  };
  if (!staging) return fail();
  auto* dst = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev,staging,false));
  if (!dst) return fail();
  if (empty) std::memset(dst,255,4);
  for (auto* preview:previews) {
    std::memcpy(dst,preview,stride);
    dst+=stride;
  }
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
  // In sRGB formats this averages light.
  if (!empty) SDL_GenerateMipmapsForGPUTexture(cmd,next);
  SDL_ReleaseGPUTransferBuffer(dev,staging);
  return next;
}

bool Renderer::UploadMaterials(SDL_GPUCommandBuffer* cmd)
{
  const auto pages = materials_ ? materials_->Pages() : nullptr;
  if (previews_[0] && uploadedPages_ == pages) return true;
  if (previews_[0] && pages && uploadedPages_ && pages->names==uploadedPages_->names &&
      pages->hashes==uploadedPages_->hashes && pages->pixels==uploadedPages_->pixels) {
    uploadedPages_=pages;
    return true;
  }
  constexpr size_t stride = TexturePages::side*TexturePages::side*4;
  const size_t count = pages ? pages->pixels.size()/stride : 0;
  if (count>TexturePages::limit || (count && pages->names.size()!=count)) return false;
  std::vector<const uint8_t*> previews[2];
  std::array<int,TexturePages::limit> places{};
  for (size_t i=0;i<count;++i) {
    auto& kind = previews[IsColorPage(pages->names[i])];
    places[i]=int(kind.size());
    kind.push_back(pages->pixels.data()+i*stride);
  }
  auto* data = UploadPreviews(*gpu_,cmd,previews[0],pageFormats[0].preview);
  auto* color = data ? UploadPreviews(*gpu_,cmd,previews[1],pageFormats[1].preview) : nullptr;
  auto* dev = gpu_->Device();
  if (!color) {
    if (data) SDL_ReleaseGPUTexture(dev,data);
    return false;
  }
  for (auto* texture:previews_) if (texture) SDL_ReleaseGPUTexture(dev,texture);
  previews_[0]=data;
  previews_[1]=color;
  previewLayers_=places;
  pendingDetail_=-1;
  detailPool_=pages ? DetailPool(*pages) : DetailPool{};
  ReleaseDetail();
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
  item.look.Apply(surface.params);
  if (item.solidBehind && surface.params.variation.w==0 && plants.Cover()) surface.params.variation.w=.5f; // plants may stand on it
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
                         const glm::mat4& vp,float push,SDL_GPUGraphicsPipeline* solid,SDL_GPUGraphicsPipeline* cutout,bool& bound)
{
  auto it=masks_.find(&item);
  bool masked=it!=masks_.end();
  if (masked!=bound) {
    SDL_BindGPUGraphicsPipeline(pass,masked ? cutout : solid);
    bound=masked;
  }
  if (!masked) return;
  auto m=it->second;
  m.params.layers.x=PreviewLayer(m.params.layers.x);
  struct {glm::mat4 vp,model,normal; glm::vec4 push;} u{vp,item.model,glm::mat4(glm::transpose(glm::inverse(glm::mat3(item.model)))),glm::vec4(push)};
  SDL_GPUTextureSamplerBinding page{previews_[1],materialSampler_};
  SDL_BindGPUFragmentSamplers(pass,0,&page,1);
  SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
  SDL_PushGPUFragmentUniformData(cmd,0,&m,sizeof(m));
}

bool Renderer::CollectCasters(const std::vector<DrawItem>& items,float push,std::vector<ShadowKey>& keys,
                              DynamicShadowBounds* dynamicBounds) const
{
  for (auto& i:items) {
    if (!Casts(i)) continue;
    if (!i.mesh->shadowRevision || keys.size()>=16384) return false;
    keys.push_back(CasterKey(i,push));
    if (dynamicBounds && !i.staticSurface) dynamicBounds->Capture(i.mesh->boundsMin,i.mesh->boundsMax);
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
                           float push,bool local,bool& maskBound,int indirectView,bool useRock,Casters subset)
{
  struct Caster { glm::mat4 lightModel; glm::vec4 offset; };
  Caster uniforms[instanceLimit];
  static_assert(sizeof(Caster)==80 && sizeof(uniforms)<=uniformSlotBytes);
  const auto& maps=local ? lampMaps_ : sunMaps_;
  bool rockBound=false;
  auto endRock=[&]() {
    SDL_BindGPUGraphicsPipeline(pass,maps.solid);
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
          if (!batch.AppendOpaque(next,true) && !batch.Instance(next,true)) break;
          ++end;
        }
      }
      if(rock) {
        if(!rockBound) {
          SDL_BindGPUGraphicsPipeline(pass,maps.rock);
          SDL_GPUTextureSamplerBinding pages[]={{previews_[0],materialSampler_},{previews_[0],materialSampler_}};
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
        BindDepth(cmd,pass,first,vp,first.solidBehind ? push : 0,maps.solid,maps.cutout,maskBound);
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
  const bool multi=indirectView>=0 && driven.active && driven.options.multidraw && maps.runs;
  const bool runs=multi && !driven.runs.empty(),clusters=multi && driven.ClustersIn(indirectView);
  const auto frustum=Frustum::FromViewProjection(vp);
  if (runs || clusters) {
    bool begun=false;
    float pushed=0;
    const auto prepare=[&](const auto& run) {
      if (!run.casts || (subset!=Casters::All && run.fixed!=(subset==Casters::Static)) ||
          !frustum.Intersects(run.lo,run.hi)) return false;
      const float amount=run.solid ? push : 0;
      if (!begun) {
        SDL_BindGPUGraphicsPipeline(pass,maps.runs);
        SDL_BindGPUVertexStorageBuffers(pass,0,&driven.storage.scene,1);
      }
      if (!begun || pushed!=amount) {
        const struct {glm::mat4 vp; glm::vec4 push;} u{vp,{amount,0,0,0}};
        SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
      }
      begun=true;
      pushed=amount;
      binding.Bind(pass,items[run.item].mesh);
      ++driven.stats.multidraws;
      ++stats_.shadowDrawCalls;
      return true;
    };
    // Displaced rock is not in the runs. Of the clusters it takes away its own part.
    if (clusters) for (unsigned k=0;k<driven.clusters.batches.size();++k) {
      const auto& batch=driven.clusters.batches[k];
      if (!prepare(batch)) continue;
      driven.clusters.Draw(pass,unsigned(indirectView),k);
      driven.stats.multidrawSlots+=batch.list.room;
    }
    if (runs) for (const auto& run:driven.runs) {
      if ((useRock && run.shell) || !prepare(run)) continue;
      driven.DrawRange(pass,unsigned(indirectView)*driven.Slots()+run.first,run.count,
                       unsigned(indirectView),unsigned(&run-driven.runs.data()));
      driven.stats.multidrawSlots+=run.count;
    }
    if (begun) {
      SDL_BindGPUGraphicsPipeline(pass,maps.solid);
      maskBound=false;
      binding.last=nullptr;
    }
  }
  for (const auto& item:items) {
    if (runs || clusters) {
      const auto member=driven.member[size_t(&item-driven.base)];
      if (member&DrivenScene::Clustered) {
        if (clusters && !(useRock && RockCaster(item))) continue;
      } else if (runs && (member&DrivenScene::InRun) && !(useRock && (member&DrivenScene::Shell))) continue;
    }
    if (!Casts(item)) continue;
    glm::vec3 lo,hi;
    if(subset!=Casters::All && item.staticSurface!=(subset==Casters::Static)) continue;
    const float pad=useRock && item.solidBehind ? rockFrame_.shell.Pad() : 0.f;
    if (local) {
      TransformAabb(item.model,item.BoundsMin()-pad,item.BoundsMax()+pad,lo,hi);
      if (!frustum.Intersects(lo,hi)) continue;
    } else {
      TransformAabb(vp*item.model,item.BoundsMin()-pad,item.BoundsMax()+pad,lo,hi);
      if (lo.x>1 || lo.y>1 || hi.x<-1 || hi.y<-1) continue;
    }
    pending[size++]=&item;
    if (size==pending.size()) flush();
  }
  if (size) flush();
  if (rockBound) endRock(); // The next atlas face expects the ordinary or masked pipeline.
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
  if (water_.builds) {
    water_.builds->Publish();
    if (water_.builds->Ready(0)) {
      water_.builds->Finish(true);
      water_.builds.reset();
      if (!water_.surface) {ReleaseWater(); water_.missing=true;}
    }
  }
  for (auto* later:{&water_.dives,&water_.panes[0],&water_.panes[1]}) if (*later) (*later)->Publish();
  static const std::vector<DrawItem> nothing;
  const auto& items=surfaces_.ForwardReady() ? sceneItems : nothing;
  SDL_GPUDevice* dev = gpu_->Device();
  stats_ = {};
  driven.stats={};
  driven.active=driven.clusters.active=false;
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
    driven.ReadTotals(*gpu_,inFlightNext_);
    plants.Read(*gpu_,inFlightNext_);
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
    localCache_.valid=false;
    sun_.Forget();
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
  // Sun and sky of this level, whichever kind they are. Under the atmosphere the sun has the strength
  // that reaches the ground, which is none after dusk.
  const Daylight day=LevelDaylight(rs);
  const bool atmosphere=day.air!=nullptr;
  const float sunPower=atmosphere ? std::max({day.sun.r,day.sun.g,day.sun.b}) : rs.sun.sunIntensity;
  const bool sunContact=contacts && rs.sunShadows && sunPower>0;
  const bool lampContact=contacts && quality.contactLamps>0 && !mode.isolateLocal && !mode.skipMaps &&
    std::any_of(lights.begin(),lights.end(),[](const Light& l) {return l.enabled && l.castShadows && l.intensity>0;});
  bool contactShadows=sunContact || lampContact;
  // Shadow maps of the strongest lamps get their own pass. Inspection views
  // count the work in the surface shader, so they keep it there.
  const auto casters=mode.skipMaps || mode.skipFilter || mode.isolateLocal ? 0 :
    std::count_if(lights.begin(),lights.end(),[](const Light& l) {return l.enabled && l.castShadows && l.intensity>0;});
  int lampMask=casters && sampleDepth_ && !mode.lightView && mode.lampMask ?
    int(std::min<ptrdiff_t>((casters+3)/4,LightBudget::maskLayers)) : 0;
  // The sun gets the same treatment.
  const bool sunCasts=rs.sunShadows && sunPower>0 && !mode.isolateSun;
  bool sunMask=sunCasts && sampleDepth_ && mode.lampMask;
  PrepareOcclusion(occlusionScale,contactShadows,lampMask,sunMask,internal);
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
  fu.cameraPos = glm::vec4(camera.Eye(), static_cast<float>(stillAt.value_or(Clock::Ms())) * 0.001f);
  fu.sunDir = glm::vec4(day.toSun, sunPower);
  fu.sunColor = glm::vec4(!atmosphere ? rs.sun.sunColor.rgb : sunPower>0 ? day.sun/sunPower : glm::vec3(1), camera.Orthographic() ? -1.f : 1.f);
  const auto& aa=rs.specularAA;
  fu.skyTop = glm::vec4(atmosphere ? day.top : rs.sun.skyTop.rgb,quality.specularAA && aa.enabled && !camera.Orthographic() ? std::clamp(aa.variance,0.f,1.f) : 0.f);
  fu.skyHorizon = glm::vec4(atmosphere ? day.horizon : rs.sun.skyHorizon.rgb,std::clamp(aa.threshold,0.f,1.f));
  fu.ground = glm::vec4(atmosphere ? day.ground : rs.sun.ground.rgb, 0); // w once AirPass has drawn the sky
  fu.fog = glm::vec4(rs.fogColor.rgb*day.veil, glm::clamp(rs.fogDensity,0.f,100.f));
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
  // Strength of each lamp's shadow. A level may have more of them than there are faces.
  std::vector<float> shadowValues(enabled.size());
  std::vector<int> shadowFaces(enabled.size());
  for (size_t i=0;i<enabled.size();++i) {
    const Light& l=*enabled[i];
    if (!l.castShadows || mode.skipMaps || mode.isolateLocal || !(fades[i]>0) || (!chosen.empty() && !chosen[i])) continue;
    shadowValues[i]=LightBudget::Importance(l,gridEye,lampView)*lightDistances.Evaluate(useDistance ? glm::distance(gridEye,l.position) : 0.f).shadow;
    shadowFaces[i]=l.type==LightType::Spot ? 1 : 6;
  }
  const auto shadowShares=LightBudget::Share(shadowValues,shadowFaces,LocalShadows::Capacity,stats_.skippedShadows);
  LocalShadows local;
  // The width of a pixel in metres, one metre from the eye or anywhere in a flat view.
  const float pixelSize=2/(std::abs(proj[1][1])*view3d.h);
  for (const Light* source : enabled) {
    const Light& l=*source;
    if (mode.isolateLocal) break;
    const unsigned original=sourceIndex++;
    const float away=glm::distance(gridEye,l.position);
    const auto fade=lightDistances.Evaluate(useDistance ? away : 0.f);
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
    const float strength=fade.shadow*shadowShares[original];
    // Half the lamp's range is where its light still shows. Judge the tile by that part's nearest surface.
    const float pixel=camera.Orthographic() ? pixelSize : pixelSize*std::max(away-.5f*l.range,.25f*l.range);
    const int first=strength>0 ? local.Add(l,LocalShadows::Texels(l,pixel),int(source-lights.data())) : 0;
    const float value=first ? shadowValues[original]*shadowShares[original] : 0.f;
    maskValues.push_back(value);
    // A lamp carried at the eye hides its contact shadows behind their casters.
    contactValues.push_back(lampContact && away>.5f ? value : 0.f);
    g.extra.y=SubmittedLights::ShadowAddress(first,strength);
    g.extra.z = lampMaps_.unit;
    g.extra.w = std::clamp(l.emitterRadius, 0.f, LightSettings::maxEmitterRadius);
    gpuLights.push_back(g);
    // Depth precision is always positive. Only the surface copy uses its
    // sign for the relief flag. Fog keeps the unmodified precision.
    if (l.heightFieldShadows && fade.shadow>0) gpuLights.back().extra.z=-lampMaps_.unit;
    // Keep order so the player priority boundary survives disabled lamps.
    g.colorIntensity.w*=l.lightsFog && !mode.isolateFog ? std::clamp(l.fogScattering,0.f,5.f) : 0.f;
    // Negative means unshadowed. Fog fades from occluded to that.
    if (!first) g.extra.y=-1;
    const float gain=player ? rs.flashlightShafts : rs.localShafts;
    g.colorIntensity.w*=std::clamp(gain,0.f,5.f);
    fogLights.push_back(g);
  }
  if (!local.lamps.empty() && !PrepareLampMaps(local)) return abandonFrame();
  local.Place(cachedLocalViews_);
  const auto contactLamps=LightBudget::ChooseContacts(contactValues,quality.contactLamps);
  if (!sunContact && !contactLamps.lamps.w) contactShadows=false;
  const auto lightDomain=DistantLightDomain::Fit(lightMin,lightMax);
  fu.params = glm::vec4(rs.exposure, atmosphere ? 1.f : rs.ambient, static_cast<float>(gpuLights.size()), debug.grid ? 1.0f : 0.0f);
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
  SDL_GPUBuffer* shadingBuffers[]={forwardLights,probeBuffer_ ? probeBuffer_ : forwardLights,forwardLights,forwardLights};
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
  fu.shadowMaps=glm::vec4(glm::vec2(fu.shadowMaps),1.f/glm::vec2(LocalShadows::Size(local.cells)));
  static const SunCover emptyCover{};
  const auto& cover=activeCover ? *activeCover : emptyCover;
  // Share the exact visible ranges and order between depth and colour.
  const float liveScale=std::abs(proj[1][1])*view3d.h*.5f;
  // The frame that freezes the view still culls for the live camera. The ones after it
  // keep that camera and its depth.
  const bool freeze=mode.clusterView && mode.freezeClusters;
  const bool held=freeze && driven.frozen;
  driven.frozen=freeze;
  if (!held) {
    driven.culling={fu.viewProj,glm::vec3(fu.cameraPos),{view3d.w,view3d.h},liveScale};
    driven.depthReady=false;
  }
  const auto& culling=driven.culling;
  const auto frustum=Frustum::FromViewProjection(culling.vp);
  const bool occlusion=quality.occlusion;
  using Candidate=DrawCandidate;
  std::vector<Candidate> solid,panes;
  std::vector<const DrawItem*> wires;
  const bool wantHierarchy=!held && gpuCamera && mode.hiz && sampleDepth_ && driven.FitDepth(*gpu_,culling.size);
  auto snow = materials_ && uploadedPages_ ? materials_->ResolveSnow(*uploadedPages_) : SnowLayer{};
  auto cliff = materials_ && uploadedPages_ ? materials_->ResolveCliff(*uploadedPages_) : CliffLayer{};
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
  const bool displacedShadows=sunMaps_.rock && lampMaps_.rock;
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
  // For the vertex shaders, which know the previews by their place in the data array.
  auto placedShell=shell;
  for (auto* info:{&placedShell.baseInfo,&placedShell.cliffInfo}) if (info->x>0) info->z=float(PreviewLayer(int(info->z)));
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
  // Solid surfaces leave their shadows to RunLampMask and RunSunMask, which read the
  // finished depth pass. That takes the pass, the images and the shaders for them. How
  // the geometry is drawn or culled has no say. Views that paint it show no light at all.
  const bool painted=mode.clusterView || (adaptiveView && adaptiveHeat);
  const bool imageShadows=sampleDepth_ && !painted && surfaces_.ImageReady() && (lampMask || !casters) && (sunMask || !sunCasts);
  // Colour can follow the culled runs over that pass. The displacement view recolours
  // single draws, so it keeps the per-draw path.
  const bool direct=tabled && gpuCamera && (imageShadows || (mode.clusterView && sampleDepth_ && surfaces_.ImageReady())) &&
      mode.multidraw && driven.depthMulti && !adaptiveView;
  auto& clusters=driven.clusters;
  driven.displaced=shell.Pad()>0;
  driven.clusterError=quality.clusterError;
  auto& memory=sceneMemory_;
  bool keep=false;
  if(tabled) {
    auto& table=driven.table;
    driven.base=items.data();
    const RecordKey key{atlas,terrainBase,terrainSize,detail ? detail->generation+1 : 0,shell.Pad(),
        atlas && atlas->preciseBounce,mode.importedClusters,
        surfaceUploaded_ && surfaceUploaded_->layout==SurfaceLayout::BakedTiles};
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
      if(item.clusterPart>=0) kind=direct ? 0 : 3; // simplified copies exist only as clusters
      else if(item.IndexCount() && !item.wireframe && item.firstIndex%3==0 && item.IndexCount()%3==0 &&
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
      if(fresh && (item.IndexCount() || !kind)) cameraBounds(item,memory.bounds[i].first,memory.bounds[i].second);
    }
    // The clusters that draw an item, if it has any.
    const auto partOf=[&](unsigned i)->const ClusterSet::Part* {
      const auto& item=items[i];
      if(!direct || categories[i] || refinement(item) || !item.mesh->clusters) return nullptr;
      const auto& set=*item.mesh->clusters;
      if(item.clusterPart>=0) return size_t(item.clusterPart)<set.parts.size() ? &set.parts[size_t(item.clusterPart)] : nullptr;
      const auto* part=ClusterCandidate(item,mode.importedClusters) ? set.Find(item.firstIndex,item.IndexCount()) : nullptr;
      return part && part->rows ? part : nullptr;
    };
    const auto writeRow=[&](unsigned i) {
      const auto& item=items[i];
      const auto* refined=refinement(item);
      const auto span=table.spans[i];
      const bool clustered=driven.member[i]&DrivenScene::Clustered;
      auto& row=table.records[span.first];
      row.model=item.model;
      row.normal=glm::mat4(glm::transpose(glm::inverse(glm::mat3(item.model))));
      row.lo={memory.bounds[i].first,shellPad(item)};
      // Light that was baked into tiles needs the triangles it was baked for.
      row.hi={memory.bounds[i].second,clustered ? key.tiled && item.staticSurface ? 2.f : 1.f : 0.f};
      // Camera and nearby shadow views use the same refined range.
      // Retain the original address for the distant sun map.
      const auto alt=refined ? TerrainDetail::Remap(*refined,item) : glm::uvec2(0);
      row.draw={FirstIndex(item),item.IndexCount(),alt.x,alt.y};
      row.group={1,0,item.surfaceOwner,terrainCode(item)<<2};
      // With colour in runs only these still draw from the single slots.
      if(direct && (categories[i] || refined)) row.group.w|=SceneTable::linked;
    };
    auto& runs=driven.runs;
    if(keep) {
      driven.stats.sent=memory.built.sent;
      driven.stats.clusters=memory.built.clusters;
      driven.stats.clusterBytes=memory.built.clusterBytes;
      driven.stats.whole=memory.built.whole;
      driven.stats.declined=memory.built.declined;
      driven.stats.unplaced=memory.built.unplaced;
      driven.dirty.clear();
      for(unsigned i:memory.changed) {
        const auto span=table.spans[i];
        if(!span.count) continue;
        writeRow(i);
        driven.dirty.push_back({span.first,span.first+span.count});
      }
      std::sort(driven.dirty.begin(),driven.dirty.end());
      if(!driven.dirty.empty()) for(auto& batch:clusters.batches) {
        batch.lo=glm::vec3(1e30f);
        batch.hi=glm::vec3(-1e30f);
        for(unsigned w=batch.list.work;w<batch.list.work+batch.list.works;++w) {
          const auto& box=memory.bounds[clusters.owners[w]];
          batch.lo=glm::min(batch.lo,box.first);
          batch.hi=glm::max(batch.hi,box.second);
        }
      }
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
      driven.Grow(*gpu_,remaining);
      table.Begin(items.size());
      runs.clear();
      driven.member.assign(items.size(),0);
      // Clusters come in works of 32. Without memory for them everything draws whole.
      std::vector<const ClusterSet::Part*> parts(items.size());
      ClusterScene::Demand demand;
      // An item that several lists draw may put all it shows into one of them.
      const auto oneList=[](const ClusterSet::Part& part) {return part.rows<=ClusterScene::workRows*ClusterScene::listWorks/2;};
      if(direct) {
        std::unordered_map<uint64_t,uint32_t> sets; // clusters of a set that this frame shows
        for(unsigned i=0;i<items.size();++i) if(const auto* part=parts[i]=partOf(i)) {
          const auto& set=items[i].mesh->clusters;
          auto [at,fresh]=sets.try_emplace(set->id,0);
          if(fresh) demand.sets.push_back(set);
          at->second+=part->rows;
          demand.works+=(part->rows+ClusterScene::workRows-1)/ClusterScene::workRows;
          demand.commands+=part->most;
          if(!oneList(*part)) demand.commands+=part->rows-part->most;
        }
        clusters.shown.clear();
        // A group may only replace clusters that are all here.
        for(const auto& set:demand.sets) if(sets.at(set->id)==set->rows.size()) {
          sets[set->id]=uint32_t(clusters.shown.size());
          clusters.shown.push_back({set->id});
        } else sets.erase(set->id);
        if(shell.Pad()>0) for(unsigned i=0;i<items.size();++i) if(parts[i] && shellPad(items[i])>0)
          if(const auto at=sets.find(items[i].mesh->clusters->id);at!=sets.end()) {
            auto& s=clusters.shown[at->second];
            s.rock=true;
            s.lo=glm::min(s.lo,memory.bounds[i].first);
            s.hi=glm::max(s.hi,memory.bounds[i].second);
          }
      }
      clusters.works.clear();
      clusters.owners.clear();
      clusters.rooms.clear();
      clusters.batches.clear();
      clusters.colours.clear();
      memory.clustered=!demand.sets.empty() && clusters.Fit(*gpu_,demand,mode.shadows ? DrivenScene::views : 1);
      if(memory.clustered) {
        for(unsigned i=0;i<items.size();++i) if(parts[i]) driven.member[i]|=DrivenScene::Clustered;
      } else {
        parts.assign(items.size(),nullptr);
        clusters.shown.clear();
        // The copies stand for others that now draw whole.
        for(unsigned i=0;i<items.size();++i) if(items[i].clusterPart>=0) categories[i]=3;
      }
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
        if(driven.member[i]&DrivenScene::Clustered) return std::tuple(0,0,0); // every view asks each cluster
        const auto [lo,hi]=memory.bounds[i];
        const auto p=glm::clamp(glm::floor((lo+hi)*.5f/cellSize),glm::vec3(-1e6f),glm::vec3(1e6f));
        return std::tuple(int(p.x),int(p.z),int(p.y));
      };
      const auto casts=[](const DrawItem& item) {return item.castShadows && !item.unlit;};
      const auto runKey=[&](unsigned i) {
        const auto& item=items[i];
        return std::tuple(driven.member[i]&(DrivenScene::Shell|DrivenScene::Refined|DrivenScene::Clustered),item.solidBehind,
                          item.staticSurface,casts(item),uintptr_t(item.mesh->vertexBuffer),cellOf(i));
      };
      // Within a run, equal materials sit together and share a colour draw.
      std::stable_sort(order.begin(),order.end(),[&](unsigned a,unsigned b) {
        const auto x=runKey(a),y=runKey(b);
        if(x!=y) return x<y;
        const auto look=[&](unsigned i) {
          static const std::array<std::string,2> bare;
          const auto& item=items[i];
          return std::tie(item.materialName,item.unlit,item.grid,item.albedo.x,item.albedo.y,item.albedo.z,
                          item.sealedRock,item.terrainCoats ? *item.terrainCoats : bare);
        };
        return look(a)<look(b);
      });
      const size_t opaque=order.size();
      for(int kind=1;kind<3;++kind) for(unsigned i=0;i<items.size();++i) if(categories[i]==kind) order.push_back(i);
      for(size_t at=0;at<order.size();++at) {
        const unsigned i=order[at];
        const auto& item=items[i];
        if(!table.Reserve(i,1)) {
          ++driven.stats.declined;
          ++driven.stats.unplaced;
          driven.member[i]&=~DrivenScene::Clustered;
          continue;
        }
        writeRow(i);
        auto& sent=driven.stats.sent;
        sent.triangles+=item.IndexCount()/3;
        if(const auto* part=parts[i]) {
          const auto& set=*item.mesh->clusters;
          const uint32_t first=clusters.Rows(set.id)+part->row;
          for(uint32_t r=0;r<part->rows;++r) if(set.rows[part->row+r].level==0) ++sent.clusters;
          driven.stats.clusters+=part->rows;
          const auto [lo,hi]=memory.bounds[i];
          for(uint32_t r=0;r<part->rows;r+=ClusterScene::workRows) {
            const auto n=std::min(part->rows-r,ClusterScene::workRows);
            auto& batches=clusters.batches;
            const uint32_t wanted=oneList(*part) && !r ? (part->rows+ClusterScene::workRows-1)/ClusterScene::workRows : 1;
            const bool joins=!batches.empty() && batches.back().list.works+wanted<=ClusterScene::listWorks && runKey(batches.back().item)==runKey(i);
            if(!joins) {
              const uint32_t command=batches.empty() ? 0 : batches.back().list.command+batches.back().list.room;
              batches.push_back({i,{uint32_t(clusters.works.size()),0,command,0},item.staticSurface,casts(item),item.solidBehind,
                                 (driven.member[i]&DrivenScene::Shell)!=0,lo,hi});
            }
            auto& batch=batches.back();
            ++batch.list.works;
            const uint32_t room=!oneList(*part) ? n : r ? 0u : part->most;
            batch.list.room+=room;
            batch.lo=glm::min(batch.lo,lo);
            batch.hi=glm::max(batch.hi,hi);
            clusters.works.push_back({table.spans[i].first,first+r,n,item.mesh->pageFirst});
            clusters.owners.push_back(i);
            clusters.rooms.push_back(room);
          }
          driven.member[i]|=DrivenScene::InRun;
          continue;
        }
        ++sent.objects;
        if(at<opaque) ++driven.stats.whole;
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
      driven.stats.clusterBytes=memory.clustered ? clusters.Bytes() : 0;
      memory.built=driven.stats;
      driven.dirty.assign(1,{0,table.used});
    }
    driven.active=table.used>0;
    clusters.active=direct && memory.clustered && !clusters.works.empty();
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
      auto delta=glm::clamp(culling.eye,lo,hi)-culling.eye;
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
  Visibility visibility(float(culling.size.x),float(culling.size.y));
  TextureDemand demand;
  // Reuse a coat across material runs and mesh chunks. Keep unmodified
  // page numbers here since detail residency changes after demand collection.
  std::unordered_map<std::string,MaterialParams> coats;
  const auto coat=[&](const std::string& name) {
    if (auto it=coats.find(name);it!=coats.end()) return it->second;
    auto p=materials_->TerrainCoat(name,*uploadedPages_).params;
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
      const auto bounds=ScreenBounds::Project(culling.vp,lo,hi);
      if (occlusion && visibility.Hidden(bounds)) {
        ++stats_.occluded;
        return true;
      }
      if (occlusion && opaque && bounds.Coverage()>.001f && !masks_.contains(&item) && shellPad(item)==0 &&
          !(gpuCamera && mode.lod && ClusterCandidate(item,mode.importedClusters)))
        visibility.Add(item.mesh->occluders,culling.vp*item.model,item.firstIndex,item.IndexCount());
      // Textures follow the picture, also while the culling camera is frozen.
      const float area=(held ? ScreenBounds::Project(fu.viewProj,lo,hi) : bounds).Coverage();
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
  const bool streamed=StreamDetail(cmd,demand);
  texturesArriving_=textures_.on ? !textures_.reads.empty() : detailRead_.valid() || detailPool_.upload.id>=0;
  if (!streamed) {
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
  PlanVisible(solid,ordered,stats_.batches,ownerPages);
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
    {surfaceTexture_ ? surfaceTexture_ : skyTexture_,skySampler_},{previews_[0],materialSampler_}};
  static_assert(sizeof(placedShell)<=uniformSlotBytes);
  // A high bit is a flag for the draw and stripped before TerrainLight.
  constexpr unsigned shellFlag=0x40000000u;
  auto pushObjects=[&](const DrawBatch& batch,bool depthOnly,bool edges=false) {
    for (unsigned n=0;n<batch.instances;++n) {
      const auto& item=n ? *solid[batch.start+n].item : *batch.first;
      auto& dst=objects.entries[n];
      dst.model=item.model;
      dst.normal=depthOnly ? glm::mat4(1) : glm::mat4(glm::transpose(glm::inverse(glm::mat3(item.model))));
      dst.identity=glm::uvec4(item.surfaceOwner,depthOnly?0u:terrainCode(item),terrainBase,
                              terrainStride | (shellPad(item)>0 ? shellFlag:0u));
      if(edges) {
        // The wire VS uses the first new vertex ID instead of an owner.
        // UINT32_MAX is outside every atlas and code zero disables lighting.
        const auto* range=refinement(item);
        dst.identity={range ? range->firstAdded : UINT32_MAX,0u,UINT32_MAX,dst.identity.w&shellFlag};
      }
    }
    SDL_PushGPUVertexUniformData(cmd,0,&objects,uint32_t(sizeof(glm::mat4)+batch.instances*sizeof(MeshInstance)));
  };
  FindWater(rs,camera,fu.viewProj);
  // Water ends the fog like glass does, in front of the opaque scene.
  if (!water_.views.empty()) panesThisFrame_=PaneRegion::Full();
  const bool visibleGlass=!panes.empty() || !water_.views.empty();
  // From page numbers to what the shaders read: streamed detail from 256 on, else the preview.
  auto resident = [&](glm::ivec4& layers) {
    for (int k=0;k<4;++k) {
      int& layer=layers[k];
      if (layer<0) continue;
      const int id=2*layer+int(k==1);
      int map=-1;
      if (quality.detail) {
        if (textures_.on) map=textures_.Slot(id);
        else if (const int slot=detailPool_.Slot(id);slot>=0) map=detailPool_.Layer(slot);
      }
      layer=map>=0 ? 256+map : PreviewLayer(layer);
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
                         (hasRelief(item) ? 16u:0u) | (shellPad(item)>0 ? (displacedShadows ? 64u : 128u) : 0u) | (Casts(item) ? 0u : 256u),
                         unsigned(PreviewLayer(basePage)+1));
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
          quality.detail,reliefView,displacedShadows,textures_.version,plants.Cover()!=nullptr};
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
      if(every || !memory.changed.empty()) {
        driven.Split();
        clusters.SplitColours([&](unsigned a,unsigned b) {return !std::memcmp(&driven.shading[a],&driven.shading[b],sizeof(SceneShading));});
      }
      memory.shaded=memory.valid=true;
    }
    if(!driven.PrepareCounts(*gpu_,cmd,inFlightNext_)) return abandonFrame();
  }
  // Draft views and views that paint a diagnosis show the bare ground.
  const bool growing=!plain && !camera.Orthographic() && !debug.sunVisibility;
  if(growing && !plants.Prepare(*gpu_,cmd,unsigned(inFlightNext_),rs.plants,culling,pixelSize,
      plants.options.time ? *plants.options.time : stillAt ? double(*stillAt)*1e-3 : double(Clock::Ns())*1e-9,hdrFormat_)) return abandonFrame();
  if(!growing) plants.stats={};
  if(auto* cover=plants.Cover()) shadingBuffers[3]=cover;
  gpuTimers.EndPass("Uploads");
  stage(1);
  const bool gpuCasters=driven.active && mode.shadows && driven.table.used;
  if(gpuCasters!=driven.shadowPath) {
    localCache_.valid=false;
    sun_.Forget();
    driven.shadowPath=gpuCasters;
  }
  rockFrame_={};
  rockBounds_={};
  if(displacedShadows && shell.Pad()>0) {
    const auto heightHash=[&](glm::vec4 info)->uint64_t {
      return info.x>0 && size_t(info.z)<uploadedPages_->hashes.size() ? uploadedPages_->hashes[size_t(info.z)] : 0;
    };
    rockFrame_={placedShell,heightHash(shell.baseInfo),heightHash(shell.cliffInfo),detail ? detail->generation : 0};
    // Include off-camera casters. A triangle with only one endpoint in
    // the fade may cover pixels outside a simple eye-centred sphere.
    for(const auto& item:items) {
      if(!item.IndexCount() || !item.castShadows || item.wireframe || item.unlit || !RockCaster(item)) continue;
      rockBounds_.IncludeBox(item.BoundsMin()-shell.Pad(),item.BoundsMax()+shell.Pad(),item.model);
    }
    if(!rockBounds_.changed && !rockBounds_.unknown) rockFrame_={};
  }
  if(clusters.active) {
    // Rock that is displaced around the eye keeps all its triangles, and so does what a
    // simplified group would have to replace together with it.
    const RockShadowState around{placedShell};
    clusters.Mark([&](glm::vec3 lo,glm::vec3 hi) {return around.Near(lo,hi);});
    if(!clusters.Upload(*gpu_,cmd)) return abandonFrame();
  }
  if(sunCasts) ShadowPass(cmd,rs,debug.sunVisibility,items,camera.Orthographic() ? camera.orthoCenter : camera.Eye(),fu);
  else fu.shadow=glm::vec4(0);
  gpuTimers.EndPass("Sun shadows");
  if (!submissionFailed_ && quality.coloredSun && rs.coloredSun && fu.shadow.x>0 && transmissionPipeline_) {
    TransmissionPass(cmd,items,fu);
    gpuTimers.EndPass("Transmission");
  }
  // The camera and the maps each draw their own simplified copies of a surface.
  fu.transmit.w=driven.copyError=gpuCamera ? driven.ClusterPixels()/liveScale : 0.f;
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
  fu.lightAudit=glm::vec4(displacementColors ? 9 : mode.clusterView ? (mode.clusterColors?8:7) : mode.lightView,driven.ClusterPixels(),
      uploadedReflections_ ? uploadedReflections_->count : 0,0);
  if (submissionFailed_) return abandonFrame();
  stage(3);
  const bool indirect=gpuCamera && driven.active;
  driven.stats.cameraActive=indirect;
  if (mode.clusterView && gpuCamera && !driven.active && !driven.table.used)
    driven.stats.status="No eligible geometry draws";
  // Everything that needs the depth of the whole frame before its colour.
  const bool depthFirst=screenFogActive || traceOcclusion || imageShadows || direct || (indirect && wantHierarchy);
  const bool twoPhase=indirect && wantHierarchy && mode.twoPhase && mode.multidraw && driven.depthMulti;
  driven.stats.twoPhase=twoPhase;
  if(indirect) {
    driven.Cull(cmd,culling,0,twoPhase ? DrivenScene::Early : DrivenScene::Whole);
    driven.CullClusters(cmd,false,false,true);
    // The depth of a frozen camera is there already. Drop what it hides before the depth
    // pass of the live one, or the hidden parts would leave their outline in it.
    if(held && mode.hiz && driven.depthReady) {
      driven.Cull(cmd,culling,0,DrivenScene::Recull);
      driven.CullClusters(cmd,true,false,true);
    }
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
  auto drawRuns=[&](SDL_GPURenderPass* pass,MeshBinding& binding,unsigned view,bool withClusters) {
    SDL_PushGPUVertexUniformData(cmd,1,&placedShell,sizeof(placedShell));
    SDL_BindGPUGraphicsPipeline(pass,driven.depthMulti);
    SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
    SDL_GPUBuffer* data[]={driven.storage.scene,driven.storage.ids};
    SDL_BindGPUVertexStorageBuffers(pass,0,data,2);
    int displaced=-1;
    const auto prepare=[&](const auto& run) {
      if (!frustum.Intersects(run.lo,run.hi)) return false;
      if (displaced!=int(run.shell)) {
        displaced=run.shell;
        const struct {glm::mat4 vp;glm::uvec4 slot;} u{fu.viewProj,{0,terrainBase,0,unsigned(run.shell)}};
        SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
      }
      binding.Bind(pass,items[run.item].mesh);
      ++driven.stats.multidraws;
      ++stats_.drawCalls;
      return true;
    };
    if (withClusters && clusters.active) for (unsigned k=0;k<clusters.batches.size();++k) {
      if (!prepare(clusters.batches[k])) continue;
      clusters.Draw(pass,0,k);
      driven.stats.multidrawSlots+=clusters.batches[k].list.room;
    }
    for (const auto& run:driven.runs) {
      if (run.refined || !prepare(run)) continue;
      driven.DrawRange(pass,view*driven.Slots()+run.first,run.count,view,unsigned(&run-driven.runs.data()));
      driven.stats.multidrawSlots+=run.count;
    }
  };
  if (depthFirst) {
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
    SDL_PushGPUVertexUniformData(cmd,1,&placedShell,sizeof(placedShell));
    bool maskBound=false;
    MeshBinding binding;
    const bool runs=indirect && mode.multidraw && driven.depthMulti;
    if (runs) {
      drawRuns(pass,binding,0,true);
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
      BindDepth(cmd,pass,item,fu.viewProj,0,fogDepthPipeline_,cutoutDepth_,maskBound);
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
  if(indirect && wantHierarchy) {
    driven.Pyramid(cmd,depth_,depthSampler_,view3d);
    driven.Cull(cmd,culling,0,DrivenScene::Recull);
    driven.CullClusters(cmd,true,true,true);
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
      drawRuns(pass,binding,DrivenScene::views,false);
      SDL_EndGPURenderPass(pass);
      gpuTimers.EndPass("Late depth");
    }
  }
  if(clusters.active && !wantHierarchy) {
    driven.CullClusters(cmd,held && mode.hiz && driven.depthReady,true,false);
    if(driven.failed) return abandonFrame();
  }
  const CloudView noClouds{};
  if(plants.Ready()) {
    // The sun has its maps and rock and buildings their depth, so both can judge every plant.
    if(!plants.Place(cmd,unsigned(inFlightNext_),fu,sun_.map,depthSampler_,driven.depth,indirect && wantHierarchy && driven.depthReady))
      return abandonFrame();
    gpuTimers.EndPass("Plants: place");
    if(depthFirst && plants.options.depth) {
      SDL_GPUDepthStencilTargetInfo z{};
      z.texture=depth_;
      z.load_op=SDL_GPU_LOADOP_LOAD;
      z.store_op=SDL_GPU_STOREOP_STORE;
      z.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
      z.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
      auto* pass=SDL_BeginGPURenderPass(cmd,nullptr,0,&z);
      if(!pass) return abandonFrame();
      SDL_SetGPUViewport(pass,&view3d);
      SDL_SetGPUScissor(pass,&scissor3d);
      plants.DrawDepth(cmd,pass,fu,{noClouds.layer,noClouds.footprint,shadingBuffers[2]});
      SDL_EndGPURenderPass(pass);
      gpuTimers.EndPass("Plants: depth");
    }
  }
  if(indirect && !driven.SendTotals(cmd,inFlightNext_)) return abandonFrame();
  LightBudget::Masked maskedLamps;
  maskedLamps.fill(glm::ivec4(-1));
  const glm::mat4 raster=glm::translate(glm::mat4(1),jitter)*proj;
  if (lampMask && imageShadows) {
    maskedLamps=LightBudget::Strongest(maskValues);
    if (maskedLamps[0].x>=0 && !RunLampMask(cmd,maskedLamps,gpuLights,local,camera,raster,view3d)) return abandonFrame();
  }
  const bool sunImage=sunMask && imageShadows && fu.shadow.x>0;
  if (sunImage && !RunSunMask(cmd,fu,cover,camera,raster,view3d)) return abandonFrame();
  if (traceOcclusion && !RunOcclusion(cmd,occlusionScale,contactShadows,sunContact,contactLamps,sunImage,maskedLamps,gpuLights,rs,camera,raster,view3d)) return abandonFrame();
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
  if (atmosphere && !camera.Orthographic() && AirPass(cmd,fu,day)) {
    const float eye=day.air->shape.land.w+fu.cameraPos.y*.001f,low=day.air->shape.land.w;
    fu.ground.w=paneFrame.ground.w=2+air::AirHorizon(std::max(eye,low+.002f),low); // air_read.hlsli
    gpuTimers.EndPass("Atmosphere");
  }
  const auto clouds=CloudPass(cmd,fu,rs.clouds,!diagnostic && !inspection);
  if (clouds.layer.z>0) {
    shadingBuffers[2]=cloudSun_;
    gpuTimers.EndPass("Clouds");
  }
  if (!PrepareWater(cmd,rs,items,camera,fu,{int(depthW_),int(depthH_)},liveScale)) return abandonFrame();
  // Pass 1: sky, opaque meshes, water, sorted translucent surfaces, then wires.
  {
    SDL_GPUColorTargetInfo color{};
    color.texture = sceneColor_;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    color.clear_color = {0, 0, 0, 1};
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_;
    depth.clear_depth = 0.0f;  // reverse-Z: far = 0
    depth.load_op = depthFirst ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
    depth.store_op = record || stats_.antialias || water_.ready ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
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
    const SDL_GPUTextureSamplerBinding cloudBinding{clouds.layer.z>0 || fu.ground.w>0 ? cloudField_ : skyTexture_,skySampler_};
    const SDL_GPUTextureSamplerBinding skyBindings[]={fogBinding,cloudBinding};
    SDL_PushGPUFragmentUniformData(cmd,1,&clouds,sizeof(clouds));
    SDL_BindGPUFragmentSamplers(pass,0,skyBindings,2);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    ++stats_.drawCalls;
    gpuTimers.EndPass("Sky");
    // Before the ground, so pixels behind a blade are never shaded. They read the air through
    // the images and constants the sky has just bound.
    if (plants.Ready() && !diagnostic && !inspection) {
      plants.DrawColor(cmd,pass,fu,{clouds.layer,clouds.footprint,shadingBuffers[2]},skyBindings);
      gpuTimers.EndPass("Plants");
    }

    auto* pageSampler=SurfaceSampler();
    // Any 2D image will do where a shader does not read the slot this frame.
    SDL_GPUTexture* none=localAtlas_;
    SDL_GPUTextureSamplerBinding shadowBinding[16] = {
        {sun_.map, depthSampler_}, {skyTexture_, skySampler_}, {localAtlas_, depthSampler_},
        {surfaceTexture_ ? surfaceTexture_ : skyTexture_, skySampler_}, {previews_[0],pageSampler},fogBinding,
        {details_[0] ? details_[0] : previews_[0],pageSampler},{sunImage ? occlusion_.sun.texture : none,depthSampler_},
        {fu.transmit.x>0 ? transmission_ : none,depthSampler_},
        {reproject ? ssrHistory_ : none,depthSampler_},cloudBinding,
        {previews_[1],pageSampler},{details_[1] ? details_[1] : previews_[1],pageSampler},
        {occlusionScale ? occlusion_.targets[1].texture : none,depthSampler_},
        {contactShadows ? occlusion_.contact.texture : none,depthSampler_},
        {maskedLamps[0].x>=0 ? occlusion_.lamps.texture : previews_[0],depthSampler_}};
    struct LocalMaps {
      LocalProjections faces;
      glm::mat4 previous;
      CloudView clouds;
      DistantLightDomain distant;
      glm::vec4 occlusionRect,occlusionView,viewSlices;
      LightBudget::Contacts contact;
      LightBudget::Masked masked;
      glm::vec4 plantsGrow{0};
    } maps{projections,lastVP_,clouds,lightDomain};
    maps.masked=maskedLamps;
    maps.plantsGrow.x=growing && plants.Cover() ? 1.f : 0.f;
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
    const auto pick=[&](SurfaceSet::Kind kind,SurfaceSet::Source source) {return surfaces_.Pick(imageShadows,kind,source,shading);};
    auto* first=pick(SurfaceSet::Solid,SurfaceSet::Single).pipeline;
    SDL_BindGPUGraphicsPipeline(pass,first);
    SDL_BindGPUFragmentSamplers(pass, 0, shadowBinding, 16);
    SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
    SDL_PushGPUVertexUniformData(cmd,1,&placedShell,sizeof(placedShell));
    SDL_BindGPUFragmentStorageBuffers(pass, 0, shadingBuffers, 4);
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
    // Glass that stands in water is drawn into the picture behind the water as well.
    struct {DrawMaterial material; WaterBlock water;} look{};
    static_assert(sizeof(look)==sizeof(DrawMaterial)+sizeof(WaterBlock) && sizeof(look)<=uniformSlotBytes);
    const auto bindPane=[&](const WaterView& view,bool over) {
      const auto& w=water_;
      look.water=*view.block;
      look.water.options.y=over ? 1.f : 0.f;
      SDL_BindGPUGraphicsPipeline(pass,over ? w.raised : w.sunken);
      SDL_GPUTextureSamplerBinding wet[16];
      std::copy_n(shadowBinding,16,wet);
      if (paneFog) wet[5].texture=paneFog;
      wet[13]={view.place ? view.place->ground : w.blank,w.clamped};
      wet[14]={view.place ? view.place->sheet : w.blank,w.clamped};
      wet[15]={w.fields,materialSampler_};
      SDL_BindGPUFragmentSamplers(pass,0,wet,16);
      SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
      SDL_BindGPUFragmentStorageBuffers(pass,0,shadingBuffers,4);
      SDL_PushGPUVertexUniformData(cmd,1,&placedShell,sizeof(placedShell));
      auto open=maps; // the images of occlusion and contact shadows show what lies behind
      open.occlusionView=glm::vec4(0);
      open.contact={};
      SDL_PushGPUFragmentUniformData(cmd,2,&open,sizeof(open));
      SDL_PushGPUFragmentUniformData(cmd,0,paneFog ? &paneFrame : &fu,sizeof(fu));
    };
    const auto drawPane=[&](size_t index) {
      pushMaterial(shadeItem(*ordered[index].first));
      look.material=material;
      SDL_PushGPUFragmentUniformData(cmd,1,&look,sizeof(look));
      binding.Bind(pass,ordered[index].first->mesh);
      pushObjects(ordered[index],false);
      submitBatch(pass,ordered[index],{});
    };
    // The water that the eye is in, when glass has to tell what lies above it.
    const auto divedIn=[&]()->const WaterView* {
      if (!water_.ready || water_.views.empty() || !water_.views.back().wet) return nullptr;
      InitPanes(true);
      if (!water_.raised) return nullptr;
      return &water_.views.back();
    };
    // Water reads the finished scene behind it, so it interrupts this pass.
    const auto drawWaters=[&] {
      SDL_EndGPURenderPass(pass);
      pass=nullptr;
      gpuTimers.EndPass("Opaque");
      if (!camera.Orthographic() && !WetGround(cmd,view3d,fu)) return false;
      const auto& w=water_;
      // The images of occlusion, contact and lamp shadows show what lies behind.
      auto lamps=maps;
      lamps.occlusionView=glm::vec4(0);
      lamps.contact={};
      lamps.masked.fill(glm::ivec4(-1));
      auto frame=paneFog ? paneFrame : fu;
      frame.transmit.x=0; // its image makes room for the scene
      color.load_op=depth.load_op=SDL_GPU_LOADOP_LOAD;
      bool stained=false; // the picture behind the water holds glass that belongs to another water
      for (const auto& view:w.views) {
        std::vector<size_t> sunken;
        if (!camera.Orthographic()) for (size_t k=glassStart;k<ordered.size();++k) {
          const auto& item=*ordered[k].first;
          if (item.wireframe) continue;
          glm::vec3 lo,hi;
          TransformAabb(item.model,item.BoundsMin(),item.BoundsMax(),lo,hi);
          if (view.wet || lo.y<view.body.position.y+view.block->shore.w) sunken.push_back(k);
        }
        if (!sunken.empty()) InitPanes(false);
        if (!w.sunken) sunken.clear();
        if (!camera.Orthographic() && (&view==&w.views.front() || stained || !sunken.empty())) {
          if (pass) SDL_EndGPURenderPass(pass);
          pass=nullptr;
          if (!CopyWaterScene(cmd,view3d,camera)) return false;
          stained=!sunken.empty();
          if (stained) {
            auto behind=color;
            behind.texture=w.scene;
            pass=SDL_BeginGPURenderPass(cmd,&behind,1,&depth);
            if (!pass) return false;
            SDL_SetGPUViewport(pass,&view3d);
            SDL_SetGPUScissor(pass,&scissor3d);
            binding.last=nullptr;
            bindPane(view,false);
            for (size_t k:sunken) drawPane(k);
            SDL_EndGPURenderPass(pass);
            pass=nullptr;
          }
          gpuTimers.EndPass("Water view");
        }
        if (!pass) {
          pass=SDL_BeginGPURenderPass(cmd,&color,1,&depth);
          if (!pass) return false;
          SDL_SetGPUViewport(pass,&view3d);
          SDL_SetGPUScissor(pass,&scissor3d);
          SDL_PushGPUFragmentUniformData(cmd,0,&frame,sizeof(frame));
          SDL_PushGPUFragmentUniformData(cmd,2,&lamps,sizeof(lamps));
          SDL_BindGPUFragmentStorageBuffers(pass,0,shadingBuffers,4);
        }
        const auto* place=view.place;
        SDL_BindGPUGraphicsPipeline(pass,w.surface);
        SDL_GPUTextureSamplerBinding wet[16];
        std::copy_n(shadowBinding,16,wet);
        if (paneFog) wet[5].texture=paneFog;
        wet[4]={w.caustics,pageSampler};
        wet[6]={place ? place->tops : w.lace,w.clamped};
        wet[8]={camera.Orthographic() ? none : w.scene,skySampler_};
        wet[9]={place ? place->sheet : w.blank,w.clamped};
        if (w.rippling) wet[11]={w.ripples[w.rippleNow],w.clamped};
        wet[12]={w.lace,pageSampler};
        wet[13]={place ? place->ground : w.blank,w.clamped};
        wet[14]={place ? place->foam[place->foamNow] : w.blank,w.clamped};
        wet[15]={w.fields,pageSampler};
        SDL_BindGPUFragmentSamplers(pass,0,wet,16);
        look.material={};
        look.water=*view.block;
        SDL_PushGPUFragmentUniformData(cmd,1,&look,sizeof(look));
        const bool dive=view.wet && w.dive && &view==&w.views.back();
        if (dive) {
          // The lens is compared with the grid, which reads the waves without a bias.
          const SDL_GPUTextureSamplerBinding exact{w.fields,materialSampler_};
          SDL_BindGPUGraphicsPipeline(pass,w.dive);
          SDL_BindGPUFragmentSamplers(pass,15,&exact,1);
          SDL_DrawGPUPrimitives(pass,3,1,0,0);
          SDL_BindGPUGraphicsPipeline(pass,w.surface);
          SDL_BindGPUFragmentSamplers(pass,15,&wet[15],1);
        }
        DrawWater(cmd,pass,view,fu.viewProj);
        if (dive) DrawWaterLine(cmd,pass,view,fu);
      }
      gpuTimers.EndPass("Water");
      SDL_PushGPUFragmentUniformData(cmd,0,&fu,sizeof(fu));
      SDL_PushGPUFragmentUniformData(cmd,2,&maps,sizeof(maps));
      SDL_PushGPUVertexUniformData(cmd,1,&placedShell,sizeof(placedShell));
      bound=nullptr;
      binding.last=nullptr;
      return true;
    };
    if(direct && indirect && (clusters.active || !driven.runs.empty())) {
      // One call per material and buffer. The GPU already dropped hidden
      // records, and the prepass leaves nothing to overwrite.
      const auto choice=surfaces_.Pick(true,SurfaceSet::Solid,SurfaceSet::Run,shading);
      SDL_BindGPUGraphicsPipeline(pass,choice.pipeline);
      SDL_BindGPUFragmentSamplers(pass,0,shadowBinding,16);
      SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
      SDL_BindGPUFragmentStorageBuffers(pass,0,shadingBuffers,4);
      SDL_GPUBuffer* geometry[]={driven.storage.scene,driven.storage.ids};
      SDL_BindGPUVertexStorageBuffers(pass,0,geometry,2);
      int displaced=-1;
      const auto prepare=[&](const auto& run) {
        if(!frustum.Intersects(run.lo,run.hi)) return false;
        binding.Bind(pass,items[run.item].mesh);
        if(displaced!=int(run.shell)) {
          displaced=run.shell;
          const struct {glm::mat4 vp;glm::uvec4 slot;} u{fu.viewProj,{0,terrainBase,terrainStride,unsigned(run.shell)}};
          SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
        }
        return true;
      };
      const auto count=[&](unsigned slots) {
        ++driven.stats.multidraws;
        driven.stats.multidrawSlots+=slots;
        ++stats_.drawCalls;
        if(choice.probe) ++stats_.probeLitBatches;
      };
      if(clusters.active) for(const auto& batch:clusters.batches) {
        if(!prepare(batch)) continue;
        for(unsigned c=batch.colour;c<batch.colour+batch.colours;++c) {
          pushMaterial(driven.shading[clusters.colours[c].item]);
          clusters.DrawColour(pass,c);
          count(clusters.colours[c].list.room);
        }
      }
      unsigned last=UINT_MAX;
      bool shown=false;
      for(const auto& segment:driven.segments) {
        const auto& run=driven.runs[segment.run];
        if(segment.run!=last) {
          last=segment.run;
          shown=prepare(run);
        }
        if(!shown) continue;
        pushMaterial(driven.shading[segment.item]);
        driven.DrawRange(pass,segment.first,segment.count,DrivenScene::views+1,unsigned(&segment-driven.segments.data()));
        count(segment.count);
      }
      for(const auto& run:driven.runs) if(!run.refined && frustum.Intersects(run.lo,run.hi)) stats_.triangles+=run.indices/3;
      if(clusters.active) for(unsigned i=0;i<items.size();++i)
        if((driven.member[i]&DrivenScene::Clustered) && frustum.Intersects(memory.bounds[i].first,memory.bounds[i].second)) stats_.triangles+=items[i].IndexCount()/3;
      bound=nullptr;
      binding.last=nullptr;
    }
    for (size_t index=0;index<=ordered.size();++index) {
      if (index==glassStart && water_.ready) {
        if (!drawWaters()) return abandonFrame();
      } else if (index && index==glassStart && index<ordered.size()) gpuTimers.EndPass("Opaque");
      if (index==ordered.size()) break;
      const DrawItem& item=*ordered[index].first;
      const bool pane=!item.wireframe && index>=glassStart;
      if (const auto* inside=pane ? divedIn() : nullptr) {
        // What lies beyond the surface is already in the picture.
        bindPane(*inside,true);
        drawPane(index);
        bound=nullptr;
        continue;
      }
      auto span=commandsFor(ordered[index]);
      const bool masked=masks_.contains(&item);
      // Cutout and glass shaders consume the regular singleton uniform.
      // The indirect command controls visibility only, preserving sort order.
      const bool compact=!pane && !masked && span.count==1;
      if(span.count && pane) ++driven.stats.glassCommands;
      if(span.count && masked) ++driven.stats.maskedCommands;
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
        SDL_BindGPUFragmentStorageBuffers(pass, 0, shadingBuffers, 4);
      }
      pushMaterial(shadeItem(item));
      binding.Bind(pass,cameraMesh(item));
      if (compact) bindInstances(pass,span,item);
      else pushObjects(ordered[index],false);
      submitBatch(pass,ordered[index],span);
      // Replay only opaque terrain, with the final depth buffer in place
      // and before glass. The same packed mesh, GPU index ranges and HiZ
      // results feed both draws. No extra scene rows or readback.
      if(displacementEdges && index+1==glassStart) {
        bound=wirePipeline_;
        SDL_BindGPUGraphicsPipeline(pass,bound);
        SDL_BindGPUFragmentSamplers(pass,0,shadowBinding,16);
        SDL_BindGPUVertexSamplers(pass,0,terrainBindings,2);
        SDL_BindGPUFragmentStorageBuffers(pass,0,shadingBuffers,4);
        DrawMaterial edges{};
        edges.owner.z=32u;
        SDL_PushGPUFragmentUniformData(cmd,1,&edges,offsetof(DrawMaterial,snow));
        binding.last=nullptr;
        for(size_t k=0;k<glassStart;++k) {
          const auto& batch=ordered[k];
          const auto& rock=*batch.first;
          if(!rock.solidBehind || masks_.contains(&rock)) continue;
          pushObjects(batch,true,true);
          binding.Bind(pass,cameraMesh(rock));
          submitBatch(pass,batch,commandsFor(batch),false);
        }
      }
    }
    SDL_EndGPURenderPass(pass);
    gpuTimers.EndPass(glassStart<ordered.size() || water_.ready ? "Glass" : "Opaque");
    finishPass(1);
  }

  // Resolve HDR into the presentation target before drawing either UI layer.
  const bool radianceView=inspection>=4 && inspection<=6;
  PostParams params(rs,depthW_,depthH_,view3d,diagnostic || (inspection && !radianceView));
  if(radianceView) params.grade={1,1,0,0}; // Exposure and display mapping only.
  // An inspection view must not steer the picture.
  const bool metered=!diagnostic && !inspection;
  const float gain=ExposureGain(rs,day,metered);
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
  // settings.x and y were for the bloom. Only the final pass needs gamma and tone curve.
  params.settings.x=displayGamma;
  params.settings.y=rs.grade.curve==ToneCurve::Photo ? 1.f : 0.f;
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
  if(!w || !h || uint64_t(w)*h>UINT32_MAX/4) return abandonFrame();
  ti.size=uint32_t(4ull*w*h);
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
  driven.ReadTotals(*gpu_,inFlightNext_);
  plants.Read(*gpu_,inFlightNext_);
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
    const auto& n=driven.stats;
    std::ofstream out(capturePath_+".clusters.txt");
    out<<"Camera clusters, HiZ "<<n.hiz<<" LOD "<<driven.options.lod<<" declined "<<n.declined<<" of all levels "<<n.clusters<<"\n";
    for(const auto& [name,t]:{std::pair{"Full detail",n.sent},std::pair{"In view",n.inView},std::pair{"Drawn",n.kept}})
      out<<name<<" clusters "<<t.clusters<<" objects "<<t.objects<<" triangles "<<t.triangles<<"\n";
    out.close();
    if(!out) submissionFailed_=true;
  }
  SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(w), static_cast<int>(h), format, pixels, static_cast<int>(w * 4));
  SDL_Surface* rgb = surface ? SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGB24) : nullptr;  // drop alpha
  if (rgb && captureTo && capturePath_ == captureFilm) captureTo(rgb);
  else if (rgb && SDL_SaveBMP(rgb, capturePath_.c_str())) SDL_Log("Saved capture %s", capturePath_.c_str());
  else SDL_Log("Capture failed: %s", SDL_GetError());
  SDL_DestroySurface(rgb);
  SDL_DestroySurface(surface);
  SDL_UnmapGPUTransferBuffer(dev, download);
}

}  // namespace cave
