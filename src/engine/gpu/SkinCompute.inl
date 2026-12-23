// Allocate only for animated, private streams. Never change a shared mesh page.
bool Gpu::DispatchSkin(GpuMesh& mesh,const Skeleton& rig,const std::vector<glm::mat4>& palette)
{
  static_assert(sizeof(Vertex)==28 && sizeof(Skeleton::Influence)==16 && sizeof(glm::mat4)==64);
  if (uploadFailed_ || mesh.page || !mesh.vertexBuffer || rig.source.empty() ||
      rig.source.size()>Skeleton::maxVertices || rig.influences.size()!=rig.source.size() ||
      palette.empty() || palette.size()>Skeleton::maxJoints) return false;
  const auto count=uint32_t(rig.source.size());
  const uint32_t bones=uint32_t(palette.size())*64,bytes=count*44;
  bool init=!mesh.skinSource;
  if (!init && (!mesh.skinPalette || mesh.skinCount!=count || mesh.skinBones!=bones)) return false;
  // Skin last frame's pose again beside this one, for per-pixel motion.
  bool twice=keepPoses && !init && &mesh!=&previewMesh_ && mesh.skinPose.size()==palette.size();
  if (twice && !mesh.skinPrevious) {
    twice=memory.FitsOptional(8*1024*1024+count*28ull+bones);
    if (twice) {
      mesh.skinPreviousPalette=CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,bones);
      mesh.skinPrevious=CreateBuffer(SDL_GPU_BUFFERUSAGE_VERTEX|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,count*28);
      twice=mesh.skinPreviousPalette && mesh.skinPrevious;
    }
  }
  uint32_t upload=bones+(init?bytes:0)+(twice?bones:0);
  if ((init && skinBytes_+bytes+bones>16*1024*1024) ||
      !memory.FitsOptional(8*1024*1024+3ull*upload+count*84ull)) return false;
  if (!skinAttempted_) {
    skinAttempted_=true;
    auto code=ReadBinaryFile(shaderDir_+"skin_pose.comp.spv");
    if (!code || code->empty()) return false;
    SDL_GPUComputePipelineCreateInfo p{};
    p.code=code->data(); p.code_size=code->size();
    p.entrypoint="CSMain"; p.format=SDL_GPU_SHADERFORMAT_SPIRV;
    p.num_readonly_storage_buffers=2;p.num_readwrite_storage_buffers=1;p.num_uniform_buffers=1;
    p.threadcount_x=64;p.threadcount_y=p.threadcount_z=1;
    skinPipeline_=SDL_CreateGPUComputePipeline(device_,&p);
  }
  if (!skinPipeline_) return false;
  auto* source=mesh.skinSource;
  auto* matrices=mesh.skinPalette;
  auto* target=mesh.vertexBuffer;
  SDL_GPUTransferBuffer* staging=nullptr;
  SDL_GPUCommandBuffer* cmd=nullptr;
  auto fail=[&] {
    if (cmd) SDL_CancelGPUCommandBuffer(cmd);
    if (staging) SDL_ReleaseGPUTransferBuffer(device_,staging);
    if (init) {
      if (source) ReleaseBuffer(source);
      if (matrices) ReleaseBuffer(matrices);
      if (target && target!=mesh.vertexBuffer) ReleaseBuffer(target);
    }
    return false;
  };
  if (init) {
    source=CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,bytes);
    matrices=CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,bones);
    target=CreateBuffer(SDL_GPU_BUFFERUSAGE_VERTEX|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,count*28);
    if (!source || !matrices || !target) return fail();
  }
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;info.size=upload;
  staging=SDL_CreateGPUTransferBuffer(device_,&info);
  if (!staging) return fail();
  auto* mapped=static_cast<unsigned char*>(SDL_MapGPUTransferBuffer(device_,staging,false));
  if (!mapped) return fail();
  std::memcpy(mapped,palette.data(),bones);
  if (twice) std::memcpy(mapped+bones,mesh.skinPose.data(),bones);
  if (init) for (uint32_t i=0;i<count;++i) {
    auto* record=mapped+bones+44*i;
    std::memcpy(record,&rig.source[i],28);
    std::memcpy(record+28,&rig.influences[i],16);
    mesh.skinRadius=std::max(mesh.skinRadius,glm::length(rig.source[i].position));
  }
  SDL_UnmapGPUTransferBuffer(device_,staging);
  // Convex skin weights keep the result inside the union of transformed source bounds.
  glm::vec3 lo(-mesh.skinRadius),hi(mesh.skinRadius);
  for (auto& m:palette) {
    auto center=glm::vec3(m[3])*rig.scale;
    auto extent=(glm::abs(glm::vec3(m[0]))+glm::abs(glm::vec3(m[1]))+glm::abs(glm::vec3(m[2])))*
                (mesh.skinRadius*std::abs(rig.scale));
    lo=glm::min(lo,center-extent);hi=glm::max(hi,center+extent);
  }
  if (!glm::all(glm::lessThan(glm::max(glm::abs(lo),glm::abs(hi)),glm::vec3(1e6f)))) return fail();
  cmd=SDL_AcquireGPUCommandBuffer(device_);
  if (!cmd) return fail();
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if (!copy) return fail();
  SDL_GPUTransferBufferLocation src{staging,0};
  SDL_GPUBufferRegion dst{matrices,0,bones};
  SDL_UploadToGPUBuffer(copy,&src,&dst,!init);
  if (init) {
    src.offset=bones;
    dst={source,0,bytes};
    SDL_UploadToGPUBuffer(copy,&src,&dst,false);
  }
  if (twice) {
    src.offset=bones;
    dst={mesh.skinPreviousPalette,0,bones};
    SDL_UploadToGPUBuffer(copy,&src,&dst,true);
  }
  SDL_EndGPUCopyPass(copy);
  auto skin=[&](SDL_GPUBuffer* pose,SDL_GPUBuffer* out) {
    SDL_GPUStorageBufferReadWriteBinding output{out,!init};
    auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&output,1);
    if (!pass) return false;
    SDL_BindGPUComputePipeline(pass,skinPipeline_);
    SDL_GPUBuffer* inputs[]={source,pose};
    SDL_BindGPUComputeStorageBuffers(pass,0,inputs,2);
    struct Params {uint32_t vertices,joints;float scale;uint32_t pad;};
    Params p{count,uint32_t(palette.size()),rig.scale,0};
    SDL_PushGPUComputeUniformData(cmd,0,&p,sizeof(p));
    SDL_DispatchGPUCompute(pass,(count+63)/64,1,1);
    SDL_EndGPUComputePass(pass);
    return true;
  };
  if (!skin(matrices,target) || (twice && !skin(mesh.skinPreviousPalette,mesh.skinPrevious))) return fail();
  bool ok=SDL_SubmitGPUCommandBuffer(cmd);
  cmd=nullptr;
  if (!ok) {uploadFailed_=true;return fail();}
  SDL_ReleaseGPUTransferBuffer(device_,staging);
  if (init) {
    ReleaseBuffer(mesh.vertexBuffer);
    mesh.vertexBuffer=target;
    mesh.skinSource=source;mesh.skinPalette=matrices;
    mesh.skinCount=count;mesh.skinBones=bones;
    mesh.skinBytes=bytes+bones;skinBytes_+=mesh.skinBytes;
  }
  if (twice) mesh.skinFrame=frame;
  mesh.skinPose=keepPoses ? palette : std::vector<glm::mat4>{};
  mesh.boundsMin=lo;mesh.boundsMax=hi;mesh.occluders={};
  static uint64_t version=uint64_t(1)<<62;
  mesh.shadowRevision=++version;
  return true;
}
