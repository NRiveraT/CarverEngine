// World-space shape noise is immutable. The integrated view and projected
// sunlight are rebuilt together, with no history or dynamic texture cycling.
void Renderer::ReleaseClouds()
{
  auto* device=gpu_->Device();
  if(cloudField_) SDL_ReleaseGPUTexture(device,cloudField_);
  if(cloudNoise_) SDL_ReleaseGPUTexture(device,cloudNoise_);
  if(cloudSun_) SDL_ReleaseGPUTexture(device,cloudSun_);
  if(cloudNoisePipeline_) SDL_ReleaseGPUComputePipeline(device,cloudNoisePipeline_);
  if(cloudLightPipeline_) SDL_ReleaseGPUComputePipeline(device,cloudLightPipeline_);
  cloudField_=cloudNoise_=cloudSun_=nullptr;
  cloudNoisePipeline_=cloudLightPipeline_=nullptr;
  cloudNoiseReady_=false;
}

Renderer::CloudView Renderer::CloudPass(SDL_GPUCommandBuffer* cmd,const FrameUniforms& frame,
                                        const CloudLayer& settings,bool litView)
{
  if(!settings.enabled) {
    if(cloudField_) ReleaseClouds();
    cloudStatus="Off";
    return {};
  }
  if(!litView || frame.sunColor.w<0) {
    cloudStatus="Visible in perspective Lit view";
    return {};
  }
  const auto& c=settings;
  if(!std::isfinite(c.base) || !std::isfinite(c.thickness) || !std::isfinite(c.size) ||
     !std::isfinite(c.reach) || !std::isfinite(c.coverage) || !std::isfinite(c.density) ||
     !std::isfinite(c.wind.x) || !std::isfinite(c.wind.y)) {
    cloudStatus="Invalid cloud settings";
    return {};
  }
  if(c.coverage<=0 || c.density<=0) {
    cloudStatus="Clear sky";
    return {};
  }
  const float base=std::clamp(c.base,-100000.f,100000.f);
  const float thickness=std::clamp(c.thickness,.5f,5000.f);
  const float top=base+thickness;
  const float size=std::clamp(c.size,1.f,5000.f);
  const float reach=std::clamp(c.reach,5.f,50000.f);
  if(frame.cameraPos.y+reach<=base || frame.cameraPos.y-reach>=top) {
    cloudStatus="Clouds are beyond the view distance";
    return {};
  }
  if(cloudUnsupported_) return {};
  constexpr uint32_t width=256, height=144, depth=12, shadow=128;
  constexpr uint32_t tile=64, layers=32;
  constexpr uint64_t bytes=8ull*(width*height*depth+shadow*shadow)+4ull*tile*tile*layers;
  static_assert(bytes<=4ull*MemoryBudget::MiB);
  auto* device=gpu_->Device();
  if(!cloudField_) {
    SDL_GPUTextureCreateInfo view{};
    view.type=SDL_GPU_TEXTURETYPE_3D;
    view.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    view.usage=SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    view.width=width;
    view.height=height;
    view.layer_count_or_depth=depth;
    view.num_levels=1;
    auto noise=view;
    noise.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    noise.width=noise.height=tile;
    noise.layer_count_or_depth=layers;
    auto sun=view;
    sun.type=SDL_GPU_TEXTURETYPE_2D;
    sun.width=sun.height=shadow;
    sun.layer_count_or_depth=1;
    for(const auto& input:{noise,view,sun}) {
      if(!SDL_GPUTextureSupportsFormat(device,input.format,input.type,input.usage)) {
        cloudUnsupported_=true;
        cloudStatus="Cloud textures unavailable on this device";
        SDL_Log("%s",cloudStatus);
        return {};
      }
    }
    // Decline this optional effect before a charge could trip the guard.
    if(!gpu_->memory.FitsOptional(bytes+8ull*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) {
      cloudStatus="Clouds paused for memory budget";
      return {};
    }
    auto pipeline=[&](const char* file,bool lighting)->SDL_GPUComputePipeline* {
      auto binary=ReadBinaryFile(std::string(SDL_GetBasePath())+"shaders/"+file);
      if(!binary || binary->empty()) return nullptr;
      SDL_GPUComputePipelineCreateInfo info{};
      info.code_size=static_cast<uint32_t>(binary->size());
      info.code=binary->data();
      info.entrypoint="CSMain";
      info.format=SDL_GPU_SHADERFORMAT_SPIRV;
      info.num_samplers=lighting ? 1 : 0;
      info.num_readwrite_storage_textures=lighting ? 2 : 1;
      info.num_uniform_buffers=lighting ? 2 : 0;
      info.threadcount_x=info.threadcount_y=8;
      info.threadcount_z=1;
      return SDL_CreateGPUComputePipeline(device,&info);
    };
    cloudNoisePipeline_=pipeline("cloud_noise.comp.spv",false);
    cloudLightPipeline_=pipeline("cloud_light.comp.spv",true);
    if(cloudNoisePipeline_ && cloudLightPipeline_) {
      cloudNoise_=SDL_CreateGPUTexture(device,&noise);
      cloudSun_=SDL_CreateGPUTexture(device,&sun);
      cloudField_=SDL_CreateGPUTexture(device,&view);
    }
    if(!cloudNoise_ || !cloudSun_ || !cloudField_) {
      SDL_Log("Cloud setup failed. Keeping the clear sky. %s",SDL_GetError());
      ReleaseClouds();
      cloudUnsupported_=true;
      cloudStatus="Cloud setup failed. Check the renderer log.";
      return {};
    }
  }
  if(!cloudNoiseReady_) {
    SDL_GPUStorageTextureReadWriteBinding first{};
    first.texture=cloudNoise_;
    auto* pass=SDL_BeginGPUComputePass(cmd,&first,1,nullptr,0);
    if(!pass) { cloudStatus="Waiting for cloud noise"; return {}; }
    SDL_BindGPUComputePipeline(pass,cloudNoisePipeline_);
    SDL_DispatchGPUCompute(pass,tile/8,tile/8,layers);
    SDL_EndGPUComputePass(pass);
    cloudNoiseReady_=true;
  }
  const int q=std::clamp(c.quality,0,2);
  const uint32_t nx=std::min(128u+64u*q,static_cast<uint32_t>(std::round(1.f/frame.fogViewport.z)));
  const uint32_t ny=std::min(72u+36u*q,static_cast<uint32_t>(std::round(1.f/frame.fogViewport.w)));
  if(!nx || !ny) return {};
  struct Params {
    CloudView view;
    glm::vec4 profile,scroll;
  } params{};
  static_assert(sizeof(CloudView)==48 && sizeof(Params)==80);
  auto& out=params.view;
  out.layer={base,top,reach,.65f*glm::smoothstep(.08f,.24f,frame.sunDir.y)};
  out.grid={float(nx),float(ny),1.f/width,1.f/height};
  // Snap the projection to whole shadow texels so still clouds stay
  // fixed in the world when the camera moves.
  const float extent=2.f*std::min(reach,4.f*std::max(size,thickness));
  const glm::vec2 centre{frame.cameraPos.x,frame.cameraPos.z};
  const float step=extent/float(shadow);
  const glm::vec2 origin=glm::floor(centre/step)*step-glm::vec2(.5f*extent);
  out.footprint=glm::vec4(origin,extent,1.f/extent);
  const float scale=.25f/size;
  params.profile={scale,std::clamp(c.coverage,0.f,1.f),7.f*std::clamp(c.density,0.f,2.f)/thickness,float(q+1)};
  // Wrap each periodic domain independently in double precision so
  // long sessions do not jitter or reset the weather tile.
  const double t=double(stillAt.value_or(SDL_GetTicks()))*.001;
  const double seed=double(std::clamp(c.seed,0,1000000));
  const double x=.61803398875*seed-t*double(std::clamp(c.wind.x,-100.f,100.f))*scale;
  const double z=.41421356237*seed-t*double(std::clamp(c.wind.y,-100.f,100.f))*scale;
  auto wrap=[](double a){return float(a-std::floor(a));};
  params.scroll={wrap(x),wrap(z),wrap(.28*x-.17*z),wrap(.17*x+.28*z)};
  SDL_GPUStorageTextureReadWriteBinding outputs[2]{};
  outputs[0].texture=cloudField_;
  outputs[1].texture=cloudSun_;
  auto* pass=SDL_BeginGPUComputePass(cmd,outputs,2,nullptr,0);
  if(!pass) { cloudStatus="Waiting for cloud lighting"; return {}; }
  SDL_BindGPUComputePipeline(pass,cloudLightPipeline_);
  const SDL_GPUTextureSamplerBinding input{cloudNoise_,materialSampler_};
  SDL_BindGPUComputeSamplers(pass,0,&input,1);
  SDL_PushGPUComputeUniformData(cmd,0,&frame,sizeof(frame));
  SDL_PushGPUComputeUniformData(cmd,1,&params,sizeof(params));
  SDL_DispatchGPUCompute(pass,(std::max(nx,shadow)+7)/8,(std::max(ny,shadow)+7)/8,1);
  SDL_EndGPUComputePass(pass);
  cloudStatus=q==0 ? "Low - 11 samples" : q==1 ? "Balanced - 22 samples" : "Fine - 33 samples";
  return out;
}
