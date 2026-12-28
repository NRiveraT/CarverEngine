// Included by Renderer.cpp. FSR 1 takes a display-referred RGB image.
// Both passes use the reference FP32 kernels and ordinary UNORM targets.
// Nothing is allocated or compiled on the GPU until the user opts in.
void Renderer::ReleaseFsr(bool pipelines)
{
  auto* dev=gpu_->Device();
  if (fsr_.input) SDL_ReleaseGPUTexture(dev,fsr_.input);
  if (fsr_.output) SDL_ReleaseGPUTexture(dev,fsr_.output);
  fsr_.input=fsr_.output=nullptr;
  fsr_.inputSize=fsr_.outputSize={};
  if (pipelines) {
    for (auto* pipe:{fsr_.tone,fsr_.easu,fsr_.rcas})
      if (pipe) SDL_ReleaseGPUGraphicsPipeline(dev,pipe);
    fsr_={};
  }
}

bool Renderer::PrepareFsr(glm::ivec2 input,glm::ivec2 output)
{
  if (input==fsr_.inputSize && output==fsr_.outputSize && fsr_.input && fsr_.output) return true;
  auto* dev=gpu_->Device();
  constexpr SDL_GPUTextureUsageFlags usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  if (!fsr_.attempted) {
    fsr_.attempted=true;
    auto* vs=gpu_->LoadShader("post",SDL_GPU_SHADERSTAGE_VERTEX,{});
    auto make=[&](const char* name,SDL_GPUTextureFormat format,unsigned samplers) {
      auto* fs=gpu_->LoadShader(name,SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=samplers,.uniformBuffers=1});
      if (!fs) return static_cast<SDL_GPUGraphicsPipeline*>(nullptr);
      const auto color=ColorTarget(format,false);
      SDL_GPUGraphicsPipelineCreateInfo info{};
      info.vertex_shader=vs;
      info.fragment_shader=fs;
      info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
      info.target_info.color_target_descriptions=&color;
      info.target_info.num_color_targets=1;
      auto* pipe=SDL_CreateGPUGraphicsPipeline(dev,&info);
      SDL_ReleaseGPUShader(dev,fs);
      return pipe;
    };
    if (vs) {
      for (auto format:{SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM}) {
        if (!SDL_GPUTextureSupportsFormat(dev,format,SDL_GPU_TEXTURETYPE_2D,usage)) continue;
        fsr_.format=format;
        fsr_.tone=make("post",format,2);
        fsr_.easu=make("fsr_easu",format,1);
        if (fsr_.tone && fsr_.easu) break;
        if (fsr_.tone) SDL_ReleaseGPUGraphicsPipeline(dev,fsr_.tone);
        if (fsr_.easu) SDL_ReleaseGPUGraphicsPipeline(dev,fsr_.easu);
        fsr_.tone=fsr_.easu=nullptr;
      }
      fsr_.rcas=make("fsr_rcas",gpu_->SwapchainFormat(),1);
      SDL_ReleaseGPUShader(dev,vs);
    }
  }
  if (!fsr_.tone || !fsr_.easu || !fsr_.rcas) {
    stats_.upscaleWarning="FSR 1 shaders unavailable. Rendering at native resolution.";
    return false;
  }

  // The budget includes old images while these are replaced. Keep the
  // output across changes to input quality at a fixed window resolution.
  const bool reuseOutput=fsr_.output && output==fsr_.outputSize;
  const auto bytes=RenderScale::TargetBytes(input.x,input.y)+
                   (reuseOutput ? 0 : RenderScale::TargetBytes(output.x,output.y));
  // Resizing also replaces depth and the HDR scene before the old
  // images retire. Their actual charges stay in EnsureDepth/ResizePost.
  const bool resize=!depth_ || input.x!=int(depthW_) || input.y!=int(depthH_);
  const uint64_t targets=resize ? RenderScale::TargetBytes(input.x,input.y)*
          (hdrFormat_==SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT ? 2 : 3) : 0;
  if (!gpu_->memory.FitsOptional(bytes+targets+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) {
    stats_.upscaleWarning="FSR 1 needs more GPU memory headroom. Rendering at native resolution.";
    return false;
  }
  auto create=[&](glm::ivec2 size) {
    SDL_GPUTextureCreateInfo desc{};
    desc.type=SDL_GPU_TEXTURETYPE_2D;
    desc.usage=usage;
    desc.format=fsr_.format;
    desc.width=size.x;
    desc.height=size.y;
    desc.num_levels=desc.layer_count_or_depth=1;
    return SDL_CreateGPUTexture(dev,&desc);
  };
  auto* src=create(input);
  auto* dst=reuseOutput ? fsr_.output : create(output);
  if (!src || !dst) {
    if (src) SDL_ReleaseGPUTexture(dev,src);
    if (dst && !reuseOutput) SDL_ReleaseGPUTexture(dev,dst);
    stats_.upscaleWarning="FSR 1 texture allocation failed. Rendering at native resolution.";
    return false;
  }
  if (fsr_.input) SDL_ReleaseGPUTexture(dev,fsr_.input);
  if (!reuseOutput && fsr_.output) SDL_ReleaseGPUTexture(dev,fsr_.output);
  fsr_.input=src;
  fsr_.output=dst;
  fsr_.inputSize=input;
  fsr_.outputSize=output;
  return true;
}

static void FsrDraw(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,SDL_GPUGraphicsPipeline* pipe,
                    SDL_GPUTexture* texture,SDL_GPUSampler* sampler,glm::ivec2 renderSize,
                    glm::ivec2 allocation,const SDL_GPUViewport& display,float sharpness,bool graded)
{
  const glm::vec4 uniforms[]={{glm::vec2(renderSize),glm::vec2(allocation)},
                              {display.x,display.y,display.w,display.h},
                              {sharpness,graded ? 1.f : 0.f,0,0}};
  const SDL_GPUTextureSamplerBinding binding{texture,sampler};
  SDL_BindGPUGraphicsPipeline(pass,pipe);
  SDL_BindGPUFragmentSamplers(pass,0,&binding,1);
  SDL_PushGPUFragmentUniformData(cmd,0,uniforms,sizeof(uniforms));
  SDL_DrawGPUPrimitives(pass,3,1,0,0);
}

bool Renderer::Upscale(SDL_GPUCommandBuffer* cmd,PostParams params,const SDL_GPUViewport& display,SDL_GPUTexture* antialiased)
{
  auto begin=[&](SDL_GPUTexture* texture,glm::ivec2 size) {
    SDL_GPUColorTargetInfo color{};
    color.texture=texture;
    color.load_op=SDL_GPU_LOADOP_DONT_CARE;
    color.store_op=SDL_GPU_STOREOP_STORE;
    auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
    if (pass) {
      const SDL_GPUViewport v{0,0,float(size.x),float(size.y),0,1};
      SDL_SetGPUViewport(pass,&v);
    }
    return pass;
  };
  SDL_GPURenderPass* pass=nullptr;
  if (!antialiased) {
    pass=begin(fsr_.input,stats_.renderSize);
    if (!pass) return false;
    params.settings.z=-1; // defer the final dither until after sharpening
    DrawPost(cmd,pass,fsr_.tone,sceneColor_,params.grade.w>0 ? bloom_[0] : sceneColor_,skySampler_,params);
    SDL_EndGPURenderPass(pass);
    gpuTimers.EndPass("Display");
  }
  pass=begin(fsr_.output,stats_.displaySize);
  if (!pass) return false;
  FsrDraw(cmd,pass,fsr_.easu,antialiased ? antialiased : fsr_.input,skySampler_,stats_.renderSize,fsr_.inputSize,display,0,false);
  SDL_EndGPURenderPass(pass);
  gpuTimers.EndPass("FSR 1 EASU");
  return true;
}

void Renderer::PresentUpscale(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,
                              const SDL_GPUViewport& display,bool graded)
{
  FsrDraw(cmd,pass,fsr_.rcas,fsr_.output,skySampler_,stats_.renderSize,fsr_.inputSize,display,scale.sharpness,graded);
  gpuTimers.EndPass(graded && scale.sharpness>0 ? "FSR 1 RCAS" : "FSR 1 present");
}
