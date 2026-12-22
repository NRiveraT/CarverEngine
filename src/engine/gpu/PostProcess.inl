// Included inside namespace cave. Scene and bloom stay linear through blending.
struct PostParams {
  glm::vec4 extent,rect,grade,settings;
  PostParams(const RenderSettings& r,unsigned w,unsigned h,const SDL_GPUViewport& v,bool debug) {
    const auto& g=r.grade;
    extent={1.f/w,1.f/h,0,0};
    rect={v.x+.5f,v.y+.5f,v.x+v.w-.5f,v.y+v.h-.5f};
    grade={std::clamp(g.contrast,.5f,2.f),std::clamp(g.saturation,0.f,2.f),
           std::clamp(g.warmth,-1.f,1.f),g.bloom && !debug ? std::clamp(g.strength,0.f,1.f) : 0.f};
    settings={std::clamp(g.threshold,0.f,16.f),std::clamp(g.radius,.25f,3.f),0,
              debug ? -1.f : std::clamp(r.exposure,0.f,64.f)};
  }
};
static_assert(sizeof(PostParams)==64);

static void DrawPost(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,SDL_GPUGraphicsPipeline* pipe,
                     SDL_GPUTexture* a,SDL_GPUTexture* b,SDL_GPUSampler* sampler,const PostParams& params,SDL_GPUSampler* second=nullptr) {
  SDL_BindGPUGraphicsPipeline(pass,pipe);
  SDL_GPUTextureSamplerBinding inputs[]={{a,sampler},{b,second?second:sampler}};
  SDL_BindGPUFragmentSamplers(pass,0,inputs,2);
  SDL_PushGPUFragmentUniformData(cmd,0,&params,sizeof(params));
  SDL_DrawGPUPrimitives(pass,3,1,0,0);
}

bool Renderer::InitPost(Gpu& gpu) {
  auto* dev=gpu.Device();
  auto* vs=gpu.LoadShader("post",SDL_GPU_SHADERSTAGE_VERTEX,{});
  auto* fs=gpu.LoadShader("post",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=2,.uniformBuffers=1});
  auto make=[&](SDL_GPUTextureFormat format,bool blend=false) {
    auto color=ColorTarget(format,blend);
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader=vs;
    info.fragment_shader=fs;
    info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.target_info.color_target_descriptions=&color;
    info.target_info.num_color_targets=1;
    return SDL_CreateGPUGraphicsPipeline(dev,&info);
  };
  if(vs && fs) {
    post_=make(gpu.SwapchainFormat());
    if(SDL_GPUTextureSupportsFormat(dev,SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,SDL_GPU_TEXTURETYPE_2D,
                                   SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER))
      ssrCopy_=make(SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    for(auto format:{SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT,SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT}) {
      if(!SDL_GPUTextureSupportsFormat(dev,format,SDL_GPU_TEXTURETYPE_2D,
          SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER)) continue;
      blur_=make(format);
      if(blur_) {
        hdrFormat_=format;
        bloomUp_=make(format,true);
        if(!bloomUp_) SDL_Log("Bloom disabled: HDR blending unavailable");
        break;
      }
    }
  }
  if(vs) SDL_ReleaseGPUShader(dev,vs);
  if(fs) SDL_ReleaseGPUShader(dev,fs);
  return post_ && blur_;
}

bool Renderer::PrepareHistory() {
  if(!ssrCopy_ || !sampleDepth_) return false;
  if(ssrHistory_) return true;
  constexpr unsigned bytes=960*540*8;
  if(!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) return false;
  SDL_GPUTextureCreateInfo info{};
  info.type=SDL_GPU_TEXTURETYPE_2D;
  info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
  info.width=960;
  info.height=540;
  info.layer_count_or_depth=info.num_levels=1;
  ssrHistory_=SDL_CreateGPUTexture(gpu_->Device(),&info);
  return ssrHistory_!=nullptr;
}

void Renderer::ReleasePostTargets() {
  ssrValid_=false;
  if(sceneColor_) SDL_ReleaseGPUTexture(gpu_->Device(),sceneColor_);
  sceneColor_=nullptr;
  for(auto& t:bloom_) {
    if(t) SDL_ReleaseGPUTexture(gpu_->Device(),t);
    t=nullptr;
  }
}

// A quarter-size bright pass and four successively wider bands. Every
// level is a separate texture so a pass never samples its own attachment.
static uint32_t BloomSize(uint32_t n,int level) {
  return 1+(n-1)/(4u<<level);
}

bool Renderer::ResizePost(uint32_t w,uint32_t h) {
  const unsigned stride=hdrFormat_==SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT ? 4 : 8;
  if(!w || !h || !gpu_->memory.Allow(uint64_t(w)*h*stride)) return false;
  ReleasePostTargets();
  SDL_GPUTextureCreateInfo info{};
  info.type=SDL_GPU_TEXTURETYPE_2D;
  info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.format=hdrFormat_;
  info.width=w;
  info.height=h;
  info.layer_count_or_depth=info.num_levels=1;
  sceneColor_=SDL_CreateGPUTexture(gpu_->Device(),&info);
  if(!sceneColor_) return false;
  if(!bloomUp_) return true;

  // Charge the whole chain up front including 64 KiB alignment per image.
  // At 1080p the five levels together use fewer texels than two 1/4 buffers.
  uint64_t bytes=0;
  for(int i=0;i<kBloomLevels;++i) {
    const uint64_t size=uint64_t(BloomSize(w,i))*BloomSize(h,i)*stride;
    bytes+=((size+65535)/65536)*65536;
  }
  if(!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB)) {
    SDL_Log("Bloom disabled: insufficient GPU memory headroom");
    return true;
  }
  if(!gpu_->memory.Allow(bytes)) return false;
  for(int i=0;i<kBloomLevels;++i) {
    info.width=BloomSize(w,i);
    info.height=BloomSize(h,i);
    bloom_[i]=SDL_CreateGPUTexture(gpu_->Device(),&info);
    if(!bloom_[i]) {
      for(auto& t:bloom_) {
        if(t) SDL_ReleaseGPUTexture(gpu_->Device(),t);
        t=nullptr;
      }
      SDL_Log("Bloom disabled: GPU allocation failed");
      break;
    }
  }
  return true;
}

bool Renderer::RenderBloom(SDL_GPUCommandBuffer* cmd,PostParams& params) {
  if(!bloom_[0] || params.grade.w<=0 || params.settings.w<=0) {
    params.grade.w=0;
    return true;
  }
  // Pack the active view into the top-left of each allocation. Resizing an
  // editor dock changes only the viewports. Clamp reads to the written texels.
  const auto w=uint32_t(params.rect.z-params.rect.x+1);
  const auto h=uint32_t(params.rect.w-params.rect.y+1);
  auto draw=[&](int level,bool up,float weight) {
    const int src=level+(up?1:-1);
    const uint32_t dw=BloomSize(w,level),dh=BloomSize(h,level);
    auto p=params;
    p.extent.z=1.f/dw;
    p.extent.w=1.f/dh;
    if(src>=0) {
      p.extent.x=1.f/BloomSize(depthW_,src);
      p.extent.y=1.f/BloomSize(depthH_,src);
      p.rect={.5f,.5f,BloomSize(w,src)-.5f,BloomSize(h,src)-.5f};
    }
    p.settings.z=up ? 3.f : src<0 ? 1.f : 2.f;
    if(up) p.settings.y=weight;
    auto* input=src<0 ? sceneColor_ : bloom_[src];
    SDL_GPUColorTargetInfo dst{};
    dst.texture=bloom_[level];
    dst.load_op=up ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
    dst.store_op=SDL_GPU_STOREOP_STORE;
    auto* pass=SDL_BeginGPURenderPass(cmd,&dst,1,nullptr);
    if(!pass) return false;
    const SDL_GPUViewport viewport{0,0,float(dw),float(dh),0,1};
    SDL_SetGPUViewport(pass,&viewport);
    DrawPost(cmd,pass,up ? bloomUp_ : blur_,input,input,skySampler_,p);
    SDL_EndGPURenderPass(pass);
    return true;
  };

  int last=0;
  while(last+1<kBloomLevels && (BloomSize(w,last)>1 || BloomSize(h,last)>1)) ++last;
  for(int i=0;i<=last;++i) if(!draw(i,false,0)) return false;
  // Geometric band weights 1, r, r^2, ... . Blend the normalized tail into
  // each finer image so radius changes spread without amplifying flat areas.
  const float radius=params.settings.y;
  const float ratio=2.f*radius/(radius+2.f);
  float sum=1;
  for(int i=last-1;i>=0;--i) {
    const float tail=ratio*sum;
    sum=1+tail;
    if(!draw(i,true,tail/sum)) return false;
  }

  // Fold the viewport offset and clamp limits into the composite uniforms.
  const float u=1.f/BloomSize(depthW_,0),v=1.f/BloomSize(depthH_,0);
  const float bw=float(BloomSize(w,0)),bh=float(BloomSize(h,0));
  params.extent={bw*u/w,bh*v/h,.5f*u,.5f*v};
  params.rect={params.rect.x-.5f,params.rect.y-.5f,(bw-.5f)*u,(bh-.5f)*v};
  return true;
}
