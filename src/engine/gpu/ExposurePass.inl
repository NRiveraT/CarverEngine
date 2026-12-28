// Included by Renderer.cpp. Measures the scene for AutoExposure.
void Renderer::ReleaseExposure()
{
  auto* dev=gpu_->Device();
  auto& e=exposure_;
  if (e.pipeline) SDL_ReleaseGPUComputePipeline(dev,e.pipeline);
  if (e.bins) SDL_ReleaseGPUBuffer(dev,e.bins);
  for (auto* buffer:e.readback) if (buffer) SDL_ReleaseGPUTransferBuffer(dev,buffer);
  e={};
}

bool Renderer::InitExposure()
{
  auto& e=exposure_;
  if (e.attempted) return e.pipeline!=nullptr;
  e.attempted=true;
  auto* dev=gpu_->Device();
  constexpr uint32_t bytes=sizeof(AutoExposure::Bins);
  const auto binary=ReadBinaryFile(std::string(SDL_GetBasePath())+"shaders/exposure.comp.spv");
  SDL_GPUBufferCreateInfo storage{};
  storage.usage=SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
  storage.size=bytes;
  e.bins=SDL_CreateGPUBuffer(dev,&storage);
  bool ok=binary && !binary->empty() && e.bins;
  for (auto*& buffer:e.readback) {
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size=bytes;
    buffer=SDL_CreateGPUTransferBuffer(dev,&info);
    ok&=buffer!=nullptr;
  }
  if (ok) {
    SDL_GPUComputePipelineCreateInfo info{};
    info.code_size=uint32_t(binary->size());
    info.code=binary->data();
    info.entrypoint="CSMain";
    info.format=SDL_GPU_SHADERFORMAT_SPIRV;
    info.num_samplers=1;
    info.num_readwrite_storage_buffers=1;
    info.num_uniform_buffers=1;
    info.threadcount_x=info.threadcount_y=16;
    info.threadcount_z=1;
    e.pipeline=SDL_CreateGPUComputePipeline(dev,&info);
  }
  if (e.pipeline) return true;
  ReleaseExposure();
  exposure_.attempted=true;
  SDL_Log("Auto exposure unavailable: %s",SDL_GetError());
  return false;
}

// The slot's fence has signalled, so its counts are complete.
void Renderer::ReadExposure(int slot)
{
  auto& e=exposure_;
  if (!e.pending[slot]) return;
  e.pending[slot]=false;
  AutoExposure::Bins bins;
  const void* data=SDL_MapGPUTransferBuffer(gpu_->Device(),e.readback[slot],false);
  if (!data) return;
  std::memcpy(bins.data(),data,sizeof(bins));
  SDL_UnmapGPUTransferBuffer(gpu_->Device(),e.readback[slot]);
  e.measured=AutoExposure::Measure(bins,e.target) || e.measured;
}

// The gain for this frame. Off forgets the last level's brightness.
float Renderer::ExposureGain(const RenderSettings& rs,const Daylight& day,bool live)
{
  auto& e=exposure_;
  const auto now=Clock::Ns();
  const float seconds=e.last ? float(double(now-e.last)*1e-9) : 0.f;
  e.last=now;
  if (!live) return 1;
  if (!rs.autoExposure) {
    e.adapted={};
    e.measured=false;
    return 1;
  }
  if (!day.air) {
    if (e.measured) e.adapted.Adapt(e.target,rs.autoExposureRange,seconds);
    return e.adapted.Gain();
  }
  // Under the atmosphere the light of the day is known, and the camera is set by it like by a meter held
  // into the light: snow stays white and dark rock dark, whatever fills the picture. Only a picture that
  // is much darker than that, a cave or a room, opens the camera further.
  if (e.measured) e.adapted.Adapt(AutoExposure::Open(e.target,std::log2(std::max(rs.exposure*day.exposure,1e-6f))),rs.autoExposureRange,seconds);
  return day.exposure*e.adapted.Gain();
}

bool Renderer::MeasureExposure(SDL_GPUCommandBuffer* cmd,const SDL_GPUViewport& view,int slot)
{
  if (!InitExposure()) return true;
  auto& e=exposure_;
  struct {glm::ivec4 rect; glm::vec4 range;} u;
  u.rect={int(view.x),int(view.y),int(view.x+view.w),int(view.y+view.h)};
  const int step=std::max(2,int(view.h)/270);
  for (int clear=1;clear>=0;--clear) {
    u.range={AutoExposure::lowest,AutoExposure::binsPerStop,float(step),float(clear)};
    SDL_GPUStorageBufferReadWriteBinding out{};
    out.buffer=e.bins;
    out.cycle=clear!=0;
    auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&out,1);
    if (!pass) return false;
    SDL_BindGPUComputePipeline(pass,e.pipeline);
    const SDL_GPUTextureSamplerBinding input{sceneColor_,depthSampler_};
    SDL_BindGPUComputeSamplers(pass,0,&input,1);
    SDL_PushGPUComputeUniformData(cmd,0,&u,sizeof(u));
    const auto groups=[&](float size) {return clear ? 1u : unsigned(int(size)/step+16)/16;};
    SDL_DispatchGPUCompute(pass,groups(view.w),groups(view.h),1);
    SDL_EndGPUComputePass(pass);
  }
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if (!copy) return false;
  const SDL_GPUBufferRegion region{e.bins,0,sizeof(AutoExposure::Bins)};
  const SDL_GPUTransferBufferLocation to{e.readback[slot],0};
  SDL_DownloadFromGPUBuffer(copy,&region,&to);
  SDL_EndGPUCopyPass(copy);
  e.pending[slot]=true;
  gpuTimers.EndPass("Auto exposure");
  return true;
}
