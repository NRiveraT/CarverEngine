// Included by Renderer.cpp. Ambient occlusion and contact shadows from the
// camera's depth, before the colour pass, which reads both (shaders/mesh.hlsl).
void Renderer::ReleaseOcclusion(bool all)
{
  auto* dev=gpu_->Device();
  for (auto* texture:{&occlusion_.targets[0],&occlusion_.targets[1],&occlusion_.contact,&occlusion_.lamps,&occlusion_.lampsHalf}) {
    if (*texture) SDL_ReleaseGPUTexture(dev,*texture);
    *texture=nullptr;
  }
  occlusion_.size=occlusion_.contactSize=occlusion_.lampSize={};
  occlusion_.lampLayers=0;
  if (!all) return;
  for (auto* pipe:{occlusion_.trace,occlusion_.blur,occlusion_.march,occlusion_.filter,occlusion_.filterHalf}) if (pipe) SDL_ReleaseGPUGraphicsPipeline(dev,pipe);
  occlusion_={};
}

// Scale is scene pixels per ambient occlusion texel. Clears what this frame
// cannot have.
void Renderer::PrepareOcclusion(int& scale,bool& contact,int& lamps,glm::ivec2 scene)
{
  auto& o=occlusion_;
  const glm::ivec2 size=scale ? (scene+scale-1)/scale : glm::ivec2(0),full=contact ? scene : glm::ivec2(0);
  const glm::ivec2 masked=lamps ? scene : glm::ivec2(0);
  if (o.size!=size || o.contactSize!=full || o.lampSize!=masked || o.lampLayers<lamps) ReleaseOcclusion(false);
  if (!scale && !contact && !lamps) return;
  auto* dev=gpu_->Device();
  constexpr auto format=SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,contactFormat=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  constexpr SDL_GPUTextureUsageFlags usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  if (!o.attempted) {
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
      o.march=make("occlusion_contact",contactFormat,2);
      o.filter=make("occlusion_lamps",contactFormat,2,3);
      o.filterHalf=make("occlusion_lamps_half",contactFormat,2,2);
    }
    if (vs) SDL_ReleaseGPUShader(dev,vs);
  }
  auto create=[&](SDL_GPUTexture*& texture,SDL_GPUTextureFormat kind,unsigned stride,glm::ivec2 extent,int layers=0) {
    if (texture) return true;
    const uint64_t bytes=(uint64_t(extent.x)*extent.y*stride*std::max(layers,1)+65535)/65536*65536;
    if (!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) return false;
    SDL_GPUTextureCreateInfo info{};
    info.type=layers ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D;
    info.usage=usage;
    info.format=kind;
    info.width=extent.x;
    info.height=extent.y;
    info.layer_count_or_depth=Uint32(std::max(layers,1));
    info.num_levels=1;
    texture=SDL_CreateGPUTexture(dev,&info);
    return texture!=nullptr;
  };
  if (scale) {
    if (o.trace && o.blur && create(o.targets[0],format,4,size) && create(o.targets[1],format,4,size)) o.size=size;
    else scale=0;
  }
  if (contact) {
    contact=o.march && create(o.contact,contactFormat,4,full);
    if (contact) o.contactSize=full;
  }
  if (lamps) {
    if (!o.filter || !create(o.lamps,contactFormat,4,masked,lamps)) lamps=0;
    else if (!o.lampLayers) {
      o.lampSize=masked;
      o.lampLayers=lamps;
      if (o.filterHalf) create(o.lampsHalf,contactFormat,4,(masked+1)/2); // without it every pixel is filtered
    }
  }
}

// Clip xy = scale*view xy + offset*distance, with this frame's jitter.
static glm::vec4 PixelRay(const glm::mat4& raster,const SDL_GPUViewport& view)
{
  return {2/(view.w*raster[0][0]),2/(view.h*raster[1][1]),
          (raster[2][0]-1-2*view.x/view.w)/raster[0][0],(-raster[2][1]-1-2*view.y/view.h)/raster[1][1]};
}

// Filters the shadow maps of the strongest lamps for every opaque pixel. Lamps
// are indices into the light list, one per colour channel and layer.
bool Renderer::RunLampMask(SDL_GPUCommandBuffer* cmd,const LightBudget::Masked& layers,std::span<const GpuLight> lights,const LocalShadows& local,
                           const Camera& camera,const glm::mat4& raster,const SDL_GPUViewport& view)
{
  const glm::vec4 rect(view.x,view.y,view.x+view.w,view.y+view.h);
  const struct {glm::vec4 ray,rect,tuning,options;} u{PixelRay(raster,view),rect,{camera.nearZ,camera.farZ,0,0},{}};
  struct Mask {
    glm::mat4 world;
    glm::vec4 settings;
    GpuLight lamps[4];
    glm::mat4 faces[24];
    glm::vec4 tiles[24];
  };
  static_assert(sizeof(Mask)<=uniformSlotBytes);
  const glm::mat4 world=glm::inverse(camera.View())*glm::mat4(glm::vec4(1,0,0,0),glm::vec4(0,-1,0,0),glm::vec4(0,0,-1,0),glm::vec4(0,0,0,1));
  for (int layer=0;layer<occlusion_.lampLayers && layers[size_t(layer)].x>=0;++layer) {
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
    const bool half=occlusion_.lampsHalf && driven.options.halfLamps;
    mask.settings={float(count),driven.options.fastPCSS ? 1.f : 0.f,half ? 1.f : 0.f,.004f};
    const auto draw=[&](bool reduced) {
      SDL_GPUColorTargetInfo color{};
      color.texture=reduced ? occlusion_.lampsHalf : occlusion_.lamps;
      color.layer_or_depth_plane=reduced ? 0 : Uint32(layer);
      color.load_op=SDL_GPU_LOADOP_DONT_CARE;
      color.store_op=SDL_GPU_STOREOP_STORE;
      auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
      if (!pass) return false;
      const SDL_Rect area=reduced ? SDL_Rect{0,0,(int(view.w)+1)/2,(int(view.h)+1)/2} : SDL_Rect{int(view.x),int(view.y),int(view.w),int(view.h)};
      const SDL_GPUViewport port{float(area.x),float(area.y),float(area.w),float(area.h),0,1};
      SDL_SetGPUViewport(pass,&port);
      SDL_SetGPUScissor(pass,&area);
      SDL_BindGPUGraphicsPipeline(pass,reduced ? occlusion_.filterHalf : occlusion_.filter);
      const SDL_GPUTextureSamplerBinding inputs[]={{depth_,depthSampler_},{localAtlas_,depthSampler_},{half ? occlusion_.lampsHalf : shadowMap_,depthSampler_}};
      SDL_BindGPUFragmentSamplers(pass,0,inputs,reduced ? 2 : 3);
      SDL_PushGPUFragmentUniformData(cmd,0,&u,sizeof(u));
      SDL_PushGPUFragmentUniformData(cmd,1,&mask,sizeof(mask));
      SDL_DrawGPUPrimitives(pass,3,1,0,0);
      SDL_EndGPURenderPass(pass);
      return true;
    };
    if ((half && !draw(true)) || !draw(false)) return false;
  }
  gpuTimers.EndPass("Lamp shadows");
  return true;
}

bool Renderer::RunOcclusion(SDL_GPUCommandBuffer* cmd,int scale,bool contact,bool sunContact,const LightBudget::Contacts& lamps,
                            std::span<const GpuLight> lights,const RenderSettings& rs,const Camera& camera,
                            const glm::mat4& raster,const SDL_GPUViewport& view)
{
  auto& o=occlusion_;
  const glm::vec4 rect(view.x,view.y,view.x+view.w,view.y+view.h);
  struct {glm::vec4 ray,rect,tuning,options;} u;
  u.ray=PixelRay(raster,view);
  u.rect=rect;
  const float radius=std::clamp(rs.occlusionRadius,.05f,10.f);
  u.tuning={camera.nearZ,camera.farZ,radius,std::clamp(rs.occlusionStrength,0.f,4.f)};
  // A temporal mode averages other rotations every frame.
  u.options={float(scale),.35f*radius,raster[1][1]*view.h*.5f,stats_.antialias>=RenderQuality::SmaaT2x ? float(smaa_.frame%16) : 0.f};
  const glm::mat4 eye=camera.View();
  const glm::vec3 sun=glm::mat3(eye)*SunDirection(rs.sun);
  const float length=std::clamp(rs.contactShadowLength,.02f,2.f);
  glm::vec4 march[5]={{sun.x,-sun.y,-sun.z,sunContact ? length : 0.f},{.5f*length,1/u.options.z,length,0}};
  for (int i=0;i<lamps.lamps.w;++i) {
    const auto& lamp=lights[size_t(lamps.lamps[i])].positionRange;
    const auto at=eye*glm::vec4(glm::vec3(lamp),1);
    march[2+i]={at.x,-at.y,-at.z,lamp.w};
  }
  auto draw=[&](SDL_GPUTexture* target,SDL_GPUGraphicsPipeline* pipe,SDL_GPUTexture* source,int scale) {
    const int x=int(view.x)/scale,y=int(view.y)/scale;
    const SDL_GPUViewport port{float(x),float(y),float((int(rect.z)-1)/scale+1-x),float((int(rect.w)-1)/scale+1-y),0,1};
    const SDL_Rect scissor{x,y,int(port.w),int(port.h)};
    SDL_GPUColorTargetInfo color{};
    color.texture=target;
    color.load_op=SDL_GPU_LOADOP_DONT_CARE;
    color.store_op=SDL_GPU_STOREOP_STORE;
    auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,nullptr);
    if (!pass) return false;
    SDL_SetGPUViewport(pass,&port);
    SDL_SetGPUScissor(pass,&scissor);
    SDL_BindGPUGraphicsPipeline(pass,pipe);
    const SDL_GPUTextureSamplerBinding input{source,depthSampler_};
    SDL_BindGPUFragmentSamplers(pass,0,&input,1);
    SDL_PushGPUFragmentUniformData(cmd,0,&u,sizeof(u));
    if (pipe==o.march) SDL_PushGPUFragmentUniformData(cmd,1,march,sizeof(march));
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
    SDL_EndGPURenderPass(pass);
    return true;
  };
  if (scale) {
    if (!draw(o.targets[0],o.trace,depth_,scale) || !draw(o.targets[1],o.blur,o.targets[0],scale)) return false;
    gpuTimers.EndPass("Ambient occlusion");
  }
  if (contact) {
    if (!draw(o.contact,o.march,depth_,1)) return false;
    gpuTimers.EndPass("Contact shadows");
  }
  return true;
}
