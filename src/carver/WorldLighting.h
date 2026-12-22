#pragma once
#include <carver/CaveMesh.h>
#include <carver/Surfels.h>
#include <carver/SkyVisibility.h>
#include <engine/scene/Scene.h>
#include <engine/scene/BakeFile.h>
#include <carver/BakePages.h>
#include <array>
#include <map>

namespace cave::carver {

// Snapshot on the editor thread. Workers never touch live chunks or scene objects.
struct TerrainSnapshot;
class WorldLighting {
public:
  WorldLighting(const Scene& scene, const ChunkMap& chunks, const std::vector<ActorDraw>& actors = {}, BakeLimits limits = {});
  const BakeCounts& Counts() const { return counts_; }
  bool Paged() const { return storage_.Spilled(); }
  bool Prepare(const std::atomic<bool>* cancel=nullptr);
  std::shared_ptr<const SurfelSet> GenerateSurfels(float spacing, const SurfelSet* previous = nullptr,
                                                   const std::atomic<bool>* cancel = nullptr, bool planDensity = false) const;
  std::shared_ptr<const SurfelSet> SolveSurfels(float spacing, const SurfelLighting& lighting,
                                              const SurfelSet* previous = nullptr,
                                              const std::atomic<bool>* cancel = nullptr,
                                              SurfaceLayout layout = SurfaceLayout::Dense,
                                              bool refineSameLighting = false, std::atomic<unsigned>* progress=nullptr);
  void CapturePassages(const CaveSdf* field) {
    passages_=field ? field->PassageSites() : std::vector<CaveSdf::PassageSite>{};
  }
  // Only path bake requests need the original index topology.
  void CaptureTerrain(const ChunkMap& chunks,const Scene* scene=nullptr,float spacing=0,
                      const CaveSdf* field=nullptr,uint64_t version=bakefile::current);
  std::shared_ptr<SurfelSet> BakeTiles(float spacing, const SurfelLighting& input,
      const std::atomic<bool>* cancel=nullptr, std::atomic<unsigned>* progress=nullptr);
  // Static diffuse GI only. No surface mapping or serialized tile state.
  std::shared_ptr<SurfelSet> BakeStaticProbes(const SurfelLighting& input,
      const std::atomic<bool>* cancel=nullptr, std::atomic<unsigned>* progress=nullptr);
  // Capture reflections from the finished field. A captures-only request
  // requires the caller's already published, same-revision diffuse result.
  std::shared_ptr<const SurfelSet> SolveStaticLighting(SurfelLighting input,
      const SurfelSet* previous=nullptr, const std::atomic<bool>* cancel=nullptr,
      std::atomic<unsigned>* progress=nullptr, const std::string& path={}, bool force=false, bool cacheOnly=false);
  // A separate coarse pass for large continuous fields. Never mix its
  // sample locations or transport history into the final solve.
  float PreviewSpacing(float requested) const;
  size_t TriangleCount() const { return triangleCount_; }
  const Aabb& Bounds() const { return bounds_; }
  bool Occluded(glm::vec3 p, glm::vec3 direction, float& distance) const;
  bool ClosestSurface(glm::vec3 p, glm::vec3 direction, float& distance, glm::vec3& normal, glm::vec3& color, bool* insideSolid = nullptr) const;
  bool InRock(glm::vec3 point, float radius) const;
  bool NearSurface(const Aabb& box) const;
  std::shared_ptr<SkyVolume> Bake(glm::vec3 sun, const SkyVisibilitySettings& settings,
                                  const std::atomic<bool>* cancel, SkyVisibilityStats& stats,
                                  SkyUpdate& update, const std::string& cachePath = {}, bool cacheOnly=false, bool forceRefresh=false);

private:
  // Only the region metadata reader may construct a hash-only snapshot.
  // Keep it private: this variant has no geometry for tracing.
  friend struct RegionLighting;
  enum class SnapshotMode { Full, Signatures };
  WorldLighting(const Scene&,const ChunkMap&,const std::vector<ActorDraw>&,BakeLimits,SnapshotMode);
  static constexpr uint64_t kRevision=0x434152564552000aull;
  enum class Surface { Rock, Solid, Sheet };
  struct Triangle {
    glm::vec3 a,b,c,airNormal;
    std::array<uint32_t,3> uv;
    uint32_t material;
    Surface surface;
    bool terrainLayers=false;
    uint8_t coats=0;
  };
  struct Visibility { bool gi, reflections; };
  struct Part {
    Visibility visibility{true,true};
    uint64_t signature=0;
    double area=0;
    glm::mat4 model{1}, inverse{1};
    glm::mat3 normals{1};
    uint32_t first=0, end=0, material=0, batch=0;
    Surface surface{};
    bool identity=true, terrainLayers=false;
    uint8_t coats=0;
  };
  struct Pending {
    const MeshData* mesh;
    glm::mat4 model;
    SurfelOwner owner;
    uint32_t material,offset,count,first;
    Surface surface;
    bool custom, unique, terrainLayers;
    Visibility visibility;
    uint8_t coats=0;
  };
  struct PlacedPage { Aabb bounds; const Part* part; uint32_t page; };
  std::vector<CaveSdf::PassageSite> passages_;
  std::vector<MaterialInstance> materials_;
  SnowLayer snow_;
  CliffLayer cliff_;
  float contrast_=0;
  bool layerEmitter_=false;
  BakeCounts counts_;
  std::shared_ptr<const TerrainSnapshot> terrain_;
  size_t triangleCount_=0;
  std::vector<Pending> pending_;
  BakePages storage_;
  std::vector<PlacedPage> placements_;
  BakeTree tree_;
  bool flat_=false, prepared_=false;
  void Freeze(BakeLimits limits, SnapshotMode mode);
  static Triangle Place(const BakeFace& face,const Part& part);
  Triangle At(const Part& part,uint32_t index) const;
  SurfaceSample SampleMaterial(const Triangle& t,glm::vec3 point,glm::vec3 normal) const;
  std::shared_ptr<const TexturePages> pages_;
  void Add(const MeshData& mesh, const glm::mat4& transform, const MaterialInstance& material, Surface surface, SurfelOwner owner,
           const std::array<MaterialInstance,6>* faces=nullptr,size_t offset=0,size_t count=0,bool terrainBase=false, Visibility visibility={true,true});
  // Separate keys keep changes to reflection volumes out of the diffuse bake.
  std::shared_ptr<SurfelSet> CachedStaticProbes(const SurfelLighting&,const std::string&,bool force,
      const std::atomic<bool>*,std::atomic<unsigned>*,bool cacheOnly);
  uint64_t ReflectionKey(const SurfelSet&,const SurfelLighting&) const;
  bool RestoreProbeReflections(SurfelSet&,const SurfelLighting&,const std::string&,const std::atomic<bool>*) const;
  void SaveProbeReflections(SurfelSet&,const SurfelLighting&,const std::string&,const std::atomic<bool>*) const;
  struct SunGuide;
  std::shared_ptr<const SunGuide> BuildSunGuide(const SurfelLighting& input,const std::atomic<bool>* cancel) const;
  bool TraceDiffuse(SurfelSet& set,const SurfelLighting& input,const std::atomic<bool>* cancel,
                    std::atomic<unsigned>* progress, const uint64_t* texelSeeds=nullptr,
                    size_t offset=0, size_t total=0, const SunGuide* sunGuide=nullptr) const;
  bool Trace(size_t node, glm::vec3 p, glm::vec3 direction, glm::vec3 inverse, float& distance, glm::vec3* normal = nullptr, glm::vec3* color = nullptr, bool* insideSolid = nullptr, uint32_t* batch = nullptr, const uint8_t* exclude = nullptr, SurfaceSample* hitMaterial=nullptr, bool reflectionRay=false) const;
  // Both use the same bounded geometry pages and BVH. Reflection-only
  // placements never consume GI samples, affect grid bounds or acquire a batch.
  std::map<SurfelOwner, Part> sources_, reflectionOnly_;
  Aabb reflectionBounds_;
  Aabb bounds_;
  std::map<uint64_t, Aabb> parts_;
};

// Shared implementation with the cave-only field sampler.
std::shared_ptr<SkyVolume> WorldGrid(const Aabb& bounds, const SkyVisibilitySettings& settings);
std::shared_ptr<SkyVolume> BakeWorldSamples(const WorldLighting& world, std::shared_ptr<SkyVolume> grid,
    glm::vec3 sun, const SkyVisibilitySettings& settings, const std::atomic<bool>* cancel,
    SkyVisibilityStats& stats, SkyUpdate& update);
}  // namespace cave::carver
