#include "RockClusters.h"
#include <carver/PaintField.h>
#include <carver/Sdf.h>
#include <engine/App.h>
#include <SDL3/SDL_log.h>
#include <algorithm>
#include <thread>
#include <tuple>

namespace cave {
using namespace carver;
namespace {
// Leaves room for the frame. More hands hardly help, but each keeps memory.
void Spread(size_t count,const std::function<void(size_t)>& body) {
  std::atomic<size_t> next{0};
  const auto work=[&] {for(size_t i;(i=next++)<count;) body(i);};
  const size_t hands=std::min<size_t>(count,std::clamp(std::thread::hardware_concurrency()/2,1u,8u));
  std::vector<std::jthread> others;
  for(size_t i=1;i<hands;++i) others.emplace_back(work);
  work();
}
} // namespace

RockLeaves::RockLeaves(const ChunkMesh& chunk,const PaintField& paint) {
  const auto runs=chunk.palette.Active() ? chunk.terrainSlots : PaintRuns(chunk.mesh,paint,chunk.terrainSlots);
  std::vector<uint32_t> counts;
  for(const auto& run:runs) {
    counts.push_back(run.count);
    slots.push_back(chunk.palette.Active() ? std::string() : run.slot);
  }
  if(counts.empty()) {
    counts.push_back(uint32_t(chunk.mesh.indices.size()));
    slots.emplace_back();
  }
  build=BuildLeaves(chunk.mesh,counts);
}

void RockClusters::Forget(const ChunkKey& key) {
  Stop();
  chunks_.erase(key);
  stale_=true;
}

void RockClusters::Take(const ChunkKey& key,RockLeaves leaves) {
  chunks_.insert_or_assign(key,std::move(leaves));
}

void RockClusters::Stop() {
  if(!job_.valid()) return;
  stop_=true;
  job_.get();
  stop_=false;
  stale_=true;
}

uint32_t RockClusters::Name(const Look& look) {
  const auto it=std::find(looks_.begin(),looks_.end(),look);
  if(it==looks_.end()) looks_.push_back(look);
  return uint32_t(it-looks_.begin());
}

void RockClusters::Update(App& app,const CaveMesher& mesher,bool dragging) {
  wanted_=app.renderer.driven.options.lod;
  auto& gpu=app.gpu;
  if(job_.valid() && job_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
    next_=job_.get();
    if(!next_) stale_=true;
  }
  if(next_) {
    // A few cells every frame, so that a large level neither holds one up nor needs
    // another block of memory for the way there.
    std::vector<const ClusterCell*> cells;
    std::vector<MeshData> meshes;
    size_t bytes=0;
    bool rest=false;
    for(const auto& c:next_->cells) if(!c->groups.empty() && !cells_.contains(c->set->id)) {
      if(bytes>=MemoryBudget::MiB) {rest=true; break;}
      bytes+=c->vertices.size()*sizeof(Vertex)+c->indices.size()*4;
      cells.push_back(c.get());
    }
    if(!cells.empty()) {
      if(gpu.memory.Available() && !gpu.memory.FitsOptional(2*bytes+16*MemoryBudget::MiB)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Far rock keeps all its triangles, graphics memory is short.");
        next_.reset();
        return;
      }
      std::vector<const MeshData*> upload;
      meshes.resize(cells.size());
      for(size_t i=0;i<cells.size();++i) {
        meshes[i].vertices=cells[i]->vertices;
        meshes[i].indices=cells[i]->indices;
        upload.push_back(&meshes[i]);
      }
      auto made=gpu.CreateMeshes(upload,false,{},{},true);
      for(size_t i=0;i<cells.size();++i) {
        auto& m=made[i];
        if(!m.indexCount) return;
        m.clusters=cells[i]->set;
        m.indexCount=0; // only its clusters are ever drawn
        m.occluders={};
        cells_.emplace(cells[i]->set->id,std::move(m));
      }
    }
    if(rest) return;
    forest_=std::move(next_);
    app.renderer.driven.clusters.forest=forest_;
    std::erase_if(cells_,[&](auto& c) {
      if(forest_->owners.contains(c.first)) return false;
      gpu.DestroyMesh(c.second);
      return true;
    });
    size_t rows=0;
    for(const auto& [_,m]:cells_) rows+=m.clusters->rows.size();
    SDL_Log("Simpler rock: %zu clusters in %zu cells, %u of them new, %.1f ms in the background, %.1f MiB",
            rows,cells_.size(),forest_->built,forest_->milliseconds,double(forest_->Bytes())/MemoryBudget::MiB);
  }
  if(!stale_ || !wanted_ || job_.valid() || dragging || mesher.Busy()) return;
  stale_=false;
  const auto sdf=mesher.LastSdf();
  sources_.clear();
  // A fixed order, whatever the map and the threads do, so that the same rock gives the same clusters.
  std::vector<std::pair<ChunkKey,const RockLeaves*>> sorted;
  for(const auto& [key,c]:chunks_) sorted.push_back({key,&c});
  std::sort(sorted.begin(),sorted.end(),[](const auto& a,const auto& b) {
    return std::tie(a.first.x,a.first.y,a.first.z)<std::tie(b.first.x,b.first.y,b.first.z);
  });
  for(const auto& [key,leaves]:sorted) {
    const auto& c=*leaves;
    const auto it=mesher.Chunks().find(key);
    if(it==mesher.Chunks().end()) continue;
    const auto& set=c.build.set;
    const auto& chunk=it->second;
    ClusterForest::Source source{set,&chunk.mesh.vertices,&c.build.indices,uint32_t(chunk.mesh.indices.size()),{}};
    glm::vec3 lo(1e30f),hi(-1e30f);
    for(const auto& row:set->rows) {lo=glm::min(lo,row.lo); hi=glm::max(hi,row.hi);}
    Look look;
    look.sealed=sdf && sdf->SealedRock({lo,hi});
    if(chunk.palette.Active()) look.palette=chunk.palette;
    for(const auto& slot:c.slots) {
      look.slot=slot;
      source.looks.push_back(Name(look));
    }
    sources_.push_back(std::move(source));
  }
  job_=std::async(std::launch::async,[this,before=forest_] {return ClusterForest::Build(sources_,before.get(),Spread,&stop_);});
}

void RockClusters::Draw(App& app,const std::shared_ptr<const CaveSdf>& sdf,bool sealedView,std::vector<DrawItem>& items) const {
  // Baked light on rock belongs to the points of its chunks, which have to be drawn for it.
  if(!forest_ || !wanted_ || (app.surfelPreview && !app.surfelPreview->terrain.empty())) return;
  const auto& materials=app.scene.materials;
  const bool coated=materials.snow.enabled || materials.cliff.enabled;
  for(const auto& cell:forest_->cells) if(const auto it=cells_.find(cell->set->id);it!=cells_.end())
    for(size_t p=0;p<cell->looks.size();++p) {
      // As CarverEditor::AddDrawItems draws the chunks.
      const auto& look=looks_[cell->looks[p]];
      const bool palette=look.palette.Active(),plain=palette || look.slot.empty();
      DrawItem item;
      item.mesh=&it->second;
      item.clusterPart=int(p);
      item.albedo=glm::vec3(.42f,.40f,.37f);
      item.materialName=plain ? materials.rock : look.slot;
      item.terrainBase=plain && coated;
      if(palette) item.terrainCoats=&look.palette.names;
      item.projection=Projection::Triplanar;
      item.staticSurface=true;
      item.solidBehind=true;
      item.sealedView=sealedView;
      item.sealedRock=look.sealed;
      if(sdf && sdf->Cover().grid.w>0) item.cover=std::shared_ptr<const SunCover>(sdf,&sdf->Cover());
      items.push_back(item);
    }
}

void RockClusters::Clear(Gpu& gpu) {
  Stop();
  for(auto& [_,m]:cells_) gpu.DestroyMesh(m);
  cells_.clear();
  chunks_.clear();
  forest_.reset();
  next_.reset();
  stale_=false;
}
} // namespace cave
