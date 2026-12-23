// Included in Renderer.cpp, inside namespace cave.
void DrivenScene::Release(Gpu& gpu) {
  auto* dev=gpu.Device();
  for(auto* b:{scene,commands,multi,ids,depth,grid}) if(b) gpu.ReleaseBuffer(b);
  for(auto* t:staging) if(t) SDL_ReleaseGPUTransferBuffer(dev,t);
  for(auto* p:{cull,reduce,cluster}) if(p) SDL_ReleaseGPUComputePipeline(dev,p);
  for(auto* p:{mesh,prepass,depthMulti,shadowMulti,color,colorLit,colorProbe}) if(p) SDL_ReleaseGPUGraphicsPipeline(dev,p);
  scene=commands=multi=ids=depth=grid=nullptr;
  resident.clear();
  staging[0]=staging[1]=nullptr;
  cull=reduce=cluster=nullptr;
  mesh=prepass=depthMulti=shadowMulti=color=colorLit=colorProbe=nullptr;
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
  unsigned pending=options.lights && !grid ? gridBytes : 0;
  if(!ready && (options.camera || options.shadows)) pending+=total-gridBytes;
  if(pending && !gpu.memory.FitsOptional(pending+16ull*MemoryBudget::MiB)) return false;
  // Light-only mode needs just a 278 KiB output, no scene staging.
  if(options.lights && !grid) {
    cluster=pipeline("scene_grid",0,1,1,64,1);
    if(cluster) grid=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE|
                                      SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,gridBytes);
    if(!grid) {failed=true;return false;}
  }
  if(ready || (!options.camera && !options.shadows)) return true;
  // Reserve two fence-protected uploads. Storage buffers are charged
  // independently by CreateBuffer and never cycled or resized.
  if(!gpu.memory.Allow(2ull*recordBytes)) return false;
  failed=true;
  cull=pipeline("scene_cull",0,2,3,64,1);
  reduce=pipeline("scene_depth",1,0,1,8,8);
  if(!cull || !reduce) return false;
  constexpr auto read=SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
  constexpr auto vertex=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
  constexpr auto write=SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
  scene=gpu.CreateBuffer(read|vertex,recordBytes);
  ids=gpu.CreateBuffer(write|vertex,idBytes);
  commands=gpu.CreateBuffer(read|write|SDL_GPU_BUFFERUSAGE_INDIRECT,commandBytes);
  multi=gpu.CreateBuffer(write|SDL_GPU_BUFFERUSAGE_INDIRECT,multiBytes);
  depth=gpu.CreateBuffer(write|read,pyramidBytes);
  if(!scene || !ids || !commands || !multi || !depth) return false;
  SDL_GPUTransferBufferCreateInfo t{};
  t.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  t.size=recordBytes;
  for(auto& b:staging) if(!(b=SDL_CreateGPUTransferBuffer(dev,&t))) return false;
  table.records.resize(slots);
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
  auto* dst=static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(gpu.Device(),staging[frame],false));
  if(!dst) return false;
  for(auto [first,last]:spans) std::memcpy(dst+first*size,&data[first],(last-first)*size);
  SDL_UnmapGPUTransferBuffer(gpu.Device(),staging[frame]);
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if(!copy) return false;
  for(auto [first,last]:spans) {
    SDL_GPUTransferBufferLocation src{staging[frame],first*size};
    SDL_GPUBufferRegion region{scene,first*size,(last-first)*size};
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

void DrivenScene::Cull(SDL_GPUCommandBuffer* cmd,const glm::mat4& vp,unsigned view,
                       const SDL_GPUViewport& viewport,float scale,Phase phase,bool shell) {
  static_assert(sizeof(SDL_GPUIndexedIndirectDrawCommand)==20);
  if(!active || !table.used || view>=views || failed) return;
  struct Parameters {glm::mat4 vp;glm::uvec4 control;glm::vec4 screen;};
  if(view || (phase==Recull && (!stats.hiz || !DrivenSettings::FitsPyramid(viewport.w,viewport.h)))) phase=Whole;
  Parameters p{vp,{table.used,view,unsigned(phase),unsigned(view ? shell : options.lod)},
                  {viewport.w,viewport.h,scale,std::clamp(options.error,.25f,3.f)}};
  SDL_GPUStorageBufferReadWriteBinding outputs[3]{};
  outputs[0].buffer=commands;
  outputs[1].buffer=ids;
  outputs[2].buffer=multi;
  auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,outputs,3);
  if(!pass) {failed=true;return;}
  SDL_BindGPUComputePipeline(pass,cull);
  SDL_GPUBuffer* sources[]={scene,depth};
  SDL_BindGPUComputeStorageBuffers(pass,0,sources,2);
  SDL_PushGPUComputeUniformData(cmd,0,&p,sizeof(p));
  SDL_DispatchGPUCompute(pass,(table.used+63)/64,1,1);
  SDL_EndGPUComputePass(pass);
}

int DrivenScene::ShadowView(SDL_GPUCommandBuffer* cmd,const glm::mat4& vp,bool shell) {
  if(!active || !options.shadows || !table.used || nextView>=views || failed) return -1;
  unsigned view=nextView++;
  Cull(cmd,vp,view,{},0,Whole,shell);
  return failed ? -1 : int(view);
}

void DrivenScene::Pyramid(SDL_GPUCommandBuffer* cmd,SDL_GPUTexture* texture,
                          SDL_GPUSampler* sampler,const SDL_GPUViewport& viewport) {
  if(failed || !DrivenSettings::FitsPyramid(viewport.w,viewport.h)) return;
  glm::uvec4 region(viewport.x,viewport.y,viewport.w,viewport.h);
  SDL_GPUStorageBufferReadWriteBinding output{};
  output.buffer=depth;
  auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&output,1);
  if(!pass) {failed=true;return;}
  SDL_BindGPUComputePipeline(pass,reduce);
  SDL_GPUTextureSamplerBinding input{texture,sampler};
  SDL_BindGPUComputeSamplers(pass,0,&input,1);
  SDL_PushGPUComputeUniformData(cmd,0,&region,sizeof(region));
  SDL_DispatchGPUCompute(pass,(region.z+31)/32,(region.w+31)/32,1);
  SDL_EndGPUComputePass(pass);
  stats.hiz=true;
}

void DrivenScene::Lights(SDL_GPUCommandBuffer* cmd,SDL_GPUBuffer* source,glm::vec3 eye,unsigned count,
                         const DistantLightDomain& domain) {
  if(failed || !grid || !options.lights || count<=ForwardGrid::threshold || count>256) return;
  SDL_GPUStorageBufferReadWriteBinding output{};
  output.buffer=grid;
  auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&output,1);
  if(!pass) {failed=true;return;}
  SDL_BindGPUComputePipeline(pass,cluster);
  SDL_BindGPUComputeStorageBuffers(pass,0,&source,1);
  struct {glm::vec4 eyeCount; DistantLightDomain distant;} params{{eye,float(count)},domain};
  SDL_PushGPUComputeUniformData(cmd,0,&params,sizeof(params));
  SDL_DispatchGPUCompute(pass,ForwardGrid::cells/64,1,1);
  SDL_EndGPUComputePass(pass);
  stats.lights=true;
}
