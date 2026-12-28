// Included by Renderer.cpp. The atmosphere: sky, haze and the light of the sky (shaders/air.hlsl).

// Clouds and air share one texture, because the surface shaders have no slot for another (air.hlsli).
bool Renderer::PrepareAirField()
{
  if(cloudField_) return true;
  auto* device=gpu_->Device();
  SDL_GPUTextureCreateInfo info{};
  info.type=SDL_GPU_TEXTURETYPE_3D;
  info.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
  info.usage=SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width=air::AirFieldWide;
  info.height=air::AirFieldHigh;
  info.layer_count_or_depth=air::AirLayers;
  info.num_levels=1;
  if(!SDL_GPUTextureSupportsFormat(device,info.format,info.type,info.usage)) return false;
  if(!gpu_->memory.Allow(8ull*info.width*info.height*info.layer_count_or_depth)) return false;
  cloudField_=SDL_CreateGPUTexture(device,&info);
  return cloudField_!=nullptr;
}

void Renderer::ReleaseAir()
{
  auto* device=gpu_->Device();
  if(air_.pipeline) SDL_ReleaseGPUComputePipeline(device,air_.pipeline);
  if(air_.tables) SDL_ReleaseGPUTexture(device,air_.tables);
  air_={};
}

// The two tables of this air, one above the other.
bool Renderer::UploadAir(SDL_GPUCommandBuffer* cmd,const std::shared_ptr<const AirTables>& tables)
{
  if(air_.uploaded==tables) return true;
  constexpr uint32_t wide=air::AirThroughWide,high=air::AirThroughHigh+air::AirManySide,bytes=8*wide*high;
  auto* device=gpu_->Device();
  if(!air_.tables) {
    SDL_GPUTextureCreateInfo info{};
    info.type=SDL_GPU_TEXTURETYPE_2D;
    info.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    info.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width=wide;
    info.height=high;
    info.layer_count_or_depth=info.num_levels=1;
    if(!gpu_->memory.Allow(bytes)) return false;
    air_.tables=SDL_CreateGPUTexture(device,&info);
    if(!air_.tables) return false;
  }
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size=bytes;
  auto* staging=SDL_CreateGPUTransferBuffer(device,&info);
  auto* texels=staging ? static_cast<uint64_t*>(SDL_MapGPUTransferBuffer(device,staging,false)) : nullptr;
  if(!texels) {
    if(staging) SDL_ReleaseGPUTransferBuffer(device,staging);
    return false;
  }
  std::fill_n(texels,size_t(wide)*high,0ull);
  for(size_t i=0;i<tables->through.size();++i) texels[i]=glm::packHalf4x16(tables->through[i]);
  for(size_t y=0;y<air::AirManySide;++y) for(size_t x=0;x<air::AirManySide;++x)
    texels[(y+air::AirThroughHigh)*wide+x]=glm::packHalf4x16(tables->many[y*air::AirManySide+x]);
  SDL_UnmapGPUTransferBuffer(device,staging);
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if(copy) {
    const SDL_GPUTextureTransferInfo from{staging,0,0,0};
    SDL_GPUTextureRegion to{};
    to.texture=air_.tables;
    to.w=wide;
    to.h=high;
    to.d=1;
    SDL_UploadToGPUTexture(copy,&from,&to,true);
    SDL_EndGPUCopyPass(copy);
    air_.uploaded=tables;
  }
  SDL_ReleaseGPUTransferBuffer(device,staging);
  return copy!=nullptr;
}

// Whatever stops it leaves the plain gradient of the same colours, which the frame uniforms still hold.
bool Renderer::AirPass(SDL_GPUCommandBuffer* cmd,const FrameUniforms& frame,const Daylight& day)
{
  if(air_.failed || !PrepareAirField()) return false;
  auto* device=gpu_->Device();
  if(!air_.pipeline) {
    const auto binary=ReadBinaryFile(std::string(SDL_GetBasePath())+"shaders/air.comp.spv");
    if(binary && !binary->empty()) {
      SDL_GPUComputePipelineCreateInfo info{};
      info.code_size=uint32_t(binary->size());
      info.code=binary->data();
      info.entrypoint="CSMain";
      info.format=SDL_GPU_SHADERFORMAT_SPIRV;
      info.num_samplers=1;
      info.num_readwrite_storage_textures=1;
      info.num_uniform_buffers=2;
      info.threadcount_x=info.threadcount_y=8;
      info.threadcount_z=1;
      air_.pipeline=SDL_CreateGPUComputePipeline(device,&info);
    }
    if(!air_.pipeline) {
      SDL_Log("The atmosphere is unavailable, the sky stays a gradient: %s",SDL_GetError());
      air_.failed=true;
      return false;
    }
  }
  if(!UploadAir(cmd,day.air)) return false;
  struct Params {
    air::AirShape shape;
    glm::vec4 space;
    std::array<glm::vec4,9> light;
  } params{day.air->shape,glm::vec4(day.space,day.air->shape.land.w+frame.cameraPos.y*.001f),{}};
  for(size_t i=0;i<params.light.size();++i) params.light[i]=glm::vec4(day.dome->harmonics[i],0);
  static_assert(sizeof(params)==208);
  SDL_GPUStorageTextureReadWriteBinding field{};
  field.texture=cloudField_;
  auto* pass=SDL_BeginGPUComputePass(cmd,&field,1,nullptr,0);
  if(!pass) return false;
  SDL_BindGPUComputePipeline(pass,air_.pipeline);
  const SDL_GPUTextureSamplerBinding tables{air_.tables,skySampler_};
  SDL_BindGPUComputeSamplers(pass,0,&tables,1);
  SDL_PushGPUComputeUniformData(cmd,0,&frame,sizeof(frame));
  SDL_PushGPUComputeUniformData(cmd,1,&params,sizeof(params));
  // The sky on the left, haze and light on its right.
  SDL_DispatchGPUCompute(pass,(air::AirSkyWide+air::AirTile+7)/8,(air::AirSkyHigh+7)/8,1);
  SDL_EndGPUComputePass(pass);
  return true;
}
