// Included in Renderer.cpp, inside namespace cave.
static constexpr uint32_t plantCounts=8*4; // bytes: four lists, asked, flowers, spare

unsigned PlantStats::Triangles() const {
  unsigned sum=0;
  for (int k=0;k<4;++k) sum+=lists[k]*plant::indices[k]/3;
  return sum;
}

void Plants::Release(Gpu& gpu) {
  auto* dev=gpu.Device();
  for (auto* p:{grow_,push_,count_}) if (p) SDL_ReleaseGPUComputePipeline(dev,p);
  for (auto* p:{color_,depth_,motion_}) if (p) SDL_ReleaseGPUGraphicsPipeline(dev,p);
  for (auto* b:{tiles_,samples_,jobsBuffer_,plants_,counts_,draws_,pushed_,shape_,cover_}) if (b) gpu.ReleaseBuffer(b);
  for (auto* t:{staging_[0],staging_[1],answers_[0],answers_[1]}) if (t) SDL_ReleaseGPUTransferBuffer(dev,t);
  const auto keep=options;
  const auto level=ground;
  *this={};
  options=keep;
  ground=level;
}

bool Plants::Init(Gpu& gpu,SDL_GPUTextureFormat color) {
  if (ready_ || failed_) return ready_;
  failed_=true;
  auto* dev=gpu.Device();
  const auto kernel=[&](const char* name,unsigned samplers,unsigned reads,unsigned writes,unsigned blocks,unsigned x,unsigned y) {
    const auto bytes=ReadBinaryFile(std::string(SDL_GetBasePath())+"shaders/"+name+".comp.spv");
    if (!bytes || bytes->empty()) return static_cast<SDL_GPUComputePipeline*>(nullptr);
    SDL_GPUComputePipelineCreateInfo p{};
    p.code=bytes->data();
    p.code_size=bytes->size();
    p.format=SDL_GPU_SHADERFORMAT_SPIRV;
    p.entrypoint="CSMain";
    p.num_samplers=samplers;
    p.num_readonly_storage_buffers=reads;
    p.num_readwrite_storage_buffers=writes;
    p.num_uniform_buffers=blocks;
    p.threadcount_x=x; p.threadcount_y=y; p.threadcount_z=1;
    return SDL_CreateGPUComputePipeline(dev,&p);
  };
  grow_=kernel("plant_place",1,6,2,2,64,1);
  push_=kernel("plant_push",0,0,1,1,8,8);
  count_=kernel("plant_count",0,0,2,1,1,1);
  if (!grow_ || !push_ || !count_) return false;

  auto* vertex=gpu.LoadShader("plant",SDL_GPU_SHADERSTAGE_VERTEX,{.storageBuffers=3,.uniformBuffers=1});
  auto* pixel=gpu.LoadShader("plant",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=2,.uniformBuffers=2});
  auto* empty=gpu.LoadShader("shadow",SDL_GPU_SHADERSTAGE_FRAGMENT,{});
  auto* move=gpu.LoadShader("plant_motion",SDL_GPU_SHADERSTAGE_VERTEX,{.storageBuffers=2,.uniformBuffers=1});
  auto* moved=gpu.LoadShader("plant_motion",SDL_GPU_SHADERSTAGE_FRAGMENT,{.samplers=1,.uniformBuffers=1});
  const auto target=ColorTarget(color,false),velocity=ColorTarget(SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,false);
  SDL_GPUGraphicsPipelineCreateInfo info{};
  info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_NONE; // a leaf has two sides
  info.rasterizer_state.front_face=SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.depth_stencil_state.enable_depth_test=true;
  info.depth_stencil_state.enable_depth_write=true;
  info.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
  info.target_info.has_depth_stencil_target=true;
  info.target_info.depth_stencil_format=gpu.DepthFormat();
  if (vertex && pixel) {
    info.vertex_shader=vertex;
    info.fragment_shader=pixel;
    info.target_info.color_target_descriptions=&target;
    info.target_info.num_color_targets=1;
    color_=SDL_CreateGPUGraphicsPipeline(dev,&info);
  }
  if (vertex && empty) {
    info.vertex_shader=vertex;
    info.fragment_shader=empty;
    info.target_info.color_target_descriptions=nullptr;
    info.target_info.num_color_targets=0;
    depth_=SDL_CreateGPUGraphicsPipeline(dev,&info);
  }
  if (move && moved) {
    SDL_GPUGraphicsPipelineCreateInfo flat{};
    flat.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    flat.vertex_shader=move;
    flat.fragment_shader=moved;
    flat.target_info.color_target_descriptions=&velocity;
    flat.target_info.num_color_targets=1;
    motion_=SDL_CreateGPUGraphicsPipeline(dev,&flat);
  }
  for (auto* s:{vertex,pixel,empty,move,moved}) if (s) SDL_ReleaseGPUShader(dev,s);
  if (!color_ || !depth_) return false;

  unsigned total=0;
  for (int k=0;k<4;++k) {shapeFirst_[k]=total; total+=plant::indices[k]*plant::PlantGroup;}
  shape_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_INDEX,total*4);
  counts_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,plantCounts);
  draws_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_INDIRECT|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,4*2*sizeof(SDL_GPUIndexedIndirectDrawCommand));
  constexpr uint32_t pushBytes=plant::pushSide*plant::pushSide*16;
  pushed_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,pushBytes);
  for (auto*& t:answers_) {
    SDL_GPUTransferBufferCreateInfo back{};
    back.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    back.size=plantCounts;
    t=SDL_CreateGPUTransferBuffer(dev,&back);
    if (!t) return false;
  }
  if (!shape_ || !counts_ || !draws_ || !pushed_) return false;
  bytes_=total*4+plantCounts+pushBytes+160;
  ready_=true;
  failed_=false;
  return true;
}

// Sixty-four plants of one shape after another, the same for every instance.
static std::vector<uint32_t> PlantShapes() {
  std::vector<uint32_t> out;
  const auto ribbon=[](std::vector<uint32_t>& t,unsigned rows) { // edges in pairs, then the tip
    for (unsigned k=0;k+1<rows;++k) {
      const unsigned a=2*k;
      t.insert(t.end(),{a,a+1,a+3,a,a+3,a+2});
    }
    const unsigned a=2*(rows-1);
    t.insert(t.end(),{a,a+1,a+2});
  };
  for (int list=0;list<4;++list) {
    std::vector<uint32_t> one;
    if (list==0) ribbon(one,4);
    if (list==3) ribbon(one,2);
    if (list==1) for (unsigned k=0;k<15;k+=5) one.insert(one.end(),{k,k+1,k+3,k,k+3,k+2,k+2,k+3,k+4});
    if (list==2) one={0,1,2,3,4,5,6,7,8};
    if (list==3) {
      for (unsigned p=0;p<13;++p) {
        const unsigned a=5+5*p;
        one.insert(one.end(),{a,a+1,a+3,a,a+3,a+2,a+2,a+3,a+4});
      }
      for (unsigned k=0;k<6;++k) one.insert(one.end(),{70+k,70+(k+1)%6,76});
    }
    SDL_assert(one.size()==plant::indices[list]);
    for (unsigned n=0;n<plant::PlantGroup;++n) for (auto v:one) out.push_back(v+n*plant::corners[list]);
  }
  return out;
}

// One number decides how rich the meadow is. Less first makes the far blades wider, then ends them
// sooner. The ground below has their colour, so it takes over where they end.
Plants::Budget Plants::BudgetAt(float level,float pixel) const {
  return {pixel,glm::clamp(1.05f/std::pow(level,.7f),.6f,4.f),glm::clamp(level,.8f,3.f),glm::clamp(52.f*std::pow(level,.4f),20.f,220.f),.7f*middleShape_};
}

double Plants::Count(const DrivenScene::View& from,const Budget& budget,bool list) {
  const auto frustum=Frustum::FromViewProjection(from.vp);
  const auto eye=from.eye;
  const auto distance=[&](glm::vec3 lo,glm::vec3 hi) {return glm::distance(eye,glm::clamp(eye,lo,hi));};
  const float whole=plant::PlantTile*plant::PlantTile;
  double sum=0;
  if (list) seen_.clear();
  for (const auto& [key,resident]:residents_) {
    const auto& piece=*resident.piece;
    const auto& look=looks_[lookOf_[piece.land]];
    const auto own=plant::PlantBudgetOf(budget.pixel,budget.wide,budget.cover,budget.reach,budget.split,look.width,look.height,look.amount);
    const glm::vec3 over(0,look.height*2.2f+.05f,0);
    if (distance(piece.lo,piece.hi+over)>=own.reach || !frustum.Intersects(piece.lo,piece.hi+over)) continue;
    for (uint32_t k=0;k<piece.tiles.size();++k) {
      const auto& box=piece.boxes[k];
      const auto hi=box.hi+over;
      const float away=distance(box.lo,hi);
      if (away>=own.reach || !frustum.Intersects(box.lo,hi)) continue;
      const auto to=eye-.5f*(box.lo+box.hi);
      const float far0=glm::length(to),slope=glm::clamp(glm::dot(box.normal,to)/std::max(far0,.01f),0.f,1.f);
      // The planned number is the most any spot of the tile can want. The shader asks per plant.
      const auto rise=[](float s) {return s/std::sqrt(std::max(1-s*s,1e-4f));};
      const float bend=std::min(.98f,slope+.06f+1.4f/std::max(far0,1.4f));
      if (list) {
        Seen s{away,resident.first+k,0,0,0};
        s.blades=uint32_t(std::ceil(plant::PlantAmount(own,away,rise(bend))*whole*box.share*1.12f));
        if (box.flowers && look.flowers>0) s.flowers=uint32_t(std::ceil(plant::PlantFlowerMost*whole));
        if (look.herbs>0 && away<herbReach_) s.herbs=uint32_t(std::ceil(plant::PlantHerbMost*whole));
        if (s.blades || s.flowers || s.herbs) seen_.push_back(s);
        sum+=s.blades;
      } else sum+=plant::PlantAmount(own,std::max(far0-.4f,.5f),rise(slope))*whole*box.share;
    }
  }
  return sum;
}

bool Plants::Prepare(Gpu& gpu,SDL_GPUCommandBuffer* cmd,unsigned frame,const PlantSettings& settings,const DrivenScene::View& from,
                     float pixel,double seconds,SDL_GPUTextureFormat color) {
  stats={};
  if (!ground || (ground->Empty() && residents_.empty())) {
    stats.status="Nothing grows in this level";
    last_=-1;
    return true;
  }
  if (!Init(gpu,color)) {
    stats.status="Plants need shaders this graphics card did not accept";
    return true;
  }
  const auto begin=SDL_GetTicksNS();
  if (!SendGround(gpu,cmd,from.eye,1.25f*std::max(BudgetAt(options.level,pixel).reach,options.wanted>0 ? 120.f : 0.f))) return false;
  stats.sendMs=float(SDL_GetTicksNS()-begin)*1e-6f;
  stats.pieces=unsigned(ground->pieces.size());
  stats.area=ground->area;
  for (const auto& [key,r]:residents_) stats.tiles+=unsigned(r.piece->tiles.size());
  if (residents_.empty() || !cover_) return true;
  stats.status="On";
  if (options.wanted==0) {
    stats.status="Zero plants asked for";
    last_=seconds;
    return true;
  }
  stats.counted=answer_.known;
  stats.asked=answer_.asked;
  stats.flowers=answer_.flowers;
  std::copy(std::begin(answer_.lists),std::end(answer_.lists),stats.lists);
  const auto listing=SDL_GetTicksNS();

  // Find the level that shows the wanted number: a guess from the ground in view, corrected by the
  // share of it that the graphics card really drew.
  float level=options.level;
  if (options.wanted>0) {
    const double wanted=options.wanted;
    const auto shown=[&](float l) {return Count(from,BudgetAt(l,pixel),false)*ratio_;};
    if (std::abs(shown(steer_)/wanted-1)>.01) {
      float low=.02f,high=40.f;
      for (int k=0;k<14;++k) {
        const float middle=std::sqrt(low*high);
        (shown(middle)<wanted ? low : high)=middle;
      }
      steer_=std::sqrt(low*high);
    }
    level=steer_;
  }
  level=glm::clamp(level,.02f,40.f);
  const float detail=glm::clamp(std::sqrt(level),.6f,2.2f);
  nearShape_=5.5f*detail;
  middleShape_=15.f*detail;
  flowerShape_=8.f*detail;
  herbReach_=18.f*detail;
  budget_=BudgetAt(level,pixel);
  stats.level=level;
  stats.wide=budget_.wide;
  stats.reach=budget_.reach;

  Count(from,budget_,true);
  planned_[frame]=options.wanted>0 ? Count(from,budget_,false) : 0;
  std::sort(seen_.begin(),seen_.end(),[](const Seen& a,const Seen& b) {return a.away<b.away;});
  jobs_.clear();
  unsigned room[4]{};
  for (const auto& s:seen_) {
    const unsigned list=s.away<nearShape_ ? 0 : s.away<middleShape_ ? 1 : 2;
    for (unsigned first=0;first<s.blades;first+=plant::PlantGroup) {
      const unsigned n=std::min(plant::PlantGroup,s.blades-first);
      jobs_.push_back({s.tile,first,n,list});
      room[list]+=n;
    }
    const unsigned head=s.away<flowerShape_ ? 3 : 2;
    for (unsigned first=0;first<s.flowers;first+=plant::PlantGroup) {
      const unsigned n=std::min(plant::PlantGroup,s.flowers-first);
      jobs_.push_back({s.tile,first,n,head|256});
      room[head]+=n;
    }
    for (unsigned first=0;first<s.herbs;first+=plant::PlantGroup) {
      const unsigned n=std::min(plant::PlantGroup,s.herbs-first);
      jobs_.push_back({s.tile,first,n,3|512});
      room[3]+=n;
    }
  }
  if (jobs_.size()>65535) jobs_.resize(65535); // groups of one dispatch, nearest first
  unsigned total=0;
  for (int k=0;k<4;++k) {regions_[k]=total; total+=room[k];}
  stats.seen=unsigned(seen_.size());
  stats.placed=total;
  if (jobs_.empty()) return true;

  auto* dev=gpu.Device();
  if (jobs_.size()>jobsRoom_) {
    const uint32_t next=std::min<uint32_t>(65535,uint32_t(jobs_.size())*5/4+256);
    if (jobsBuffer_) gpu.ReleaseBuffer(jobsBuffer_);
    jobsBuffer_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,next*sizeof(Job));
    jobsRoom_=jobsBuffer_ ? next : 0;
    if (!jobsBuffer_) return false;
  }
  if (total>plantsRoom_) {
    const uint32_t next=total+total/4+4096;
    if (!gpu.memory.FitsOptional(uint64_t(next)*sizeof(plant::Record),8*MemoryBudget::MiB)) {
      stats.status="Not enough graphics memory for this many plants";
      stats.placed=0;
      return true;
    }
    if (plants_) gpu.ReleaseBuffer(plants_);
    plants_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE|SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,next*sizeof(plant::Record));
    plantsRoom_=plants_ ? next : 0;
    if (!plants_) return false;
  }
  const auto shapes=shapeSent_ ? std::vector<uint32_t>{} : PlantShapes();
  const uint32_t jobBytes=uint32_t(jobs_.size()*sizeof(Job)),shapeBytes=uint32_t(shapes.size()*4),bytes=plantCounts+jobBytes+shapeBytes;
  if (bytes>stagingRoom_[frame]) {
    SDL_GPUTransferBufferCreateInfo t{};
    t.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    t.size=bytes+bytes/4+4096;
    if (!gpu.memory.Allow(t.size)) return false;
    if (staging_[frame]) SDL_ReleaseGPUTransferBuffer(dev,staging_[frame]);
    staging_[frame]=SDL_CreateGPUTransferBuffer(dev,&t);
    stagingRoom_[frame]=staging_[frame] ? t.size : 0;
    if (!staging_[frame]) return false;
  }
  auto* mapped=static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev,staging_[frame],false));
  if (!mapped) return false;
  std::memset(mapped,0,plantCounts);
  std::memcpy(mapped+plantCounts,jobs_.data(),jobBytes);
  if (shapeBytes) std::memcpy(mapped+plantCounts+jobBytes,shapes.data(),shapeBytes);
  SDL_UnmapGPUTransferBuffer(dev,staging_[frame]);
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if (!copy) return false;
  const auto send=[&](uint32_t offset,SDL_GPUBuffer* to,uint32_t size) {
    const SDL_GPUTransferBufferLocation src{staging_[frame],offset};
    const SDL_GPUBufferRegion region{to,0,size};
    SDL_UploadToGPUBuffer(copy,&src,&region,false);
  };
  send(0,counts_,plantCounts);
  send(plantCounts,jobsBuffer_,jobBytes);
  if (shapeBytes) send(plantCounts+jobBytes,shape_,shapeBytes);
  SDL_EndGPUCopyPass(copy);
  shapeSent_=true;

  // What walks here, nearest first. The window of small cells follows the camera.
  const double before=last_<0 ? seconds : last_;
  const float passed=float(glm::clamp(seconds-before,0.,.1));
  constexpr float cell=.125f;
  const glm::ivec2 window=glm::ivec2(glm::floor(glm::vec2(from.eye.x,from.eye.z)/cell))-int(plant::pushSide)/2;
  auto feet=options.feet;
  const auto near0=[&](const glm::vec4& a) {return glm::distance(glm::vec3(a),from.eye);};
  std::erase_if(feet,[&](const glm::vec4& f) {return near0(f)>.5f*plant::pushSide*cell+f.w;});
  std::sort(feet.begin(),feet.end(),[&](auto& a,auto& b) {return near0(a)<near0(b);});
  if (feet.size()>plant::mostFeet) feet.resize(plant::mostFeet);
  moves_.assign(feet.size(),glm::vec4(0));
  for (size_t k=0;k<feet.size() && k<feet_.size() && passed>0;++k) {
    const glm::vec2 way=glm::vec2(feet[k].x,feet[k].z)-glm::vec2(feet_[k].x,feet_[k].z);
    if (glm::length(way)<2*passed*10) moves_[k]=glm::vec4(way/passed,0,0);
  }
  feet_=std::move(feet);
  pushOn_|=!feet_.empty();
  place_.viewProj=from.vp;
  place_.eye={from.eye,float(seconds)};
  // Gusts travel by the metre, so a new wind speed does not make them jump. The front of a gust outruns the mean.
  const auto wind=settings.Wind();
  const double speed=1.6*glm::length(wind)+.6;
  if (travel_<0) travel_=std::fmod(seconds,3600.)*speed;
  const double travelled=travel_;
  travel_+=(seconds-before>=0 && seconds-before<.5 ? seconds-before : 0)*speed;
  place_.wind={wind,glm::clamp(settings.gusts,0.f,1.5f),float(seconds-passed)};
  place_.budget={budget_.pixel,budget_.wide,budget_.cover,budget_.reach};
  place_.travel={float(travel_),float(travelled),herbReach_,0};
  place_.shapes={nearShape_,middleShape_,0,4};
  place_.push={glm::vec2(window),cell,pushOn_};
  place_.regions={regions_[0],regions_[1],regions_[2],regions_[3]};
  place_.view={from.size,0,0};
  window_=forget_ ? window : window_;
  plant::Push push{};
  if (pushOn_) {
    push.window={glm::vec2(window),glm::vec2(window_)};
    push.settings={passed,cell,float(feet_.size()),forget_ ? 1.f : 0.f};
    std::copy(feet_.begin(),feet_.end(),push.feet);
    std::copy(moves_.begin(),moves_.end(),push.moves);
    SDL_GPUStorageBufferReadWriteBinding out{};
    out.buffer=pushed_;
    auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&out,1);
    if (!pass) return false;
    SDL_BindGPUComputePipeline(pass,push_);
    SDL_PushGPUComputeUniformData(cmd,0,&push,sizeof(push));
    SDL_DispatchGPUCompute(pass,plant::pushSide/8,plant::pushSide/8,1);
    SDL_EndGPUComputePass(pass);
    forget_=false;
  }
  window_=window;
  last_=seconds;
  stats.on=true;
  stats.listMs=float(SDL_GetTicksNS()-listing)*1e-6f;
  stats.bytes=bytes_+GroundBytes()+uint64_t(jobsRoom_)*sizeof(Job)+uint64_t(plantsRoom_)*sizeof(plant::Record)+stagingRoom_[0]+stagingRoom_[1];
  return true;
}

bool Plants::Place(SDL_GPUCommandBuffer* cmd,unsigned frame,const FrameUniforms& fu,SDL_GPUTexture* sunMap,SDL_GPUSampler* sampler,
                   SDL_GPUBuffer* depth,bool usable) {
  if (!Ready()) return true;
  place_.view.z=usable && depth;
  {
    SDL_GPUStorageBufferReadWriteBinding out[2]{};
    out[0].buffer=plants_;
    out[1].buffer=counts_;
    auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,out,2);
    if (!pass) return false;
    SDL_BindGPUComputePipeline(pass,grow_);
    const SDL_GPUTextureSamplerBinding sun{sunMap,sampler};
    SDL_BindGPUComputeSamplers(pass,0,&sun,1);
    SDL_GPUBuffer* reads[]={jobsBuffer_,tiles_,samples_,depth ? depth : samples_,pushed_,cover_};
    SDL_BindGPUComputeStorageBuffers(pass,0,reads,6);
    SDL_PushGPUComputeUniformData(cmd,0,&place_,sizeof(place_));
    SDL_PushGPUComputeUniformData(cmd,1,&fu,sizeof(fu));
    SDL_DispatchGPUCompute(pass,uint32_t(jobs_.size()),1,1);
    SDL_EndGPUComputePass(pass);
  }
  SDL_GPUStorageBufferReadWriteBinding out[2]{};
  out[0].buffer=counts_;
  out[1].buffer=draws_;
  auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,out,2);
  if (!pass) return false;
  SDL_BindGPUComputePipeline(pass,count_);
  const struct {glm::uvec4 indices,firsts;} shapes{{plant::indices[0],plant::indices[1],plant::indices[2],plant::indices[3]},
                                                  {shapeFirst_[0],shapeFirst_[1],shapeFirst_[2],shapeFirst_[3]}};
  SDL_PushGPUComputeUniformData(cmd,0,&shapes,sizeof(shapes));
  SDL_DispatchGPUCompute(pass,1,1,1);
  SDL_EndGPUComputePass(pass);
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if (!copy) return false;
  const SDL_GPUBufferRegion region{counts_,0,plantCounts};
  const SDL_GPUTransferBufferLocation to{answers_[frame],0};
  SDL_DownloadFromGPUBuffer(copy,&region,&to);
  SDL_EndGPUCopyPass(copy);
  pending_[frame]=true;
  return true;
}

void Plants::Read(Gpu& gpu,unsigned frame) {
  if (!std::exchange(pending_[frame],false)) return;
  const auto* data=static_cast<const uint32_t*>(SDL_MapGPUTransferBuffer(gpu.Device(),answers_[frame],false));
  if (!data) return;
  answer_.known=true;
  std::copy_n(data,4,answer_.lists);
  answer_.asked=data[4];
  answer_.flowers=data[5];
  stats.counted=true;
  stats.asked=answer_.asked;
  stats.flowers=answer_.flowers;
  std::copy_n(data,4,stats.lists);
  if (planned_[frame]>1 && stats.Drawn()) ratio_=glm::clamp(float(stats.Drawn()/planned_[frame]),.02f,3.f);
  SDL_UnmapGPUTransferBuffer(gpu.Device(),answers_[frame]);
}

void Plants::Submit(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,void* block,unsigned size,glm::uvec4& list,unsigned lists) {
  SDL_GPUBuffer* reads[]={plants_,cover_};
  SDL_BindGPUVertexStorageBuffers(pass,0,reads,2);
  const SDL_GPUBufferBinding shape{shape_,0};
  SDL_BindGPUIndexBuffer(pass,&shape,SDL_GPU_INDEXELEMENTSIZE_32BIT);
  constexpr uint32_t stride=sizeof(SDL_GPUIndexedIndirectDrawCommand);
  for (unsigned k=0;k<4;++k) if (lists>>k&1) {
    list=glm::uvec4(regions_[k],plant::corners[k],k,options.showLists);
    SDL_PushGPUVertexUniformData(cmd,0,block,size);
    SDL_DrawGPUIndexedPrimitivesIndirect(pass,draws_,2*k*stride,2);
  }
}

void Plants::FillDraw(plant::Draw& b,const FrameUniforms& fu,const Light& light) const {
  b.viewProj=fu.viewProj;
  b.eye={glm::vec3(fu.cameraPos),middleShape_};
  b.sunDir=fu.sunDir;
  b.sunColor={glm::vec3(fu.sunColor),1.05f};
  b.skyTop={glm::vec3(fu.skyTop),fu.params.y};
  b.lowLight=glm::vec4(glm::vec3(fu.ground),budget_.pixel);
  b.cloudBand=light.band;
  b.cloudPlace=light.place;
  b.limits={budget_.reach,0,0,0};
}

void Plants::DrawColor(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const FrameUniforms& fu,const Light& light,
                       const SDL_GPUTextureSamplerBinding* air) {
  if (!Ready()) return;
  plant::Draw block{};
  FillDraw(block,fu,light);
  SDL_BindGPUGraphicsPipeline(pass,color_);
  SDL_BindGPUFragmentSamplers(pass,0,air,2);
  SDL_BindGPUVertexStorageBuffers(pass,2,&light.sun,1);
  Submit(cmd,pass,&block,sizeof(block),block.list,15);
}

void Plants::DrawDepth(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const FrameUniforms& fu,const Light& light) {
  if (!Ready()) return;
  plant::Draw block{};
  FillDraw(block,fu,light);
  SDL_BindGPUGraphicsPipeline(pass,depth_);
  SDL_BindGPUVertexStorageBuffers(pass,2,&light.sun,1);
  Submit(cmd,pass,&block,sizeof(block),block.list,15);
}

void Plants::DrawMotion(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const glm::mat4& raster,const glm::mat4& now,const glm::mat4& before,
                        const SDL_GPUTextureSamplerBinding& depth) {
  if (!Moving()) return;
  plant::Motion block{raster,now,before,{glm::vec3(place_.eye),middleShape_},{},{budget_.pixel,0,0,0}};
  SDL_BindGPUGraphicsPipeline(pass,motion_);
  SDL_BindGPUFragmentSamplers(pass,0,&depth,1);
  Submit(cmd,pass,&block,sizeof(block),block.list,1|2|8); // far blades move less than a pixel
}
