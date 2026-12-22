#include "RegionPlayer.h"
#include "RegionScatter.h"
#include "RegionLighting.h"
#include <carver/RegionPlan.h>
#include <engine/gpu/ClusterLod.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_timer.h>
#include <imgui.h>
#include <chrono>
#include <future>
#include <stdexcept>
#include <utility>

namespace cave {
namespace {
using namespace carver;

struct Page {
  ChunkMesh mesh;
  ClusterLod lod;
  size_t index=0;
  std::string error;
};

class RegionPlayer final : public RuntimeTerrain {
  Layout layout_;
  RegionCook file_;
  RegionPlan plan_;
  RegionScatter scatter_;
  std::shared_ptr<const CaveSdf> field_;
  ChunkMap base_;
  struct Tile {
    GpuMesh base,detail;
    std::unique_ptr<ChunkMesh> mesh;
  };
  std::vector<Tile> tiles_;
  Gpu* gpu_=nullptr;
  std::future<std::vector<Page>> read_;
  size_t resident_=0, clusterBytes_=0, ranges_=0, fine_=0;
  unsigned loaded_=0, evicted_=0, failed_=0;
  bool show_=false, paused_=false;
  uint64_t retry_=0;
  glm::vec3 eye_{},feet_{};
  std::string lighting_;

  // The worker owns only the immutable manifest, bounded CPU meshes and
  // index suffixes. Upload and destruction stay on the render thread.
  std::vector<Page> Fetch(const std::vector<size_t>& requests,size_t spare,size_t records) const {
    std::vector<Page> done;
    done.reserve(requests.size());
    for (auto index:requests) {
      auto& p=done.emplace_back();
      p.index=index;
      if (!file_.Read(index,p.mesh,p.error)) continue;
      if (!records) continue;
      auto& lod=p.lod;
      lod.BuildRuns(p.mesh.mesh,spare,p.mesh.terrainSlots);
      if (lod.Bytes()>spare || lod.ranges.size()>records) lod={};
      else {
        spare-=lod.Bytes();
        records-=lod.ranges.size();
      }
    }
    return done;
  }

  void Drop(size_t i) {
    auto& s=plan_.slots[i];
    auto& tile=tiles_[i];
    if (!s.resident) return;
    if (tile.detail.clusters) {
      ranges_-=tile.detail.clusters->size();
      for (auto& r:*tile.detail.clusters) clusterBytes_-=r.Bytes();
    }
    gpu_->DestroyMesh(tile.detail);
    tile.mesh.reset();
    s.resident=false;
    resident_-=file_.Entries()[i].Charge();
    --fine_;
    ++evicted_;
  }

  // Stage a whole mesh before replacing the fallback. A changed target
  // after a teleport discards the old request without touching any buffers.
  bool Publish(App& app,std::vector<Page> pages) {
    bool changed=false, reselect=false;
    for (auto& p:pages) {
      const auto i=p.index;
      auto& s=plan_.slots[i];
      if (!p.error.empty()) {
        s.failed=true;
        reselect=true;
        ++failed_;
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Terrain region %zu kept its fallback. %s",i,p.error.c_str());
        continue;
      }
      const auto bytes=file_.Entries()[i].Charge();
      if (!s.wanted || s.resident || bytes>kTerrainBytes-resident_) continue;
      const size_t suffix=p.lod.Bytes();
      if (suffix>ClusterLod::indexBudget-clusterBytes_ ||
          p.lod.ranges.size()>ClusterLod::limit-ranges_) p.lod={};
      // Include the transfer buffer as well as the final buffers.
      if (gpu_->memory.Available() && !gpu_->memory.FitsOptional(2*(bytes+p.lod.Bytes()))) {
        retry_=SDL_GetTicks()+500;
        continue;
      }
      auto mesh=std::make_unique<ChunkMesh>(std::move(p.mesh));
      auto clusters=std::make_shared<std::vector<ClusterRange>>(std::move(p.lod.ranges));
      auto upload=gpu_->CreateMeshes({&mesh->mesh},false,{},std::span<const ClusterLod>(&p.lod,1));
      if (upload.empty() || !upload.front().indexCount) {
        paused_=true;
        break;
      }
      auto& tile=tiles_[i];
      tile.detail=std::move(upload.front());
      if (!clusters->empty()) {
        for (auto& r:*clusters) clusterBytes_+=r.Bytes();
        ranges_+=clusters->size();
        tile.detail.clusters=std::move(clusters);
      }
      tile.mesh=std::move(mesh);
      resident_+=bytes;
      s.resident=true;
      ++fine_;
      ++loaded_;
      changed=true;
    }
    if (changed) app.MarkCollisionDirty();
    if (reselect) plan_.Select(file_,eye_,feet_);
    return changed;
  }

  void UploadBase() {
    // Pack only permanent fallbacks. Evictable meshes own private buffers.
    std::vector<const MeshData*> batch;
    size_t first=0, bytes=0;
    auto flush=[&] {
      if (batch.empty()) return;
      auto meshes=gpu_->CreateMeshes(batch,true);
      for (auto& m:meshes) {
        if (!m.indexCount) throw std::runtime_error("Terrain fallback upload failed.");
        tiles_[first++].base=std::move(m);
      }
      bytes=0;
      batch.clear();
    };
    for (const auto& e:file_.Base()) {
      if (bytes+e.Charge()>RegionPlan::batchBytes || batch.size()==64) flush();
      bytes+=e.Charge();
      batch.push_back(&base_.at(e.key).mesh);
    }
    flush();
  }

public:
  explicit RegionPlayer(Layout&& data):layout_(std::move(data)) {}
  ~RegionPlayer() override {
    if (read_.valid()) read_.wait();
    if (gpu_) for (auto& t:tiles_) {
      gpu_->DestroyMesh(t.detail);
      gpu_->DestroyMesh(t.base);
    }
  }

  bool Start(App& app) override {
    try {
      gpu_=&app.gpu;
      const auto& settings=app.scene.render;
      if (!settings.fogZones.empty() || (!settings.StaticProbes() &&
          (settings.UsesSurfaces() || settings.skyOcclusion || settings.autoReflections || !settings.reflectionProbes.empty())))
        throw std::runtime_error("Streaming supports static probes or simple ambient lighting. Use ordinary Play for surface bakes and local fog zones.");
      std::string error;
      const auto revision=RegionCook::Revision(layout_,app.scene.rockPaint);
      if (!file_.Open(app.options.scenePath+".regions",revision,error))
        throw std::runtime_error("Cook terrain regions for this saved level first. "+error);
      if (file_.Spacing()!=layout_.params.voxelSize)
        throw std::runtime_error("Region spacing changed. Cook the level again.");
      field_=std::make_shared<CaveSdf>(layout_);
      plan_.Init(file_);
      tiles_.resize(plan_.slots.size());
      resident_=plan_.baseline;
      if (settings.StaticProbes()) {
        lighting_=RestoreRegionLighting(app,file_,field_.get());
        if (!lighting_.empty()) SDL_Log("Streamed lighting: %s",lighting_.c_str());
      }
      for (size_t i=0;i<tiles_.size();++i) {
        auto& proxy=base_[file_.Entries()[i].key];
        if (!file_.ReadBase(i,proxy,error)) throw std::runtime_error("Damaged terrain fallback. "+error);
      }
      scatter_.Prepare(app,base_,*field_,file_.Spacing());
      UploadBase();
      eye_=app.camera.position;
      feet_=eye_-glm::vec3(0,app.Dims().eyeHeight,0);
      plan_.Select(file_,eye_,feet_);
      // Prewarm spawn before App builds static collision. A missing detail
      // page leaves the matching coarse render and collision pair intact.
      for (;;) {
        auto first=plan_.Next(file_,resident_,true);
        if (first.empty()) break;
        const auto bytes=app.renderer.driven.options.lod?ClusterLod::indexBudget-clusterBytes_:0;
        if (!Publish(app,Fetch(first,bytes,ClusterLod::limit-ranges_)) || paused_ || retry_) break;
      }
      SDL_Log("Streaming %zu terrain regions, %.2f MiB base, %.1f m radius. F3 shows residency.",
              tiles_.size(),double(plan_.baseline)/MemoryBudget::MiB,plan_.radius);
      return !gpu_->UploadFailed();
    } catch (const std::exception& e) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,"Terrain startup failed. %s",e.what());
      return false;
    }
  }

  void Update(App& app) override {
    if (app.input.Pressed(SDL_SCANCODE_F3)) show_=!show_;
    const auto eye=app.camera.position, feet=app.physics.CharacterFeet();
    try {
      if (glm::distance(eye_,eye)>.5f || glm::distance(feet_,feet)>.5f) {
        eye_=eye;
        feet_=feet;
        plan_.Select(file_,eye_,feet_);
      }
      // Do not stall physics for a large teleport. Limit releases per frame.
      int released=0;
      for (size_t i=0;i<tiles_.size() && released<8;++i) {
        if (!plan_.slots[i].resident || plan_.slots[i].wanted) continue;
        Drop(i);
        ++released;
      }
      if (released) app.MarkCollisionDirty();
      if (read_.valid() && read_.wait_for(std::chrono::seconds(0))==std::future_status::ready)
        Publish(app,read_.get());
      if (!paused_ && !read_.valid() && SDL_GetTicks()>=retry_) {
        auto requests=plan_.Next(file_,resident_);
        if (!requests.empty()) {
          const auto bytes=app.renderer.driven.options.lod?ClusterLod::indexBudget-clusterBytes_:0;
          const auto count=ClusterLod::limit-ranges_;
          read_=std::async(std::launch::async,[this,ids=std::move(requests),bytes,count] {
            return Fetch(ids,bytes,count);
          });
        }
      }
    } catch (const std::exception& e) {
      paused_=true;
      SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Terrain detail paused. %s",e.what());
    }
    if (!show_ || app.options.hideUi) return;
    ImGui::SetNextWindowPos({12,64},ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Terrain streaming",nullptr,ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings)) {
      ImGui::Text("%zu regions    %zu detailed    %.0f m radius",tiles_.size(),fine_,plan_.radius);
      ImGui::Text("Mesh data  %.2f / 96 MiB    Cluster data  %.2f / 4 MiB",
                  double(resident_)/MemoryBudget::MiB,double(clusterBytes_)/MemoryBudget::MiB);
      ImGui::Text("Loaded  %u    Evicted  %u    Failed  %u",loaded_,evicted_,failed_);
      ImGui::TextUnformatted(paused_?"Detail paused":SDL_GetTicks()<retry_?"Waiting for GPU memory":
                             read_.valid()?"Loading detail":"Ready");
      if (!lighting_.empty()) ImGui::TextUnformatted(lighting_.c_str());
    }
    ImGui::End();
  }

  void AddStaticMeshes(App& app,std::vector<StaticMesh>& meshes,bool reuse) override {
    for (size_t i=0;i<tiles_.size();++i) {
      const auto k=file_.Entries()[i].key;
      const auto& c=tiles_[i].mesh?*tiles_[i].mesh:base_.at(k);
      auto& m=meshes.emplace_back();
      m.key={StaticKey::Chunk,k.x,k.y,k.z};
      m.hash=c.collisionHash;
      m.retain=reuse && app.physics.MatchesStatic(m.key,m.hash,c.mesh.vertices.size(),c.CollisionIndices().size());
      if (!m.retain) {
        m.positions.reserve(c.mesh.vertices.size());
        for (const auto& v:c.mesh.vertices) m.positions.push_back(v.position);
        m.indices=c.CollisionIndices();
      }
    }
  }

  void AddDrawItems(App& app,std::vector<DrawItem>& items) override {
    scatter_.Draw(app,items);
    const auto& materials=app.scene.materials;
    const bool sealed=field_->SealedAir(app.camera.position);
    for (size_t i=0;i<tiles_.size();++i) {
      const auto& tile=tiles_[i];
      const auto& c=tile.mesh?*tile.mesh:base_.at(file_.Entries()[i].key);
      const auto& m=tile.mesh?tile.detail:tile.base;
      DrawItem item;
      item.mesh=&m;
      item.albedo=glm::vec3(.42f,.40f,.37f);
      item.projection=Projection::Triplanar;
      item.staticSurface=true;
      item.solidBehind=true;
      item.terrainSource=&c.mesh;
      item.sealedView=sealed;
      item.sealedRock=field_->SealedRock({m.boundsMin,m.boundsMax});
      if (field_->Cover().grid.w>0)
        item.cover=std::shared_ptr<const SunCover>(field_,&field_->Cover());
      const bool layers=materials.snow.enabled || materials.cliff.enabled;
      if (c.palette.Active()) item.terrainCoats=&c.palette.names;
      if (c.terrainSlots.empty()) {
        item.terrainBase=layers;
        item.materialName=materials.rock;
        items.push_back(item);
      } else for (const auto& run:c.terrainSlots) {
        const bool automatic=item.terrainCoats || run.slot.empty();
        item.terrainBase=layers && automatic;
        item.materialName=automatic?materials.rock:run.slot;
        item.firstIndex=run.first;
        item.rangeCount=run.count;
        items.push_back(item);
      }
    }
  }
};
} // namespace

std::unique_ptr<RuntimeTerrain> MakeRegionPlayer(carver::Layout&& layout) {
  return std::make_unique<RegionPlayer>(std::move(layout));
}
} // namespace cave
