#pragma once
// Included by Renderer.h after DrawItem.

namespace cave {
// What one scene item looked like when its GPU rows were last written.
// Pointers borrowed for a frame are compared here, never followed.
struct ItemMemory {
  enum class Change { None, Look, Shape };
  // A new shape can change the row count, the run or the buffers.
  const GpuMesh* mesh=nullptr;
  const SDL_GPUBuffer *vertices=nullptr,*indices=nullptr;
  const void* clusters=nullptr;
  uint32_t pageFirst=0,pageVertexFirst=0,vertexCount=0,meshIndices=0,firstIndex=0,rangeCount=0;
  int clusterPart=-1;
  uint8_t kind=3,flags=0;
  bool fixed=false,casts=false,solid=false,imported=false,terrainLod=false;
  std::string material;
  // Everything else is rewritten in place.
  glm::mat4 model{1};
  glm::vec3 albedo{},lo{},hi{};
  SurfaceLook look;
  uint64_t revision=0;
  uint32_t owner=0,terrainFirst=0,terrainCount=0;
  int primitive=0;
  Projection projection=Projection::Auto;
  bool grid=false,unlit=false,sealed=false,mapped=false,terrainBase=false,covered=false,hasCoats=false;
  const SkyVolume* volume=nullptr;
  std::array<std::string,2> coats;

  Change Compare(const DrawItem& i,uint8_t nextKind,uint8_t nextFlags,const SunCover* cover) const {
    const auto* m=i.mesh;
    if (kind!=nextKind || flags!=nextFlags || mesh!=m || firstIndex!=i.firstIndex || rangeCount!=i.rangeCount ||
        clusterPart!=i.clusterPart || fixed!=i.staticSurface || casts!=i.castShadows || unlit!=i.unlit || solid!=i.solidBehind || imported!=i.staticImport ||
        terrainLod!=i.terrainLod || material!=i.materialName) return Change::Shape; // runs sort by material
    if (m && (vertices!=m->vertexBuffer || indices!=m->indexBuffer || clusters!=m->clusters.get() ||
              pageFirst!=m->pageFirst || pageVertexFirst!=m->pageVertexFirst || vertexCount!=m->vertexCount ||
              meshIndices!=m->indexCount)) return Change::Shape;
    const bool moved=model!=i.model;
    if (moved && solid) return Change::Shape; // clusters need an identity model
    if (moved || albedo!=i.albedo || look!=i.look || owner!=i.surfaceOwner || primitive!=i.primitive || projection!=i.projection ||
        grid!=i.grid || sealed!=i.sealedRock || mapped!=i.mappedBrush || terrainBase!=i.terrainBase ||
        covered!=Covered(i,cover) || volume!=i.terrainVolume || terrainFirst!=i.terrainFirst ||
        terrainCount!=i.terrainCount || hasCoats!=(i.terrainCoats!=nullptr) ||
        (hasCoats && coats!=*i.terrainCoats)) return Change::Look;
    if (m && (revision!=m->shadowRevision || lo!=i.BoundsMin() || hi!=i.BoundsMax())) return Change::Look;
    return Change::None;
  }
  void Store(const DrawItem& i,uint8_t nextKind,uint8_t nextFlags,const SunCover* cover) {
    *this={};
    kind=nextKind; flags=nextFlags;
    mesh=i.mesh;
    if (const auto* m=i.mesh) {
      vertices=m->vertexBuffer; indices=m->indexBuffer; clusters=m->clusters.get();
      pageFirst=m->pageFirst; pageVertexFirst=m->pageVertexFirst;
      vertexCount=m->vertexCount; meshIndices=m->indexCount;
      revision=m->shadowRevision; lo=i.BoundsMin(); hi=i.BoundsMax();
    }
    firstIndex=i.firstIndex; rangeCount=i.rangeCount; clusterPart=i.clusterPart;
    fixed=i.staticSurface; casts=i.castShadows; solid=i.solidBehind;
    imported=i.staticImport; terrainLod=i.terrainLod;
    model=i.model; albedo=i.albedo; look=i.look; owner=i.surfaceOwner;
    terrainFirst=i.terrainFirst; terrainCount=i.terrainCount;
    primitive=i.primitive; projection=i.projection;
    grid=i.grid; unlit=i.unlit; sealed=i.sealedRock; mapped=i.mappedBrush;
    terrainBase=i.terrainBase; covered=Covered(i,cover);
    volume=i.terrainVolume; material=i.materialName;
    hasCoats=i.terrainCoats!=nullptr;
    if (hasCoats) coats=*i.terrainCoats;
  }
  static bool Covered(const DrawItem& i,const SunCover* cover) { return cover && i.cover.get()==cover; }
};

// Frame-wide inputs of every scene record, and of every material row.
struct RecordKey {
  const void* atlas=nullptr;
  unsigned terrainBase=0,terrainSize=0;
  uint64_t refined=0;
  float pad=0;
  bool precise=false,imports=false,tiled=false;
  bool operator==(const RecordKey&) const = default;
};
struct ShadingKey {
  const void *atlas=nullptr,*cover=nullptr;
  std::shared_ptr<const TexturePages> pages; // held, so an address is never reused
  std::array<int,TextureDetail::slots> detail{};
  glm::vec4 snow{},cliff{};
  float mapped=0,pad=0;
  bool wantsDetail=false,relief=false,rockShadow=false;
  unsigned textures=0,plants=0;
  bool operator==(const ShadingKey&) const = default;
};
struct SceneMemory {
  std::vector<ItemMemory> items;
  std::vector<std::pair<glm::vec3,glm::vec3>> bounds; // padded, world space
  std::vector<unsigned> changed;
  RecordKey records;
  ShadingKey shading;
  MaterialLibrary materials;
  DrivenStats built;
  TextureDemand demand;
  unsigned scan=0;
  bool valid=false,shaded=false,clustered=false;
};
} // namespace cave
