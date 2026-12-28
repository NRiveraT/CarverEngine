// Included by Renderer.cpp. Draws the water of a level (scene/Water.h).
//
// All water shares one field of waves, computed on the GPU. The bodies nearest to
// the camera get maps of their surroundings of their own (WaterPlace). Each frame:
//   waves     shaders/water_waves.hlsl, an inverse FFT
//   caustics  where the small waves gather sunlight on the ground
//   ground    seen from above, only when the level or the camera's place changed
//   shore     shallow water that breaks and runs up the ground, water_flow.hlsl
//   foam      what broken waves leave behind, carried from frame to frame
//   ripples   rings and wakes of whoever moves in the water, water_ripple.hlsl
//   wet       ground under and beside the water gets darker, before anything transparent
//   scene     a copy of the finished opaque picture, which water bends and mirrors
//   surface   a grid around the camera, after everything opaque and before glass
// Without memory or a format for them the level is drawn without its water.

// Mirrors shaders/water_block.hlsli.
struct WaterBlock {
  glm::vec4 bands{0},gains{0},place{0},extent{0},deep{0},taken{0},inward{0},view{0},ground{0},drift{0},options{0},shore{0},ripples{0},lost[6]{};
};
static_assert(sizeof(WaterBlock)==19*16);
// Mirrors shaders/water_flow.hlsli.
struct WaterStep {
  glm::vec4 window{0},step{0},wave{0},bed{0},wind{0};
};
namespace {
// Depths at which the waves of the open water hand over to those that a shore makes itself.
struct Shoal {
  float arrive,deepest;
  explicit Shoal(const WaterBody& body):arrive(body.ShoreDepth()),deepest(1.8f*arrive) {}
};
}

void Renderer::ReleaseWater()
{
  auto& w=water_;
  auto* dev=gpu_->Device();
  for (auto& b:{w.builds,w.dives,w.panes[0],w.panes[1]}) if (b) b->Finish(false);
  for (auto& place:w.places) ReleasePlace(place);
  if (w.waves) SDL_ReleaseGPUComputePipeline(dev,w.waves);
  for (auto* p:{w.surface,w.copy,w.rays,w.under,w.trail,w.flow,w.coast,w.sheet,w.moisten,w.ripple,w.dive,w.line,w.sunken,w.raised}) if (p) SDL_ReleaseGPUGraphicsPipeline(dev,p);
  for (auto* t:{w.fields,w.caustics,w.lace,w.blank,w.jumps[0],w.jumps[1],w.ripples[0],w.ripples[1],w.scene}) if (t) SDL_ReleaseGPUTexture(dev,t);
  for (auto& [size,t]:w.depths) if (t) SDL_ReleaseGPUTexture(dev,t);
  for (auto* b:{w.spectrum,w.work,w.indices}) if (b) gpu_->ReleaseBuffer(b);
  if (w.clamped) SDL_ReleaseGPUSampler(dev,w.clamped);
  w={};
}

void Renderer::ReleasePlace(WaterPlace& place)
{
  auto* dev=gpu_->Device();
  for (auto* t:{place.ground,place.tops,place.coast,place.flow[0],place.flow[1],place.sheet,place.foam[0],place.foam[1]})
    if (t) SDL_ReleaseGPUTexture(dev,t);
  place={};
}

SDL_GPUTexture* Renderer::WaterImage(SDL_GPUTextureFormat format,uint32_t size,uint32_t layers,bool mips,SDL_GPUTextureUsageFlags usage)
{
  SDL_GPUTextureCreateInfo info{};
  info.type=layers ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D;
  info.format=format;
  info.usage=usage;
  info.width=info.height=size;
  info.layer_count_or_depth=std::max(layers,1u);
  info.num_levels=mips ? std::bit_width(size) : 1;
  return SDL_CreateGPUTexture(gpu_->Device(),&info);
}

// Once in the log, and in the editor as long as it lasts.
void Renderer::TellWater(uint64_t missing)
{
  const auto text="The water is not drawn: "+std::to_string(missing/MemoryBudget::MiB+1)+" MiB of graphics memory are not free.";
  if (waterStatus!=text) SDL_Log("%s",text.c_str());
  waterStatus=text;
}

// Creates what does not depend on the window. A level with water asks for it.
// Memory that is short now may be there later, so it asks again after a while.
bool Renderer::InitWater(SDL_GPUCommandBuffer* cmd)
{
  auto& w=water_;
  if (w.fields) return true;
  if (w.missing || SDL_GetTicks()<w.retryAt || !gpu_->frame) return false;
  auto* dev=gpu_->Device();
  constexpr uint32_t side=WaterSpectrum::side,bands=WaterSpectrum::bands,texels=side*side*bands;
  constexpr uint32_t spectrumBytes=texels*sizeof(glm::vec4),workBytes=2*spectrumBytes;
  constexpr uint32_t rays=Water::raySide,lace=Water::laceSide,coast=Water::coastSide;
  constexpr auto half4=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,half2=SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,half1=SDL_GPU_TEXTUREFORMAT_R16_FLOAT;
  constexpr auto target=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  const auto fail=[&](const char* what) {
    SDL_Log("Water unavailable: %s %s",what,SDL_GetError());
    ReleaseWater();
    water_.missing=true;
    return false;
  };
  if (!sampleDepth_) return fail("depth cannot be read.");
  if (!SDL_GPUTextureSupportsFormat(dev,half4,SDL_GPU_TEXTURETYPE_2D_ARRAY,target|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE) ||
      !SDL_GPUTextureSupportsFormat(dev,half2,SDL_GPU_TEXTURETYPE_2D,target) ||
      !SDL_GPUTextureSupportsFormat(dev,half1,SDL_GPU_TEXTURETYPE_2D_ARRAY,target)) return fail("no half float images.");
  const uint64_t bytes=spectrumBytes+workBytes+(uint64_t(side)*side*8*2*bands+uint64_t(rays)*rays*2*Water::rayLayers+
      uint64_t(lace)*lace*4)*4/3+uint64_t(coast)*coast*16;
  if (!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) {
    TellWater(bytes);
    w.retryAt=SDL_GetTicks()+3000;
    return false;
  }

  if (const auto binary=ReadBinaryFile(std::string(SDL_GetBasePath())+"shaders/water_waves.comp.spv");binary && !binary->empty()) {
    SDL_GPUComputePipelineCreateInfo info{};
    info.code_size=uint32_t(binary->size());
    info.code=binary->data();
    info.entrypoint="CSMain";
    info.format=SDL_GPU_SHADERFORMAT_SPIRV;
    info.num_readonly_storage_buffers=1;
    info.num_readwrite_storage_textures=2*bands;
    info.num_readwrite_storage_buffers=1;
    info.num_uniform_buffers=1;
    info.threadcount_x=side/2;
    info.threadcount_y=info.threadcount_z=1;
    w.waves=SDL_CreateGPUComputePipeline(dev,&info);
  }
  w.spectrum=gpu_->CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,spectrumBytes);
  w.work=gpu_->CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,workBytes);
  w.fields=WaterImage(half4,side,2*bands,true,target|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE);
  w.caustics=WaterImage(half1,rays,Water::rayLayers,true,target);
  w.lace=WaterImage(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,lace,1,true,target);
  w.blank=WaterImage(half4,4,0,false,target); // for water without maps, whose shaders never read it
  for (auto*& t:w.jumps) t=WaterImage(half4,coast,0,false,target);
  SDL_GPUSamplerCreateInfo smooth{};
  smooth.min_filter=smooth.mag_filter=SDL_GPU_FILTER_LINEAR;
  smooth.mipmap_mode=SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
  smooth.address_mode_u=smooth.address_mode_v=smooth.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  smooth.max_lod=9;
  w.clamped=SDL_CreateGPUSampler(dev,&smooth);
  if (!w.waves || !w.spectrum || !w.work || !w.fields || !w.caustics || !w.lace || !w.blank || !w.jumps[0] || !w.jumps[1] || !w.clamped)
    return fail("no room for the waves.");

  // One square of the grid. Vertices need no buffer, their number says where they are.
  std::vector<uint16_t> indices;
  constexpr uint32_t n=Water::gridSide;
  for (uint32_t y=0;y<n;++y) for (uint32_t x=0;x<n;++x) {
    const uint32_t a=y*(n+1)+x,b=a+1,c=a+n+1,d=c+1;
    for (uint32_t v:{a,c,b,b,c,d}) indices.push_back(uint16_t(v));
  }
  const auto indexBytes=uint32_t(indices.size()*sizeof(uint16_t));
  w.indices=gpu_->CreateBuffer(SDL_GPU_BUFFERUSAGE_INDEX,indexBytes);
  if (!w.indices || !UploadWater(cmd,w.indices,indices.data(),indexBytes)) return fail("no room for the grid.");

  auto* full=gpu_->LoadShader("post",SDL_GPU_SHADERSTAGE_VERTEX,{});
  const auto screen=[&](const char* name,ShaderResources bindings,SDL_GPUTextureFormat format,bool darkens=false) {
    auto* shader=gpu_->LoadShader(name,SDL_GPU_SHADERSTAGE_FRAGMENT,bindings);
    SDL_GPUGraphicsPipeline* out=nullptr;
    if (full && shader) {
      SDL_GPUColorTargetDescription color{};
      color.format=format;
      if (darkens) {
        auto& blend=color.blend_state;
        blend.enable_blend=true;
        blend.src_color_blendfactor=SDL_GPU_BLENDFACTOR_ONE;
        blend.dst_color_blendfactor=SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        blend.src_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ZERO;
        blend.dst_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ONE;
        blend.color_blend_op=blend.alpha_blend_op=SDL_GPU_BLENDOP_ADD;
      }
      SDL_GPUGraphicsPipelineCreateInfo info{};
      info.vertex_shader=full;
      info.fragment_shader=shader;
      info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
      info.target_info.color_target_descriptions=&color;
      info.target_info.num_color_targets=1;
      out=SDL_CreateGPUGraphicsPipeline(dev,&info);
    }
    if (shader) SDL_ReleaseGPUShader(dev,shader);
    return out;
  };
  w.copy=screen("water_scene",{.samplers=2,.uniformBuffers=1},half4);
  w.trail=screen("water_foam",{.samplers=4,.uniformBuffers=1},half4);
  w.flow=screen("water_flow",{.samplers=3,.uniformBuffers=1},half4);
  w.coast=screen("water_coast",{.samplers=2,.uniformBuffers=1},half4);
  w.sheet=screen("water_sheet",{.samplers=2,.uniformBuffers=1},half4);
  w.ripple=screen("water_ripple",{.samplers=2,.uniformBuffers=1},half4);
  w.moisten=screen("water_wet",{.samplers=4,.uniformBuffers=2},hdrFormat_,true);
  auto* knit=screen("water_lace",{},SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
  if (full) SDL_ReleaseGPUShader(dev,full);

  const auto build=[&](const char* name,ShaderResources vertex,SDL_GPUGraphicsPipelineCreateInfo& info) {
    auto* vs=gpu_->LoadShader(name,SDL_GPU_SHADERSTAGE_VERTEX,vertex);
    auto* fs=gpu_->LoadShader(name,SDL_GPU_SHADERSTAGE_FRAGMENT,{});
    info.vertex_shader=vs;
    info.fragment_shader=fs;
    info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.front_face=SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    auto* out=vs && fs ? SDL_CreateGPUGraphicsPipeline(dev,&info) : nullptr;
    for (auto* s:{vs,fs}) if (s) SDL_ReleaseGPUShader(dev,s);
    return out;
  };
  {
    SDL_GPUColorTargetDescription color{};
    color.format=half1;
    auto& blend=color.blend_state;
    blend.enable_blend=true;
    blend.src_color_blendfactor=blend.dst_color_blendfactor=blend.src_alpha_blendfactor=blend.dst_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ONE;
    blend.color_blend_op=blend.alpha_blend_op=SDL_GPU_BLENDOP_ADD;
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.target_info.color_target_descriptions=&color;
    info.target_info.num_color_targets=1;
    w.rays=build("water_caustics",{.samplers=1,.uniformBuffers=1},info);
  }
  {
    SDL_GPUVertexBufferDescription stream{};
    stream.pitch=sizeof(Vertex);
    stream.input_rate=SDL_GPU_VERTEXINPUTRATE_VERTEX;
    const SDL_GPUVertexAttribute position{0,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,offsetof(Vertex,position)};
    SDL_GPUColorTargetDescription color{};
    color.format=half2;
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_input_state={&stream,1,&position,1};
    info.depth_stencil_state.enable_depth_test=info.depth_stencil_state.enable_depth_write=true;
    info.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_LESS;
    info.target_info.color_target_descriptions=&color;
    info.target_info.num_color_targets=1;
    info.target_info.has_depth_stencil_target=true;
    info.target_info.depth_stencil_format=gpu_->DepthFormat();
    w.under=build("water_ground",{.uniformBuffers=1},info);
  }
  if (knit) {
    SDL_GPUColorTargetInfo color{};
    color.texture=w.lace;
    color.load_op=SDL_GPU_LOADOP_DONT_CARE;
    color.store_op=SDL_GPU_STOREOP_STORE;
    if (auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr)) {
      SDL_BindGPUGraphicsPipeline(pass,knit);
      SDL_DrawGPUPrimitives(pass,3,1,0,0);
      SDL_EndGPURenderPass(pass);
      SDL_GenerateMipmapsForGPUTexture(cmd,w.lace);
    }
    SDL_ReleaseGPUGraphicsPipeline(dev,knit);
  }
  if (!w.copy || !w.trail || !w.flow || !w.coast || !w.sheet || !w.moisten || !w.ripple || !knit || !w.rays || !w.under) return fail("pipeline.");

  // The surface compiles like the other large shaders.
  auto* vs=gpu_->LoadShader("water_vertex",SDL_GPU_SHADERSTAGE_VERTEX,{.samplers=3,.uniformBuffers=2});
  auto* fs=gpu_->LoadShader("water",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=16,.storageBuffers=4,.uniformBuffers=4});
  w.builds=std::make_shared<SurfaceBuilds>(dev,1);
  for (auto* s:{vs,fs}) if (s) w.builds->shaders.push_back(s);
  if (!vs || !fs) return fail("shader.");
  const SDL_GPUVertexBufferDescription none{};
  auto color=ColorTarget(hdrFormat_,false);
  SDL_GPUGraphicsPipelineCreateInfo info{};
  info.vertex_shader=vs;
  info.fragment_shader=fs;
  info.vertex_input_state.vertex_buffer_descriptions=&none;
  info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE; // seen from below as well
  info.rasterizer_state.enable_depth_clip=true; // what lies in front of the lens is not seen
  info.rasterizer_state.front_face=SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.depth_stencil_state.enable_depth_test=info.depth_stencil_state.enable_depth_write=true;
  info.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
  info.target_info.color_target_descriptions=&color;
  info.target_info.num_color_targets=1;
  info.target_info.has_depth_stencil_target=true;
  info.target_info.depth_stencil_format=gpu_->DepthFormat();
  w.builds->Add(0,info,w.surface);
  w.builds->Start(!offscreen_ && SelectedGpuBackend()==GpuBackend::Vulkan);
  w.builds->Publish();
  return true;
}

// The view from inside the water. Few cameras go there, so it is built when the
// first one comes close to a surface.
void Renderer::InitDive()
{
  auto& w=water_;
  if (w.dives) return;
  auto* dev=gpu_->Device();
  w.dives=std::make_shared<SurfaceBuilds>(dev,1);
  auto* full=gpu_->LoadShader("post",SDL_GPU_SHADERSTAGE_VERTEX,{});
  auto* murk=gpu_->LoadShader("water_under",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=16,.storageBuffers=4,.uniformBuffers=4});
  auto* rim=gpu_->LoadShader("water_line",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=3,.uniformBuffers=1});
  for (auto* s:{full,murk}) if (s) w.dives->shaders.push_back(s);
  const SDL_GPUVertexBufferDescription none{};
  auto color=ColorTarget(hdrFormat_,false);
  SDL_GPUGraphicsPipelineCreateInfo info{};
  info.vertex_shader=full;
  info.vertex_input_state.vertex_buffer_descriptions=&none;
  info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.target_info.color_target_descriptions=&color;
  info.target_info.num_color_targets=1;
  info.target_info.has_depth_stencil_target=true;
  info.target_info.depth_stencil_format=gpu_->DepthFormat();
  if (full && rim) {
    auto mixed=ColorTarget(hdrFormat_,true);
    auto line=info;
    line.target_info.color_target_descriptions=&mixed;
    line.fragment_shader=rim;
    w.line=SDL_CreateGPUGraphicsPipeline(dev,&line);
  }
  if (rim) SDL_ReleaseGPUShader(dev,rim);
  if (!full || !murk) return;
  info.fragment_shader=murk;
  w.dives->Add(0,info,w.dive);
  w.dives->Start(!offscreen_ && SelectedGpuBackend()==GpuBackend::Vulkan);
  w.dives->Publish();
}

// Glass that stands in water, seen through the water or, for an eye in the water,
// over it. Its shader is as large as that of any surface, so each is built when it
// is first needed.
void Renderer::InitPanes(bool over)
{
  auto& w=water_;
  auto& panes=w.panes[over];
  if (panes) return;
  auto* dev=gpu_->Device();
  panes=std::make_shared<SurfaceBuilds>(dev,1);
  auto* vs=gpu_->LoadShader("mesh",SDL_GPU_SHADERSTAGE_VERTEX,{.samplers=2,.uniformBuffers=2});
  auto* fs=gpu_->LoadShader(textures_.on ? "mesh_submerged_table" : "mesh_submerged",SDL_GPU_SHADERSTAGE_FRAGMENT,
                            {.samplers=16,.storageBuffers=4,.uniformBuffers=4,.textureTable=textures_.on});
  for (auto* s:{vs,fs}) if (s) panes->shaders.push_back(s);
  if (!vs || !fs) return;
  SDL_GPUVertexBufferDescription stream{};
  stream.pitch=sizeof(Vertex);
  stream.input_rate=SDL_GPU_VERTEXINPUTRATE_VERTEX;
  const SDL_GPUVertexAttribute attributes[]={{0,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,offsetof(Vertex,position)},
    {1,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,offsetof(Vertex,normal)},{2,0,SDL_GPU_VERTEXELEMENTFORMAT_HALF2,offsetof(Vertex,texcoord)}};
  SDL_GPUGraphicsPipelineCreateInfo info{};
  info.vertex_shader=vs;
  info.fragment_shader=fs;
  info.vertex_input_state={&stream,1,attributes,3};
  info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_BACK;
  info.rasterizer_state.front_face=SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.depth_stencil_state.enable_depth_test=true;
  info.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
  auto color=ColorTarget(over ? hdrFormat_ : SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,true);
  if (!over) {
    // The alpha of the picture behind the water is the distance of what is solid.
    color.blend_state.enable_color_write_mask=true;
    color.blend_state.color_write_mask=SDL_GPU_COLORCOMPONENT_R|SDL_GPU_COLORCOMPONENT_G|SDL_GPU_COLORCOMPONENT_B;
  }
  info.target_info.num_color_targets=1;
  info.target_info.has_depth_stencil_target=true;
  info.target_info.depth_stencil_format=gpu_->DepthFormat();
  info.target_info.color_target_descriptions=&color;
  panes->Add(0,info,over ? w.raised : w.sunken);
  panes->Start(!offscreen_ && SelectedGpuBackend()==GpuBackend::Vulkan);
  panes->Publish();
}

bool Renderer::UploadWater(SDL_GPUCommandBuffer* cmd,SDL_GPUBuffer* to,const void* data,uint32_t bytes)
{
  auto* dev=gpu_->Device();
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size=bytes;
  auto* staging=SDL_CreateGPUTransferBuffer(dev,&info);
  auto* mapped=staging ? SDL_MapGPUTransferBuffer(dev,staging,false) : nullptr;
  if (mapped) {
    std::memcpy(mapped,data,bytes);
    SDL_UnmapGPUTransferBuffer(dev,staging);
  }
  auto* copy=mapped ? SDL_BeginGPUCopyPass(cmd) : nullptr;
  if (copy) {
    const SDL_GPUTransferBufferLocation from{staging,0};
    const SDL_GPUBufferRegion region{to,0,bytes};
    SDL_UploadToGPUBuffer(copy,&from,&region,false);
    SDL_EndGPUCopyPass(copy);
  }
  if (staging) SDL_ReleaseGPUTransferBuffer(dev,staging);
  return copy!=nullptr;
}

// The copy of the scene has the size of the view.
bool Renderer::ResizeWater(glm::ivec2 size)
{
  auto& w=water_;
  if (w.scene && w.size==size) return true;
  auto* dev=gpu_->Device();
  // The new picture takes the place of the old one, so only what is more has to be free.
  const uint64_t bytes=uint64_t(size.x)*size.y*8,held=w.scene ? uint64_t(w.size.x)*w.size.y*8 : 0;
  if (bytes>held && (!gpu_->memory.FitsOptional(bytes-held+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes-held))) {
    TellWater(bytes-held);
    return false;
  }
  if (w.scene) SDL_ReleaseGPUTexture(dev,w.scene);
  w.scene=nullptr;
  SDL_GPUTextureCreateInfo info{};
  info.type=SDL_GPU_TEXTURETYPE_2D;
  info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.layer_count_or_depth=info.num_levels=1;
  info.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
  info.width=Uint32(size.x);
  info.height=Uint32(size.y);
  w.scene=SDL_CreateGPUTexture(dev,&info);
  w.size=size;
  return w.scene!=nullptr;
}

// The waves at one moment.
bool Renderer::RunWaves(SDL_GPUCommandBuffer* cmd,float seconds)
{
  auto& w=water_;
  constexpr int bands=WaterSpectrum::bands;
  struct {glm::vec4 patch,clock;} u;
  u.patch={WaterSpectrum::patch[0],WaterSpectrum::patch[1],WaterSpectrum::patch[2],0};
  for (int columns=0;columns<2;++columns) {
    u.clock={seconds,float(columns),0,0};
    SDL_GPUStorageTextureReadWriteBinding images[2*bands]{};
    for (int i=0;i<2*bands;++i) {
      images[i].texture=w.fields;
      images[i].layer=Uint32(i);
    }
    SDL_GPUStorageBufferReadWriteBinding work{};
    work.buffer=w.work;
    auto* pass=SDL_BeginGPUComputePass(cmd,images,2*bands,&work,1);
    if (!pass) return false;
    SDL_BindGPUComputePipeline(pass,w.waves);
    SDL_BindGPUComputeStorageBuffers(pass,0,&w.spectrum,1);
    SDL_PushGPUComputeUniformData(cmd,0,&u,sizeof(u));
    SDL_DispatchGPUCompute(pass,1,WaterSpectrum::side,bands);
    SDL_EndGPUComputePass(pass);
  }
  SDL_GenerateMipmapsForGPUTexture(cmd,w.fields);
  return true;
}

// Squares of the grid, finest around the camera and roughly near to far. Sizes
// change by distance along the water's own axes, so neighbours always fit.
void Renderer::PlaceWater(const WaterBody& body,glm::vec3 eye,const Frustum& frustum,WaterView& out) const
{
  const float turn=glm::radians(body.turnDeg),c=std::cos(turn),s=std::sin(turn);
  const glm::vec2 away(eye.x-body.position.x,eye.z-body.position.z);
  const glm::vec2 local(c*away.x-s*away.y,s*away.x+c*away.y),half=.5f*body.size;
  const float height=std::abs(eye.y-body.position.y);
  const bool endless=body.Endless();
  constexpr float square=Water::finest*Water::gridSide;
  const auto size=[](int level) {return square*float(1<<level);};
  constexpr float spread=3.f; // squares of one size on each side of the camera
  const int top=Water::levels-1;
  const float edge=spread*size(top);
  out.eye={local,height,.5f*edge};
  out.reach={edge,endless ? 60000.f : edge,0,0};
  const float pad=1.2f*body.waveHeight+.05f;
  const auto seen=[&](glm::vec2 lo,float across,bool stretched) {
    const glm::vec2 m=lo+.5f*across;
    const glm::vec3 middle(body.position.x+c*m.x+s*m.y,body.position.y,body.position.z-s*m.x+c*m.y);
    const float r=.5f*across*(std::abs(c)+std::abs(s))+pad;
    glm::vec3 a=middle-glm::vec3(r,pad,r),b=middle+glm::vec3(r,pad,r);
    // Moving a square outwards moves its picture towards the horizon.
    if (stretched) {a.y=std::min(a.y,eye.y); b.y=std::max(b.y,eye.y);}
    for (int side=0;side<4;++side) {
      const glm::vec4 p=frustum.planes[side];
      const glm::vec3 far=glm::mix(a,b,glm::greaterThan(glm::vec3(p),glm::vec3(0)));
      if (glm::dot(glm::vec3(p),far)+p.w<0) return false;
    }
    return true;
  };
  const auto visit=[&](auto&& self,int level,glm::vec2 lo)->void {
    const float across=size(level);
    if (!endless && (lo.x>=half.x || lo.y>=half.y || lo.x+across<=-half.x || lo.y+across<=-half.y)) return;
    const glm::vec2 gap=glm::max(glm::max(lo-local,local-lo-across),glm::vec2(0));
    const float nearest=std::max({gap.x,gap.y,height});
    if (nearest>=edge && endless) return;
    const glm::vec2 span=glm::max(glm::abs(lo-local),glm::abs(lo+across-local));
    if (!seen(lo,across,endless && std::max(span.x,span.y)>.5f*edge)) return;
    if (level>0 && nearest<spread*size(level-1)) {
      const float part=.5f*across;
      std::array<glm::vec2,4> parts{lo,lo+glm::vec2(part,0),lo+glm::vec2(0,part),lo+part};
      const auto distance=[&](glm::vec2 p) {const auto d=p+.5f*part-local; return glm::dot(d,d);};
      std::sort(parts.begin(),parts.end(),[&](auto a,auto b) {return distance(a)<distance(b);});
      for (const auto& p:parts) self(self,level-1,p);
      return;
    }
    out.blocks.push_back({lo,across/Water::gridSide,spread*across});
  };
  const float whole=size(top);
  const auto first=glm::ivec2(glm::floor((endless ? local-edge : glm::max(local-edge,-half))/whole));
  const auto last=glm::ivec2(glm::ceil((endless ? local+edge : glm::min(local+edge,half))/whole));
  std::vector<glm::vec2> roots;
  for (int y=first.y;y<last.y;++y) for (int x=first.x;x<last.x;++x) roots.push_back(whole*glm::vec2(x,y));
  std::sort(roots.begin(),roots.end(),[&](auto a,auto b) {
    const auto p=a+.5f*whole-local,q=b+.5f*whole-local;
    return glm::dot(p,p)<glm::dot(q,q);
  });
  for (const auto& root:roots) visit(visit,top,root);
}

// Finds the water in view. Everything else only runs when there is some.
void Renderer::FindWater(const RenderSettings& rs,const Camera& camera,const glm::mat4& vp)
{
  auto& w=water_;
  w.views.clear();
  w.ready=false;
  if (rs.water.bodies.empty() || !showWater) return;
  const auto frustum=Frustum::FromViewProjection(vp);
  // A flat view has no eye. Its height decides how fine the grid is.
  const auto eye=camera.Orthographic() ? camera.orthoCenter+glm::vec3(0,2*camera.orthoHeight,0) : camera.Eye();
  for (size_t i=0;i<rs.water.bodies.size();++i) if (const auto& body=rs.water.bodies[i];body.enabled) {
    WaterView view;
    view.number=body.id ? body.id : uint32_t(i)+1;  // its maps stay its own when the list changes
    view.body=body;
    view.body.Clamp();
    PlaceWater(view.body,eye,frustum,view);
    const auto& at=view.body;
    const float turn=glm::radians(at.turnDeg),c=std::cos(turn),s=std::sin(turn);
    const glm::vec2 d(eye.x-at.position.x,eye.z-at.position.z),side=glm::abs(glm::vec2(c*d.x-s*d.y,s*d.x+c*d.y));
    view.wet=!camera.Orthographic() && eye.y<at.position.y+at.Crest() &&
             (at.Endless() || glm::all(glm::lessThan(side,.5f*at.size+.2f)));
    if (view.wet || !view.blocks.empty()) w.views.push_back(std::move(view));
  }
  // Water nearer to the eye's height is drawn last, over water behind it.
  std::stable_sort(w.views.begin(),w.views.end(),[&](const auto& a,const auto& b) {return a.eye.z>b.eye.z;});
}

// Gives the nearest bodies in view the maps of their surroundings. Farther ones
// are drawn without: their waves do not know the ground.
void Renderer::GivePlaces(glm::vec3 eye)
{
  auto& w=water_;
  constexpr auto half4=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,half2=SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT;
  constexpr auto target=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  const uint64_t frame=gpu_->frame;
  for (auto& place:w.places) if (place.body && place.used+600<frame) ReleasePlace(place);
  size_t given=0;
  for (auto view=w.views.rbegin();view!=w.views.rend();++view) {
    if (given==size_t(std::clamp(quality.water+1,1,int(w.places.size())))) break;
    const auto& body=view->body;
    const float turn=glm::radians(body.turnDeg),c=std::abs(std::cos(turn)),s=std::abs(std::sin(turn));
    const glm::vec2 half=body.Endless() ? glm::vec2(1e6f) : .5f*glm::vec2(c*body.size.x+s*body.size.y,s*body.size.x+c*body.size.y);
    const glm::vec2 away=glm::max(glm::abs(glm::vec2(eye.x-body.position.x,eye.z-body.position.z))-half,glm::vec2(0));
    if (glm::length(away)>250) continue;
    // A pool gets a small map with small texels.
    const float wanted=2*std::max(half.x,half.y)+4;
    const float metres=wanted<=32 ? 32.f : wanted<=64 ? 64.f : wanted<=128 || quality.water==0 ? 128.f : 192.f;
    const int side=metres<=64 ? 256 : metres<=128 ? 384 : quality.water>1 ? 640 : 512;
    WaterPlace* own=nullptr;
    for (auto& place:w.places) if (place.body==view->number) own=&place;
    if (own && (own->side!=side || own->metres!=metres)) {ReleasePlace(*own); own=nullptr;}
    if (!own) {
      for (auto& place:w.places) if (!place.body || (place.used<frame && (!own || (own->body && place.used<own->used)))) own=&place;
      if (!own) break;
      ReleasePlace(*own);
      const uint64_t texels=uint64_t(side)*side,bytes=texels*(2*4+3*8)*4/3+texels*2*8+uint64_t(Water::coastSide)*Water::coastSide*8;
      if (!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) break;
      auto& p=*own;
      p.ground=WaterImage(half2,side,0,true,target);
      p.tops=WaterImage(half2,side,1,true,target);
      p.coast=WaterImage(half4,Water::coastSide,0,false,target);
      p.sheet=WaterImage(half4,side,0,true,target);
      for (auto*& t:p.flow) t=WaterImage(half4,side,0,false,target);
      for (auto*& t:p.foam) t=WaterImage(half4,side,0,true,target);
      auto& depth=w.depths[side];
      if (!depth) depth=WaterImage(gpu_->DepthFormat(),side,0,false,SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
      if (!p.ground || !p.tops || !p.coast || !p.sheet || !p.flow[0] || !p.flow[1] || !p.foam[0] || !p.foam[1] || !depth) {
        ReleasePlace(p);
        break;
      }
      p.body=view->number;
      p.side=side;
      p.metres=metres;
    }
    own->used=frame;
    view->place=own;
    ++given;
  }
}

// One full image from others.
bool Renderer::FillWater(SDL_GPUCommandBuffer* cmd,SDL_GPUTexture* to,SDL_GPUGraphicsPipeline* pipeline,
                         std::span<const SDL_GPUTextureSamplerBinding> inputs,const void* uniforms,size_t bytes)
{
  SDL_GPUColorTargetInfo color{};
  color.texture=to;
  color.load_op=SDL_GPU_LOADOP_DONT_CARE;
  color.store_op=SDL_GPU_STOREOP_STORE;
  auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
  if (!pass) return false;
  SDL_BindGPUGraphicsPipeline(pass,pipeline);
  SDL_BindGPUFragmentSamplers(pass,0,inputs.data(),uint32_t(inputs.size()));
  SDL_PushGPUFragmentUniformData(cmd,0,uniforms,uint32_t(bytes));
  SDL_DrawGPUPrimitives(pass,3,1,0,0);
  SDL_EndGPURenderPass(pass);
  return true;
}

// Heights of the ground around the camera, seen from just above the water.
bool Renderer::DrawWaterGround(SDL_GPUCommandBuffer* cmd,const std::vector<DrawItem>& items,const WaterView& view,glm::vec3 eye)
{
  auto& w=water_;
  auto& place=*view.place;
  const auto& body=view.body;
  const float across=place.metres,step=across/float(place.side)*32;
  // Around the camera, but not further out than the water reaches.
  glm::vec2 middle(eye.x,eye.z);
  if (!body.Endless()) {
    const float turn=glm::radians(body.turnDeg),c=std::abs(std::cos(turn)),s=std::abs(std::sin(turn));
    const glm::vec2 at(body.position.x,body.position.z),half=.5f*glm::vec2(c*body.size.x+s*body.size.y,s*body.size.x+c*body.size.y);
    const auto room=glm::max(half+2.f-.5f*across,glm::vec2(0));
    middle=glm::clamp(middle,at-room,at+room);
  }
  const glm::vec2 corner=step*glm::floor((middle-.5f*across)/step+.5f);
  const float level=body.position.y,above=level+.35f+.8f*body.waveHeight,below=level-45,sky=level+60;
  std::vector<ShadowKey> keys;
  struct Caster {const DrawItem* item; bool under,over;};
  std::vector<Caster> casters;
  for (const auto& item:items) {
    if (!item.IndexCount() || item.wireframe || item.unlit || !item.mesh->vertexBuffer || item.mesh->skin || GlassTint(item).a<1) continue;
    glm::vec3 lo,hi;
    TransformAabb(item.model,item.BoundsMin(),item.BoundsMax(),lo,hi);
    if (hi.x<corner.x || lo.x>corner.x+across || hi.z<corner.y || lo.z>corner.y+across || lo.y>sky || hi.y<below) continue;
    keys.push_back(CasterKey(item,0));
    casters.push_back({&item,lo.y<=above,hi.y>=level});
  }
  const bool same=place.mapped && place.corner==corner && place.level==glm::vec2(level,above) && keys==place.keys;
  if (same) return true;
  place.keys=std::move(keys);
  if (place.mapped) place.moved+=corner-place.corner;
  place.corner=corner;
  place.level={level,above};
  place.mapped=true;
  // From just above the surface, and from high up for what stands around it.
  const auto draw=[&](SDL_GPUTexture* image,float top,float bottom,float nothing,float inside,bool Caster::*wanted) {
    SDL_GPUColorTargetInfo color{};
    color.texture=image;
    color.load_op=SDL_GPU_LOADOP_CLEAR;
    color.store_op=SDL_GPU_STOREOP_STORE;
    color.clear_color={nothing,0,0,0};
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture=w.depths[place.side];
    depth.clear_depth=1;
    depth.load_op=SDL_GPU_LOADOP_CLEAR;
    depth.store_op=SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
    auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,&depth);
    if (!pass) return false;
    SDL_BindGPUGraphicsPipeline(pass,w.under);
    // Right is +x and down is +z, as in the map's coordinates.
    const glm::vec3 centre(corner.x+.5f*across,top,corner.y+.5f*across);
    const auto look=glm::lookAtRH(centre,centre-glm::vec3(0,1,0),glm::vec3(0,0,-1));
    struct {glm::mat4 vp,model; glm::vec4 level;} u;
    u.vp=glm::orthoRH_ZO(-.5f*across,.5f*across,-.5f*across,.5f*across,0.f,top-bottom)*look;
    u.level={level,inside,0,0};
    MeshBinding binding;
    for (const auto& caster:casters) if (caster.*wanted) {
      const auto* item=caster.item;
      u.model=item->model;
      SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
      binding.Bind(pass,item->mesh);
      SDL_DrawGPUIndexedPrimitives(pass,item->IndexCount(),1,FirstIndex(*item),0,0);
    }
    SDL_EndGPURenderPass(pass);
    return true;
  };
  if (!draw(place.ground,above,below,-30,1,&Caster::under) || !draw(place.tops,sky,level,0,60,&Caster::over)) return false;
  for (auto* t:{place.ground,place.tops}) SDL_GenerateMipmapsForGPUTexture(cmd,t);
  if (!FindCoast(cmd,place)) return false;
  gpuTimers.EndPass("Water ground");
  return true;
}

// Distance and direction to the shore, for the waves that arrive there.
bool Renderer::FindCoast(SDL_GPUCommandBuffer* cmd,WaterPlace& place)
{
  auto& w=water_;
  const float texel=place.metres/float(place.side);
  struct {glm::vec4 step,look;} u;
  u.look={std::log2(std::clamp(.03f*place.metres,1.f,6.f)/texel),0,0,0};
  int now=0;
  const auto run=[&](float kind,float jump,SDL_GPUTexture* to) {
    u.step={kind,jump,1.f/Water::coastSide,place.metres};
    const SDL_GPUTextureSamplerBinding inputs[]={{w.jumps[now],w.clamped},{place.ground,w.clamped}};
    return FillWater(cmd,to,w.coast,inputs,&u,sizeof(u));
  };
  if (!run(0,0,w.jumps[1])) return false;
  now=1;
  for (int jump=Water::coastSide/2;jump>0;jump/=2) {
    if (!run(1,float(jump),w.jumps[1-now])) return false;
    now=1-now;
  }
  if (!run(2,0,w.jumps[1-now])) return false;
  now=1-now;
  return run(3,0,place.coast);
}

// Moves the shallow water of a shore on.
bool Renderer::RunShore(SDL_GPUCommandBuffer* cmd,WaterPlace& place,const WaterBody& body,float windDeg,float seconds,bool fresh)
{
  auto& w=water_;
  constexpr float gravity=WaterSpectrum::gravity;
  const Shoal shoal(body);
  const float cell=place.metres/float(place.side);
  // A wave may not cross a cell in one step.
  const float fastest=1.5f*std::sqrt(gravity*(shoal.deepest+body.waveHeight));
  const float longest=.62f*cell/fastest;
  const int steps=std::clamp(int(std::ceil(seconds/longest)),0,16);
  const float dt=steps ? std::min(seconds/float(steps),longest) : 0;
  const WaveShape shape{body.waveHeight,body.waveLength,body.Reach(),windDeg};
  const float turn=std::min(WaterSpectrum::Peak(shape),WaterSpectrum::tau/1.7f),wind=glm::radians(windDeg);
  WaterStep u;
  u.window={place.corner,place.metres,1.f/float(place.side)};
  u.wave={.85f*body.waveHeight,turn,turn/std::sqrt(gravity*1.3f*shoal.arrive),fresh ? 1.f : 0.f};
  u.bed={shoal.deepest,shoal.arrive,.026f,.0035f};
  u.wind={std::sin(wind),std::cos(wind),22,body.position.y};
  for (int k=0;k<steps;++k) {
    place.clock+=dt;
    u.step={dt,place.clock,glm::round(place.moved/cell)};
    const SDL_GPUTextureSamplerBinding inputs[]={{place.flow[place.flowNow],w.clamped},{place.ground,w.clamped},{place.coast,w.clamped}};
    if (!FillWater(cmd,place.flow[1-place.flowNow],w.flow,inputs,&u,sizeof(u))) return false;
    place.flowNow=1-place.flowNow;
    place.moved=glm::vec2(0);
    u.wave.w=0;
  }
  if (!steps) return true;
  const SDL_GPUTextureSamplerBinding inputs[]={{place.flow[place.flowNow],w.clamped},{place.ground,w.clamped}};
  if (!FillWater(cmd,place.sheet,w.sheet,inputs,&u,sizeof(u))) return false;
  SDL_GenerateMipmapsForGPUTexture(cmd,place.sheet);
  return true;
}

bool Renderer::RunFoam(SDL_GPUCommandBuffer* cmd,WaterPlace& place,const WaterBlock& block,glm::vec2 last,float elapsed,bool keep)
{
  auto& w=water_;
  struct {glm::vec4 window,past; WaterBlock water;} u;
  u.window={place.corner,place.metres,1.f/float(place.side)};
  u.past={last,elapsed,keep ? 1.f : 0.f};
  u.water=block;
  const SDL_GPUTextureSamplerBinding inputs[]={{w.fields,materialSampler_},{place.ground,w.clamped},{place.foam[place.foamNow],w.clamped},
                                               {place.flow[place.flowNow],w.clamped}};
  if (!FillWater(cmd,place.foam[1-place.foamNow],w.trail,inputs,&u,sizeof(u))) return false;
  place.foamNow=1-place.foamNow;
  return true;
}

// Rings, wakes and splashes around the camera, from when something moves in the water until that is calm again.
bool Renderer::RunRipples(SDL_GPUCommandBuffer* cmd,glm::vec3 eye,float now)
{
  auto& w=water_;
  constexpr float cell=.05f;
  const int side=quality.water==0 ? 256 : 512;
  auto stirs=std::exchange(waterStirs,{});
  const glm::vec2 middle(eye.x,eye.z);
  std::erase_if(stirs,[&](const WaterStir& s) {return s.radius<=0 || glm::distance(s.to,middle)>.7f*side*cell+s.radius;});
  if (!stirs.empty()) w.stirred=now;
  if (now<w.stirred || now-w.stirred>15) {w.rippling=false; return true;}
  if (w.rippleSide!=side) {
    for (auto*& t:w.ripples) if (t) {SDL_ReleaseGPUTexture(gpu_->Device(),t); t=nullptr;}
    w.rippling=false;
    w.rippleSide=0;
    const uint64_t bytes=2*uint64_t(side)*side*8*4/3;
    if (!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) return true;
    for (auto*& t:w.ripples) t=WaterImage(SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,uint32_t(side),1,true,SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (!w.ripples[0] || !w.ripples[1]) return true;
    w.rippleSide=side;
  }
  // The map moves in steps of eight texels, so that its smaller copies stay as they were.
  const glm::ivec2 corner=glm::ivec2(glm::floor(middle/(8*cell)))*8-side/2;
  const auto* place=w.views.back().place;
  struct {glm::vec4 window,moment; WaterBlock water; glm::vec4 stirs[128];} u{};
  static_assert(sizeof(u)<=uniformSlotBytes);
  constexpr size_t most=sizeof(u.stirs)/sizeof(glm::vec4)/2;
  u.window={cell*glm::vec2(corner),cell*float(side),1.f/float(side)};
  u.water=*w.views.back().block;
  // Short steps, in which no wave gets past a texel. Each takes its part of the way that a body went.
  const float elapsed=w.rippling ? std::clamp(now-w.rippleTime,0.f,.25f) : 0.f;
  const int steps=std::max(int(std::ceil(elapsed/.02f)),1);
  for (int k=0;k<steps;++k) {
    size_t done=0;
    do {
      const size_t count=std::min(stirs.size()-done,most);
      const float a=float(k)/float(steps),b=float(k+1)/float(steps);
      for (size_t i=0;i<count;++i) {
        const auto& s=stirs[done+i];
        u.stirs[2*i]={glm::mix(s.from,s.to,a),glm::mix(s.from,s.to,b)};
        u.stirs[2*i+1]={s.radius,glm::mix(s.before,s.now,a),glm::mix(s.before,s.now,b),s.foam};
      }
      if (count<most) u.stirs[2*count+1].x=0;
      u.moment={glm::vec2(corner-w.rippleCorner),done ? 0.f : elapsed/float(steps),w.rippling ? 1.f : 0.f};
      const SDL_GPUTextureSamplerBinding inputs[]={{w.ripples[w.rippleNow],w.clamped},{place ? place->ground : w.blank,w.clamped}};
      if (!FillWater(cmd,w.ripples[1-w.rippleNow],w.ripple,inputs,&u,sizeof(u))) return false;
      w.rippleNow=1-w.rippleNow;
      w.rippleCorner=corner;
      w.rippling=true;
      done+=count;
    } while (done<stirs.size());
  }
  SDL_GenerateMipmapsForGPUTexture(cmd,w.ripples[w.rippleNow]);
  w.rippleTime=now;
  for (auto& view:w.views) view.block->ripples={cell*glm::vec2(corner),1/(cell*float(side)),1.f/float(side)};
  return true;
}

// Waves, caustics, ground, shore and foam, before the main pass. Returns false
// when the frame must be abandoned. water_.ready tells whether water can be drawn.
bool Renderer::PrepareWater(SDL_GPUCommandBuffer* cmd,const RenderSettings& rs,const std::vector<DrawItem>& items,
                            const Camera& camera,const FrameUniforms& fu,glm::ivec2 size,float pixelsPerMetre)
{
  auto& w=water_;
  if (w.views.empty()) return true;
  if (!InitWater(cmd)) return !submissionFailed_ && gpu_->memory.Failure().empty();
  if (!w.surface) return true;
  if (!camera.Orthographic() && !ResizeWater(size)) return gpu_->memory.Failure().empty();
  waterStatus.clear();
  const float now=waterClock.value_or(fu.cameraPos.w);

  // The roughest water of the level shapes the field, seen or not.
  const WaveShape shape=SharedWaves(rs.water);
  if (!w.shaped || !(w.shape==shape)) {
    const auto spectrum=SpectrumOf(shape);
    if (!UploadWater(cmd,w.spectrum,spectrum->start.data(),uint32_t(spectrum->start.size()*sizeof(glm::vec4)))) return false;
    w.lost=spectrum->lost;
    w.shape=shape;
    w.shaped=true;
  }

  const auto field=WaterSpectrum::Variance(shape);
  const float wind=glm::radians(rs.water.windDeg);
  const glm::vec3 sun(fu.sunDir);
  const glm::vec3 down=sun.y>0 ? glm::refract(-sun,glm::vec3(0,1,0),1/1.333f) : glm::vec3(0,-1,0);
  for (auto& view:w.views) {
    const auto& body=view.body;
    WaterBlock b;
    b.bands={WaterSpectrum::patch[0],WaterSpectrum::patch[1],WaterSpectrum::patch[2],std::min(body.choppiness,1.5f)};
    const WaveShape own{body.waveHeight,body.waveLength,body.Reach(),rs.water.windDeg};
    b.gains={WaterSpectrum::Gains(own==shape ? field : WaterSpectrum::Variance(own),field),body.foam};
    const float turn=glm::radians(body.turnDeg);
    b.place={body.position.x,body.position.z,std::cos(turn),std::sin(turn)};
    b.extent={.5f*body.size,body.position.y,body.Endless() ? 1.f : 0.f};
    b.deep={body.color.rgb,body.waveHeight};
    // Water looks the colour that it swallows least (Kubelka-Munk). Clarity
    // sets how fast that one fades, down and up again.
    const glm::vec3 color=body.color.rgb,ratio=(1.f-color)*(1.f-color)/(2.f*color);
    const float least=std::min({ratio.r,ratio.g,ratio.b});
    b.taken=glm::vec4(2.3f/body.clarity*glm::pow(ratio/least,glm::vec3(.62f)),w.lost[2][WaterSpectrum::mips-1]);
    b.inward={-down,.97f};
    b.view={camera.nearZ,camera.farZ,now,float(smaa_.frame%64)};
    // Breaking waves are shorter and slower than the longest ones.
    b.drift={std::sin(wind),std::cos(wind),.5f*WaterSpectrum::gravity/WaterSpectrum::Peak(own),.012f};
    b.options={quality.water==0 ? 14.f : 26.f,1,0,pixelsPerMetre};
    b.shore={1,body.ShoreDepth(),0,.75f*body.waveHeight+.06f};
    for (int band=0;band<WaterSpectrum::bands;++band) for (int mip=0;mip<WaterSpectrum::mips;++mip)
      b.lost[2*band+mip/4][mip%4]=w.lost[size_t(band)][size_t(mip)];
    view.block=std::make_shared<WaterBlock>(b);
  }
  if (camera.Orthographic()) {
    w.ready=RunWaves(cmd,now);
    return w.ready;
  }

  if (w.views.back().wet) InitDive();
  GivePlaces(camera.Eye());
  // Automated pictures need the shore as it looks after a while, at once.
  const bool hurry=offscreen_ || waterClock.has_value();
  for (auto& view:w.views) if (view.place) {
    auto& place=*view.place;
    auto& block=*view.block;
    const auto& body=view.body;
    const auto last=place.corner;
    if (!DrawWaterGround(cmd,items,view,camera.Eye())) return false;
    block.ground={place.corner,1/place.metres,1};
    block.shore.x=place.metres/float(place.side);
    const bool runs=body.ShoreRuns(),foams=runs && body.foam>0;
    block.shore.z=runs ? 1.f : 0.f;
    block.options.z=foams ? 1.f : 0.f;
    if (!runs) {place.running=place.foamed=false; continue;}
    if (!foams) place.foamed=false;
    if (!place.running) {
      place.behind=14;
      place.clock=now-place.behind;
      place.moved=glm::vec2(0);
      place.foamed=false;
    }
    bool started=place.running;
    place.running=true;
    // A new shore starts with calm water. The first waves need some seconds.
    constexpr float pace=.1f;
    for (float left=hurry ? place.behind : std::min(place.behind,.8f);left>.5f*pace;left-=pace) {
      if (!RunShore(cmd,place,body,rs.water.windDeg,pace,!started)) return false;
      place.behind-=pace;
      if (foams && place.behind<5 && (!RunWaves(cmd,now-place.behind) || !RunFoam(cmd,place,block,place.corner,pace,place.foamed))) return false;
      place.foamed|=foams && place.behind<5;
      started=true;
    }
    if (place.behind<.5f*pace) place.behind=0;
    // A shore that was out of sight goes on where it was.
    const float elapsed=std::clamp(now-place.time,0.f,.25f);
    place.time=now;
    if (!RunShore(cmd,place,body,rs.water.windDeg,elapsed,false)) return false;
    place.foamDue=foams ? elapsed : 0;
    place.foamFrom=last;
  }
  if (!RunWaves(cmd,now)) return false;
  for (auto& view:w.views) if (view.place && view.place->foamDue>0) {
    auto& place=*view.place;
    if (!RunFoam(cmd,place,*view.block,place.foamFrom,place.foamDue,place.foamed)) return false;
    place.foamed=true;
    SDL_GenerateMipmapsForGPUTexture(cmd,place.foam[place.foamNow]);
  }
  if (!RunRipples(cmd,camera.Eye(),now)) return false;
  gpuTimers.EndPass("Water waves");

  for (int layer=0;layer<Water::rayLayers;++layer) {
    SDL_GPUColorTargetInfo color{};
    color.texture=w.caustics;
    color.layer_or_depth_plane=Uint32(layer);
    color.load_op=SDL_GPU_LOADOP_CLEAR;
    color.store_op=SDL_GPU_STOREOP_STORE;
    auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
    if (!pass) return false;
    SDL_BindGPUGraphicsPipeline(pass,w.rays);
    const SDL_GPUTextureSamplerBinding input{w.fields,materialSampler_};
    SDL_BindGPUVertexSamplers(pass,0,&input,1);
    const SDL_GPUBufferBinding indices{w.indices,0};
    SDL_BindGPUIndexBuffer(pass,&indices,SDL_GPU_INDEXELEMENTSIZE_16BIT);
    const glm::vec4 net(WaterSpectrum::patch[2],.35f*std::exp2(1.5f*layer),1,.5f*layer);
    SDL_PushGPUVertexUniformData(cmd,0,&net,sizeof(net));
    SDL_DrawGPUIndexedPrimitives(pass,Water::gridSide*Water::gridSide*6,100,0,0,0);
    SDL_EndGPURenderPass(pass);
  }
  SDL_GenerateMipmapsForGPUTexture(cmd,w.caustics);
  gpuTimers.EndPass("Water caustics");
  w.ready=true;
  return true;
}

// Darkens the ground under water, and what the waves have wetted beside it.
bool Renderer::WetGround(SDL_GPUCommandBuffer* cmd,const SDL_GPUViewport& view,const FrameUniforms& fu)
{
  auto& w=water_;
  SDL_GPUColorTargetInfo color{};
  color.texture=sceneColor_;
  color.load_op=SDL_GPU_LOADOP_LOAD;
  color.store_op=SDL_GPU_STOREOP_STORE;
  auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
  if (!pass) return false;
  SDL_SetGPUViewport(pass,&view);
  SDL_BindGPUGraphicsPipeline(pass,w.moisten);
  SDL_PushGPUFragmentUniformData(cmd,0,&fu,sizeof(fu));
  for (const auto& water:w.views) {
    const auto* place=water.place;
    const SDL_GPUTextureSamplerBinding inputs[]={{depth_,depthSampler_},{place ? place->ground : w.blank,w.clamped},
                                                 {place ? place->flow[place->flowNow] : w.blank,w.clamped},{skyTexture_,skySampler_}};
    SDL_BindGPUFragmentSamplers(pass,0,inputs,4);
    SDL_PushGPUFragmentUniformData(cmd,1,water.block.get(),sizeof(WaterBlock));
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
  }
  SDL_EndGPURenderPass(pass);
  return true;
}

// The finished opaque picture, for what lies behind the water or shows in it.
bool Renderer::CopyWaterScene(SDL_GPUCommandBuffer* cmd,const SDL_GPUViewport& view,const Camera& camera)
{
  auto& w=water_;
  SDL_GPUColorTargetInfo color{};
  color.texture=w.scene;
  color.load_op=SDL_GPU_LOADOP_DONT_CARE;
  color.store_op=SDL_GPU_STOREOP_STORE;
  auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
  if (!pass) return false;
  SDL_SetGPUViewport(pass,&view);
  SDL_BindGPUGraphicsPipeline(pass,w.copy);
  const SDL_GPUTextureSamplerBinding inputs[]={{sceneColor_,depthSampler_},{depth_,depthSampler_}};
  SDL_BindGPUFragmentSamplers(pass,0,inputs,2);
  const glm::vec4 lens(camera.nearZ,camera.farZ,0,0);
  SDL_PushGPUFragmentUniformData(cmd,0,&lens,sizeof(lens));
  SDL_DrawGPUPrimitives(pass,3,1,0,0);
  SDL_EndGPURenderPass(pass);
  return true;
}

// Inside the main pass, with the shared uniforms and images already bound.
void Renderer::DrawWater(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const WaterView& view,const glm::mat4& vp)
{
  auto& w=water_;
  const SDL_GPUTextureSamplerBinding inputs[]={{w.fields,materialSampler_},{view.place ? view.place->ground : w.blank,w.clamped},
                                               {view.place ? view.place->sheet : w.blank,w.clamped}};
  SDL_BindGPUVertexSamplers(pass,0,inputs,3);
  const SDL_GPUBufferBinding indices{w.indices,0};
  SDL_BindGPUIndexBuffer(pass,&indices,SDL_GPU_INDEXELEMENTSIZE_16BIT);
  struct {glm::mat4 vp; glm::vec4 eye,reach; WaterBlock water;} u{vp,view.eye,view.reach,*view.block};
  SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
  constexpr size_t most=uniformSlotBytes/sizeof(glm::vec4);
  for (size_t at=0;at<view.blocks.size();at+=most) {
    const auto count=std::min(most,view.blocks.size()-at);
    SDL_PushGPUVertexUniformData(cmd,1,&view.blocks[at],uint32_t(count*sizeof(glm::vec4)));
    SDL_DrawGPUIndexedPrimitives(pass,Water::gridSide*Water::gridSide*6,uint32_t(count),0,0,0);
    ++stats_.drawCalls;
    stats_.triangles+=unsigned(count)*Water::gridSide*Water::gridSide*2;
  }
}

// Where the surface crosses the lens.
void Renderer::DrawWaterLine(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const WaterView& view,const FrameUniforms& fu)
{
  auto& w=water_;
  if (!w.line) return;
  SDL_BindGPUGraphicsPipeline(pass,w.line);
  const SDL_GPUTextureSamplerBinding inputs[]={{w.fields,materialSampler_},{view.place ? view.place->ground : w.blank,w.clamped},
                                               {view.place ? view.place->sheet : w.blank,w.clamped}};
  SDL_BindGPUFragmentSamplers(pass,0,inputs,3);
  struct {glm::mat4 invViewProj; glm::vec4 view,light; WaterBlock water;} u;
  u.invViewProj=fu.invViewProj;
  u.view=fu.fogViewport;
  u.light=glm::vec4((glm::vec3(fu.skyTop)+glm::vec3(fu.skyHorizon))*.5f*fu.params.y+glm::vec3(fu.sunColor)*fu.sunDir.w*std::max(fu.sunDir.y,0.f)*.25f,1);
  u.water=*view.block;
  SDL_PushGPUFragmentUniformData(cmd,0,&u,sizeof(u));
  SDL_DrawGPUPrimitives(pass,3,1,0,0);
}
