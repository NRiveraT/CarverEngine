// Included in Renderer.cpp, inside namespace cave.
void DrivenScene::Destroy(Gpu& gpu,Storage& s) {
  for(auto* b:{s.scene,s.commands,s.multi,s.ids}) if(b) gpu.ReleaseBuffer(b);
  for(auto* t:s.staging) if(t) SDL_ReleaseGPUTransferBuffer(gpu.Device(),t);
  s={};
}

bool DrivenScene::Create(Gpu& gpu,Layout size,Storage& s) {
  // Storage buffers are charged by CreateBuffer. The two uploads, one per
  // frame in flight, are charged here.
  if(!gpu.memory.Allow(2ull*size.StagingBytes())) return false;
  constexpr auto read=SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
  constexpr auto vertex=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
  constexpr auto write=SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
  s.scene=gpu.CreateBuffer(read|vertex,size.RecordBytes());
  s.ids=gpu.CreateBuffer(write|vertex,size.IdBytes());
  s.commands=gpu.CreateBuffer(read|write|SDL_GPU_BUFFERUSAGE_INDIRECT,size.CommandBytes());
  s.multi=gpu.CreateBuffer(write|SDL_GPU_BUFFERUSAGE_INDIRECT,size.MultiBytes());
  SDL_GPUTransferBufferCreateInfo t{};
  t.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  t.size=size.StagingBytes();
  for(auto& b:s.staging) b=SDL_CreateGPUTransferBuffer(gpu.Device(),&t);
  if(s.scene && s.ids && s.commands && s.multi && s.staging[0] && s.staging[1]) return true;
  Destroy(gpu,s);
  return false;
}

void DrivenScene::Grow(Gpu& gpu,size_t wanted) {
  const unsigned next=SceneTable::Fit(wanted);
  if(!ready || next<=table.capacity) return;
  const Layout size{next};
  if(!gpu.memory.FitsOptional(size.Total()+16ull*MemoryBudget::MiB)) return;
  Storage larger;
  if(!Create(gpu,size,larger)) return;
  // Submitted frames keep the old buffers alive until their fence signals.
  Destroy(gpu,storage);
  storage=larger;
  table.capacity=next;
  table.records.resize(next);
  resident.clear();
  places.clear();
}

void DrivenScene::Release(Gpu& gpu) {
  auto* dev=gpu.Device();
  Destroy(gpu,storage);
  clusters.Release(gpu);
  for(auto* b:{depth,grid}) if(b) gpu.ReleaseBuffer(b);
  for(auto*& t:totals) {
    if(t) SDL_ReleaseGPUTransferBuffer(dev,t);
    t=nullptr;
  }
  pending[0]=pending[1]=Answer::None;
  depthCells=0;
  depthReady=false;
  for(auto* p:{cull,reduce,cluster}) if(p) SDL_ReleaseGPUComputePipeline(dev,p);
  for(auto* p:{prepass,depthMulti}) if(p) SDL_ReleaseGPUGraphicsPipeline(dev,p);
  depth=grid=nullptr;
  resident.clear();
  places.clear();
  cull=reduce=cluster=nullptr;
  prepass=depthMulti=nullptr;
  ready=active=false;
}

static SDL_GPUComputePipeline* SceneKernel(SDL_GPUDevice* dev,const char* name,unsigned samplers,unsigned reads,unsigned writes,unsigned x,unsigned y) {
    auto bytes=ReadBinaryFile(std::string(SDL_GetBasePath())+"shaders/"+name+".comp.spv");
    if(!bytes || bytes->empty()) return static_cast<SDL_GPUComputePipeline*>(nullptr);
    SDL_GPUComputePipelineCreateInfo p{};
    p.code=bytes->data();
    p.code_size=bytes->size();
    p.format=SDL_GPU_SHADERFORMAT_SPIRV;
    p.entrypoint="CSMain";
    p.num_samplers=samplers;
    p.num_readonly_storage_buffers=reads;
    p.num_readwrite_storage_buffers=writes;
    p.num_uniform_buffers=1;
    p.threadcount_x=x; p.threadcount_y=y; p.threadcount_z=1;
    return SDL_CreateGPUComputePipeline(dev,&p);
}

bool DrivenScene::Init(Gpu& gpu) {
  if(failed) return false;
  auto* dev=gpu.Device();
  auto pipeline=[&](auto... args){return SceneKernel(dev,args...);};
  // Leave room for the foreground frame. The default GPU path should
  // decline optional storage before the hard allocation guard is hit.
  unsigned wanted=options.lights && !grid ? gridBytes : 0;
  if(!ready && (options.camera || options.shadows)) wanted+=Size().Total();
  if(wanted && !gpu.memory.FitsOptional(wanted+16ull*MemoryBudget::MiB)) return false;
  // Light-only mode needs just a 386 KiB output, no scene staging.
  if(options.lights && !grid) {
    cluster=pipeline("scene_grid",0,1,1,64,1);
    if(cluster) grid=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE|
                                      SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,gridBytes);
    if(!grid) {failed=true;return false;}
  }
  if(ready || (!options.camera && !options.shadows)) return true;
  failed=true;
  cull=pipeline("scene_cull",0,2,3,64,1);
  reduce=pipeline("scene_depth",1,0,1,8,8);
  if(!cull || !reduce) return false;
  if(!Create(gpu,Size(),storage)) return false;
  for(auto*& t:totals) {
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size=totalsBytes;
    t=SDL_CreateGPUTransferBuffer(dev,&info);
    if(!t) return false;
  }
  // Culling always binds the pyramid. It gets its size with the first one.
  if(!FitDepth(gpu,glm::uvec2(1))) return false;
  table.records.resize(table.capacity);
  ready=true;
  failed=false;
  return true;
}

SceneSpan DrivenScene::Span(const DrawItem& item) const {
  return active ? table.spans[size_t(&item-base)] : SceneSpan{};
}

// Send the records that differ from the GPU copy. They keep their offset in
// staging, and nearby edits share one region.
bool DrivenScene::Upload(Gpu& gpu,SDL_GPUCommandBuffer* cmd,unsigned frame) {
  constexpr unsigned gap=8, size=sizeof(SceneRecord);
  const auto& data=table.records;
  const auto count=table.used;
  stats.records=count;
  std::vector<std::pair<unsigned,unsigned>> spans;
  for(auto [begin,end]:dirty) for(unsigned i=begin;i<end;++i) {
    if(i<resident.size() && !std::memcmp(&data[i],&resident[i],size)) continue;
    ++stats.changed;
    if(!spans.empty() && i-spans.back().second<=gap) spans.back().second=i+1;
    else spans.push_back({i,i+1});
  }
  if(spans.empty()) return true;
  auto* dst=static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(gpu.Device(),storage.staging[frame],false));
  if(!dst) return false;
  for(auto [first,last]:spans) std::memcpy(dst+first*size,&data[first],(last-first)*size);
  SDL_UnmapGPUTransferBuffer(gpu.Device(),storage.staging[frame]);
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if(!copy) return false;
  for(auto [first,last]:spans) {
    SDL_GPUTransferBufferLocation src{storage.staging[frame],first*size};
    SDL_GPUBufferRegion region{storage.scene,first*size,(last-first)*size};
    SDL_UploadToGPUBuffer(copy,&src,&region,false);
  }
  SDL_EndGPUCopyPass(copy);
  if(resident.size()<count) resident.resize(count);
  for(auto [first,last]:spans) std::copy(data.begin()+first,data.begin()+last,resident.begin()+first);
  return true;
}

void DrivenScene::Split() {
  segments.clear();
  for(unsigned r=0;r<runs.size();++r) {
    const auto& run=runs[r];
    if(run.refined) continue;
    bool open=false;
    for(unsigned n=0;n<run.members;++n) {
      const unsigned i=order[run.order+n];
      const auto span=table.spans[i];
      if(!span.count) continue;
      if(open && !std::memcmp(&shading[i],&shading[segments.back().item],sizeof(SceneShading)))
        segments.back().count+=span.count;
      else segments.push_back({r,i,span.first,span.count});
      open=true;
    }
  }
}

void DrivenScene::Cull(SDL_GPUCommandBuffer* cmd,const View& from,unsigned view,Phase phase,bool shell) {
  static_assert(sizeof(SDL_GPUIndexedIndirectDrawCommand)==20);
  if(!active || !table.used || view>=views || failed) return;
  if(phase==Recull) stats.hiz=true;
  Parameters p{from.vp,{table.used,view,unsigned(phase),unsigned(shell)},
                  {glm::vec2(from.size),0,0},{counting,Slots(),0,0}};
  // The second look at the camera's draws counts them again.
  if(counting && phase==Recull) {
    auto zero=p;
    zero.control.z=ZeroCamera;
    Dispatch(cmd,&zero,sizeof(zero),Slots()/64);
  }
  Dispatch(cmd,&p,sizeof(p),(table.used+63)/64);
}

void DrivenScene::Dispatch(SDL_GPUCommandBuffer* cmd,const void* parameters,unsigned size,unsigned groups) {
  if(failed) return;
  SDL_GPUStorageBufferReadWriteBinding outputs[3]{};
  outputs[0].buffer=storage.commands;
  outputs[1].buffer=storage.ids;
  outputs[2].buffer=storage.multi;
  auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,outputs,3);
  if(!pass) {failed=true;return;}
  SDL_BindGPUComputePipeline(pass,cull);
  SDL_GPUBuffer* sources[]={storage.scene,depth};
  SDL_BindGPUComputeStorageBuffers(pass,0,sources,2);
  SDL_PushGPUComputeUniformData(cmd,0,parameters,size);
  SDL_DispatchGPUCompute(pass,groups,1,1);
  SDL_EndGPUComputePass(pass);
}

bool DrivenScene::PrepareCounts(Gpu& gpu,SDL_GPUCommandBuffer* cmd,unsigned frame) {
  if(!active) return true;
  counting=options.drawCounts && options.multidraw && gpuApi.DrawIndirectCount && !runs.empty();
  Parameters zero{};
  zero.control.z=ZeroAll;
  zero.counting.y=Slots();
  if(!counting) {
    Dispatch(cmd,&zero,sizeof(zero),1); // the camera's totals alone
    return !failed;
  }
  constexpr uint32_t none=UINT32_MAX;
  const auto size=Size();
  const unsigned slots=size.slots;
  std::vector<uint32_t> next(2*slots,none);
  const auto place=[&](unsigned half,unsigned index,unsigned first,unsigned count) {
    for(unsigned n=0;n<count && first+n<slots;++n) next[2*(first+n)+half]=index<<16|n;
  };
  for(unsigned i=0;i<runs.size();++i) place(0,i,runs[i].first,runs[i].count);
  for(unsigned i=0;i<segments.size();++i) place(1,i,segments[i].first,segments[i].count);
  if(next!=places) {
    auto* dst=static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(gpu.Device(),storage.staging[frame],false));
    if(!dst) return false;
    std::memcpy(dst+size.RecordBytes(),next.data(),next.size()*4);
    SDL_UnmapGPUTransferBuffer(gpu.Device(),storage.staging[frame]);
    auto* copy=SDL_BeginGPUCopyPass(cmd);
    if(!copy) return false;
    SDL_GPUTransferBufferLocation src{storage.staging[frame],size.RecordBytes()};
    SDL_GPUBufferRegion region{storage.multi,size.MapAt()*4,2*slots*4};
    SDL_UploadToGPUBuffer(copy,&src,&region,false);
    SDL_EndGPUCopyPass(copy);
    places=std::move(next);
  }
  Dispatch(cmd,&zero,sizeof(zero),Slots()/64);
  return !failed;
}

bool DrivenScene::SendTotals(SDL_GPUCommandBuffer* cmd,unsigned frame) {
  if(!active || failed) return !failed;
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if(!copy) return false;
  const SDL_GPUBufferRegion region{storage.multi,Size().TotalsAt()*4,totalsBytes};
  const SDL_GPUTransferBufferLocation to{totals[frame],0};
  SDL_DownloadFromGPUBuffer(copy,&region,&to);
  SDL_EndGPUCopyPass(copy);
  pending[frame]=stats.hiz ? Answer::Tested : Answer::Whole;
  return true;
}

void DrivenScene::ReadTotals(Gpu& gpu,unsigned frame) {
  const auto answer=pending[frame];
  pending[frame]=Answer::None;
  if(answer==Answer::None) return;
  const auto* data=static_cast<const DrawTotals*>(SDL_MapGPUTransferBuffer(gpu.Device(),totals[frame],false));
  if(!data) return;
  stats.inView=data[0];
  stats.kept=data[answer==Answer::Tested ? 1 : 0];
  stats.counted=true;
  SDL_UnmapGPUTransferBuffer(gpu.Device(),totals[frame]);
}

void DrivenScene::DrawRange(SDL_GPURenderPass* pass,unsigned firstCommand,unsigned count,unsigned block,unsigned index) const {
  if(counting) gpuApi.DrawIndirectCount(pass,storage.multi,firstCommand*20,storage.multi,(Size().CountAt()+block*Slots()+index)*4,count);
  else SDL_DrawGPUIndexedPrimitivesIndirect(pass,storage.multi,firstCommand*20,count);
}

int DrivenScene::ShadowView(SDL_GPUCommandBuffer* cmd,const glm::mat4& vp,float texels,bool shell) {
  if(!active || !options.shadows || !table.used || nextView>=views || failed) return -1;
  unsigned view=nextView++;
  Cull(cmd,{vp},view,Whole,shell);
  // A map picks clusters by its own texels, so what it holds does not depend on the camera
  // and stays right while it is kept.
  if(ClustersIn(int(view)) && !clusters.Cull(cmd,{storage.scene,depth,storage.multi},ClusterView::From(vp,glm::vec2(texels)),
      ClusterPixels(),view,ClusterScene::Shadow|(shell ? ClusterScene::Near : 0u),false,ClusterScene::nothing)) failed=true;
  return failed ? -1 : int(view);
}

bool DrivenScene::CullClusters(SDL_GPUCommandBuffer* cmd,bool hidden,bool byColour,bool count) {
  if(!clusters.active) return true;
  const auto from=ClusterView::From(culling.vp,glm::vec2(culling.size));
  const auto total=count ? Size().TotalsAt()+(hidden ? 3u : 0u) : ClusterScene::nothing;
  if(!clusters.Cull(cmd,{storage.scene,depth,storage.multi},from,ClusterPixels(),0,
      (hidden ? ClusterScene::Hidden : 0u)|(displaced ? ClusterScene::Near : 0u),byColour,total)) failed=true;
  return !failed;
}

bool DrivenScene::FitDepth(Gpu& gpu,glm::uvec2 view) {
  using namespace pyramid;
  if(depth && PyramidStart(view,PyramidLevels)<=depthCells) return true;
  // Dragging the edge of a window must not ask for a new one every frame.
  if(depth) view=(view+255u)/256u*256u;
  const unsigned cells=PyramidStart(view,PyramidLevels);
  if(!gpu.memory.FitsOptional(4ull*cells,16*MemoryBudget::MiB)) return false;
  auto* larger=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,4*cells);
  if(!larger) return false;
  // Passes already recorded keep the old one until they have run.
  if(depth) gpu.ReleaseBuffer(depth);
  depth=larger;
  depthCells=cells;
  depthReady=false;
  return true;
}

void DrivenScene::Pyramid(SDL_GPUCommandBuffer* cmd,SDL_GPUTexture* texture,
                          SDL_GPUSampler* sampler,const SDL_GPUViewport& viewport) {
  using namespace pyramid;
  if(failed) return;
  const glm::uvec2 view(viewport.w,viewport.h);
  struct {glm::uvec4 region,next;} u{{viewport.x,viewport.y,view},{}};
  // Three levels a pass, the second from the last one of the first.
  static_assert(PyramidLevels%3==0);
  for(;u.next.x<PyramidLevels;u.next.x+=3) {
    SDL_GPUStorageBufferReadWriteBinding output{};
    output.buffer=depth;
    auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&output,1);
    if(!pass) {failed=true;return;}
    SDL_BindGPUComputePipeline(pass,reduce);
    const SDL_GPUTextureSamplerBinding input{texture,sampler};
    SDL_BindGPUComputeSamplers(pass,0,&input,1);
    SDL_PushGPUComputeUniformData(cmd,0,&u,sizeof(u));
    const auto groups=PyramidSize(view,u.next.x+2);
    SDL_DispatchGPUCompute(pass,groups.x,groups.y,1);
    SDL_EndGPUComputePass(pass);
  }
  depthReady=true;
}

void DrivenScene::Lights(SDL_GPUCommandBuffer* cmd,SDL_GPUBuffer* source,glm::vec3 eye,unsigned count,
                         const DistantLightDomain& domain,const ViewSlices& view) {
  if(failed || !grid || !options.lights || count<=ForwardGrid::threshold || count>256) return;
  SDL_GPUStorageBufferReadWriteBinding output{};
  output.buffer=grid;
  auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&output,1);
  if(!pass) {failed=true;return;}
  SDL_BindGPUComputePipeline(pass,cluster);
  SDL_BindGPUComputeStorageBuffers(pass,0,&source,1);
  struct {glm::vec4 eyeCount; DistantLightDomain distant; ViewSlices view;} params{{eye,float(count)},domain,view};
  SDL_PushGPUComputeUniformData(cmd,0,&params,sizeof(params));
  SDL_DispatchGPUCompute(pass,(ForwardGrid::cells+(view.slices.x>0 ? ViewSlices::cells : 0))/64,1,1);
  SDL_EndGPUComputePass(pass);
  stats.lights=true;
}
