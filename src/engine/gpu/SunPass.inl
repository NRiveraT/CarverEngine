// Included by Renderer.cpp. The sun's shadow maps: SunLayout.h says where they
// lie, this file finds the ones a frame has to draw again, and draws coloured
// glass over them. shaders/sun_filter.hlsli reads the result.

bool Renderer::Casts(const DrawItem& i) const
{
  return i.IndexCount() && !i.wireframe && !i.unlit && i.castShadows && GlassTint(i).a>=1;
}

// Everything that decides the depth an item leaves in a map.
Renderer::ShadowKey Renderer::CasterKey(const DrawItem& i,float push) const
{
  ShadowKey key{i.mesh->shadowRevision,i.firstIndex,i.IndexCount(),i.model,i.solidBehind ? push : 0};
  key.fixed=i.staticSurface;
  if (auto it=masks_.find(&i);it!=masks_.end()) {
    const auto& p=it->second.params;
    key.coverage=p.layers.x<0 ? 1 : uploadedPages_->hashes[p.layers.x];
    for (auto b:std::bit_cast<std::array<unsigned char,sizeof(p)>>(p)) key.coverage=(key.coverage^b)*1099511628211ull;
  }
  return key;
}

// Room for this many maps. All get fewer texels where memory is short, and more once
// there is enough. There is no path with a single map over a large level: its texels
// would be metres wide.
bool Renderer::PrepareSunMaps(int layers)
{
  auto& s=sun_;
  const bool other=s.wanted!=quality.sunTexels;
  if (other || s.room<layers) {
    if (s.map) SDL_ReleaseGPUTexture(gpu_->Device(),s.map);
    s.map=nullptr;
    s.size=s.told=0;
    s.room=other ? layers : std::max(layers,s.room);
    s.wanted=quality.sunTexels;
  }
  for (const int size:std::views::reverse(RenderQuality::sunSizes)) {
    if (size<=s.size) break;
    const bool least=size==RenderQuality::sunSizes[0];
    if (size>s.wanted && !least) continue;
    auto* map=DepthMaps(sunMaps_,glm::ivec2(size),s.room,least);
    if (!map) continue;
    if (s.map) SDL_ReleaseGPUTexture(gpu_->Device(),s.map);
    s.map=map;
    s.size=size;
    s.Forget();
    break;
  }
  if (gpu_->frame && s.size<s.wanted && s.size!=s.told) {
    s.told=s.size;
    SDL_Log("The sun's shadow maps are %d texels wide, not %d. GPU memory is short.",s.size,s.wanted);
  }
  return s.map!=nullptr;
}

// "centre" is where detail matters most: the camera, or the middle of a flat view.
void Renderer::ShadowPass(SDL_GPUCommandBuffer* cmd,const RenderSettings& rs,bool debugView,const std::vector<DrawItem>& items,
                          glm::vec3 centre,FrameUniforms& fu)
{
  fu.shadow=glm::vec4(0);
  if (!rs.sunShadows || fu.sunDir.w<=0) return;
  auto& s=sun_;
  const auto axes=sun::Axes(SunDirection(rs.sun));
  const float push=std::clamp(rs.shadowPush,0.f,1.f);
  if (axes!=s.axes || push!=s.push) {
    s.casters.clear();
    s.fit={};
    s.layout={};
    s.Forget();
    s.axes=axes;
    s.push=push;
  }

  // Compare with the casters of the last frame. One that moved matters where it
  // was and where it is. If some came or went, both lists agree up to the first
  // difference and again after the last, and everything between counts as moved.
  const auto& was=s.casters;
  auto& now=s.next;
  now.clear();
  s.changes.clear();
  std::vector<const DrawItem*>& from=s.items;
  from.clear();
  for (const auto& item:items) if (Casts(item)) {
    now.push_back({CasterKey(item,1),{}});
    from.push_back(&item);
  }
  // A mesh without a revision can change unseen.
  const auto same=[&](size_t a,size_t b) {return now[a].key.revision && now[a].key==was[b].key;};
  const bool paired=now.size()==was.size();
  size_t head=0,tail=0;
  if (!paired) {
    const size_t shorter=std::min(now.size(),was.size());
    while (head<shorter && same(head,head)) ++head;
    while (tail<shorter-head && same(now.size()-1-tail,was.size()-1-tail)) ++tail;
    for (size_t i=head;i<was.size()-tail;++i) s.changes.push_back(was[i].box);
  }
  sun::Box bounds;
  for (size_t i=0;i<now.size();++i) {
    const size_t old=paired || i<head ? i : i+was.size()-now.size();
    if (paired ? same(i,i) : i<head || i>=now.size()-tail) now[i].box=was[old].box;
    else {
      TransformAabb(glm::mat4(axes)*from[i]->model,from[i]->BoundsMin(),from[i]->BoundsMax(),now[i].box.lo,now[i].box.hi);
      if (paired) s.changes.push_back(was[i].box);
      s.changes.push_back(now[i].box);
    }
    bounds.Add(now[i].box);
  }
  std::swap(s.casters,s.next);
  if (bounds.Empty()) {
    s.fit={};
    s.layout={};
    s.Forget();
    return;
  }

  s.fit=sun::Fit(s.fit,bounds);
  const float top=s.fit.hi.z,span=s.fit.hi.z-s.fit.lo.z;
  const float tangent=glm::tan(glm::radians(glm::clamp(rs.sunAngularDiameter,0.f,5.f)*.5f));
  const glm::vec3 eye=axes*centre;
  if (!PrepareSunMaps(sun::Place(s.layout,s.fit,glm::vec2(eye),tangent,quality.sunTexels).count)) return;
  s.layout=sun::Place(s.layout,s.fit,glm::vec2(eye),tangent,s.size);

  // World to metres across the light from the centre, and depth 0 at the top of
  // the level to 1 at its bottom.
  const auto row=[&](int k) {return glm::vec3(axes[0][k],axes[1][k],axes[2][k]);};
  fu.sunView=glm::transpose(glm::mat4(glm::vec4(row(0),-eye.x),glm::vec4(row(1),-eye.y),
                                      glm::vec4(-row(2)/span,top/span),glm::vec4(0,0,0,1)));
  fu.sunFilter={float(s.size),float(s.layout.count),span,tangent};
  fu.shadowMaps.x=sun::FadeStart;
  fu.shadowMaps.y=sun::FadeEnd;
  // Legacy scenes ask for tens of centimetres of bias. With receiver planes that
  // could erase an entire wall, so bound all three offsets by the texels.
  fu.shadow={1,s.layout.widest,std::clamp(rs.shadowNormalBias,0.f,.5f),debugView ? 1.f : 0.f};
  struct Draw {float push=0; int view=-1; bool rock=false,stale=false;};
  std::array<Draw,sun::Most> draws;
  const bool shell=rockFrame_.shell.Pad()>0;
  stats_.sunMaps=s.layout.count;
  stats_.sunTexels=s.size;
  for (int i=0;i<s.layout.count;++i) {
    const auto& at=s.layout.layers[size_t(i)];
    auto& kept=s.drawn[size_t(i)];
    auto& draw=draws[size_t(i)];
    const float texel=2*at.half/float(s.size);
    fu.sunLayers[i]={at.centre-glm::vec2(eye),texel,
      std::max(sunMaps_.unit*span,std::clamp(rs.shadowBias,0.f,std::min(.01f,.5f*texel)))};
    s.vp[size_t(i)]=glm::orthoRH_ZO(at.centre.x-at.half,at.centre.x+at.half,at.centre.y-at.half,at.centre.y+at.half,
                                    -top,span-top)*glm::mat4(axes);
    // Displaced rock fades out 12 m from the camera, at RockShadowState::Near.
    draw.rock=shell && s.layout.Near(i,12.1f);
    draw.push=push*std::min(texel,.02f);
    const RockShadowState ground=draw.rock ? rockFrame_ : RockShadowState{};
    draw.stale=!kept.valid || kept.at.centre!=at.centre || kept.at.half!=at.half || kept.depth!=glm::vec2(top,span) ||
               !(kept.rock==ground) || (kept.missed && kept.at.anchor!=at.anchor);
    for (const auto& change:s.changes) {
      if (at.Needs(change)) {draw.stale=true;break;}
      // Not read here while the camera stays. Once it moves away, it could be.
      if (at.Touches(change)) kept.missed=true;
    }
    if (draw.stale) kept={at,{top,span},ground,true,false};
    else kept.at=at;
  }
  // All culling first, then the maps.
  for (int i=0;i<s.layout.count;++i) if (auto& draw=draws[size_t(i)];draw.stale)
    draw.view=driven.ShadowView(cmd,s.vp[size_t(i)],float(s.size),draw.rock);
  if (driven.failed && driven.active) {submissionFailed_=true;return;}
  for (int i=0;i<s.layout.count;++i) {
    const auto& draw=draws[size_t(i)];
    if (!draw.stale) continue;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture=s.map;
    depth.layer=Uint8(i);
    depth.clear_depth=1;
    depth.load_op=SDL_GPU_LOADOP_CLEAR;
    depth.store_op=SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
    auto* pass=SDL_BeginGPURenderPass(cmd,nullptr,0,&depth);
    if (!pass) {submissionFailed_=true;return;}
    SDL_BindGPUGraphicsPipeline(pass,sunMaps_.solid);
    bool maskBound=false;
    DrawCasters(cmd,pass,items,s.vp[size_t(i)],draw.push,false,maskBound,draw.view,draw.rock);
    SDL_EndGPURenderPass(pass);
    ++stats_.sunMapsDrawn;
  }
}

// Coloured glass over the whole level and over the map around the camera, side by
// side in one image. shaders/sun_tint.hlsli reads it.
void Renderer::TransmissionPass(SDL_GPUCommandBuffer* cmd,const std::vector<DrawItem>& items,FrameUniforms& fu)
{
  std::vector<std::pair<const DrawItem*,glm::vec4>> panes;
  for (auto& item:items) if (item.IndexCount()) {
    const auto tint=GlassTint(item);
    if (item.castShadows && tint.a>0 && tint.a<1) panes.emplace_back(&item,tint);
  }
  if (panes.empty()) return;
  constexpr int size=sun::tintSize;
  if (!transmission_) {
    // Leave room for the full fog allocation before reserving optional color.
    const auto& budget=gpu_->memory;
    if (budget.Available() && budget.local.used+sun::tintBytes+36*MemoryBudget::MiB >=
        budget.local.budget-budget.local.budget/10) return;
    if (!gpu_->memory.Allow(sun::tintBytes)) {submissionFailed_=true;return;}
    SDL_GPUTextureCreateInfo desc{};
    desc.type=SDL_GPU_TEXTURETYPE_2D;
    desc.width=2*size;
    desc.height=size;
    desc.num_levels=desc.layer_count_or_depth=1;
    desc.format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM;
    desc.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    transmission_=SDL_CreateGPUTexture(gpu_->Device(),&desc);
    desc.format=sunMaps_.format;
    desc.usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    transmissionDepth_=SDL_CreateGPUTexture(gpu_->Device(),&desc);
  }
  if (!transmission_ || !transmissionDepth_) {submissionFailed_=true;return;}
  SDL_GPUColorTargetInfo color{};
  color.texture=transmission_;
  color.load_op=SDL_GPU_LOADOP_CLEAR;
  color.clear_color={1,1,1,1};
  color.store_op=SDL_GPU_STOREOP_STORE;
  SDL_GPUDepthStencilTargetInfo depth{};
  depth.texture=transmissionDepth_;
  depth.load_op=SDL_GPU_LOADOP_CLEAR;
  depth.clear_depth=1;
  depth.store_op=SDL_GPU_STOREOP_DONT_CARE;
  depth.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
  auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,&depth);
  if (!pass) {submissionFailed_=true;return;}
  SDL_BindGPUGraphicsPipeline(pass,transmissionPipeline_);
  // The finest map is smaller than a room. The tint has far fewer texels, so it
  // follows the first map of about 15 m.
  const auto& s=sun_;
  const int last=s.layout.count-1;
  int close=0;
  while (close<last && s.layout.layers[size_t(close)].half<15) ++close;
  for (int half=0;half<(close<last ? 2 : 1);++half) {
    const auto& vp=s.vp[size_t(half ? close : last)];
    SDL_GPUViewport view{float(half*size),0,float(size),float(size),0,1};
    SDL_Rect rect{half*size,0,size,size};
    SDL_SetGPUViewport(pass,&view);
    SDL_SetGPUScissor(pass,&rect);
    for (auto& [item,tint]:panes) {
      auto model=vp*item->model;
      glm::vec3 lo,hi;
      TransformAabb(model,item->BoundsMin(),item->BoundsMax(),lo,hi);
      if (lo.x>1 || lo.y>1 || hi.x<-1 || hi.y<-1) continue;
      if (!materials_ || !uploadedPages_) continue;
      auto m=FrameMaterial(*item);
      m.params.layers.x=PreviewLayer(m.params.layers.x);
      struct {glm::mat4 vp,model,normal; glm::vec4 push;} u{vp,item->model,
          glm::mat4(glm::transpose(glm::inverse(glm::mat3(item->model)))),glm::vec4(0)};
      SDL_GPUTextureSamplerBinding page{previews_[1],materialSampler_};
      SDL_BindGPUFragmentSamplers(pass,0,&page,1);
      SDL_PushGPUVertexUniformData(cmd,0,&u,sizeof(u));
      SDL_PushGPUFragmentUniformData(cmd,0,&m,sizeof(m));
      SDL_GPUBufferBinding vb{item->mesh->vertexBuffer,0},ib{item->mesh->indexBuffer,0};
      SDL_BindGPUVertexBuffers(pass,0,&vb,1);
      SDL_BindGPUIndexBuffer(pass,&ib,SDL_GPU_INDEXELEMENTSIZE_32BIT);
      SDL_DrawGPUIndexedPrimitives(pass,item->IndexCount(),1,FirstIndex(*item),0,0);
      ++stats_.shadowDrawCalls;
    }
  }
  SDL_EndGPURenderPass(pass);
  fu.transmit={float(size),fu.sunFilter.z/65535,float(close),0};
}
