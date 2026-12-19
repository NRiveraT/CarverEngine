// One outstanding CPU read, one bounded transfer, no texture cycling.
// A miss always draws from the complete low-resolution array.
bool Renderer::StreamDetail(SDL_GPUCommandBuffer* cmd,const FrameUniforms& frame,const std::vector<DrawItem>& items)
{
  if (!uploadedPages_ || !materials_) return true;
  stats_.texturePreviews=unsigned(uploadedPages_->names.size());
  if (detailUnsupported_) return true;
  auto* dev=gpu_->Device();
  TextureDemand demand;
  auto frustum=Frustum::FromViewProjection(frame.viewProj);
  for (auto& item:items) {
    if (!item.mesh || item.materialName.empty() || item.wireframe) continue;
    glm::vec3 lo,hi;
    TransformAabb(item.model,item.hasSlotBounds?item.slotMin:item.mesh->boundsMin,
                  item.hasSlotBounds?item.slotMax:item.mesh->boundsMax,lo,hi);
    if (!frustum.Intersects(lo,hi)) continue;
    auto eye=glm::vec3(frame.cameraPos);
    float distance=glm::distance(eye,glm::clamp(eye,lo,hi));
    float score=std::min(8.f,glm::length(hi-lo)/(.5f+distance))/(1+.08f*distance);
    if (score<.08f) continue;
    for (auto& entry:materials_->entries) if (item.materialName.starts_with("asset://") ? std::string_view(item.materialName).substr(8)==entry.assetId : entry.name==item.materialName) {
      SurfaceMaterial inherited;
      const auto& m=entry.parentId.empty() ? entry : (inherited=materials_->Effective(entry));
      demand.Add(uploadedPages_->Find(m.baseMap,true),false,score);
      demand.Add(uploadedPages_->Find(m.normalMap,false),true,score);
      demand.Add(uploadedPages_->Find(m.ormMap,false),false,score*.55f);
      demand.Add(uploadedPages_->Find(m.emissionMap,true),false,score*.7f);
      break;
    }
  }
  for (auto page:detailPool_.pages) if (page>=0) ++stats_.textureDetails;
  auto [id,slot]=detailPool_.Next(demand);
  if (!detailRead_.valid()) {
    if (id<0) return true;
    if (!detailTexture_) {
      SDL_GPUTextureCreateInfo t{};
      t.type=SDL_GPU_TEXTURETYPE_2D_ARRAY;
      t.format=SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
      t.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
      t.width=t.height=TextureDetail::side;
      t.num_levels=TextureDetail::levels;
      t.layer_count_or_depth=TextureDetail::slots;
      if (!SDL_GPUTextureSupportsFormat(dev,t.format,t.type,t.usage)) {
        detailUnsupported_=true;
        return true;
      }
      if (!gpu_->memory.Allow(TextureDetail::bytes*TextureDetail::slots+65536)) return false;
      detailTexture_=SDL_CreateGPUTexture(dev,&t);
      if (!detailTexture_) return false;
    }
    try {
      pendingDetail_=id;
      detailRead_=std::async(std::launch::async,TextureDetail::Read,uploadedPages_->names[id/2],bool(id%2));
    } catch (const std::exception&) { detailPool_.failed[id]=true; }
    return true;
  }
  if (detailRead_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready) return true;
  auto detail=detailRead_.get();
  if (id<0 || id!=pendingDetail_) return true;
  if (detail.blocks.size()!=TextureDetail::bytes) { detailPool_.failed[id]=true;return true; }
  SDL_GPUTransferBufferCreateInfo transfer{};
  transfer.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  transfer.size=uint32_t(detail.blocks.size());
  if (!gpu_->memory.Allow(transfer.size)) return false;
  auto* staging=SDL_CreateGPUTransferBuffer(dev,&transfer);
  if (!staging) return false;
  void* dst=SDL_MapGPUTransferBuffer(dev,staging,false);
  if (!dst) {SDL_ReleaseGPUTransferBuffer(dev,staging);return false;}
  std::memcpy(dst,detail.blocks.data(),transfer.size);
  SDL_UnmapGPUTransferBuffer(dev,staging);
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if (!copy) {SDL_ReleaseGPUTransferBuffer(dev,staging);return false;}
  SDL_GPUTextureTransferInfo src{};
  src.transfer_buffer=staging;
  SDL_GPUTextureRegion region{};
  region.texture=detailTexture_;
  region.layer=slot;
  region.d=1;
  for (unsigned level=0;level<TextureDetail::levels;level++) {
    region.mip_level=level;
    region.w=region.h=TextureDetail::side>>level;
    SDL_UploadToGPUTexture(copy,&src,&region,false);
    src.offset+=region.w*region.h;
  }
  SDL_EndGPUCopyPass(copy);
  SDL_ReleaseGPUTransferBuffer(dev,staging);
  detailPool_.pages[slot]=id;
  return true;
}