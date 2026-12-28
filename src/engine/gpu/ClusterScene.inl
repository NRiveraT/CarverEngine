// Included in Renderer.cpp, inside namespace cave.
ClusterView ClusterView::From(const glm::mat4& vp,glm::vec2 size) {
  const auto row=[&](int k) {return glm::vec4(vp[0][k],vp[1][k],vp[2][k],vp[3][k]);};
  const auto x=row(0),y=row(1),w=row(3);
  ClusterView view{vp,{},size,glm::length(glm::vec3(y))*size.y*.5f};
  // The eye is where all three are zero. A flat view has the same w everywhere.
  const float ahead=glm::length(glm::vec3(w));
  if(ahead<=1e-6f) {view.scale/=std::max(std::abs(w.w),1e-6f); return view;}
  const auto m=glm::transpose(glm::mat3(glm::vec3(x),glm::vec3(y),glm::vec3(w)));
  view.eye=glm::vec4(-(glm::inverse(m)*glm::vec3(x.w,y.w,w.w)),1);
  view.scale/=ahead;
  return view;
}

bool ClusterScene::Init(Gpu& gpu) {
  static_assert(sizeof(Work)==16 && sizeof(List)==16);
  if(failed) return false;
  if(cull_ && pack_) return true;
  cull_=SceneKernel(gpu.Device(),"cluster_cull",0,4,1,workRows,1);
  pack_=SceneKernel(gpu.Device(),"cluster_pack",0,4,3,listWorks,1);
  failed=!cull_ || !pack_;
  return !failed;
}

void ClusterScene::Release(Gpu& gpu) {
  for(auto** b:{&rows_,&works_,&lists_,&masks_,&commands_,&counts_}) {
    if(*b) gpu.ReleaseBuffer(*b);
    *b=nullptr;
  }
  for(auto** p:{&cull_,&pack_}) {
    if(*p) SDL_ReleaseGPUComputePipeline(gpu.Device(),*p);
    *p=nullptr;
  }
  *this={};
}

bool ClusterScene::Fit(Gpu& gpu,const Demand& demand,unsigned views) {
  if(!Init(gpu)) return false;
  ++round_;
  size_t fresh=0;
  for(const auto& set:demand.sets) {
    const auto it=entries_.find(set->id);
    if(it!=entries_.end()) it->second.used=round_;
    else fresh+=set->rows.size();
  }
  const auto drop=[&](uint64_t age) {
    std::erase_if(entries_,[&](const auto& e) {
      if(round_-e.second.used<age) return false;
      heap_.Give(e.second.first,e.second.count);
      return true;
    });
  };
  drop(8);
  constexpr auto read=SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,write=SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
  // A bigger buffer in place of another. Submitted frames keep theirs until they are done.
  const auto grow=[&](SDL_GPUBuffer*& buffer,uint32_t& room,size_t wanted,size_t least,SDL_GPUBufferUsageFlags usage,size_t size) {
    if(wanted<=room && buffer) return true;
    const size_t next=std::max(least,wanted+wanted/4);
    if(next*size>UINT32_MAX || !gpu.memory.FitsOptional(next*size,16*MemoryBudget::MiB)) return false;
    auto* bigger=gpu.CreateBuffer(usage,uint32_t(next*size));
    if(!bigger) return false;
    if(buffer) gpu.ReleaseBuffer(buffer);
    buffer=bigger;
    room=uint32_t(next);
    return true;
  };
  // Rows first. Whoever does not fit into the holes waits for a bigger buffer.
  std::vector<const std::shared_ptr<const ClusterSet>*> late;
  const auto place=[&](const std::shared_ptr<const ClusterSet>& set) {
    if(entries_.contains(set->id)) return true;
    const auto at=heap_.Take(uint32_t(set->rows.size()));
    if(!at) return false;
    entries_[set->id]={*at,uint32_t(set->rows.size()),round_,true,set};
    std::copy(set->rows.begin(),set->rows.end(),mirror_.begin()+*at);
    dirty_.push_back({*at,*at+uint32_t(set->rows.size())});
    return true;
  };
  for(const auto& set:demand.sets) if(!set->rows.empty() && !place(set)) late.push_back(&set);
  if(!late.empty()) {
    size_t more=0;
    for(auto* set:late) more+=(*set)->rows.size();
    const auto had=rowRoom_;
    if(!grow(rows_,rowRoom_,had+more,8192,read,sizeof(ClusterRow))) return false;
    mirror_.resize(rowRoom_);
    heap_.Give(had,rowRoom_-had);
    dirty_.assign(1,{0,had});
    for(const auto& [_,e]:entries_) if(e.first>=had) dirty_.push_back({e.first,e.first+e.count});
    for(auto* set:late) if(!place(*set)) return false;
  }
  // Lists: at most one for every work, and once more by material.
  const auto usage=read;
  const uint32_t lists=uint32_t(2*demand.works);
  uint32_t workRoom=workRoom_,listRoom=listRoom_;
  if(demand.works>workRoom_ || !works_) {
    if(!grow(works_,workRoom,demand.works,256,usage,sizeof(Work))) return false;
    if(!grow(lists_,listRoom,lists,512,usage,sizeof(List))) return false;
    views_=0;
  }
  const uint32_t room=std::max<uint32_t>(uint32_t(demand.commands),1024);
  if(room>commandRoom_ || views_<views) {
    // Commands, answers and counts for the camera, its colour pass and the shadow views.
    // Where memory is short, fewer shadow views have them, and the rest draw items whole.
    const uint32_t commands=std::max(commandRoom_,room+room/4);
    for(unsigned n=views;n;n/=2) {
      const uint64_t a=uint64_t(n+1)*commands*20,b=uint64_t(n)*workRoom*4,c=(uint64_t(n+1)*listRoom)*4;
      if(a>UINT32_MAX || !gpu.memory.FitsOptional(a+b+c,16*MemoryBudget::MiB)) continue;
      auto* first=gpu.CreateBuffer(write|SDL_GPU_BUFFERUSAGE_INDIRECT,uint32_t(a));
      auto* second=gpu.CreateBuffer(read|write,uint32_t(b));
      auto* third=gpu.CreateBuffer(write|SDL_GPU_BUFFERUSAGE_INDIRECT,uint32_t(c));
      if(!first || !second || !third) {
        for(auto* buffer:{first,second,third}) if(buffer) gpu.ReleaseBuffer(buffer);
        failed=true;
        return false;
      }
      for(auto* buffer:{commands_,masks_,counts_}) if(buffer) gpu.ReleaseBuffer(buffer);
      commands_=first;
      masks_=second;
      counts_=third;
      commandRoom_=commands;
      views_=n;
      break;
    }
    if(!views_ || room>commandRoom_) {workRoom_=0; return false;}
  }
  workRoom_=workRoom;
  listRoom_=listRoom;
  bytes_=size_t(rowRoom_)*sizeof(ClusterRow)+size_t(workRoom_)*(sizeof(Work)+4*views_)+size_t(listRoom_)*(sizeof(List)+4*(views_+1))+
         size_t(commandRoom_)*20*(views_+1);
  return true;
}

void ClusterScene::MarkRows() {
  markedRound_=round_;
  marked_=forest;
  std::unordered_map<uint64_t,bool> near;
  near.reserve(shown.size());
  for(const auto& s:shown) near[s.set]=s.near;
  if(forest) {
    present_.assign(forest->rows.size(),0);
    for(const auto& s:shown) if(const auto o=forest->owners.find(s.set);o!=forest->owners.end())
      if(const auto e=entries_.find(s.set);e!=entries_.end()) std::fill_n(present_.begin()+o->second,e->second.count,uint8_t(s.near ? 3 : 1));
    forest->Mark(present_,state_);
  }
  for(auto& [id,entry]:entries_) {
    const auto it=near.find(id);
    const bool displaced=it!=near.end() && it->second;
    const uint32_t* linked=nullptr;
    if(forest) if(const auto o=forest->owners.find(id);o!=forest->owners.end()) linked=&o->second;
    const bool plain=!linked && !displaced;
    if(plain && entry.plain) continue;
    entry.plain=plain;
    uint32_t from=nothing,to=0;
    for(uint32_t r=0;r<entry.count;++r) {
      auto row=entry.set->rows[r];
      if(linked) {
        const auto& link=forest->rows[*linked+r];
        row.above=link.above;
        row.aboveError=link.error;
        row.state=state_[*linked+r];
      } else if(displaced) row.state=ClusterRow::Displaced;
      auto& have=mirror_[entry.first+r];
      if(have==row) continue;
      have=row;
      from=std::min(from,r);
      to=r+1;
    }
    if(to) dirty_.push_back({entry.first+from,entry.first+to});
  }
}

bool ClusterScene::Upload(Gpu& gpu,SDL_GPUCommandBuffer* cmd) {
  // Neighbours go in one piece.
  std::sort(dirty_.begin(),dirty_.end());
  std::vector<std::pair<uint32_t,uint32_t>> spans;
  for(const auto& d:dirty_) {
    if(!spans.empty() && d.first<=spans.back().second+8) spans.back().second=std::max(spans.back().second,d.second);
    else spans.push_back(d);
  }
  dirty_.clear();
  std::vector<List> all;
  if(listsDirty_) {
    all.reserve(batches.size()+colours.size());
    for(const auto& b:batches) all.push_back(b.list);
    for(const auto& c:colours) all.push_back(c.list);
    if(works.size()>workRoom_ || all.size()>listRoom_) return false;
  }
  size_t bytes=(listsDirty_ ? works.size()*sizeof(Work)+all.size()*sizeof(List) : 0);
  for(const auto& [a,b]:spans) bytes+=size_t(b-a)*sizeof(ClusterRow);
  if(!bytes) return true;
  if(bytes>UINT32_MAX || !gpu.memory.Allow(bytes)) return false;
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size=uint32_t(bytes);
  auto* staging=SDL_CreateGPUTransferBuffer(gpu.Device(),&info);
  auto* to=staging ? static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(gpu.Device(),staging,false)) : nullptr;
  if(!to) {
    if(staging) SDL_ReleaseGPUTransferBuffer(gpu.Device(),staging);
    return false;
  }
  struct Copy {SDL_GPUBuffer* buffer; uint32_t from,at,size;};
  std::vector<Copy> copies;
  uint32_t used=0;
  const auto add=[&](SDL_GPUBuffer* buffer,uint32_t at,const void* data,size_t size) {
    if(!size) return;
    std::memcpy(to+used,data,size);
    copies.push_back({buffer,used,at,uint32_t(size)});
    used+=uint32_t(size);
  };
  for(const auto& [a,b]:spans) add(rows_,a*uint32_t(sizeof(ClusterRow)),&mirror_[a],size_t(b-a)*sizeof(ClusterRow));
  if(listsDirty_) {
    add(works_,0,works.data(),works.size()*sizeof(Work));
    add(lists_,0,all.data(),all.size()*sizeof(List));
  }
  SDL_UnmapGPUTransferBuffer(gpu.Device(),staging);
  auto* pass=SDL_BeginGPUCopyPass(cmd);
  if(pass) {
    for(const auto& c:copies) {
      const SDL_GPUTransferBufferLocation from{staging,c.from};
      const SDL_GPUBufferRegion region{c.buffer,c.at,c.size};
      SDL_UploadToGPUBuffer(pass,&from,&region,false);
    }
    SDL_EndGPUCopyPass(pass);
    listsDirty_=false;
  }
  SDL_ReleaseGPUTransferBuffer(gpu.Device(),staging);
  return pass!=nullptr;
}

bool ClusterScene::Cull(SDL_GPUCommandBuffer* cmd,const Targets& with,const ClusterView& from,float pixels,unsigned view,uint32_t flags,bool byColour,uint32_t total) {
  if(!active || failed || view>=views_ || works.empty()) return !failed;
  counted_=gpuApi.DrawIndirectCount!=nullptr;
  constexpr unsigned width=1024;
  const auto run=[&](SDL_GPUComputePipeline* pipeline,std::span<SDL_GPUBuffer* const> in,std::span<SDL_GPUBuffer* const> out,const auto& uniform,size_t groups) {
    SDL_GPUStorageBufferReadWriteBinding targets[3]{};
    for(size_t i=0;i<out.size();++i) targets[i].buffer=out[i];
    auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,targets,Uint32(out.size()));
    if(!pass) {failed=true; return;}
    SDL_BindGPUComputePipeline(pass,pipeline);
    SDL_BindGPUComputeStorageBuffers(pass,0,in.data(),Uint32(in.size()));
    SDL_PushGPUComputeUniformData(cmd,0,&uniform,sizeof(uniform));
    SDL_DispatchGPUCompute(pass,Uint32(std::min<size_t>(groups,width)),Uint32((groups+width-1)/width),1);
    SDL_EndGPUComputePass(pass);
  };
  const uint32_t masks=view*workRoom_;
  {
    const struct {glm::mat4 vp; glm::vec4 eye; glm::uvec4 control; glm::vec4 screen;} u{
      from.vp,from.eye,{works.size(),masks,flags,width},{from.size,from.scale,pixels}};
    SDL_GPUBuffer* in[]={with.scene,rows_,works_,with.depth};
    run(cull_,in,std::array{masks_},u,works.size());
  }
  // The colour pass of the camera has its own commands and counts, behind those of all views.
  const uint32_t place=byColour ? views_ : view;
  const uint32_t lists=uint32_t(byColour ? colours.size() : batches.size());
  if(!lists || failed) return !failed;
  const struct {glm::uvec4 from,to;} u{{lists,byColour ? batches.size() : 0,masks,width},
    {place*commandRoom_,CountAt(place),counted_ ? 0u : 1u,total}};
  SDL_GPUBuffer* in[]={rows_,works_,lists_,masks_};
  run(pack_,in,std::array{commands_,counts_,with.totals},u,lists);
  return !failed;
}

void ClusterScene::Draw(SDL_GPURenderPass* pass,unsigned view,unsigned batch) const {
  const auto& list=batches[batch].list;
  const uint32_t at=(view*commandRoom_+list.command)*20;
  if(counted_) gpuApi.DrawIndirectCount(pass,commands_,at,counts_,(CountAt(view)+batch)*4,list.room);
  else SDL_DrawGPUIndexedPrimitivesIndirect(pass,commands_,at,list.room);
}

void ClusterScene::DrawColour(SDL_GPURenderPass* pass,unsigned colour) const {
  const auto& list=colours[colour].list;
  const uint32_t at=(views_*commandRoom_+list.command)*20;
  if(counted_) gpuApi.DrawIndirectCount(pass,commands_,at,counts_,(CountAt(views_)+colour)*4,list.room);
  else SDL_DrawGPUIndexedPrimitivesIndirect(pass,commands_,at,list.room);
}
