// Included by Renderer.cpp. The lamps' shadow maps: LocalShadows.h says where the
// faces lie in their atlas, this file finds the ones a frame has to draw again.
// shaders/lamp_filter.hlsli reads the result.

// A depth texture for casters, or null where memory is short. "needed" is one the frame
// can not do without. The others wait until one frame is finished: what that needs comes
// first, and only then can anyone tell how much memory is left.
SDL_GPUTexture* Renderer::DepthMaps(const CasterMaps& maps,glm::ivec2 size,int layers,bool needed)
{
  const uint64_t bytes=uint64_t(maps.Bytes())*size.x*size.y*std::max(layers,1);
  auto& memory=gpu_->memory;
  // Leave room for what loading uploads.
  if (!needed && (!gpu_->frame || !(memory.Available() ? memory.FitsOptional(bytes,32*MemoryBudget::MiB) : bytes<=128*MemoryBudget::MiB))) return nullptr;
  SDL_GPUTextureCreateInfo info{};
  info.type=layers ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D;
  info.usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.format=maps.format;
  info.width=Uint32(size.x);
  info.height=Uint32(size.y);
  info.layer_count_or_depth=Uint32(std::max(layers,1));
  info.num_levels=1;
  auto* texture=memory.Allow(bytes) ? SDL_CreateGPUTexture(gpu_->Device(),&info) : nullptr;
  if (!texture && needed) submissionFailed_=true;
  return texture;
}

// The atlas starts small and grows with what the lamps in view ask for, up to the chosen
// size and as far as memory allows.
bool Renderer::PrepareLampMaps(LocalShadows& local)
{
  const int side=quality.lampTexels/LocalShadows::Cell,most=side*side;
  const int have=lampCells_<=most ? lampCells_ : 0; // a smaller choice starts again
  const int wanted=have ? local.Wanted(cachedLocalViews_,most) : LocalShadows::Least;
  for (int cells=wanted;cells>have;cells/=2) {
    auto* atlas=DepthMaps(lampMaps_,LocalShadows::Size(cells),0,!have);
    if (submissionFailed_) return false;
    if (!atlas) continue;
    for (auto** old:{&localAtlas_,&staticDepth_}) {
      if (*old) SDL_ReleaseGPUTexture(gpu_->Device(),*old);
      *old=nullptr;
    }
    localAtlas_=atlas;
    lampCells_=cells;
    staticTiles_={};
    localCache_.valid=false;
    break;
  }
  if (wanted>lampCells_ && wanted>lampsShort_) {
    lampsShort_=wanted;
    SDL_Log("The lamps' shadow maps have %d of the %d cells they ask for. GPU memory is short.",lampCells_,wanted);
  }
  local.cells=lampCells_;
  return true;
}

void Renderer::LocalShadowPass(SDL_GPUCommandBuffer* cmd, const LocalShadows& shadows,
                               const std::vector<DrawItem>& items)
{
  constexpr int most=LocalShadows::Capacity;
  stats_.localViews = shadows.Count();
  stats_.lampAtlas = LocalShadows::Size(lampCells_);
  for (int i=0;i<most;++i) stats_.lampTiles[i].rect=shadows.faces[i].tile;
  if (!shadows.Count()) return;

  std::vector<ShadowKey> keys;
  DynamicShadowBounds dynamicBounds;
  const bool reusable=CollectCasters(items,0,keys,&dynamicBounds);
  const auto& previous=localCache_.keys;
  ShadowChanges changes;
  changes.unknown=!reusable || !localCache_.valid || keys.size()!=previous.size();
  bool staticChanged=changes.unknown;
  if (!changes.unknown && keys!=previous) {
    // Count all previous dynamic keys, even unchanged ones. The current
    // frame may have changed mobility or replaced a caster in this slot.
    size_t index=0,oldDynamic=0;
    for (const auto& item:items) {
      if (!Casts(item)) continue;
      if (index>=keys.size()) { changes.unknown=true; break; }
      const auto& old=previous[index];
      const auto& now=keys[index++];
      const size_t slot=oldDynamic;
      if (!old.fixed) ++oldDynamic;
      if (old==now) continue;
      const bool fixed=old.fixed || now.fixed;
      if (fixed) staticChanged=true;
      if (old.revision!=now.revision || old.first!=now.first || old.count!=now.count) {
        changes.IncludeRevision(cachedDynamicBounds_,slot,fixed,item.mesh->boundsMin,
                                item.mesh->boundsMax,old.model,now.model);
        if (changes.unknown) break;
      } else {
        changes.Include(item.mesh->boundsMin,item.mesh->boundsMax,old.model,now.model);
      }
    }
    if (index!=keys.size()) changes.unknown=true;
  }

  // What the atlas holds, under this frame's numbers. Lamps come and go.
  static_assert(most<=64);
  std::array<LocalShadows::Face,most> kept{};
  uint64_t rockBefore=0;
  for (int i=0;i<most;++i) if (const int was=shadows.before[i];was>=0) {
    kept[i]=cachedLocalViews_.faces[was];
    rockBefore|=(cachedRockFaces_>>was & 1u)<<i;
  }
  // The camera cut is independent of mesh revision. Limit invalidation
  // to the old and new footprints.
  const bool useRock=rockFrame_.shell.Pad()>0;
  uint64_t faces=0;
  if(useRock) for(int i=0;i<most;++i) {
    auto& face=shadows.faces[i];
    if(face.tile.z && rockBounds_.Touches(face.projection)) faces|=uint64_t(1)<<i;
  }
  const auto dirty=rockFrame_.DirtyFaces(localCache_.rock,rockBefore,faces);
  cachedRockFaces_=faces;
  localCache_.rock=rockFrame_;
  // A tile restored from the static tier must never contain a camera-dependent
  // shell from a different cut.
  StaticTiles rest;
  if (!staticChanged && !changes.unknown) for (int i=0;i<most;++i) {
    if (shadows.before[i]<0 || ((faces|dirty)>>i & 1u) || shadows.faces[i].projection!=kept[i].projection) continue;
    rest.slots[i]=staticTiles_.slots[shadows.before[i]];
    rest.slots[i].busy=false;
  }
  staticTiles_=rest;
  std::array<bool,most> clean{};
  bool partial=false;
  for(int i=0;i<most;++i) {
    const auto& face=shadows.faces[i];
    clean[i]=face.tile.z && !(dirty>>i & 1u) && face==kept[i] && !changes.Touches(face.projection);
    partial|=clean[i];
    if (clean[i] && shadows.needed[i]) {
      ++stats_.reusedViews;
      stats_.lampTiles[i].state=1;
    }
  }
  const auto remember=[&] {
    localCache_.keys=std::move(keys);
    cachedDynamicBounds_=dynamicBounds;
    cachedLocalViews_=shadows;
    // Out of view a face is not drawn. Its old picture lasts until a caster changes it.
    for (int i=0;i<most;++i) if (!shadows.needed[i] && !clean[i]) cachedLocalViews_.faces[i].tile.z=0;
  };
  if (stats_.reusedViews==shadows.Count()) return remember();
  if (!tileClear_ || !partial) {
    partial=false;
    clean.fill(false);
    stats_.reusedViews=0;
  }

  const auto cellsOf=[&](int i) {
    const int width=int(shadows.faces[i].tile.z)/LocalShadows::Cell;
    return width*width;
  };
  const int staticCells=lampCells_/4;
  std::array<int,most> slots;
  slots.fill(-1);
  std::array<bool,most> fill{};
  // Admit only stationary views dirtied by moving casters, never a
  // moving flashlight. A changed static key invalidates all base layers.
  if(!staticChanged && !changes.unknown && changes.changed && restoreDepth_ && tileClear_ &&
     std::any_of(keys.begin(),keys.end(),[](auto& k){return k.fixed;})) {
    for(bool hit:{true,false}) for(int i=0;i<most;++i) {
      if(!shadows.needed[i] || clean[i] || (faces>>i & 1u) || slots[i]>=0 ||
         shadows.faces[i].projection!=kept[i].projection) continue;
      if(!staticDepth_ && !(staticDepth_=DepthMaps(lampMaps_,LocalShadows::Size(staticCells),0,false))) break;
      slots[i]=staticTiles_.Reserve(i,cellsOf(i),staticCells,hit);
      if(slots[i]<0) continue;
      fill[i]=!hit;
      if(hit) ++stats_.staticHits;
      else ++stats_.staticFills;
    }
  }
  localCache_.valid=false;
  std::array<int,most> views;
  views.fill(-1);
  // Cache hits need only dynamic geometry. Reserve the limited indirect
  // regions for full or newly populated static views.
  // Every remaining view is still rendered this frame via direct draws.
  std::array<int,most> schedule{};
  int jobs=0;
  for(bool restore:{false,true}) for(int i=0;i<most;++i) {
    if(!shadows.needed[i] || clean[i]) continue;
    if(restore!=(slots[i]>=0 && !fill[i])) continue;
    if(!restore) views[i]=driven.ShadowView(cmd,shadows.faces[i].projection,shadows.faces[i].tile.z,useRock);
    schedule[jobs++]=i;
  }
  if(driven.failed && driven.active) {submissionFailed_=true;return;}

  SDL_GPUDepthStencilTargetInfo depth{};
  if(stats_.staticFills) {
    depth.texture=staticDepth_;
    depth.load_op=stats_.staticHits ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
    depth.clear_depth=1;
    depth.store_op=SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op=SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op=SDL_GPU_STOREOP_DONT_CARE;
    auto* base=SDL_BeginGPURenderPass(cmd,nullptr,0,&depth);
    if(!base) {submissionFailed_=true;return;}
    for(int i=0;i<most;++i) if(fill[i]) {
      const auto origin=LocalShadows::Corner(slots[i]);
      const auto& face=shadows.faces[i];
      float size=face.tile.z;
      SDL_GPUViewport vp{float(origin.x),float(origin.y),size,size,0,1};
      SDL_Rect rect{origin.x,origin.y,int(size),int(size)};
      SDL_SetGPUViewport(base,&vp);
      SDL_SetGPUScissor(base,&rect);
      SDL_BindGPUGraphicsPipeline(base,tileClear_);
      SDL_DrawGPUPrimitives(base,3,1,0,0);
      SDL_BindGPUGraphicsPipeline(base,lampMaps_.solid);
      bool masked=false;
      DrawCasters(cmd,base,items,face.projection,0,true,masked,views[i],useRock,Casters::Static);
    }
    SDL_EndGPURenderPass(base);
    if(!stats_.staticHits)
      for(auto& slot:staticTiles_.slots) if(!slot.busy) slot={};
  }
  depth.texture = localAtlas_;
  depth.clear_depth = 1;
  depth.load_op = partial ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_STORE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.cycle = false;
  auto* pass = SDL_BeginGPURenderPass(cmd, nullptr, 0, &depth);
  if (!pass) {
    submissionFailed_ = true;
    return;
  }
  SDL_BindGPUGraphicsPipeline(pass, lampMaps_.solid);
  bool maskBound=false;
  for(int job=0;job<jobs;++job) {
    const int i=schedule[job];
    const auto& face=shadows.faces[i];
    const auto tile = face.tile;
    stats_.lampTiles[i].state=2;
    const SDL_GPUViewport viewport{tile.x, tile.y, tile.z, tile.z, 0, 1};
    const SDL_Rect scissor{int(tile.x), int(tile.y), int(tile.z), int(tile.z)};
    SDL_SetGPUViewport(pass, &viewport);
    SDL_SetGPUScissor(pass, &scissor);
    if(slots[i]>=0) {
      SDL_BindGPUGraphicsPipeline(pass,restoreDepth_);
      SDL_GPUTextureSamplerBinding src{staticDepth_,depthSampler_};
      SDL_BindGPUFragmentSamplers(pass,0,&src,1);
      glm::ivec4 delta(LocalShadows::Corner(slots[i])-glm::ivec2(tile),0,0);
      SDL_PushGPUFragmentUniformData(cmd,0,&delta,sizeof(delta));
      SDL_DrawGPUPrimitives(pass,3,1,0,0);
      SDL_BindGPUGraphicsPipeline(pass,lampMaps_.solid);
      maskBound=false;
    } else if (partial) {
      SDL_BindGPUGraphicsPipeline(pass,tileClear_);
      SDL_DrawGPUPrimitives(pass,3,1,0,0);
      SDL_BindGPUGraphicsPipeline(pass,lampMaps_.solid);
      maskBound=false;
    }
    DrawCasters(cmd,pass,items,face.projection,0,true,maskBound,views[i],useRock,slots[i]>=0 ? Casters::Dynamic : Casters::All);
  }
  SDL_EndGPURenderPass(pass);
  remember();
  localCache_.valid=reusable;
}
