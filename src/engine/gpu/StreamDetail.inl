// Reads up to three maps at once and sends one per frame.
bool Renderer::StreamTextures(SDL_GPUCommandBuffer* cmd,const TextureDemand& demand)
{
  auto& set=textures_;
  auto* dev=gpu_->Device();
  auto& memory=gpu_->memory;
  const auto& pages=*uploadedPages_;
  const size_t limit=size_t(quality.textureMemory)*MemoryBudget::MiB;
  const unsigned side=TextureSet::SideFor(pages.names.size(),limit);
  stats_.textureTable=true;
  stats_.detailSide=side;
  stats_.detailCapacity=unsigned(pages.names.size());
  stats_.textureDetails=set.Count();
  stats_.textureBytes=set.bytes;
  for (auto score:demand.score) if (score>0) ++stats_.detailWanted;
  if (!quality.detail) return true;
  const auto drop=[&](int id) {
    auto& m=set.maps[size_t(id)];
    SDL_ReleaseGPUTexture(dev,m.texture);
    set.bytes-=m.bytes;
    m={};
    ++set.version;
  };
  while (set.bytes>limit) {
    const int worst=set.Victim(demand,FLT_MAX);
    if (worst<0) break;
    drop(worst);
  }
  while (set.reads.size()<TextureSet::readers) {
    const auto size=TextureDetail::ChainBytes(side);
    const int id=set.Wanted(demand,pages,size,limit);
    if (id<0) break;
    try {
      const auto& name=pages.names[size_t(id/2)];
      set.reads.push_back({name,pages.hashes[size_t(id/2)],bool(id%2),size,
                           std::async(std::launch::async,TextureDetail::ReadNative,name,bool(id%2),side)});
    } catch (const std::exception&) {
      set.maps[size_t(id)].failed=true;
      break;
    }
  }
  const auto ready=std::find_if(set.reads.begin(),set.reads.end(),[](auto& r) {
    return r.result.wait_for(std::chrono::seconds(0))==std::future_status::ready;
  });
  if (ready==set.reads.end()) return true;
  // Under memory pressure the finished map waits and its preview stays.
  if (memory.Available() && !memory.FitsOptional(2*ready->bytes+32*MemoryBudget::MiB)) return true;
  auto read=std::move(*ready);
  set.reads.erase(ready);
  const int layer=TextureSet::Find(pages,read.name,read.hash);
  const auto detail=read.result.get();
  if (layer<0) return true; // the material changed meanwhile
  const int id=2*layer+int(read.normal);
  auto& map=set.maps[size_t(id)];
  const auto size=detail.blocks.size();
  if (!detail.width || size!=TextureDetail::ChainBytes(detail.width)) {map.failed=true; return true;}
  while (set.bytes+size>limit) {
    const int worst=set.Victim(demand,demand.score[size_t(id)]);
    if (worst<0) return true;
    drop(worst);
  }
  if (map.texture) return true;
  if (!memory.Allow(2*size)) return false;
  SDL_GPUTextureCreateInfo info{};
  info.type=SDL_GPU_TEXTURETYPE_2D;
  info.format=SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
  info.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width=info.height=detail.width;
  info.layer_count_or_depth=1;
  info.num_levels=unsigned(std::bit_width(detail.width))-2; // down to 4x4
  SDL_GPUTransferBufferCreateInfo transfer{};
  transfer.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  transfer.size=Uint32(size);
  auto* texture=SDL_CreateGPUTexture(dev,&info);
  auto* staging=texture ? SDL_CreateGPUTransferBuffer(dev,&transfer) : nullptr;
  void* dst=staging ? SDL_MapGPUTransferBuffer(dev,staging,false) : nullptr;
  if (dst) {
    std::memcpy(dst,detail.blocks.data(),size);
    SDL_UnmapGPUTransferBuffer(dev,staging);
  }
  auto* copy=dst ? SDL_BeginGPUCopyPass(cmd) : nullptr;
  if (!copy) {
    if (staging) SDL_ReleaseGPUTransferBuffer(dev,staging);
    if (texture) SDL_ReleaseGPUTexture(dev,texture);
    return false;
  }
  SDL_GPUTextureTransferInfo src{};
  src.transfer_buffer=staging;
  SDL_GPUTextureRegion region{};
  region.texture=texture;
  region.d=1;
  for (unsigned w=detail.width;w>=4;w/=2) {
    region.w=region.h=w;
    SDL_UploadToGPUTexture(copy,&src,&region,false);
    src.offset+=w*w;
    ++region.mip_level;
  }
  SDL_EndGPUCopyPass(copy);
  SDL_ReleaseGPUTransferBuffer(dev,staging);
  map={texture,size,set.TakeSlot(),false};
  gpuApi.SetTableTexture(dev,map.slot,texture);
  set.bytes+=size;
  ++set.version;
  return true;
}

// One outstanding CPU read or one bounded transfer per frame. A miss always
// draws from the complete preview array, including during partial uploads.
bool Renderer::StreamDetail(SDL_GPUCommandBuffer* cmd,const TextureDemand& demand)
{
  if (!uploadedPages_ || !materials_ || stillAt) return true;
  stats_.texturePreviews=unsigned(uploadedPages_->names.size());
  if (textures_.on) return StreamTextures(cmd,demand);
  auto* dev=gpu_->Device();
  auto& memory=gpu_->memory;
  auto& width=detailPool_.targetSide;
  if (!width) {
    // UploadMaterials has already invalidated the old map IDs and read.
    // Only a new set of maps may change the array layout. Never cycle it
    // on camera movement, pressure fluctuations or slider changes.
    width=TextureDetail::FineEligible(*materials_,*uploadedPages_,quality.detailPages) ?
          TextureDetail::fineSide : TextureDetail::side;
    if (detailTexture_ && detailSide_!=width) {
      SDL_ReleaseGPUTexture(dev,detailTexture_);
      detailTexture_=nullptr;
      if (detailColor_) SDL_ReleaseGPUTexture(dev,detailColor_);
      detailColor_=nullptr;
      allocatedPages_=0;
      detailSide_=0;
    }
  }
  stats_.detailSide=detailSide_;
  stats_.detailAllocated=allocatedPages_;
  if (!quality.detail || detailUnsupported_) return true;
  if (!detailTexture_ && width==TextureDetail::fineSide &&
      (quality.detailPages!=int(TextureDetail::slots) ||
       !memory.FitsOptional(TextureDetail::finePoolBytes+2*65536+TextureDetail::bytes)))
    width=TextureDetail::side;
  const int limit=width==TextureDetail::fineSide ? int(TextureDetail::fineSlots) : int(TextureDetail::slots);
  detailPool_.Limit(std::min(quality.detailPages,detailTexture_ ? allocatedPages_ : limit));
  // A device short of a full regular pool can still fit the laptop
  // allocation. Do this before creating the array or selecting a slot.
  if (!detailTexture_ && memory.Available() && detailPool_.capacity>int(TextureDetail::fineSlots) &&
      !memory.FitsOptional(TextureDetail::bytes*(detailPool_.capacity+1)+65536))
    detailPool_.Limit(int(TextureDetail::fineSlots));
  stats_.detailCapacity=detailPool_.capacity;
  for (auto score:demand.score) if (score>0) ++stats_.detailWanted;
  for (auto page:detailPool_.pages) if (page>=0) ++stats_.textureDetails;

  auto& upload=detailPool_.upload;
  if (upload.id<0) {
    auto [id,slot]=detailPool_.Next(demand,uploadedPages_.get());
    if (!detailRead_.valid()) {
      if (id<0 || size_t(id/2)>=uploadedPages_->names.size()) return true;
      if (!detailTexture_) {
        SDL_GPUTextureCreateInfo t{};
        t.type=SDL_GPU_TEXTURETYPE_2D_ARRAY;
        t.format=SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
        t.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
        t.width=t.height=width;
        t.num_levels=TextureDetail::levels+unsigned(width==TextureDetail::fineSide);
        const bool fine=width==TextureDetail::fineSide;
        t.layer_count_or_depth=fine ? TextureDetail::linearSlots : unsigned(detailPool_.capacity);
        if (fine && !SDL_GPUTextureSupportsFormat(dev,SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM,t.type,t.usage)) {
          width=TextureDetail::side;
          return true;
        }
        if (!SDL_GPUTextureSupportsFormat(dev,t.format,t.type,t.usage)) {
          detailUnsupported_=true;
          return true;
        }
        const auto bytes=fine ? TextureDetail::finePoolBytes+2*65536 :
                                TextureDetail::bytes*detailPool_.capacity+65536;
        if (memory.Available() && !memory.FitsOptional(bytes+TextureDetail::bytes)) return true;
        if (!memory.Allow(bytes)) return false;
        detailTexture_=SDL_CreateGPUTexture(dev,&t);
        if (detailTexture_ && fine) {
          t.format=SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
          t.layer_count_or_depth=TextureDetail::fineSlots-TextureDetail::linearSlots;
          detailColor_=SDL_CreateGPUTexture(dev,&t);
          if (!detailColor_) {
            SDL_ReleaseGPUTexture(dev,detailTexture_);
            detailTexture_=nullptr;
          }
        }
        if (!detailTexture_) {
          if (fine) width=TextureDetail::side;
          else detailUnsupported_=true;
          return true;
        }
        stats_.detailSide=detailSide_=width;
        stats_.detailAllocated=allocatedPages_=detailPool_.capacity;
      }
      try {
        pendingDetail_=id;
        detailRead_=std::async(std::launch::async,TextureDetail::ReadSized,
                               uploadedPages_->names[id/2],bool(id%2),width);
      } catch (const std::exception&) { detailPool_.failed[id]=true; }
      return true;
    }
    if (detailRead_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready) return true;
    auto detail=detailRead_.get();
    if (id<0 || id!=pendingDetail_) return true;
    if (detail.blocks.size()!=TextureDetail::Bytes(width)) {detailPool_.failed[id]=true;return true;}
    upload={std::move(detail),id,slot,0};
  }
  if (upload.slot>=detailPool_.capacity || demand.score[upload.id]<=0) {
    upload={};
    return true;
  }
  const auto band=TextureDetail::UploadBand(width,upload.part);
  SDL_GPUTransferBufferCreateInfo transfer{};
  transfer.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  const bool color=detailColor_ && upload.slot>=int(TextureDetail::linearSlots);
  transfer.size=color ? band.size/2 : band.size;
  if (memory.Available() && !memory.FitsOptional(transfer.size)) return true;
  if (!memory.Allow(transfer.size)) return false;
  auto* staging=SDL_CreateGPUTransferBuffer(dev,&transfer);
  if (!staging) return false;
  void* dst=SDL_MapGPUTransferBuffer(dev,staging,false);
  if (!dst) {SDL_ReleaseGPUTransferBuffer(dev,staging);return false;}
  const auto* source=upload.chain.blocks.data()+band.offset;
  if (color) TextureDetail::CopyRGB(dst,source,band.size);
  else std::memcpy(dst,source,transfer.size);
  SDL_UnmapGPUTransferBuffer(dev,staging);
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if (!copy) {SDL_ReleaseGPUTransferBuffer(dev,staging);return false;}
  SDL_GPUTextureTransferInfo src{};
  src.transfer_buffer=staging;
  SDL_GPUTextureRegion region{};
  region.texture=color ? detailColor_ : detailTexture_;
  region.layer=color ? unsigned(upload.slot)-TextureDetail::linearSlots : unsigned(upload.slot);
  region.d=1;
  region.y=band.y;
  region.mip_level=band.mip;
  for (unsigned w=width>>band.mip;w>=4;w/=2) {
    region.w=w;
    region.h=band.final ? w : w/4;
    SDL_UploadToGPUTexture(copy,&src,&region,false);
    if (!band.final) break;
    src.offset+=region.w*region.h/(color?2u:1u);
    ++region.mip_level;
  }
  SDL_EndGPUCopyPass(copy);
  SDL_ReleaseGPUTransferBuffer(dev,staging);
  detailPool_.FinishBand(band.final);
  return true;
}
