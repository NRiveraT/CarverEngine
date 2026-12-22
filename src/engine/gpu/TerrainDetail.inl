// Included by Renderer.cpp inside namespace cave. Only the render thread
// touches the device. Every job owns a small immutable snapshot.
struct TerrainDetail {
  using Refine=TerrainRefinement;
  using View=Refine::View;
  using Result=Refine::Result;
  GpuMesh buffers;
  std::vector<Refine::Range> ranges;
  std::future<Result> job;
  View last{};
  uint64_t revision=0,pending=0,generation=0;
  unsigned added=0;
  bool current=false;
  uint64_t retryAt=0;

  // Scan the resident height channels once per immutable map revision.
  // All triplanar samples, mip filters and slope blends are convex. Allow
  // one UNORM rounding step per generated mip, then cap by the shader pad.
  struct Peak {
    uint64_t hash=0;
    float amplitude=.5f;
    float Bound(glm::vec4 info,const TexturePages& pages) {
      if(!(info.x>0)) return 0;
      const size_t layer=size_t(info.z),stride=4*TexturePages::side*TexturePages::side;
      if(layer>=pages.hashes.size() || layer>=pages.pixels.size()/stride) return .5f*info.x;
      if(hash!=pages.hashes[layer]) {
        hash=pages.hashes[layer];
        int peak=0;
        for(size_t j=layer*stride+3;j<(layer+1)*stride;j+=4)
          peak=std::max(peak,std::abs(2*int(pages.pixels[j])-255));
        amplitude=std::min(.5f,(.5f*peak+7.f)/255.f);
      }
      return info.x*amplitude;
    }
  } base,cliff;

  void Bounds(View& view,const RockShellUniforms& shell,const TexturePages& pages) {
    view.baseBound=base.Bound(shell.baseInfo,pages);
    view.cliffBound=cliff.Bound(shell.cliffInfo,pages);
    view.pad=std::max(view.baseBound,view.cliffBound);
    const auto& c=shell.cliff;
    if(c.x<c.y) view.baseAbove=std::max(.001f,c.y+.72f*std::abs(c.z)*std::min(.4f,c.y-c.x)+.001f);
  }

  void Release(Gpu& gpu) {
    if(job.valid()) job.wait();
    if(buffers.vertexBuffer) gpu.ReleaseBuffer(buffers.vertexBuffer);
    if(buffers.indexBuffer) gpu.ReleaseBuffer(buffers.indexBuffer);
    buffers={};
  }

  const Refine::Range* Find(const DrawItem& item) const {
    if(!item.terrainSource || !item.solidBehind || item.wireframe || !item.mesh) return nullptr;
    for(auto& range:ranges)
      if(item.mesh->shadowRevision==range.revision) return &range;
    return nullptr;
  }
  static glm::uvec2 Remap(const Refine::Range& r,const DrawItem& item) {
    const auto first=r.first[item.firstIndex/3];
    return {first,r.first[(item.firstIndex+item.IndexCount())/3]-first};
  }

  bool Upload(Gpu& gpu,SDL_GPUCommandBuffer* cmd,const MeshData& mesh) {
    if(mesh.vertices.empty() || mesh.indices.empty() ||
       mesh.vertices.size()>Refine::vertexBytes/sizeof(Vertex) ||
       mesh.indices.size()>Refine::indexBytes/sizeof(uint32_t)) return false;
    auto* dev=gpu.Device();
    const uint32_t vb=uint32_t(mesh.vertices.size()*sizeof(Vertex));
    const uint32_t ib=uint32_t(mesh.indices.size()*sizeof(uint32_t));
    const auto bytes=vb+ib;
    const size_t reserve=buffers.vertexBuffer ? 0 : Refine::vertexBytes+Refine::indexBytes;
    if(!gpu.memory.FitsOptional(reserve+bytes+MemoryBudget::MiB)) return false;
    if(!buffers.vertexBuffer) {
      auto* vertex=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_VERTEX,uint32_t(Refine::vertexBytes));
      if(!vertex) return false;
      auto* index=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_INDEX,uint32_t(Refine::indexBytes));
      if(!index) { gpu.ReleaseBuffer(vertex); return false; }
      buffers.vertexBuffer=vertex;
      buffers.indexBuffer=index;
    }
    if(!gpu.memory.Allow(bytes)) return false;
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size=bytes;
    auto* staging=SDL_CreateGPUTransferBuffer(dev,&info);
    if(!staging) return false;
    auto* data=static_cast<unsigned char*>(SDL_MapGPUTransferBuffer(dev,staging,false));
    if(!data) { SDL_ReleaseGPUTransferBuffer(dev,staging); return false; }
    std::memcpy(data,mesh.vertices.data(),vb);
    std::memcpy(data+vb,mesh.indices.data(),ib);
    SDL_UnmapGPUTransferBuffer(dev,staging);
    auto* pass=SDL_BeginGPUCopyPass(cmd);
    if(!pass) { SDL_ReleaseGPUTransferBuffer(dev,staging); return false; }
    // Queue-ordered copies into the same fixed capacity. Never cycle buffers
    // or expose the index and vertex halves of different generations.
    SDL_GPUTransferBufferLocation fromV{staging,0},fromI{staging,vb};
    SDL_GPUBufferRegion toV{buffers.vertexBuffer,0,vb},toI{buffers.indexBuffer,0,ib};
    SDL_UploadToGPUBuffer(pass,&fromV,&toV,false);
    SDL_UploadToGPUBuffer(pass,&fromI,&toI,false);
    SDL_EndGPUCopyPass(pass);
    SDL_ReleaseGPUTransferBuffer(dev,staging);
    return true;
  }

  static std::vector<Refine::Source> Snapshot(const View& view,const std::vector<DrawItem>& items) {
    struct Candidate {float distance; uint64_t id; const MeshData* mesh;};
    std::array<Candidate,Refine::maxChunks> near{};
    size_t count=0;
    auto frustum=Frustum::FromViewProjection(view.vp);
    for(auto& item:items) {
      auto* m=item.terrainSource;
      if(!m || !item.IndexCount() || item.wireframe || !item.solidBehind) continue;
      auto lo=item.mesh->boundsMin,hi=item.mesh->boundsMax;
      float d=glm::length(glm::clamp(view.eye,lo,hi)-view.eye);
      float guard=.35f+.15f*d+view.pad;
      if(!(d<12) || !frustum.Intersects(lo-guard,hi+guard)) continue;
      const auto id=item.mesh->shadowRevision;
      size_t i=0;
      while(i<count && (near[i].distance<d || (near[i].distance==d && near[i].id<id))) ++i;
      if(i==near.size() || (i<count && near[i].id==id)) continue;
      count=std::min(count+1,near.size());
      for(size_t j=count-1;j>i;--j) near[j]=near[j-1];
      near[i]={d,id,m};
    }
    std::vector<Refine::Source> sources;
    sources.reserve(count);
    size_t bytes=0,faces=0;
    for(size_t i=0;i<count;++i) {
      auto& m=*near[i].mesh;
      if(m.indices.size()>3*(Refine::maxFaces-faces) ||
         m.vertices.size()>Refine::inputBytes/sizeof(Vertex)) continue;
      const auto cost=m.vertices.size()*sizeof(Vertex)+m.indices.size()*sizeof(uint32_t);
      if(cost>Refine::inputBytes-bytes) continue;
      sources.push_back({near[i].id,m});
      bytes+=cost;
      faces+=m.indices.size()/3;
    }
    return sources;
  }

  bool Update(Gpu& gpu,SDL_GPUCommandBuffer* cmd,const View& view,const std::vector<DrawItem>& items) try {
    uint64_t stamp=14695981039346656037ull;
    bool found=false;
    for(auto& item:items) {
      if(!item.solidBehind || item.wireframe || !item.IndexCount()) continue;
      // Old per-vertex bakes index the exact uploaded vertex stream.
      // Never refine just the unmapped part of a baked or preview surface.
      if(!item.terrainSource || !item.staticSurface || item.terrainVolume || item.model!=glm::mat4(1) ||
         !item.mesh->shadowRevision || item.mesh->indexCount!=item.terrainSource->indices.size() ||
         item.mesh->vertexCount!=item.terrainSource->vertices.size() ||
         item.firstIndex%3 || item.IndexCount()%3) return false;
      stamp=(stamp^item.mesh->shadowRevision)*1099511628211ull;
      found=true;
    }
    if(!found || SDL_GetTicks()<retryAt) return false;
    if(revision!=stamp) {
      ranges.clear();
      added=0;
      current=false;
      revision=stamp;
    }
    if(job.valid() && job.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
      auto result=job.get();
      if(stamp==pending && result.view.SameSurface(view) &&
         glm::distance(result.view.eye,view.eye)<2.f && glm::dot(result.view.forward,view.forward)>.7f) {
        if(!result.added || Upload(gpu,cmd,result.mesh)) {
          // The source revision can remain unchanged across different
          // camera cuts. Only publish a new shadow key after a real upload.
          if(result.added) ++generation;
          ranges=std::move(result.ranges);
          added=result.added;
          last=result.view;
          current=true;
        } else retryAt=SDL_GetTicks()+500;
      }
    }
    if(!job.valid() && (!current || !last.Close(view))) {
      const size_t reserve=buffers.vertexBuffer ? 0 : Refine::vertexBytes+Refine::indexBytes;
      if(!gpu.memory.FitsOptional(reserve+Refine::vertexBytes+Refine::indexBytes+MemoryBudget::MiB)) {
        retryAt=SDL_GetTicks()+500;
        return false;
      }
      auto snapshot=Snapshot(view,items);
      if(snapshot.empty()) {
        ranges.clear();
        added=0;
        last=view;
        current=true;
      } else {
        pending=stamp;
        job=std::async(std::launch::async,Refine::Build,view,std::move(snapshot));
      }
    }
    return current && added && last.SameSurface(view) &&
           glm::distance(last.eye,view.eye)<2.f && glm::dot(last.forward,view.forward)>.7f;
  } catch(const std::exception&) {
    retryAt=SDL_GetTicks()+500;
    return false;
  }
};
