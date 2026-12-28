// Included by Renderer.cpp. Images made from the camera's depth before the colour
// pass, which reads them (shaders/mesh.hlsl): ambient occlusion, contact shadows
// and the filtered shadow maps of the sun and the strongest lamps.
void Renderer::ReleaseOcclusion()
{
  auto* dev=gpu_->Device();
  auto& o=occlusion_;
  for (auto* image:{&o.targets[0],&o.targets[1],&o.contact,&o.lamps,&o.lampsHalf,&o.sun,&o.sunHalf})
    if (image->texture) SDL_ReleaseGPUTexture(dev,image->texture);
  for (auto* pipe:{o.trace,o.blur,o.march,o.filter[0],o.filter[1],o.sunFilter[0],o.sunFilter[1]}) if (pipe) SDL_ReleaseGPUGraphicsPipeline(dev,pipe);
  o={};
}

// Scale is scene pixels per ambient occlusion texel. Clears what this frame
// cannot have. The first frame has none of it, for the reason in DepthMaps().
void Renderer::PrepareOcclusion(int& scale,bool& contact,int& lamps,bool& sun,glm::ivec2 scene)
{
  auto& o=occlusion_;
  auto* dev=gpu_->Device();
  constexpr auto format=SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,contactFormat=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
    sunFormat=SDL_GPU_TEXTUREFORMAT_R8G8_UNORM;
  constexpr SDL_GPUTextureUsageFlags usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  if (!o.attempted && (scale || contact || lamps || sun)) {
    o.attempted=true;
    auto* vs=gpu_->LoadShader("post",SDL_GPU_SHADERSTAGE_VERTEX,{});
    auto make=[&](const char* name,SDL_GPUTextureFormat format,unsigned buffers,unsigned samplers=1) {
      auto* fs=gpu_->LoadShader(name,SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=samplers,.uniformBuffers=buffers});
      SDL_GPUGraphicsPipeline* pipe=nullptr;
      if (vs && fs) {
        const auto color=ColorTarget(format,false);
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader=vs;
        info.fragment_shader=fs;
        info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.target_info.color_target_descriptions=&color;
        info.target_info.num_color_targets=1;
        pipe=SDL_CreateGPUGraphicsPipeline(dev,&info);
      }
      if (fs) SDL_ReleaseGPUShader(dev,fs);
      return pipe;
    };
    if (SDL_GPUTextureSupportsFormat(dev,format,SDL_GPU_TEXTURETYPE_2D,usage)) {
      o.trace=make("occlusion",format,1);
      o.blur=make("occlusion_blur",format,1);
    }
    if (SDL_GPUTextureSupportsFormat(dev,contactFormat,SDL_GPU_TEXTURETYPE_2D,usage)) {
      o.march=make("occlusion_contact",contactFormat,2,3);
      o.filter[0]=make("occlusion_lamps",contactFormat,2,3);
      o.filter[1]=make("occlusion_lamps_half",contactFormat,2,2);
    }
    if (SDL_GPUTextureSupportsFormat(dev,sunFormat,SDL_GPU_TEXTURETYPE_2D,usage)) {
      o.sunFilter[0]=make("occlusion_sun",sunFormat,4,3);
      o.sunFilter[1]=make("occlusion_sun_half",sunFormat,4,2);
    }
    if (vs) SDL_ReleaseGPUShader(dev,vs);
  }
  // Each image is kept while its size is right and asked for again while it is missing.
  const glm::ivec2 none(0),half=(scene+1)/2;
  bool lacking=false;
  const auto fit=[&](Occlusion::Image& image,SDL_GPUTextureFormat kind,unsigned stride,glm::ivec2 extent,int layers=0) {
    if (image.texture && (image.size!=extent || image.layers<layers)) {
      SDL_ReleaseGPUTexture(dev,image.texture);
      image={};
    }
    if (extent==none || image.texture) return image.texture!=nullptr;
    const uint64_t bytes=(uint64_t(extent.x)*extent.y*stride*std::max(layers,1)+65535)/65536*65536;
    if (!gpu_->frame) return false;
    if (!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB)) {
      lacking=true;
      return false;
    }
    if (!gpu_->memory.Allow(bytes)) return false;
    SDL_GPUTextureCreateInfo info{};
    info.type=layers ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D;
    info.usage=usage;
    info.format=kind;
    info.width=extent.x;
    info.height=extent.y;
    info.layer_count_or_depth=Uint32(std::max(layers,1));
    info.num_levels=1;
    image={SDL_CreateGPUTexture(dev,&info),extent,layers};
    return image.texture!=nullptr;
  };
  const glm::ivec2 shaded=scale && o.trace && o.blur ? (scene+scale-1)/scale : none;
  for (auto& target:o.targets) if (!fit(target,format,4,shaded)) scale=0;
  contact=fit(o.contact,contactFormat,4,contact && o.march ? scene : none);
  if (!fit(o.lamps,contactFormat,4,lamps && o.filter[0] ? scene : none,lamps)) lamps=0;
  sun=fit(o.sun,sunFormat,2,sun && o.sunFilter[0] ? scene : none);
  // Without these every pixel is filtered.
  fit(o.lampsHalf,contactFormat,4,lamps && o.filter[1] ? half : none);
  fit(o.sunHalf,sunFormat,2,sun && o.sunFilter[1] ? half : none);
  if (lacking && !o.told) SDL_Log("Some images for shadows or ambient occlusion do not fit. GPU memory is short.");
  o.told=lacking;
}

// The first block of shaders/occlusion.hlsli. Clip xy = scale*view xy + offset,
// times the distance in perspective, with this frame's jitter.
struct OcclusionView {
  glm::vec4 ray,rect,tuning,options{0};
  OcclusionView(const glm::mat4& raster,const Camera& camera,const SDL_GPUViewport& view) {
    const bool flat=camera.Orthographic();
    const glm::vec2 offset=flat ? glm::vec2(-raster[3][0],raster[3][1]) : glm::vec2(raster[2][0],-raster[2][1]);
    ray={2/(view.w*raster[0][0]),2/(view.h*raster[1][1]),
         (offset.x-1-2*view.x/view.w)/raster[0][0],(offset.y-1-2*view.y/view.h)/raster[1][1]};
    rect={view.x,view.y,view.x+view.w,view.y+view.h};
    tuning={flat ? 0 : camera.nearZ,camera.farZ,0,0};
  }
};
// Its axes to the world.
static glm::mat4 OcclusionWorld(const Camera& camera)
{
  return glm::inverse(camera.View())*glm::mat4(glm::vec4(1,0,0,0),glm::vec4(0,-1,0,0),glm::vec4(0,0,-1,0),glm::vec4(0,0,0,1));
}

bool Renderer::DrawShadowImage(SDL_GPUCommandBuffer* cmd,const ShadowImage& image,const SDL_GPUViewport& view)
{
  for (int reduced=image.half ? 1 : 0;reduced>=0;--reduced) {
    SDL_GPUColorTargetInfo color{};
    color.texture=reduced ? image.half : image.target;
    color.layer_or_depth_plane=reduced ? 0 : image.layer;
    color.load_op=SDL_GPU_LOADOP_DONT_CARE;
    color.store_op=SDL_GPU_STOREOP_STORE;
    auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
    if (!pass) return false;
    const SDL_Rect area=reduced ? SDL_Rect{0,0,(int(view.w)+1)/2,(int(view.h)+1)/2} : SDL_Rect{int(view.x),int(view.y),int(view.w),int(view.h)};
    const SDL_GPUViewport port{float(area.x),float(area.y),float(area.w),float(area.h),0,1};
    SDL_SetGPUViewport(pass,&port);
    SDL_SetGPUScissor(pass,&area);
    SDL_BindGPUGraphicsPipeline(pass,image.pipes[reduced]);
    const SDL_GPUTextureSamplerBinding inputs[]={{depth_,depthSampler_},{image.maps,depthSampler_},{image.half ? image.half : localAtlas_,depthSampler_}};
    SDL_BindGPUFragmentSamplers(pass,0,inputs,reduced ? 2 : 3);
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
    SDL_EndGPURenderPass(pass);
  }
  return true;
}

// Filters the sun's shadow maps for every opaque pixel.
bool Renderer::RunSunMask(SDL_GPUCommandBuffer* cmd,const FrameUniforms& fu,const SunCover& cover,const Camera& camera,const glm::mat4& raster,
                          const SDL_GPUViewport& view)
{
  auto* half=driven.options.halfLamps ? occlusion_.sunHalf.texture : nullptr;
  const OcclusionView u(raster,camera,view);
  const struct {glm::mat4 world; glm::vec4 settings;} sun{OcclusionWorld(camera),{0,driven.options.fastPCSS ? 1.f : 0.f,half ? 1.f : 0.f,.004f}};
  SDL_PushGPUFragmentUniformData(cmd,0,&u,sizeof(u));
  SDL_PushGPUFragmentUniformData(cmd,1,&sun,sizeof(sun));
  SDL_PushGPUFragmentUniformData(cmd,2,&fu,sizeof(fu));
  SDL_PushGPUFragmentUniformData(cmd,3,cover.ground,sizeof(cover.ground));
  const bool drawn=DrawShadowImage(cmd,{occlusion_.sunFilter,occlusion_.sun.texture,half,sun_.map},view);
  gpuTimers.EndPass("Sun filter");
  return drawn;
}

// Filters the shadow maps of the strongest lamps for every opaque pixel. Lamps
// are indices into the light list, one per colour channel and layer.
bool Renderer::RunLampMask(SDL_GPUCommandBuffer* cmd,const LightBudget::Masked& layers,std::span<const GpuLight> lights,const LocalShadows& local,
                           const Camera& camera,const glm::mat4& raster,const SDL_GPUViewport& view)
{
  const OcclusionView u(raster,camera,view);
  struct Mask {
    glm::mat4 world;
    glm::vec4 settings;
    GpuLight lamps[4];
    glm::mat4 faces[24];
    glm::vec4 tiles[24];
    glm::vec4 atlas;
  };
  static_assert(sizeof(Mask)<=uniformSlotBytes);
  const glm::mat4 world=OcclusionWorld(camera);
  auto* half=driven.options.halfLamps ? occlusion_.lampsHalf.texture : nullptr;
  for (int layer=0;layer<occlusion_.lamps.layers && layers[size_t(layer)].x>=0;++layer) {
    const auto chosen=layers[size_t(layer)];
    Mask mask{world};
    int count=0;
    for (;count<4 && chosen[count]>=0;++count) {
      auto& lamp=mask.lamps[count]=lights[size_t(chosen[count])];
      const size_t first=size_t(lamp.extra.y)-1;
      for (size_t k=0,faces=lamp.direction.w<-1 ? 6 : 1;k<faces;++k) {
        mask.faces[count*6+k]=local.faces[first+k].projection;
        mask.tiles[count*6+k]=local.faces[first+k].tile;
      }
      lamp.extra.y=float(count*6+1);
      lamp.extra.z=std::abs(lamp.extra.z); // its sign asks for relief shadows
    }
    mask.settings={float(count),driven.options.fastPCSS ? 1.f : 0.f,half ? 1.f : 0.f,.004f};
    mask.atlas=glm::vec4(1.f/glm::vec2(LocalShadows::Size(local.cells)),driven.copyError,driven.ClusterPixels());
    SDL_PushGPUFragmentUniformData(cmd,0,&u,sizeof(u));
    SDL_PushGPUFragmentUniformData(cmd,1,&mask,sizeof(mask));
    if (!DrawShadowImage(cmd,{occlusion_.filter,occlusion_.lamps.texture,half,localAtlas_,Uint32(layer)},view)) return false;
  }
  gpuTimers.EndPass("Lamp shadows");
  return true;
}

// "sunImage" and "masked" tell which shadows are filtered already.
bool Renderer::RunOcclusion(SDL_GPUCommandBuffer* cmd,int scale,bool contact,bool sunContact,const LightBudget::Contacts& lamps,
                            bool sunImage,const LightBudget::Masked& masked,std::span<const GpuLight> lights,const RenderSettings& rs,
                            const Camera& camera,const glm::mat4& raster,const SDL_GPUViewport& view)
{
  auto& o=occlusion_;
  OcclusionView u(raster,camera,view);
  const float radius=std::clamp(rs.occlusionRadius,.05f,10.f);
  u.tuning.z=radius;
  u.tuning.w=std::clamp(rs.occlusionStrength,0.f,4.f);
  // A temporal mode averages other rotations every frame.
  u.options={float(scale),.35f*radius,raster[1][1]*view.h*.5f,stats_.antialias>=RenderQuality::SmaaT2x ? float(smaa_.frame%16) : 0.f};
  const glm::mat4 eye=camera.View();
  const glm::vec3 sun=glm::mat3(eye)*SunDirection(rs.sun);
  const float length=std::clamp(rs.contactShadowLength,.02f,2.f);
  struct {
    glm::vec4 sun,depth,lamps[3],cones[3];
    glm::ivec4 images;
  } march{{sun.x,-sun.y,-sun.z,sunContact ? length : 0.f},{.5f*length,1/u.options.z,length,0},{},{},{sunImage ? 0 : -1,-1,-1,-1}};
  for (int i=0;i<lamps.lamps.w;++i) {
    const auto& lamp=lights[size_t(lamps.lamps[i])];
    const auto at=eye*glm::vec4(glm::vec3(lamp.positionRange),1),way=eye*glm::vec4(glm::vec3(lamp.direction),0);
    march.lamps[i]={at.x,-at.y,-at.z,lamp.positionRange.w};
    march.cones[i]={way.x,-way.y,-way.z,lamp.direction.w};
    march.images[i+1]=LightBudget::Channel(masked,lamps.lamps[i]);
  }
  auto draw=[&](const Occlusion::Image& target,SDL_GPUGraphicsPipeline* pipe,SDL_GPUTexture* source,int scale) {
    const int x=int(view.x)/scale,y=int(view.y)/scale;
    const SDL_GPUViewport port{float(x),float(y),float((int(u.rect.z)-1)/scale+1-x),float((int(u.rect.w)-1)/scale+1-y),0,1};
    const SDL_Rect scissor{x,y,int(port.w),int(port.h)};
    SDL_GPUColorTargetInfo color{};
    color.texture=target.texture;
    color.load_op=SDL_GPU_LOADOP_DONT_CARE;
    color.store_op=SDL_GPU_STOREOP_STORE;
    auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
    if (!pass) return false;
    SDL_SetGPUViewport(pass,&port);
    SDL_SetGPUScissor(pass,&scissor);
    SDL_BindGPUGraphicsPipeline(pass,pipe);
    // Without images the march gets textures of the same shape to bind.
    const SDL_GPUTextureSamplerBinding inputs[]={{source,depthSampler_},{sunImage ? o.sun.texture : localAtlas_,depthSampler_},
      {masked[0].x>=0 ? o.lamps.texture : sun_.map,depthSampler_}};
    SDL_BindGPUFragmentSamplers(pass,0,inputs,pipe==o.march ? 3 : 1);
    SDL_PushGPUFragmentUniformData(cmd,0,&u,sizeof(u));
    if (pipe==o.march) SDL_PushGPUFragmentUniformData(cmd,1,&march,sizeof(march));
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
    SDL_EndGPURenderPass(pass);
    return true;
  };
  if (scale) {
    if (!draw(o.targets[0],o.trace,depth_,scale) || !draw(o.targets[1],o.blur,o.targets[0].texture,scale)) return false;
    gpuTimers.EndPass("Ambient occlusion");
  }
  if (contact) {
    if (!draw(o.contact,o.march,depth_,1)) return false;
    gpuTimers.EndPass("Contact shadows");
  }
  return true;
}
