// Included by Gpu.cpp. Bodies that bend: their points are pooled like every other mesh, so one indirect call draws many
// of them, and a compute pass writes the points of all persons who moved before the frame is drawn.
SkinPoints::~SkinPoints() {
  if (!buffer) return;
  gpu->ReleaseBuffer(buffer);
  gpu->skins.bytes-=bytes;
}

bool Gpu::SkinReady()
{
  if (skinPipeline_) return true;
  if (skinAttempted_ || uploadFailed_) return false;
  skinAttempted_=true;
  auto code=ReadBinaryFile(shaderDir_+"skin_pose.comp.spv");
  if (!code || code->empty()) return false;
  SDL_GPUComputePipelineCreateInfo p{};
  p.code=code->data(); p.code_size=code->size();
  p.entrypoint="CSMain"; p.format=SDL_GPU_SHADERFORMAT_SPIRV;
  p.num_readonly_storage_buffers=2;p.num_readwrite_storage_buffers=1;p.num_uniform_buffers=1;
  p.threadcount_x=64;p.threadcount_y=p.threadcount_z=1;
  skinPipeline_=SDL_CreateGPUComputePipeline(device_,&p);
  return skinPipeline_!=nullptr;
}

std::shared_ptr<const SkinPoints> Gpu::LoadSkin(std::span<const Vertex> points,std::span<const Skeleton::Influence> influences)
{
  static_assert(sizeof(Vertex)==28 && sizeof(Skeleton::Influence)==16 && sizeof(glm::mat4)==64);
  const size_t bytes=points.size()*44;
  if (points.empty() || influences.size()!=points.size() || points.size()>Skeleton::maxVertices || !SkinReady() ||
      !memory.FitsOptional(2*bytes,8*MemoryBudget::MiB)) return nullptr;
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size=uint32_t(bytes);
  auto out=std::make_shared<SkinPoints>();
  auto* staging=SDL_CreateGPUTransferBuffer(device_,&info);
  auto* mapped=staging ? static_cast<unsigned char*>(SDL_MapGPUTransferBuffer(device_,staging,false)) : nullptr;
  if (mapped) {
    for (size_t i=0;i<points.size();++i) {
      std::memcpy(mapped+44*i,&points[i],28);
      std::memcpy(mapped+44*i+28,&influences[i],16);
    }
    SDL_UnmapGPUTransferBuffer(device_,staging);
    out->gpu=this;
    out->buffer=CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,uint32_t(bytes));
  }
  bool sent=false;
  if (out->buffer) {
    out->vertices=uint32_t(points.size());
    out->bytes=bytes;
    skins.bytes+=bytes;
    auto* cmd=SDL_AcquireGPUCommandBuffer(device_);
    if (auto* copy=cmd ? SDL_BeginGPUCopyPass(cmd) : nullptr) {
      SDL_GPUTransferBufferLocation from{staging,0};
      SDL_GPUBufferRegion to{out->buffer,0,uint32_t(bytes)};
      SDL_UploadToGPUBuffer(copy,&from,&to,false);
      SDL_EndGPUCopyPass(copy);
      sent=SDL_SubmitGPUCommandBuffer(cmd);
    } else if (cmd) SDL_CancelGPUCommandBuffer(cmd);
  }
  if (staging) SDL_ReleaseGPUTransferBuffer(device_,staging);
  return sent ? out : nullptr;
}

GpuMesh Gpu::PlaceSkin(std::shared_ptr<const SkinPoints> skin,std::span<const uint32_t> indices)
{
  GpuMesh out;
  if (!skin || indices.empty() || indices.size()%3 || uploadFailed_) return out;
  const auto count=uint32_t(indices.size());
  auto slice=TakeSlice(skin->vertices,count,skin->vertices,count,true);
  if (!slice) return out;
  placing_.push_back({slice->page,slice->index,uint32_t(placed_.size()),count});
  for (auto i:indices) placed_.push_back(i+slice->vertex);
  out.page=slice->page;
  out.vertexBuffer=out.page->vertices;
  out.indexBuffer=out.page->indices;
  out.pageFirst=slice->index;
  out.pageVertexFirst=slice->vertex;
  out.vertexCount=skin->vertices;
  out.indexCount=count;
  out.slice=std::move(slice);
  out.skin=std::move(skin);
  return out;
}

bool Gpu::Bend(GpuMesh& mesh,const Skeleton& rig,std::span<const JointBox> boxes,const std::vector<glm::mat4>& palette)
{
  if (!mesh.skin || !mesh.page || palette.size()!=rig.joints.size() || uploadFailed_) return false;
  glm::vec3 lo,hi;
  if (!PosedBounds(rig,boxes,palette,lo,hi)) return false;
  auto& page=*mesh.page;
  const auto bend=[&](const std::vector<glm::mat4>& pose,bool previous) {
    bending_.push_back({mesh.page,mesh.skin,mesh.pageVertexFirst,uint32_t(palettes_.size()),uint32_t(pose.size()),rig.scale,previous});
    palettes_.insert(palettes_.end(),pose.begin(),pose.end());
  };
  // The pose of the frame before once more beside this one, for per-pixel motion.
  if (keepPoses && mesh.skinPose.size()==palette.size()) {
    if (const auto bytes=page.room*uint32_t(sizeof(Vertex));!page.previous && memory.FitsOptional(bytes,8*MemoryBudget::MiB)) {
      page.previous=CreateBuffer(SDL_GPU_BUFFERUSAGE_VERTEX|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,bytes);
      if (page.previous) {page.bytes+=bytes;skins.bytes+=bytes;}
    }
    if (page.previous) {
      bend(mesh.skinPose,true);
      mesh.skinPrevious=page.previous;
      mesh.skinFrame=frame;
    }
  }
  bend(palette,false);
  mesh.skinPose=keepPoses ? palette : std::vector<glm::mat4>{};
  mesh.boundsMin=lo;
  mesh.boundsMax=hi;
  static uint64_t version=uint64_t(1)<<62;
  mesh.shadowRevision=++version;
  return true;
}

// Room for this many bytes on their way to the graphics card.
bool Gpu::SkinUpload(uint32_t bytes)
{
  if (skinStaging_ && skinStagingBytes_>=bytes) return true;
  bytes+=bytes/2;
  if (!memory.Allow(bytes)) return false;
  if (skinStaging_) SDL_ReleaseGPUTransferBuffer(device_,skinStaging_);
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size=bytes;
  skinStaging_=SDL_CreateGPUTransferBuffer(device_,&info);
  skinStagingBytes_=skinStaging_ ? bytes : 0;
  return skinStaging_!=nullptr;
}

bool Gpu::BendAll()
{
  skins.bodies=skins.points=0;
  if (bending_.empty() && placing_.empty()) return true;
  const auto bones=uint32_t(palettes_.size()*sizeof(glm::mat4)),indices=uint32_t(placed_.size()*sizeof(uint32_t));
  const auto done=[&](bool ok) {
    bending_.clear();
    placing_.clear();
    palettes_.clear();
    placed_.clear();
    if (!ok) uploadFailed_=true;
    return ok;
  };
  if (paletteBytes_<bones) {
    ReleaseBuffer(paletteBuffer_);
    paletteBuffer_=CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,bones+bones/2);
    paletteBytes_=paletteBuffer_ ? bones+bones/2 : 0;
    if (!paletteBuffer_) return done(false);
  }
  if (!SkinUpload(bones+indices)) return done(false);
  auto* mapped=static_cast<unsigned char*>(SDL_MapGPUTransferBuffer(device_,skinStaging_,true));
  if (!mapped) return done(false);
  if (bones) std::memcpy(mapped,palettes_.data(),bones);
  if (indices) std::memcpy(mapped+bones,placed_.data(),indices);
  SDL_UnmapGPUTransferBuffer(device_,skinStaging_);
  auto* cmd=SDL_AcquireGPUCommandBuffer(device_);
  auto* copy=cmd ? SDL_BeginGPUCopyPass(cmd) : nullptr;
  if (!copy) {
    if (cmd) SDL_CancelGPUCommandBuffer(cmd);
    return done(false);
  }
  if (bones) {
    SDL_GPUTransferBufferLocation from{skinStaging_,0};
    SDL_GPUBufferRegion to{paletteBuffer_,0,bones};
    SDL_UploadToGPUBuffer(copy,&from,&to,true);
  }
  for (const auto& p:placing_) {
    SDL_GPUTransferBufferLocation from{skinStaging_,bones+p.first*4};
    SDL_GPUBufferRegion to{p.page->indices,p.index*4,p.count*4};
    SDL_UploadToGPUBuffer(copy,&from,&to,false);
  }
  SDL_EndGPUCopyPass(copy);
  // One pass for every page, and one for what the page held a frame ago. Two bodies never share a place, so the
  // dispatches of a pass need not wait for each other.
  std::stable_sort(bending_.begin(),bending_.end(),[](const Bending& a,const Bending& b) {
    return std::pair(a.page.get(),a.previous)<std::pair(b.page.get(),b.previous);
  });
  SDL_GPUComputePass* pass=nullptr;
  for (size_t i=0;i<bending_.size();++i) {
    const auto& b=bending_[i];
    if (!i || b.page!=bending_[i-1].page || b.previous!=bending_[i-1].previous) {
      if (pass) SDL_EndGPUComputePass(pass);
      SDL_GPUStorageBufferReadWriteBinding out{};
      out.buffer=b.previous ? b.page->previous : b.page->vertices;
      pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&out,1);
      if (!pass) {SDL_SubmitGPUCommandBuffer(cmd);return done(false);}
      SDL_BindGPUComputePipeline(pass,skinPipeline_);
    }
    SDL_GPUBuffer* inputs[]={b.skin->buffer,paletteBuffer_};
    SDL_BindGPUComputeStorageBuffers(pass,0,inputs,2);
    struct {uint32_t vertices,joints; float scale; uint32_t first,bone,pad[3];} p{b.skin->vertices,b.bones,b.scale,b.vertex,b.bone,{}};
    SDL_PushGPUComputeUniformData(cmd,0,&p,sizeof(p));
    SDL_DispatchGPUCompute(pass,(p.vertices+63)/64,1,1);
    if (!b.previous) {
      ++skins.bodies;
      skins.points+=p.vertices;
    }
  }
  if (pass) SDL_EndGPUComputePass(pass);
  return done(SDL_SubmitGPUCommandBuffer(cmd));
}
