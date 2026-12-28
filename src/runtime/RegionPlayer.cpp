#include "RegionPlayer.h"
#include "RegionScatter.h"
#include "RegionLighting.h"
#include <carver/PlantPlaces.h>
#include <carver/RegionPlan.h>
#include <carver/RegionLightingData.h>
#include <engine/scene/ClusterTree.h>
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
  ClusterBuild clusters;
  size_t index=0;
  std::string error;
};

enum class Source { Layout, Regions };

class RegionPlayer final : public RuntimeTerrain {
  const Source source_;
  Layout layout_;
  RegionCook file_;
  RegionPlan plan_;
  RegionScatter scatter_;
  PlantPlaces plants_;
  uint64_t revision_=1; // of the finest rock there is right now
  std::shared_ptr<const CaveSdf> field_;
  ChunkMap base_;
  struct Tile {
    ChunkKey key;
    GpuMesh base,detail;
    std::unique_ptr<ChunkMesh> mesh;
    uint64_t revision=0;
    size_t clusterBytes=0;
  };
  std::vector<Tile> tiles_;
  Gpu* gpu_=nullptr;
  std::future<std::vector<Page>> read_;
  size_t resident_=0, clusterBytes_=0, fine_=0;
  unsigned loaded_=0, evicted_=0, failed_=0;
  bool show_=false, paused_=false;
  uint64_t retry_=0;
  glm::vec3 eye_{},feet_{};
  std::string lighting_;

  // The worker owns only the immutable manifest, bounded CPU meshes and
  // index suffixes. Upload and destruction stay on the render thread.
  std::vector<Page> Fetch(const std::vector<size_t>& requests) const {
    std::vector<Page> done;
    done.reserve(requests.size());
    for (auto index:requests) {
      auto& p=done.emplace_back();
      p.index=index;
      if (!file_.Read(index,p.mesh,p.error)) continue;
      std::vector<uint32_t> counts;
      for (const auto& slot:p.mesh.terrainSlots) counts.push_back(slot.count);
      if (counts.empty()) counts.push_back(uint32_t(p.mesh.mesh.indices.size()));
      p.clusters=BuildClusters(p.mesh.mesh,counts,true);
    }
    return done;
  }

  void Drop(size_t i) {
    auto& s=plan_.slots[i];
    auto& tile=tiles_[i];
    if (!s.resident) return;
    clusterBytes_-=tile.clusterBytes;
    tile.clusterBytes=0;
    gpu_->DestroyMesh(tile.detail);
    tile.mesh.reset();
    tile.revision=++revision_;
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
      const size_t suffix=p.clusters.indices.size()*4;
      // Include the transfer buffer as well as the final buffers.
      if (gpu_->memory.Available() && !gpu_->memory.FitsOptional(2*(bytes+suffix))) {
        retry_=SDL_GetTicks()+500;
        continue;
      }
      auto mesh=std::make_unique<ChunkMesh>(std::move(p.mesh));
      const std::span<const uint32_t> extra=p.clusters.indices;
      auto upload=gpu_->CreateMeshes({&mesh->mesh},false,{&extra,1});
      if (upload.empty() || !upload.front().indexCount) {
        paused_=true;
        break;
      }
      auto& tile=tiles_[i];
      tile.detail=std::move(upload.front());
      tile.detail.clusters=p.clusters.set;
      tile.clusterBytes=suffix;
      clusterBytes_+=suffix;
      tile.mesh=std::move(mesh);
      tile.revision=++revision_;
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

  // Plants stand on the mesh that is drawn, so they move with it when a region gets finer.
  void GrowPlants(App& app) {
    PlantPlaces::World world;
    world.layout=&layout_;
    world.scene=&app.scene;
    world.field=field_;
    world.revision=revision_;
    world.eye=app.camera.position;
    world.rock=[&](std::vector<PlantPlaces::Rock>& all) {
      for (const auto& tile:tiles_)
        all.push_back({tile.key,tile.mesh ? tile.mesh.get() : &base_.at(tile.key),tile.revision});
    };
    // A run of a few frames cannot wait for work in the background.
    if (app.options.offscreenSize.x) plants_.Finish(world);
    else plants_.Update(world);
    app.renderer.plants.ground=plants_.Ground();
  }

  void UploadBase() {
    // Pack permanent geometry only. Evictable meshes own private buffers.
    std::vector<const MeshData*> batch;
    size_t first=0, bytes=0;
    auto flush=[&] {
      if (batch.empty()) return;
      auto meshes=gpu_->CreateMeshes(batch,true);
      for (auto& m:meshes) {
        if (!m.indexCount) throw std::runtime_error("Terrain mesh upload failed.");
        tiles_[first++].base=std::move(m);
      }
      bytes=0;
      batch.clear();
    };
    for (size_t i=0;i<tiles_.size();++i) {
      const auto& mesh=base_.at(tiles_[i].key).mesh;
      const size_t charge=source_==Source::Regions?file_.Base()[i].Charge():
          mesh.vertices.size()*sizeof(Vertex)+mesh.indices.size()*sizeof(uint32_t);
      if (bytes+charge>RegionPlan::batchBytes || batch.size()==64) flush();
      bytes+=charge;
      batch.push_back(&mesh);
    }
    flush();
  }

  bool StartLevel(App& app) {
    PaintField paint;
    for (const auto& stamp:app.scene.rockPaint)
      if (!paint.Add(stamp)) throw std::runtime_error("Invalid paint or paint budget exceeded.");
    auto terrain=BuildLevelTerrain(layout_,app.scene.rockPaint);
    field_=std::move(terrain.field);
    base_=std::move(terrain.chunks);
    // Compute the same lighting signature as the cook, before resolving paint.
    if (app.scene.render.StaticProbes()) {
      try {
        lighting_=RestoreRegionLighting(app,BuildRegionLighting(app.scene,base_),field_.get());
        if (!lighting_.empty()) SDL_Log("Level lighting: %s",lighting_.c_str());
      } catch (const std::exception& e) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Saved probe lighting unavailable. %s",e.what());
      }
    }
    tiles_.reserve(base_.size());
    for (auto& [key,chunk]:base_) {
      if (!chunk.palette.Active() && !paint.Stamps().empty()) {
        bool overflow=false;
        chunk.terrainSlots=PaintRuns(chunk.mesh,paint,chunk.terrainSlots,&overflow);
        if (overflow) throw std::runtime_error("Too many terrain paint ranges in a chunk.");
      }
      tiles_.emplace_back().key=key;
    }
    scatter_.Prepare(app,base_,*field_,layout_.params.voxelSize);
    UploadBase();
    SDL_Log("Built %zu terrain chunks from the saved level.",tiles_.size());
    return !gpu_->UploadFailed();
  }

public:
  RegionPlayer(Layout&& data,Source source):source_(source),layout_(std::move(data)) {}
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
      if (source_==Source::Layout) return StartLevel(app);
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
        lighting_=RestoreRegionLighting(app,file_.Lighting(),field_.get());
        if (!lighting_.empty()) SDL_Log("Streamed lighting: %s",lighting_.c_str());
      }
      for (size_t i=0;i<tiles_.size();++i) {
        tiles_[i].key=file_.Entries()[i].key;
        auto& proxy=base_[tiles_[i].key];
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
        if (!Publish(app,Fetch(first)) || paused_ || retry_) break;
      }
      SDL_Log("Streaming %zu terrain regions, %.2f MiB base, %.1f m radius. F3 shows residency.",
              tiles_.size(),double(plan_.baseline)/MemoryBudget::MiB,plan_.radius);
      return !gpu_->UploadFailed();
    } catch (const std::exception& e) {
      app.startError=std::string("Terrain startup failed. ")+e.what();
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,"%s",app.startError.c_str());
      return false;
    }
  }

  void Update(App& app) override {
    if (source_==Source::Layout) return GrowPlants(app);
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
          read_=std::async(std::launch::async,[this,ids=std::move(requests)] {return Fetch(ids);});
        }
      }
    } catch (const std::exception& e) {
      paused_=true;
      SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,"Terrain detail paused. %s",e.what());
    }
    GrowPlants(app);
    if (!show_ || app.options.hideUi) return;
    ImGui::SetNextWindowPos({12,64},ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Terrain streaming",nullptr,ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings)) {
      ImGui::Text("%zu regions    %zu detailed    %.0f m radius",tiles_.size(),fine_,plan_.radius);
      ImGui::Text("Mesh data  %.2f / 96 MiB    Cluster data  %.2f MiB",
                  double(resident_)/MemoryBudget::MiB,double(clusterBytes_)/MemoryBudget::MiB);
      ImGui::Text("Loaded  %u    Evicted  %u    Failed  %u",loaded_,evicted_,failed_);
      ImGui::TextUnformatted(paused_?"Detail paused":SDL_GetTicks()<retry_?"Waiting for GPU memory":
                             read_.valid()?"Loading detail":"Ready");
      if (!lighting_.empty()) ImGui::TextUnformatted(lighting_.c_str());
    }
    ImGui::End();
  }

  void AddStaticMeshes(App& app,std::vector<StaticMesh>& meshes,bool reuse) override {
    for (const auto& tile:tiles_) {
      const auto k=tile.key;
      const auto& c=tile.mesh?*tile.mesh:base_.at(k);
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
    for (const auto& tile:tiles_) {
      const auto& c=tile.mesh?*tile.mesh:base_.at(tile.key);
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

std::unique_ptr<RuntimeTerrain> MakeLevelPlayer(carver::Layout&& layout) {
  return std::make_unique<RegionPlayer>(std::move(layout),Source::Layout);
}

std::unique_ptr<RuntimeTerrain> MakeRegionPlayer(carver::Layout&& layout) {
  return std::make_unique<RegionPlayer>(std::move(layout),Source::Regions);
}
} // namespace cave
