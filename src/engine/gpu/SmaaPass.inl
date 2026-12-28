// Included by Renderer.cpp. SMAA 1x, T2x and Filmic SMAA (Jimenez 2016),
// between the display transform and FSR 1, which wants an antialiased,
// display-encoded input. Shaders are in shaders/smaa_*.hlsl.
#include "../../../third_party/smaa/AreaTex.h"
#include "../../../third_party/smaa/SearchTex.h"

// Mirrors the constants in shaders/smaa.hlsli.
struct SmaaFrame {
  glm::vec4 metrics,rect,options,tuning;
  glm::mat4 reproject;
};
static_assert(sizeof(SmaaFrame)==128);

void Renderer::ReleaseSmaa(bool all)
{
  auto* dev=gpu_->Device();
  auto drop=[&](SDL_GPUTexture*& texture) {
    if (texture) SDL_ReleaseGPUTexture(dev,texture);
    texture=nullptr;
  };
  for (auto* texture:{&smaa_.color,&smaa_.edges,&smaa_.weights,&smaa_.blended[0],&smaa_.blended[1],
                      &smaa_.history[0],&smaa_.history[1],&smaa_.motion}) drop(*texture);
  smaa_.size={};
  smaa_.allocated=0;
  smaa_.valid=false;
  smaa_.past.clear();
  if (!all) return;
  drop(smaa_.area);
  drop(smaa_.search);
  for (auto* pipe:{smaa_.tone,smaa_.edgePipe,smaa_.weightPipe,smaa_.blendPipe,smaa_.resolve,
                   smaa_.accumulate,smaa_.motionPipe,smaa_.present})
    if (pipe) SDL_ReleaseGPUGraphicsPipeline(dev,pipe);
  smaa_={};
}

bool Renderer::InitSmaa()
{
  if (smaa_.attempted) return smaa_.present!=nullptr;
  smaa_.attempted=true;
  auto* dev=gpu_->Device();
  constexpr SDL_GPUTextureUsageFlags usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  for (auto format:{SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM})
    if (SDL_GPUTextureSupportsFormat(dev,format,SDL_GPU_TEXTURETYPE_2D,usage)) {smaa_.format=format; break;}
  auto* vs=gpu_->LoadShader("post",SDL_GPU_SHADERSTAGE_VERTEX,{});
  if (!vs || smaa_.format==SDL_GPU_TEXTUREFORMAT_INVALID) {
    if (vs) SDL_ReleaseGPUShader(dev,vs);
    return false;
  }
  auto make=[&](const char* name,SDL_GPUTextureFormat format,ShaderResources uses,SDL_GPUShader* vertex,
                const SDL_GPUVertexInputState& input={}) {
    auto* fs=gpu_->LoadShader(name,SDL_GPU_SHADERSTAGE_FRAGMENT,uses);
    if (!fs || !vertex) {
      if (fs) SDL_ReleaseGPUShader(dev,fs);
      return static_cast<SDL_GPUGraphicsPipeline*>(nullptr);
    }
    const auto color=ColorTarget(format,false);
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader=vertex;
    info.fragment_shader=fs;
    info.vertex_input_state=input;
    info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.target_info.color_target_descriptions=&color;
    info.target_info.num_color_targets=1;
    auto* pipe=SDL_CreateGPUGraphicsPipeline(dev,&info);
    SDL_ReleaseGPUShader(dev,fs);
    return pipe;
  };
  smaa_.tone=make("post",smaa_.format,{.samplers=2,.uniformBuffers=1},vs);
  smaa_.edgePipe=make("smaa_edges",SDL_GPU_TEXTUREFORMAT_R8G8_UNORM,{.samplers=2,.uniformBuffers=1},vs);
  smaa_.weightPipe=make("smaa_weights",SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,{.samplers=3,.uniformBuffers=1},vs);
  smaa_.blendPipe=make("smaa_blend",smaa_.format,{.samplers=2,.uniformBuffers=1},vs);
  smaa_.resolve=make("smaa_temporal",smaa_.format,{.samplers=4,.uniformBuffers=1},vs);
  if (SDL_GPUTextureSupportsFormat(dev,SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,SDL_GPU_TEXTURETYPE_2D,usage))
    smaa_.accumulate=make("smaa_temporal",SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,{.samplers=4,.uniformBuffers=1},vs);
  smaa_.present=make("smaa_present",gpu_->SwapchainFormat(),{.samplers=1},vs);
  SDL_ReleaseGPUShader(dev,vs);
  // Without this pass moving objects only rely on history clipping.
  if (SDL_GPUTextureSupportsFormat(dev,SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,SDL_GPU_TEXTURETYPE_2D,usage)) {
    SDL_GPUVertexBufferDescription streams[2]{};
    SDL_GPUVertexAttribute attributes[2]{};
    for (unsigned i=0;i<2;++i) {
      streams[i].slot=i;
      streams[i].pitch=sizeof(Vertex);
      streams[i].input_rate=SDL_GPU_VERTEXINPUTRATE_VERTEX;
      attributes[i]={i,i,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,offsetof(Vertex,position)};
    }
    auto* moving=gpu_->LoadShader("smaa_motion",SDL_GPU_SHADERSTAGE_VERTEX,{.uniformBuffers=1});
    smaa_.motionPipe=make("smaa_motion",SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,{.samplers=1,.uniformBuffers=1},moving,{streams,2,attributes,2});
    if (moving) SDL_ReleaseGPUShader(dev,moving);
  }
  if (smaa_.tone && smaa_.edgePipe && smaa_.weightPipe && smaa_.blendPipe && smaa_.present) return true;
  ReleaseSmaa(true);
  smaa_.attempted=true;
  return false;
}

// The two lookup tables of the reference implementation.
bool Renderer::UploadSmaaTables(SDL_GPUCommandBuffer* cmd)
{
  if (smaa_.area && smaa_.search) return true;
  auto* dev=gpu_->Device();
  static_assert(AREATEX_SIZE==sizeof(areaTexBytes) && SEARCHTEX_SIZE==sizeof(searchTexBytes));
  constexpr uint32_t bytes=AREATEX_SIZE+SEARCHTEX_SIZE;
  if (!gpu_->memory.Allow(2ull*bytes)) return false;
  auto create=[&](SDL_GPUTextureFormat format,unsigned w,unsigned h) {
    SDL_GPUTextureCreateInfo info{};
    info.type=SDL_GPU_TEXTURETYPE_2D;
    info.format=format;
    info.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width=w;
    info.height=h;
    info.layer_count_or_depth=info.num_levels=1;
    return SDL_CreateGPUTexture(dev,&info);
  };
  auto* area=create(SDL_GPU_TEXTUREFORMAT_R8G8_UNORM,AREATEX_WIDTH,AREATEX_HEIGHT);
  auto* search=create(SDL_GPU_TEXTUREFORMAT_R8_UNORM,SEARCHTEX_WIDTH,SEARCHTEX_HEIGHT);
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size=bytes;
  auto* staging=area && search ? SDL_CreateGPUTransferBuffer(dev,&info) : nullptr;
  auto* mapped=staging ? static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev,staging,false)) : nullptr;
  if (mapped) {
    std::memcpy(mapped,areaTexBytes,AREATEX_SIZE);
    std::memcpy(mapped+AREATEX_SIZE,searchTexBytes,SEARCHTEX_SIZE);
    SDL_UnmapGPUTransferBuffer(dev,staging);
  }
  auto* copy=mapped ? SDL_BeginGPUCopyPass(cmd) : nullptr;
  if (copy) {
    auto upload=[&](SDL_GPUTexture* texture,uint32_t offset,unsigned w,unsigned h) {
      const SDL_GPUTextureTransferInfo from{staging,offset,0,0};
      SDL_GPUTextureRegion to{};
      to.texture=texture;
      to.w=w;
      to.h=h;
      to.d=1;
      SDL_UploadToGPUTexture(copy,&from,&to,false);
    };
    upload(area,0,AREATEX_WIDTH,AREATEX_HEIGHT);
    upload(search,AREATEX_SIZE,SEARCHTEX_WIDTH,SEARCHTEX_HEIGHT);
    SDL_EndGPUCopyPass(copy);
    smaa_.area=area;
    smaa_.search=search;
  } else {
    if (area) SDL_ReleaseGPUTexture(dev,area);
    if (search) SDL_ReleaseGPUTexture(dev,search);
  }
  if (staging) SDL_ReleaseGPUTransferBuffer(dev,staging);
  return copy!=nullptr;
}

// Returns the best mode that fits, up to the wanted one. Zero is off.
int Renderer::PrepareSmaa(SDL_GPUCommandBuffer* cmd,int wanted,glm::ivec2 size)
{
  if (wanted<=0) {
    if (smaa_.allocated) ReleaseSmaa(false);
    return 0;
  }
  if (!sampleDepth_ || !InitSmaa() || !UploadSmaaTables(cmd)) {
    stats_.antialiasWarning="SMAA is unavailable on this device. Edges are not smoothed.";
    return 0;
  }
  if (wanted==RenderQuality::Filmic && !smaa_.accumulate) wanted=RenderQuality::SmaaT2x;
  if (wanted==RenderQuality::SmaaT2x && !smaa_.resolve) wanted=RenderQuality::Smaa1x;
  auto* dev=gpu_->Device();
  struct Target {SDL_GPUTexture** texture; SDL_GPUTextureFormat format; unsigned stride;};
  for (int mode=wanted;mode>0;--mode) {
    if (mode!=wanted) stats_.antialiasWarning="Not enough GPU memory for the chosen antialiasing. A lighter mode is active.";
    if (smaa_.allocated==mode && smaa_.size==size) return mode;
    std::vector<Target> targets{{&smaa_.color,smaa_.format,4},{&smaa_.blended[0],smaa_.format,4},
        {&smaa_.edges,SDL_GPU_TEXTUREFORMAT_R8G8_UNORM,2},{&smaa_.weights,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,4}};
    if (mode==RenderQuality::SmaaT2x) targets.push_back({&smaa_.blended[1],smaa_.format,4});
    if (mode==RenderQuality::Filmic)
      for (auto& texture:smaa_.history) targets.push_back({&texture,SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,8});
    if (mode>=RenderQuality::SmaaT2x && smaa_.motionPipe) targets.push_back({&smaa_.motion,SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,4});
    uint64_t bytes=0;
    for (const auto& target:targets) bytes+=(uint64_t(size.x)*size.y*target.stride+65535)/65536*65536;
    if (!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) continue;
    ReleaseSmaa(false);
    bool ok=true;
    for (auto& target:targets) {
      SDL_GPUTextureCreateInfo info{};
      info.type=SDL_GPU_TEXTURETYPE_2D;
      info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
      info.format=target.format;
      info.width=size.x;
      info.height=size.y;
      info.layer_count_or_depth=info.num_levels=1;
      *target.texture=SDL_CreateGPUTexture(dev,&info);
      ok&=*target.texture!=nullptr;
    }
    if (!ok) {ReleaseSmaa(false); continue;}
    smaa_.size=size;
    smaa_.allocated=mode;
    return mode;
  }
  stats_.antialiasWarning="Not enough GPU memory for SMAA. Edges are not smoothed.";
  return 0;
}

// Pairs each object with itself last frame. Only objects that moved or
// deformed are drawn into the motion image.
void Renderer::FindMovers(const std::vector<DrawItem>& items,bool usable)
{
  auto& past=smaa_.past;
  auto& movers=smaa_.movers;
  movers.clear();
  auto& current=smaa_.current;
  current.clear();
  using Key=std::pair<const GpuMesh*,uint32_t>;
  std::map<Key,std::vector<const Smaa::Past*>> lookup;
  bool indexed=false;
  constexpr float farthest=5; // metres in one frame, more is a teleport
  auto travel=[](const glm::mat4& a,const glm::mat4& b) {return glm::distance(glm::vec3(a[3]),glm::vec3(b[3]));};
  for (const auto& item:items) {
    if (!item.mesh || item.wireframe || item.solidBehind) continue;
    const auto k=current.size();
    current.push_back({item.mesh,item.firstIndex,item.model});
    if (!usable) continue;
    auto* skinned=item.mesh->skinPrevious && item.mesh->skinFrame==gpu_->frame ? item.mesh->skinPrevious : nullptr;
    const auto same=[&](const Smaa::Past& p) {return p.mesh==item.mesh && p.first==item.firstIndex;};
    const Smaa::Past* before=k<past.size() && same(past[k]) ? &past[k] : nullptr;
    if (!before || before->model!=item.model) {
      // The list changed, or this object moved. The nearest object with the
      // same mesh is the same object, or one that looks the same.
      if (!indexed) for (const auto& p:past) lookup[{p.mesh,p.first}].push_back(&p);
      indexed=true;
      const auto found=lookup.find({item.mesh,item.firstIndex});
      if (found!=lookup.end()) for (const auto* p:found->second)
        if (!before || travel(p->model,item.model)<travel(before->model,item.model)) before=p;
    }
    if (!before || travel(before->model,item.model)>farthest) continue;
    if (skinned) ++stats_.deforming;
    if (!skinned && before->model==item.model) continue;
    // Materials do not matter here: the parts of one body are one draw.
    if (!movers.empty()) {
      auto& m=movers.back();
      if (m.item->mesh==item.mesh && m.item->model==item.model && m.model==before->model && m.item->firstIndex+m.count==item.firstIndex) {
        m.count+=item.IndexCount();
        continue;
      }
    }
    movers.push_back({&item,before->model,skinned,item.IndexCount()});
  }
  std::swap(past,current);
}

bool Renderer::RunSmaa(SDL_GPUCommandBuffer* cmd,PostParams params,const SDL_GPUViewport& view,
                       const Camera& camera,const std::vector<DrawItem>& items,const glm::mat4& raster)
{
  auto& s=smaa_;
  const int mode=stats_.antialias;
  const bool temporal=mode>=RenderQuality::SmaaT2x;
  const SDL_Rect scissor{int(view.x),int(view.y),int(view.w),int(view.h)};
  const glm::vec4 rect(view.x,view.y,view.x+view.w,view.y+view.h);
  auto begin=[&](SDL_GPUTexture* texture,SDL_FColor clear={0,0,0,0}) {
    SDL_GPUColorTargetInfo color{};
    color.texture=texture;
    color.load_op=SDL_GPU_LOADOP_CLEAR;
    color.clear_color=clear;
    color.store_op=SDL_GPU_STOREOP_STORE;
    auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
    if (pass) {
      SDL_SetGPUViewport(pass,&view);
      SDL_SetGPUScissor(pass,&scissor);
    }
    return pass;
  };
  SmaaFrame frame{};
  frame.metrics={1.f/s.size.x,1.f/s.size.y,s.size};
  frame.rect=rect;
  // The table has rows for T2x's two sample positions, 1 and 2. Zero is centred.
  frame.options={camera.nearZ,camera.farZ,temporal ? 1.f+float(s.frame&1) : 0.f,0};
  auto draw=[&](SDL_GPUTexture* target,SDL_GPUGraphicsPipeline* pipe,std::initializer_list<SDL_GPUTextureSamplerBinding> inputs) {
    auto* pass=begin(target);
    if (!pass) return false;
    SDL_BindGPUGraphicsPipeline(pass,pipe);
    SDL_BindGPUFragmentSamplers(pass,0,inputs.begin(),Uint32(inputs.size()));
    SDL_PushGPUFragmentUniformData(cmd,0,&frame,sizeof(frame));
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
    SDL_EndGPURenderPass(pass);
    return true;
  };

  auto* pass=begin(s.color);
  if (!pass) return false;
  params.settings.z=-1; // dithered once, at the end
  DrawPost(cmd,pass,s.tone,sceneColor_,params.grade.w>0 ? bloom_[0] : sceneColor_,skySampler_,params);
  SDL_EndGPURenderPass(pass);
  gpuTimers.EndPass("Display");
  if (!draw(s.edges,s.edgePipe,{{s.color,skySampler_},{depth_,depthSampler_}})) return false;
  gpuTimers.EndPass("SMAA edges");
  if (!draw(s.weights,s.weightPipe,{{s.edges,skySampler_},{s.area,skySampler_},{s.search,depthSampler_}})) return false;
  gpuTimers.EndPass("SMAA weights");
  const unsigned now=s.frame&1;
  auto* smooth=s.blended[mode==RenderQuality::SmaaT2x ? now : 0];
  if (!draw(smooth,s.blendPipe,{{s.color,skySampler_},{s.weights,skySampler_}})) return false;
  gpuTimers.EndPass("SMAA blend");
  s.result=smooth;
  if (!temporal) return true;

  // A camera cut has nothing to reuse.
  const bool history=s.valid && s.rect==rect && glm::distance(camera.position,s.eye)<1.5f &&
                     glm::dot(camera.Forward(),s.forward)>.96f;
  FindMovers(items,history && s.motion);
  const bool swaying=history && s.motion && plants.Moving();
  const bool moving=swaying || !s.movers.empty();
  if (moving) {
    pass=begin(s.motion,{30000,30000,0,0});
    if (!pass) return false;
    SDL_BindGPUGraphicsPipeline(pass,s.motionPipe);
    const SDL_GPUTextureSamplerBinding depth{depth_,depthSampler_};
    SDL_BindGPUFragmentSamplers(pass,0,&depth,1);
    const glm::vec4 size(view.w,view.h,0,0);
    SDL_PushGPUFragmentUniformData(cmd,0,&size,sizeof(size));
    for (const auto& mover:s.movers) {
      const auto& item=*mover.item;
      const glm::mat4 object[]={raster*item.model,glm::mat4(s.vp*glm::dmat4(item.model)),glm::mat4(s.lastVP*glm::dmat4(mover.model))};
      SDL_PushGPUVertexUniformData(cmd,0,object,sizeof(object));
      const SDL_GPUBufferBinding streams[]={{item.mesh->vertexBuffer,0},{mover.last ? mover.last : item.mesh->vertexBuffer,0}};
      const SDL_GPUBufferBinding indices{item.mesh->indexBuffer,0};
      SDL_BindGPUVertexBuffers(pass,0,streams,2);
      SDL_BindGPUIndexBuffer(pass,&indices,SDL_GPU_INDEXELEMENTSIZE_32BIT);
      SDL_DrawGPUIndexedPrimitives(pass,mover.count,1,item.mesh->pageFirst+item.firstIndex,0,0);
      ++stats_.drawCalls;
    }
    if (!s.movers.empty()) gpuTimers.EndPass("SMAA motion");
    if (swaying) {
      plants.DrawMotion(cmd,pass,raster,glm::mat4(s.vp),glm::mat4(s.lastVP),depth);
      gpuTimers.EndPass("Plants: motion");
    }
    SDL_EndGPURenderPass(pass);
  }
  stats_.movers=unsigned(s.movers.size());
  frame.options.w=history ? 1.f : 0.f;
  // T2x averages two frames. Filmic converges over about ten when still and
  // trusts the new frame more as pixels move, which keeps motion sharp.
  frame.tuning=mode==RenderQuality::Filmic ? glm::vec4(.1f,.5f,8,0) : glm::vec4(.5f,.5f,8,0);
  frame.tuning.w=moving ? 1.f : 0.f;
  frame.reproject=glm::mat4(s.lastVP*glm::inverse(s.vp));
  const bool filmic=mode==RenderQuality::Filmic;
  auto* previous=filmic ? s.history[1-now] : s.blended[1-now];
  // T2x reuses the display image, which nothing reads any more.
  s.result=filmic ? s.history[now] : s.color;
  if (!draw(s.result,filmic ? s.accumulate : s.resolve,{{smooth,depthSampler_},{previous,skySampler_},{depth_,depthSampler_},
      {moving ? s.motion : smooth,depthSampler_}})) return false;
  gpuTimers.EndPass("SMAA resolve");
  s.lastVP=s.vp;
  s.rect=rect;
  s.eye=camera.position;
  s.forward=camera.Forward();
  s.valid=true;
  ++s.frame;
  return true;
}
