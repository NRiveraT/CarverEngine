// Included by Renderer.cpp. Ambient occlusion and contact shadows from the
// camera's depth, before the colour pass, which reads both (shaders/mesh.hlsl).
void Renderer::ReleaseOcclusion(bool all)
{
  auto* dev=gpu_->Device();
  for (auto* texture:{&occlusion_.targets[0],&occlusion_.targets[1],&occlusion_.contact}) {
    if (*texture) SDL_ReleaseGPUTexture(dev,*texture);
    *texture=nullptr;
  }
  occlusion_.size=occlusion_.contactSize={};
  if (!all) return;
  for (auto* pipe:{occlusion_.trace,occlusion_.blur,occlusion_.march}) if (pipe) SDL_ReleaseGPUGraphicsPipeline(dev,pipe);
  occlusion_={};
}

// Scale is scene pixels per ambient occlusion texel. Clears what this frame
// cannot have.
void Renderer::PrepareOcclusion(int& scale,bool& contact,glm::ivec2 scene)
{
  auto& o=occlusion_;
  const glm::ivec2 size=scale ? (scene+scale-1)/scale : glm::ivec2(0),full=contact ? scene : glm::ivec2(0);
  if (o.size!=size || o.contactSize!=full) ReleaseOcclusion(false);
  if (!scale && !contact) return;
  auto* dev=gpu_->Device();
  constexpr auto format=SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,contactFormat=SDL_GPU_TEXTUREFORMAT_R8_UNORM;
  constexpr SDL_GPUTextureUsageFlags usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
  if (!o.attempted) {
    o.attempted=true;
    auto* vs=gpu_->LoadShader("post",SDL_GPU_SHADERSTAGE_VERTEX,{});
    auto make=[&](const char* name,SDL_GPUTextureFormat format,unsigned buffers) {
      auto* fs=gpu_->LoadShader(name,SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=1,.uniformBuffers=buffers});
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
    if (SDL_GPUTextureSupportsFormat(dev,contactFormat,SDL_GPU_TEXTURETYPE_2D,usage)) o.march=make("occlusion_contact",contactFormat,2);
    if (vs) SDL_ReleaseGPUShader(dev,vs);
  }
  auto create=[&](SDL_GPUTexture*& texture,SDL_GPUTextureFormat kind,unsigned stride,glm::ivec2 extent) {
    if (texture) return true;
    const uint64_t bytes=(uint64_t(extent.x)*extent.y*stride+65535)/65536*65536;
    if (!gpu_->memory.FitsOptional(bytes+8*MemoryBudget::MiB) || !gpu_->memory.Allow(bytes)) return false;
    SDL_GPUTextureCreateInfo info{};
    info.type=SDL_GPU_TEXTURETYPE_2D;
    info.usage=usage;
    info.format=kind;
    info.width=extent.x;
    info.height=extent.y;
    info.layer_count_or_depth=info.num_levels=1;
    texture=SDL_CreateGPUTexture(dev,&info);
    return texture!=nullptr;
  };
  if (scale) {
    if (o.trace && o.blur && create(o.targets[0],format,4,size) && create(o.targets[1],format,4,size)) o.size=size;
    else scale=0;
  }
  if (contact) {
    contact=o.march && create(o.contact,contactFormat,1,full);
    if (contact) o.contactSize=full;
  }
}

bool Renderer::RunOcclusion(SDL_GPUCommandBuffer* cmd,int scale,bool contact,const RenderSettings& rs,const Camera& camera,
                            const glm::mat4& raster,const SDL_GPUViewport& view)
{
  auto& o=occlusion_;
  const glm::vec4 rect(view.x,view.y,view.x+view.w,view.y+view.h);
  struct {glm::vec4 ray,rect,tuning,options;} u;
  // The projection with this frame's jitter: clip xy = scale*view xy + offset*distance.
  u.ray={2/(view.w*raster[0][0]),2/(view.h*raster[1][1]),
         (raster[2][0]-1-2*view.x/view.w)/raster[0][0],(-raster[2][1]-1-2*view.y/view.h)/raster[1][1]};
  u.rect=rect;
  const float radius=std::clamp(rs.occlusionRadius,.05f,10.f);
  u.tuning={camera.nearZ,camera.farZ,radius,std::clamp(rs.occlusionStrength,0.f,4.f)};
  // A temporal mode averages other rotations every frame.
  u.options={float(scale),.35f*radius,raster[1][1]*view.h*.5f,stats_.antialias>=RenderQuality::SmaaT2x ? float(smaa_.frame%16) : 0.f};
  const glm::mat4 eye=camera.View();
  const glm::vec3 sun=glm::mat3(eye)*SunDirection(rs.sun);
  const float length=std::clamp(rs.contactShadowLength,.02f,2.f);
  const glm::vec4 march[]={{sun.x,-sun.y,-sun.z,length},{.5f*length,1/u.options.z,0,0}};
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
