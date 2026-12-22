// The requested fog ratio never changes with the viewport. At 1080p all
// three screen images plus the froxel path for glass still fit in 36 MiB.
static_assert(RenderQuality::ScreenBytes(960,540)+12*MemoryBudget::MiB<=36*MemoryBudget::MiB);

void Renderer::ReleaseScreenFog() {
  for (auto* image:{screenRaw_,screenHistory_[0],screenHistory_[1]})
    if (image) SDL_ReleaseGPUTexture(gpu_->Device(),image);
  screenRaw_=screenHistory_[0]=screenHistory_[1]=nullptr;
  screenCapacity_={};
  fogResult_=nullptr;
  fogValid_=false;
}

bool Renderer::PrepareScreenFog(glm::ivec2 rays) {
  auto* dev=gpu_->Device();
  auto& budget=gpu_->memory;
  const auto full=quality.ScreenSize(depthW_,depthH_);
  const bool fits=screenRaw_ && glm::all(glm::lessThanEqual(rays,screenCapacity_));
  const auto size=RenderQuality::ScreenCapacity(rays,full,screenCapacity_,budget.Available(),
      fogTexture_!=nullptr,[&](uint64_t charge){return budget.FitsOptional(charge);});
  if (size.x==0) {
    // Discard an undersized grid so a subsequent memory sample can
    // allow the requested size without holding both allocations.
    if (screenRaw_) ReleaseScreenFog();
    stats_.screenFogWarning=budget.Available() ?
        "Screen fog exceeds the GPU memory budget. Lower High fog scale or select FSR 1." :
        "GPU memory information unavailable. Using grid fog for this resolution.";
    return false;
  }
  if (fits && size==screenCapacity_) return true;
  SDL_GPUTextureCreateInfo desc{};
  desc.type=SDL_GPU_TEXTURETYPE_3D;
  desc.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
  desc.usage=SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  desc.width=size.x;
  desc.height=size.y;
  desc.layer_count_or_depth=2;
  desc.num_levels=1;
  if (!SDL_GPUTextureSupportsFormat(dev,desc.format,desc.type,desc.usage)) {
    stats_.screenFogWarning="Screen fog texture format unavailable.";
    return false;
  }
  if (!budget.Allow(RenderQuality::ScreenBytes(size.x,size.y))) return false;
  SDL_GPUTexture* next[3]{};
  for (auto& image:next) {
    image=SDL_CreateGPUTexture(dev,&desc);
    if (!image) {
      for (auto* allocated:next) if (allocated) SDL_ReleaseGPUTexture(dev,allocated);
      if (fits) return true;
      stats_.screenFogWarning="Screen fog allocation failed. Lower High fog scale or select FSR 1.";
      return false;
    }
  }
  ReleaseScreenFog();
  screenRaw_=next[0];
  screenHistory_[0]=next[1];
  screenHistory_[1]=next[2];
  screenCapacity_=size;
  return true;
}

// History is lit density, never accumulated camera rays.
bool Renderer::FogPass(SDL_GPUCommandBuffer* cmd,FrameUniforms& fu,const RenderSettings& rs,
                       const ActiveFogZones& activeZones,const LocalProjections& projections,const SunCover& cover,
                       const std::vector<GpuLight>& lights)
{
  const bool hadHistory=fogValid_;
  fogValid_=false;
  fogDispatched=false;
  if (!quality.volumetricFog || !rs.volumetricFog || fu.shadow.w>0 || fu.skyParams.z>0) return true;
  struct Zone {
    glm::mat4 inverseBox;
    glm::vec4 tintDensity,profile,wind;
  };
  struct Medium {
    glm::vec4 settings{};
    Zone zones[FogZone::limit]{};
    FogFloor lowerFloors[2]{};
    glm::mat4 previousVP;
    glm::vec4 previousEye,temporal,enclosure,region;
  } medium{};
  static_assert(FogZone::limit==4 && sizeof(Zone)==112 && offsetof(Medium,previousVP)==2512 && sizeof(Medium)==2640);
  static_assert(sizeof(Medium)<=uniformSlotBytes);
  const int count=activeZones.count;
  if (!count && !(fu.fog.a>0)) { screenFogActive=false; return true; }
  for (int slot=0;slot<count;++slot) {
    const size_t i=activeZones.indices[slot];
    const auto& z=rs.fogZones[i];
    auto& packed=medium.zones[slot];
    auto transform=FogTransform(z.transform);
    auto model=ToMatrix(transform);
    packed.inverseBox=glm::inverse(model);
    packed.tintDensity=glm::vec4(glm::clamp(z.tint.rgb,0.f,8.f),std::clamp(z.density,0.f,20.f));
    packed.profile={std::clamp(z.feather,.001f,.5f),
      z.followFloor ? transform.scale.y/std::clamp(z.height,.01f,500.f) : 0.f,
      std::clamp(z.noise,0.f,1.f),std::clamp(z.frequency,.001f,20.f)};
    packed.wind=glm::vec4(glm::clamp(z.wind,-100.f,100.f),0);
    const auto& entry=fogFloors.entries[i];
    if (z.followFloor && entry.model==model && entry.id==z.id) {
      if (slot<2) medium.lowerFloors[slot]=entry.floor;
      else fu.upperFloors[slot-2]=entry.floor;
    }
  }
  constexpr int width=120,height=68,depth=64;
  constexpr uint64_t bytesRequired=3ull*8*width*height*depth;
  static_assert(bytesRequired<=12ull*1024*1024);
  // High packs radiance/transmittance and distance into two slices of a
  // 3D texture so both quality levels use the same fragment sampler.
  const bool high=screenFogActive;
  auto& inject=high ? screenMarch_ : fogPipeline_;
  auto& integrate=high ? screenResolve_ : fogIntegrate_;
  auto& scratch=high ? screenRaw_ : fogTexture_;
  auto& history=high ? screenHistory_ : fogHistory_;
  if (!inject && !fogUnsupported_) {
    auto* device=gpu_->Device();
    SDL_GPUTextureCreateInfo desc{};
    desc.type=SDL_GPU_TEXTURETYPE_3D;
    desc.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    desc.usage=SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    desc.width=width;
    desc.height=height;
    desc.layer_count_or_depth=depth;
    desc.num_levels=1;
    if (!SDL_GPUTextureSupportsFormat(device,desc.format,desc.type,desc.usage)) {
      fogUnsupported_=true;
      SDL_Log("Volumetric fog unavailable. Using analytic height fog.");
      return true;
    }
    if (!high) {
      // Both ordinary fog and glass use this optional grid. The screen
      // path can already have been declined for lack of headroom.
      auto& budget=gpu_->memory;
      if (budget.Available() && !budget.FitsOptional(bytesRequired+8*MemoryBudget::MiB)) {
        stats_.screenFogWarning=screenRaw_ && rs.screenSpaceFog && !stats_.screenFogWarning ?
            "Glass uses basic haze. Low GPU memory." : "Using basic haze. Low GPU memory.";
        return true;
      }
      if (!budget.Allow(bytesRequired)) return false;
      SDL_GPUTexture* images[3]{};
      for (auto& image:images) {
        image=SDL_CreateGPUTexture(device,&desc);
        if (!image) {
          for (auto* t:images) if (t) SDL_ReleaseGPUTexture(device,t);
          stats_.screenFogWarning="Fog grid allocation failed. Using basic haze.";
          return true;
        }
      }
      scratch=images[0];
      history[0]=images[1];
      history[1]=images[2];
    }
    auto pipeline=[&](const char* file,uint32_t samplers,uint32_t slots)->SDL_GPUComputePipeline* {
      if (samplers>16 || slots>4) return nullptr;
      auto bytes=ReadBinaryFile(std::string(SDL_GetBasePath())+"shaders/"+file);
      if (!bytes || bytes->empty()) return nullptr;
      SDL_GPUComputePipelineCreateInfo info{};
      info.code_size=static_cast<uint32_t>(bytes->size());
      info.code=bytes->data();
      info.entrypoint="CSMain";
      info.format=SDL_GPU_SHADERFORMAT_SPIRV;
      info.num_samplers=samplers;
      info.num_readonly_storage_buffers=slots==4 ? 1 : 0;
      info.num_readwrite_storage_textures=1;
      info.num_uniform_buffers=slots;
      info.threadcount_x=info.threadcount_y=8;
      info.threadcount_z=1;
      return SDL_CreateGPUComputePipeline(device,&info);
    };
    inject=high ? pipeline("fog_march.comp.spv",6,4) : pipeline("fog.comp.spv",6,4);
    if (!inject) return false;
    integrate=high ? pipeline("fog_resolve.comp.spv",2,2) : pipeline("fog_integrate.comp.spv",1,1);
    if (!integrate) return false;
  }
  if (fogUnsupported_) return true;
  if (!scratch || !integrate || !history[0] || !history[1]) return false;
  const float reach=std::clamp(rs.fogReach,2.f,150.f);
  fu.fogVolume.x=reach;
  // March, resolve, history and final shading use the same footprint.
  const auto rays=quality.ScreenSize(int(std::round(1.f/fu.fogViewport.z)),
                                     int(std::round(1.f/fu.fogViewport.w)));
  fu.fogVolume.w=high ? float(quality.divisor) : 0.f;
  medium.region=glm::vec4(panesThisFrame_.Rect());
  medium.enclosure.y=float(quality.maxSteps);
  fu.fogVolume.y=float(std::clamp(fogView,0,6));
  fu.fogVolume.z=fogCheckDistance;
  int used=0;
  for (const auto& l:lights) if (l.extra.y!=0 && l.colorIntensity.w>0) ++used;
  fu.fogTuning={float(std::clamp(rs.fogSteps,4,64)),rs.adaptiveFog ? 1.f : 0.f,
                rs.normalizedFog ? .0795774715f : 1.f,std::clamp(rs.fogHistoryWeight,0.f,.95f)};
  medium.enclosure.x=sealedView_ ? 1.f : 0.f;
  medium.settings={float(count),float(used),sealedView_ ? 0.f : std::clamp(rs.sunShafts,0.f,5.f),1.f};
  // Invalidate on edits. Moving lights instead get a reactive blend in the shader.
  uint64_t signature=14695981039346656037ull;
  auto include=[&](const auto& value) {
    const auto* data=reinterpret_cast<const unsigned char*>(&value);
    for (size_t i=0;i<sizeof(value);++i) signature=(signature^data[i])*1099511628211ull;
  };
  include(fu.fogVolume.y); include(fu.fogVolume.w); include(medium.region);
  include(medium.enclosure); include(cover.ground);
  include(fu.fog); include(fu.fogHeight); include(fu.fogViewport);
  include(fu.sunDir); include(fu.sunColor); include(fu.shadow.x); include(fu.params.y);
  include(fu.skyVolumeMin); include(fu.skyParams.x);
  include(fu.fogTuning); include(high); include(reach); include(medium.settings); include(medium.zones);
  include(rs.flashlightShafts); include(rs.localShafts);
  include(rs.fogSunAnisotropy); include(rs.fogLampAnisotropy);
  include(fu.transmit); include(fu.nearParams); include(fu.coverGrid); include(fu.coverOpenings);
  const auto settingsSignature=signature;
  for (const auto& lamp:lights) include(lamp);
  medium.settings.w=signature!=fogLampSignature_ ? 1.f : 0.f;
  const glm::vec4 centre=fu.invViewProj*glm::vec4(0,0,.5f,1);
  const glm::vec3 forward=glm::normalize(glm::vec3(centre)/centre.w-glm::vec3(fu.cameraPos));
  const float elapsed=fu.cameraPos.w-fogPreviousEye_.w;
  const bool reuse=hadHistory && fogView<4 && settingsSignature==fogSignature_ &&
    elapsed>=0 && elapsed<.25f && glm::dot(forward,fogPreviousForward_)>.9f &&
    glm::length(glm::vec3(fu.cameraPos-fogPreviousEye_))<2.f;
  medium.previousVP=fogPreviousVP_;
  medium.previousEye=fogPreviousEye_;
  medium.temporal={float(fogFrame_%64),reuse ? 1.f : 0.f,
    std::clamp(rs.fogSunAnisotropy,0.f,.85f),std::clamp(rs.fogLampAnisotropy,0.f,.85f)};
  auto* current=history[fogFrame_%2];
  fogResult_=high ? current : scratch;
  if (high) stats_.screenRays=rays;
  const int nx=high ? rays.x : int(medium.region.z-medium.region.x);
  const int ny=high ? rays.y : int(medium.region.w-medium.region.y);
  if (nx<1 || ny<1 || nx>(high ? screenCapacity_.x : width) || ny>(high ? screenCapacity_.y : height)) return false;
  auto* previous=reuse ? history[1-fogFrame_%2] : skyTexture_;
  SDL_GPUStorageTextureReadWriteBinding output{};
  output.texture=high || fogView==6 ? scratch : current;
  auto* pass=SDL_BeginGPUComputePass(cmd,&output,1,nullptr,0);
  if (!pass) return false;
  SDL_BindGPUComputePipeline(pass,inject);
  const SDL_GPUTextureSamplerBinding maps[]={{shadowMap_,depthSampler_},{localAtlas_,depthSampler_},
    {high ? depth_ : previous,high ? depthSampler_ : skySampler_},{skyTexture_,skySampler_},
    {fu.nearParams.x>0 ? nearMap_ : shadowMap_,depthSampler_},
    {fu.transmit.x>0 ? transmission_ : shadowMap_,depthSampler_}};
  SDL_BindGPUComputeSamplers(pass,0,maps,6);
  SDL_BindGPUComputeStorageBuffers(pass,0,&fogLightsBuffer_,1);
  SDL_PushGPUComputeUniformData(cmd,0,&fu,sizeof(fu));
  SDL_PushGPUComputeUniformData(cmd,1,projections.data(),sizeof(projections));
  SDL_PushGPUComputeUniformData(cmd,2,&medium,sizeof(medium));
  SDL_PushGPUComputeUniformData(cmd,3,cover.ground,sizeof(cover.ground));
  SDL_DispatchGPUCompute(pass,(nx+7)/8,(ny+7)/8,high ? 1 : depth);
  SDL_EndGPUComputePass(pass);
  gpuTimers.EndPass(high ? "Fog march" : "Fog lighting");
  // Shadow parity reads raw depth at slice zero, bypassing integration.
  if (fogView!=6) {
    output.texture=high ? current : scratch;
    pass=SDL_BeginGPUComputePass(cmd,&output,1,nullptr,0);
    if (!pass) return false;
    SDL_BindGPUComputePipeline(pass,integrate);
    if (high) {
      const SDL_GPUTextureSamplerBinding maps[]={{scratch,depthSampler_},{previous,skySampler_}};
      SDL_BindGPUComputeSamplers(pass,0,maps,2);
      SDL_PushGPUComputeUniformData(cmd,0,&fu,sizeof(fu));
      struct Resolve { glm::mat4 vp; glm::vec4 eye,params; };
      const Resolve resolve{fogPreviousVP_,fogPreviousEye_,{medium.temporal.y,medium.settings.w,0,0}};
      SDL_PushGPUComputeUniformData(cmd,1,&resolve,sizeof(resolve));
    } else {
      const SDL_GPUTextureSamplerBinding cells{current,depthSampler_};
      SDL_BindGPUComputeSamplers(pass,0,&cells,1);
      const glm::vec4 integration[]={fu.fogVolume,medium.region};
      SDL_PushGPUComputeUniformData(cmd,0,integration,sizeof(integration));
    }
    SDL_DispatchGPUCompute(pass,(nx+7)/8,(ny+7)/8,1);
    SDL_EndGPUComputePass(pass);
    gpuTimers.EndPass(high ? "Fog resolve" : "Fog integrate");
    fogPreviousVP_=fu.viewProj;
    fogPreviousEye_=fu.cameraPos;
    fogPreviousForward_=forward;
    fogSignature_=settingsSignature;
    fogLampSignature_=signature;
    fogValid_=fogView<4;
    ++fogFrame_;
  }
  fogDispatched=true;
  fogSunActive=fu.shadow.x>.5f && medium.settings.z>0;
  fogLampCount=used;
  fogZoneCount=count;
  return true;
}
