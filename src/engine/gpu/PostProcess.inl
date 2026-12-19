// Included inside namespace cave. Scene and bloom stay linear through blending.
struct PostParams {
  glm::vec4 extent,rect,grade,settings;
  PostParams(const RenderSettings& r,unsigned w,unsigned h,const SDL_GPUViewport& v,bool debug) {
    const auto& g=r.grade;
    extent={1.f/w,1.f/h,1.f/((w+3)/4),1.f/((h+3)/4)};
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
  auto make=[&](SDL_GPUTextureFormat format) {
    auto color=ColorTarget(format,false);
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
      if(blur_) {hdrFormat_=format;break;}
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

bool Renderer::ResizePost(uint32_t w,uint32_t h) {
  const uint32_t bw=(w+3)/4,bh=(h+3)/4;
  const unsigned stride=hdrFormat_==SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT ? 4 : 8;
  if(!gpu_->memory.Allow((uint64_t(w)*h+2ull*bw*bh)*stride)) return false;
  ReleasePostTargets();
  SDL_GPUTextureCreateInfo info{};
  info.type=SDL_GPU_TEXTURETYPE_2D;
  info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.format=hdrFormat_;
  info.width=w;
  info.height=h;
  info.layer_count_or_depth=info.num_levels=1;
  sceneColor_=SDL_CreateGPUTexture(gpu_->Device(),&info);
  info.width=bw;
  info.height=bh;
  for(auto& t:bloom_) t=SDL_CreateGPUTexture(gpu_->Device(),&info);
  return sceneColor_ && bloom_[0] && bloom_[1];
}
