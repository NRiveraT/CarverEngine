#include "RegionLightingData.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace cave::carver {
namespace {
constexpr uint64_t format=0x4341564552470001ull;
constexpr uint32_t maxRuns=32768, maxTriangles=8000000;
constexpr size_t recordBytes=24;
constexpr size_t headerBytes=3*sizeof(uint64_t)+2*sizeof(uint32_t)+6*sizeof(float);
static_assert(headerBytes+recordBytes*maxRuns<1024u*1024u);
static_assert(sizeof(int)==4 && sizeof(float)==4);

// No terrain meshes or texture pixels are serialized here. Verify both the
// library description and the resolved page contents at startup so a changed
// map or generated material cannot borrow an earlier terrain signature.
uint64_t MaterialKey(const MaterialLibrary& library)
{
  uint64_t fingerprint=14695981039346656037ull;
  auto bytes=[&](const void* data,size_t n) {
    auto p=static_cast<const uint8_t*>(data);
    for (size_t i=0;i<n;++i) fingerprint=(fingerprint^p[i])*1099511628211ull;
  };
  auto field=[&](const auto& item) {
    const auto text=json(item).dump();
    bytes(text.c_str(),text.size()+1);
  };
  field(library.rock);
  field(library.snow);
  field(library.cliff);
  field(library.terrainContrast);
  for (const auto& entry:library.entries) {
    // Camera relief changes neither the bake nor the region mesh. Preserve
    // the material key of cooked regions made before the field existed.
    auto surface=json(entry);
    surface.erase("reliefCm");
    surface.erase("displacement");
    // Instance switches are camera-only too.
    if (auto it=surface.find("overrides"); it!=surface.end())
      it->erase(std::remove(it->begin(),it->end(),json("displacement")),it->end());
    // Keep pre-strength region keys valid only at the original brightness.
    if (entry.emissionStrength==1.f) surface.erase("emissionStrength");
    field(surface);
  }
  const auto pages=library.Pages();
  for (size_t i=0;i<pages->names.size();++i) {
    field(pages->names[i]);
    bytes(&pages->hashes.at(i),sizeof(uint64_t));
  }
  return fingerprint;
}

void Require(bool valid)
{
  if (!valid) throw std::runtime_error("Invalid terrain lighting metadata. Cook the regions again.");
}
} // namespace

std::vector<uint8_t> BuildRegionLighting(const Scene& scene,const ChunkMap& chunks)
{
  if (!scene.render.StaticProbes()) return {};
  return RegionLighting::Build(scene,chunks);
}

std::vector<uint8_t> RegionLighting::Build(const Scene& scene,const ChunkMap& chunks)
{
  // The normal material and paint resolution runs over original fine chunks
  // exactly once at cook time. Objects and actors are resolved separately at
  // launch so the package does not freeze model assets or light settings.
  Scene terrain;
  terrain.materials=scene.materials;
  terrain.rockPaint=scene.rockPaint;
  const WorldLighting world(terrain,chunks,{},{},WorldLighting::SnapshotMode::Signatures);
  Require(world.sources_.size()<=maxRuns && world.triangleCount_<=maxTriangles);
  std::vector<uint8_t> data;
  data.reserve(headerBytes+recordBytes*world.sources_.size());
  auto put=[&](auto field) {
    static_assert(std::is_arithmetic_v<decltype(field)>);
    const auto* p=reinterpret_cast<const uint8_t*>(&field);
    data.insert(data.end(),p,p+sizeof(field));
  };
  put(format);
  put(WorldLighting::kRevision);
  put(MaterialKey(terrain.materials));
  put(uint32_t(world.sources_.size()));
  put(uint32_t(world.triangleCount_));
  for (int i=0;i<3;++i) { put(world.bounds_.min[i]); put(world.bounds_.max[i]); }
  for (const auto& [owner,part]:world.sources_) {
    Require(owner.source==SurfelSource::Carver);
    put(owner.id);
    put(owner.x);
    put(owner.y);
    put(owner.z);
    put(part.signature);
  }
  Require(data.size()==headerBytes+recordBytes*world.sources_.size());
  return data;
}

RegionLighting::Restored RegionLighting::Restore(const Scene& scene,const std::vector<ActorDraw>& actors,
    const std::vector<uint8_t>& data,const CaveSdf* sdf,SurfelLighting input,const std::string& scenePath)
{
  if (!scene.render.StaticProbes() || scenePath.empty()) return {};
  Require(data.size()>=headerBytes && data.size()<=headerBytes+maxRuns*recordBytes);
  size_t offset=0;
  auto get=[&](auto& field) {
    Require(sizeof(field)<=data.size()-offset);
    std::memcpy(&field,data.data()+offset,sizeof(field));
    offset+=sizeof(field);
  };
  uint64_t version, revision, materials;
  uint32_t n, triangles;
  get(version);
  get(revision);
  get(materials);
  get(n);
  get(triangles);
  Require(version==format && revision==WorldLighting::kRevision &&
          n<=maxRuns && n<=triangles && triangles<=maxTriangles &&
          (n>0)==(triangles>0) && data.size()==headerBytes+recordBytes*n);
  if (materials!=MaterialKey(scene.materials))
    throw std::runtime_error("Terrain materials changed. Cook the regions again.");

  WorldLighting world(scene,{},actors,{},WorldLighting::SnapshotMode::Signatures);
  Require(world.sources_.size()<=maxRuns-n && world.triangleCount_<=maxTriangles-triangles);
  Aabb bounds;
  for (int i=0;i<3;++i) { get(bounds.min[i]); get(bounds.max[i]); }
  if (n) {
    Require(glm::all(glm::lessThanEqual(bounds.min,bounds.max)) &&
            glm::all(glm::lessThan(glm::abs(bounds.min),glm::vec3(1e15f))) &&
            glm::all(glm::lessThan(glm::abs(bounds.max),glm::vec3(1e15f))));
    world.bounds_.Expand(bounds);
    world.triangleCount_+=triangles;
  }
  for (uint32_t i=0;i<n;++i) {
    SurfelOwner owner{SurfelSource::Carver};
    get(owner.id);
    get(owner.x);
    get(owner.y);
    get(owner.z);
    const auto [it,inserted]=world.sources_.try_emplace(owner);
    Require(inserted);
    get(it->second.signature);
    // The sky cache key uses the set of triangle signatures and aggregate
    // bounds. No per-part bounds or acceleration data are needed to load.
    world.parts_.try_emplace(it->second.signature,bounds);
  }
  Require(offset==data.size());

  Restored result;
  if (scene.render.skyOcclusion) {
    SkyVisibilitySettings settings;
    settings.cell=.5f;
    settings.maxCells=500000;
    SkyVisibilityStats stats;
    SkyUpdate update;
    result.sky=world.Bake(input.sunDirection,settings,nullptr,stats,update,scenePath+".lighting",true);
  }
  if (input.automatic) world.CapturePassages(sdf);
  input.capturesOnly=false;
  input.forceCaptures=false;
  result.probes=world.SolveStaticLighting(std::move(input),nullptr,nullptr,nullptr,
                                         scenePath+".probegi",false,true);
  return result;
}
} // namespace cave::carver
