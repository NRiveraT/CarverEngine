// Included in Renderer.cpp, inside namespace cave. Keeps the ground of the plants on the graphics card in
// step with the level: only squares near the camera, and only what is new.
namespace {
// The rows of a look as plant_cover.hlsli reads them.
constexpr uint32_t plantLookRows=12,plantPageRows=uint32_t(plant::CoverPage::side*plant::CoverPage::side*2/4);
std::array<glm::vec4,plantLookRows> PlantLookRow(const PlantLook& l) {
  const auto green=glm::clamp(l.green,0.f,1.f);
  std::array<glm::vec4,plantLookRows> r{};
  // Old grass is darker and bluer than the usual one, young grass lighter and yellower.
  r[0]={green*glm::vec3(.62f,.69f,.86f),l.height};
  r[1]={green,l.dry};
  r[2]={glm::min(green*glm::vec3(1.82f,1.42f,1.45f),glm::vec3(.9f)),l.flowers};
  r[3]={l.straw,l.amount};
  r[4]={l.soil,l.bare};
  r[5]={l.herb,l.herbs};
  r[6]={l.width,l.droop,l.sway,l.wild};
  r[7]={l.stalks,l.herbSize,l.flowerSize,l.litter};
  for (int k=0;k<3;++k) r[8+k]={l.flower[k].colour,float(l.flower[k].shape)};
  return r;
}
struct PlantTileRow {uint32_t at,land; float low,range;};
} // namespace

uint64_t Plants::GroundBytes() const {
  return uint64_t(tileRoom_)*(sizeof(PlantTileRow)+plant::PlantSamples*sizeof(plant::Sample))+
         16ull*(2+landRoom_+uint64_t(lookRoom_)*plantLookRows+tableRoom_+uint64_t(pageRoom_)*plantPageRows);
}

bool Plants::SendGround(Gpu& gpu,SDL_GPUCommandBuffer* cmd,glm::vec3 eye,float reach) {
  std::vector<uint8_t> data;
  struct Part {uint32_t from; SDL_GPUBuffer* to; uint32_t at,size;};
  std::vector<Part> parts;
  const auto send=[&](SDL_GPUBuffer* to,uint32_t at,const void* bytes,size_t size) {
    if (!size) return;
    parts.push_back({uint32_t(data.size()),to,at,uint32_t(size)});
    const auto* from=static_cast<const uint8_t*>(bytes);
    data.insert(data.end(),from,from+size);
  };
  const auto& level=*ground;

  // Squares near the camera. Those farther away than any plant leave their room to others.
  const auto away=[&](const plant::Piece& p) {return glm::distance(eye,glm::clamp(eye,p.lo,p.hi));};
  const bool changed=sent_!=level.version;
  if (changed) {
    std::set<const plant::Piece*> known;
    for (const auto& p:level.pieces) known.insert(p.get());
    for (auto r=residents_.begin();r!=residents_.end();) {
      if (known.contains(r->first)) {++r; continue;}
      heap_.Give(r->second.first,uint32_t(r->second.piece->tiles.size()));
      r=residents_.erase(r);
    }
  }
  std::erase_if(residents_,[&](const auto& r) {
    if (away(*r.second.piece)<reach+40) return false;
    heap_.Give(r.second.first,uint32_t(r.second.piece->tiles.size()));
    return true;
  });
  std::vector<std::pair<float,std::shared_ptr<const plant::Piece>>> missing;
  for (const auto& p:level.pieces) if (!p->samples.empty() && !residents_.contains(p.get()))
    if (const float d=away(*p);d<reach+12) missing.push_back({d,p});
  std::sort(missing.begin(),missing.end(),[](const auto& a,const auto& b) {return a.first<b.first;});
  const auto sendPiece=[&](const plant::Piece& p,uint32_t first) {
    std::vector<PlantTileRow> rows;
    for (const auto& t:p.tiles) rows.push_back({uint32_t(uint16_t(t.at.x))|uint32_t(uint16_t(t.at.y))<<16,t.land,t.low,t.range});
    send(tiles_,first*uint32_t(sizeof(PlantTileRow)),rows.data(),rows.size()*sizeof(PlantTileRow));
    constexpr uint32_t size=plant::PlantSamples*sizeof(plant::Sample);
    send(samples_,first*size,p.samples.data(),p.samples.size()*sizeof(plant::Sample));
  };
  for (const auto& [d,p]:missing) {
    const uint32_t count=uint32_t(p->tiles.size());
    auto first=heap_.Take(count);
    if (!first) {
      // More room, and everything once more: nearest first is not worth keeping two buffers alive.
      uint32_t need=count;
      for (const auto& [key,r]:residents_) need+=uint32_t(r.piece->tiles.size());
      for (const auto& [d2,q]:missing) if (!residents_.contains(q.get())) need+=uint32_t(q->tiles.size());
      const uint32_t next=std::max(1024u,need+need/4);
      constexpr uint32_t each=sizeof(PlantTileRow)+plant::PlantSamples*sizeof(plant::Sample);
      if (!gpu.memory.FitsOptional(2ull*next*each,16*MemoryBudget::MiB)) {
        stats.status="Not enough graphics memory for the ground of all plants";
        break;
      }
      for (auto** b:{&tiles_,&samples_}) if (*b) {gpu.ReleaseBuffer(*b); *b=nullptr;}
      tiles_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,next*uint32_t(sizeof(PlantTileRow)));
      samples_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,next*plant::PlantSamples*uint32_t(sizeof(plant::Sample)));
      tileRoom_=tiles_ && samples_ ? next : 0;
      if (!tileRoom_) return false;
      heap_=RangeHeap(next);
      parts.clear();
      data.clear();
      for (auto& [key,r]:residents_) {
        r.first=*heap_.Take(uint32_t(r.piece->tiles.size()));
        sendPiece(*r.piece,r.first);
      }
      first=heap_.Take(count);
      if (!first) break;
    }
    residents_[p.get()]={p,*first};
    sendPiece(*p,*first);
  }

  if (changed) {
    // Lands, looks and the picture for the distance.
    looks_.clear();
    lookOf_.clear();
    for (const auto& land:level.lands) {
      auto at=std::find(looks_.begin(),looks_.end(),land.look);
      if (at==looks_.end() && looks_.size()<512) at=looks_.insert(looks_.end(),land.look);
      lookOf_.push_back(at==looks_.end() ? 0 : uint32_t(at-looks_.begin()));
    }
    glm::ivec2 lo(INT_MAX),hi(INT_MIN);
    for (const auto& p:level.pages) {lo=glm::min(lo,p->at); hi=glm::max(hi,p->at);}
    glm::ivec2 size=level.pages.empty() ? glm::ivec2(0) : hi-lo+1;
    // A land very far away from the others: the table keeps to the pages around the camera.
    constexpr int widest=512;
    const glm::ivec2 middle(glm::floor(glm::vec2(eye.x,eye.z)/plant::CoverPage::metres));
    for (int k=0;k<2;++k) if (size[k]>widest) {lo[k]=glm::clamp(middle[k]-widest/2,lo[k],hi[k]-widest+1); size[k]=widest;}
    const uint32_t landRows=2*uint32_t(level.lands.size()),table=uint32_t(size.x*size.y+1)/2;
    std::map<std::pair<int,int>,std::shared_ptr<const plant::CoverPage>> now;
    for (const auto& p:level.pages) if (glm::all(glm::greaterThanEqual(p->at,lo)) && glm::all(glm::lessThan(p->at,lo+size))) now[{p->at.x,p->at.y}]=p;
    const bool grow=!cover_ || landRows>landRoom_ || looks_.size()>lookRoom_ || table>tableRoom_ || now.size()>pageRoom_;
    if (grow) {
      landRoom_=std::max(landRoom_,landRows+landRows/2+16);
      lookRoom_=std::max(lookRoom_,uint32_t(looks_.size())+8);
      tableRoom_=std::max(tableRoom_,table+table/2+32);
      pageRoom_=std::max(pageRoom_,uint32_t(now.size()+now.size()/2+16));
      const uint64_t bytes=16ull*(2+landRoom_+lookRoom_*plantLookRows+tableRoom_+uint64_t(pageRoom_)*plantPageRows);
      if (cover_) gpu.ReleaseBuffer(cover_);
      cover_=nullptr;
      pages_.clear();
      freePages_.clear();
      if (!gpu.memory.FitsOptional(2*bytes,16*MemoryBudget::MiB)) {
        landRoom_=lookRoom_=tableRoom_=pageRoom_=0;
        stats.status="Not enough graphics memory for the ground of all plants";
        return true;
      }
      cover_=gpu.CreateBuffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ|SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,uint32_t(bytes));
      if (!cover_) return false;
      for (uint32_t k=pageRoom_;k--;) freePages_.push_back(k);
    }
    const uint32_t looksAt=2+landRoom_,tableAt=looksAt+lookRoom_*plantLookRows,pagesAt=tableAt+tableRoom_;
    for (auto p=pages_.begin();p!=pages_.end();) {
      if (now.contains(p->first)) {++p; continue;}
      freePages_.push_back(p->second.slot);
      p=pages_.erase(p);
    }
    std::vector<glm::uvec2> cells(size_t(table)*2,glm::uvec2(0));
    for (const auto& [at,page]:now) {
      auto& kept=pages_[at];
      if (!kept.page) {kept.slot=freePages_.back(); freePages_.pop_back();}
      if (kept.page!=page) {
        kept.page=page;
        send(cover_,16*(pagesAt+kept.slot*plantPageRows),page->texels.data(),page->texels.size()*4);
      }
      cells[size_t(at.second-lo.y)*size.x+size_t(at.first-lo.x)]={kept.slot+1,glm::floatBitsToUint(page->base)};
    }
    std::vector<glm::uvec4> rows{{uint32_t(level.pages.empty() ? 0 : level.lands.size()),looksAt,tableAt,pagesAt},
                                 {uint32_t(lo.x),uint32_t(lo.y),uint32_t(size.x),uint32_t(size.y)}};
    for (size_t k=0;k<level.lands.size();++k) {
      const auto& land=level.lands[k];
      rows.push_back(glm::floatBitsToUint(glm::vec4(land.plan.origin,land.plan.axis)));
      rows.push_back({lookOf_[k],land.seed,0,0});
    }
    send(cover_,0,rows.data(),rows.size()*16);
    std::vector<glm::vec4> looks;
    for (const auto& look:looks_) {const auto r=PlantLookRow(look); looks.insert(looks.end(),r.begin(),r.end());}
    send(cover_,16*looksAt,looks.data(),looks.size()*16);
    send(cover_,16*tableAt,cells.data(),cells.size()*8);
    sent_=level.version;
  }
  if (parts.empty()) return true;

  SDL_GPUTransferBufferCreateInfo t{};
  t.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  t.size=uint32_t(data.size());
  auto* staging=gpu.memory.Allow(t.size) ? SDL_CreateGPUTransferBuffer(gpu.Device(),&t) : nullptr;
  auto* mapped=staging ? SDL_MapGPUTransferBuffer(gpu.Device(),staging,false) : nullptr;
  if (!mapped) return false;
  std::memcpy(mapped,data.data(),data.size());
  SDL_UnmapGPUTransferBuffer(gpu.Device(),staging);
  auto* copy=SDL_BeginGPUCopyPass(cmd);
  if (copy) {
    for (const auto& p:parts) {
      const SDL_GPUTransferBufferLocation from{staging,p.from};
      const SDL_GPUBufferRegion to{p.to,p.at,p.size};
      SDL_UploadToGPUBuffer(copy,&from,&to,false);
    }
    SDL_EndGPUCopyPass(copy);
  }
  SDL_ReleaseGPUTransferBuffer(gpu.Device(),staging);
  return copy!=nullptr;
}
