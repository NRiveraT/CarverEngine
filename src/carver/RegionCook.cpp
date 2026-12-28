#include "RegionCook.h"
#include <carver/LandStore.h>
#include <carver/RegionLightingData.h>
#include <carver/SolidMesh.h>
#include <algorithm>
#include <meshoptimizer.h>
#include <engine/scene/TerrainCoverage.h>
#include <glm/gtc/packing.hpp>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <tuple>
#include <type_traits>

namespace cave::carver {
namespace {
namespace fs = std::filesystem;
using Entry = RegionCook::Entry;
constexpr uint32_t magic = 0x4e475243; // CRGN
// 5: the revision holds the cuts of buildings that reach the rock. A package from before cannot say which of them it
// was cooked with, so none of those is taken.
constexpr uint32_t version = 5;
constexpr size_t maxLighting=1024*1024;
constexpr uint64_t basis = 14695981039346656037ull;
struct Header {
  uint32_t code = magic, format = version, chunkCells = kChunkCells, count = 0;
  float spacing = 0;
  uint32_t lightingBytes = 0;
  uint64_t revision = 0, manifest = 0;
};
// Fixed-width, little-endian records, no pointers or variable ABI padding.
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(Header)==40 && sizeof(Entry)==56 && sizeof(Vertex)==28);
static_assert(std::is_trivially_copyable_v<Entry> && std::is_trivially_copyable_v<Vertex>);

void Check(bool ok, const char* reason)
{
  if (!ok) throw std::runtime_error(reason);
}

uint64_t Hash(uint64_t h, const void* p, size_t n)
{
  auto* bytes = static_cast<const unsigned char*>(p);
  for (size_t i=0;i<n;++i) h = (h^bytes[i])*1099511628211ull;
  return h;
}

uint64_t Manifest(Header header, const std::vector<Entry>& entries,const std::vector<uint8_t>& lighting)
{
  header.manifest=0;
  auto h=Hash(Hash(basis,&header,sizeof header),entries.data(),entries.size()*sizeof(Entry));
  return Hash(h,lighting.data(),lighting.size());
}

bool Earlier(ChunkKey a,ChunkKey b)
{
  return std::tie(a.x,a.y,a.z)<std::tie(b.x,b.y,b.z);
}

void CheckEntry(const Entry& e, uint64_t& bytes)
{
  constexpr uint32_t side = kChunkCells+1;
  for (auto x : {e.key.x,e.key.y,e.key.z})
    Check(std::abs(int64_t(x))<=100000000/kChunkCells+2,"Region is outside the Carver grid.");
  Check(e.vertices && e.vertices<=side*side*side &&
        e.indices && e.indices%3==0 && e.indices<=18*kChunkCells*kChunkCells*kChunkCells &&
        e.collision%3==0 && e.collision<=4096*3 && e.slots<=128,"Invalid region counts.");
  Check(e.coat0<=192 && e.coat1<=192 && (!e.coat1 || e.coat0) &&
        e.overflow<=1 && (!e.overflow || e.coat1),"Invalid region palette.");
  const uint64_t fixed=uint64_t(e.vertices)*sizeof(Vertex)+4ull*(e.indices+e.collision)+e.coat0+e.coat1;
  Check(e.bytes>=fixed+12*e.slots && e.bytes<=fixed+204*e.slots,"Invalid region size.");
  bytes += e.Charge();
  Check(bytes<=kTerrainBytes,"Cooked terrain exceeds the 96 MiB mesh budget.");
}

void ValidatePalette(const TerrainPalette& palette)
{
  const auto& names=palette.names;
  for (const auto& name:names)
    Check(name.size()<=192 && name.find('\0')==std::string::npos,"Invalid terrain material name.");
  Check(names[1].empty() || (!names[0].empty() && names[0]!=names[1]),"Invalid terrain material pair.");
}

void ValidateChunk(const ChunkMesh& chunk,const Entry& entry,float spacing)
{
  ValidatePalette(chunk.palette);
  const auto box=ChunkBounds(entry.key,spacing).Inflated(2*spacing+.125f);
  for (const auto& vertex : chunk.mesh.vertices) {
    const float n=glm::dot(vertex.normal,vertex.normal);
    Check(n>.98f && n<1.02f && glm::all(glm::greaterThanEqual(vertex.position,box.min)) &&
          glm::all(glm::lessThanEqual(vertex.position,box.max)), "Invalid region vertex.");
    if (vertex.texcoord) {
      const auto w=glm::unpackHalf2x16(vertex.texcoord);
      // Allow half-precision rounding of complementary 8-bit fractions.
      Check(chunk.palette.Active() && w.x>=0 && w.y>=0 && w.x<=1 && w.y<=1 && w.x+w.y<=1.0005f &&
            (entry.coat1 || w.y==0),"Invalid terrain material coverage.");
    }
  }
  for (const auto* indices : {&chunk.mesh.indices,&chunk.collisionIndices})
    for (auto i:*indices) Check(i<entry.vertices,"Region vertex index out of range.");
  Check(CollisionFingerprint(chunk)==entry.collisionHash,"Collision data differs from the cooked surface.");
}

// A coarse fallback is an ordinary indexed mesh. Simplify each material
// separately, with the exterior and all material boundaries locked. A
// transition can therefore swap a single region without skirts or stitching.
bool MakeProxy(const ChunkMesh& source,const std::vector<PaintRun>& runs,float spacing,ChunkMesh& out)
{
  const auto& mesh=source.mesh;
  if (mesh.indices.size()<192 || runs.size()>16) return false;
  out.palette=source.palette;
  // A brush gradient on a planar surface has zero geometric error. Preserve
  // the samples that define it even when the coarse page is the only resident.
  const auto lock=TerrainCoverageLocks(mesh,mesh.indices);
  auto& indices=out.mesh.indices;
  indices.resize(mesh.indices.size());
  size_t count=0;
  const float errorLimit=std::min(.15f,.32f*spacing);
  auto simplify=[&](size_t first,size_t n) {
    auto* dst=indices.data()+count;
    const auto* src=mesh.indices.data()+first;
    float error=0;
    const auto result=meshopt_simplifyWithAttributes(dst,src,n,&mesh.vertices.front().position.x,
        mesh.vertices.size(),sizeof(Vertex),nullptr,0,nullptr,0,lock.empty()?nullptr:lock.data(),
        std::max<size_t>(3,n/12*3),errorLimit,
        meshopt_SimplifyLockBorder|meshopt_SimplifyErrorAbsolute|meshopt_SimplifySparse,&error);
    if (!result || result%3 || result>n || !std::isfinite(error) || error>errorLimit) {
      std::copy_n(src,n,dst);
      return n;
    }
    return result;
  };
  if (runs.empty()) count=simplify(0,indices.size());
  for (const auto& run:runs) {
    const size_t n=simplify(run.first,run.count);
    out.terrainSlots.push_back({uint32_t(count),uint32_t(n),run.slot});
    count+=n;
  }
  if (count*10>=mesh.indices.size()*9) return false;
  indices.resize(count);
  auto& vertices=out.mesh.vertices;
  vertices.resize(mesh.vertices.size());
  vertices.resize(meshopt_optimizeVertexFetch(vertices.data(),indices.data(),indices.size(),
                                              mesh.vertices.data(),mesh.vertices.size(),sizeof(Vertex)));
  out.collisionHash=CollisionFingerprint(out);
  return true;
}

// A mountain whose heights are a solved land (LandStore) and not the relief that is generated from its settings.
bool FromLand(const Shape& shape)
{
  const auto& relief=shape.terrain.relief;
  return shape.terrain.kind==TerrainKind::Landmass && shape.Active() && relief.enabled && !relief.land.empty();
}

// The solved land of a mountain. While a mountain is made the editor shows what stands in for it: the land of the text
// before, a preview, a file of another text, level ground (LandStore::For). Regions of those are rock that nobody asked
// for. So there is no such land here, only the reason with the name of the mountain.
std::shared_ptr<const LandMap> LandOf(const Shape& mountain)
{
  const auto& relief=mountain.terrain.relief;
  const std::string name="The mountain \""+mountain.name+"\" ";
  std::shared_ptr<const LandMap> land;
  try { land=LandStore::Solved(relief); }
  catch (const std::invalid_argument& e) {
    throw std::runtime_error(name+(relief.plan.empty()?"has no land. ":"has a mistake in its text. ")+e.what());
  }
  if (!land)
    throw std::runtime_error(name+"is not finished: the land of its text is not made yet. Open the level in the editor, "
                             "wait until the mountain is made and save the level, or run CarverEngine --land \""+
                             relief.land+".txt\". Then cook the terrain regions.");
  return land;
}

// The rock that is about to be written was built from the solved land of every mountain. `rock` is the field of that
// rock. Chunks that come without it say nothing about their land.
void RequireRockOf(const Layout& layout,const CaveSdf* rock)
{
  for (const auto& shape:layout.shapes) if (FromLand(shape)) {
    const auto land=LandOf(shape);
    const std::string name="the mountain \""+shape.name+"\"";
    if (!rock) throw std::runtime_error("The rock of a level with "+name+" is cooked together with the field it was built from.");
    const auto* form=rock->Land()?rock->Land()->Find(shape.id):nullptr;
    if (!form || !form->mountain.land || form->mountain.land->id!=land->id)
      throw std::runtime_error("The rock was not built from the finished land of "+name+
                               ". Wait until the rock is built again, then cook the terrain regions.");
  }
}

void WritePackage(const fs::path& file,const Layout& layout,const std::vector<PaintStamp>& stamps,uint64_t revision,
                  const Scene* scene,const ChunkMap* published,const CaveSdf* rock)
{
  PaintField field;
  for (const auto& stamp:stamps) Check(field.Add(stamp),"Invalid paint or paint budget exceeded.");
  LevelTerrain terrain;
  if (!published) {
    terrain=BuildLevelTerrain(layout,stamps);
    published=&terrain.chunks;
  } else RequireRockOf(layout,rock);
  const auto& chunks=*published;
  Check(chunks.size()<=kTerrainChunks,"Carver exceeds the 4096 chunk limit.");
  Header header;
  header.spacing=layout.params.voxelSize;
  header.count=uint32_t(chunks.size());
  header.revision=revision;
  auto lighting=scene?BuildRegionLighting(*scene,chunks):std::vector<uint8_t>{};
  Check(lighting.size()<=maxLighting,"Terrain lighting signature table exceeded 1 MiB.");
  header.lightingBytes=uint32_t(lighting.size());
  std::vector<Entry> entries;
  entries.reserve(chunks.size()*2);
  for (const auto& [key,chunk]:chunks) entries.push_back(Entry{key});
  std::sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){return Earlier(a.key,b.key);});
  entries.resize(chunks.size()*2); // fine directory then permanent fallbacks

  std::ofstream stream;
  stream.exceptions(std::ios::failbit|std::ios::badbit);
  stream.open(file,std::ios::binary|std::ios::trunc);
  uint64_t offset=sizeof(Header)+entries.size()*sizeof(Entry)+lighting.size(), total=0, baseTotal=0;
  stream.seekp(std::streamoff(offset));
  auto record=[&](Entry& entry,const ChunkMesh& chunk,const std::vector<PaintRun>& runs,uint64_t& charge) {
    const auto& mesh=chunk.mesh;
    entry.offset=offset;
    entry.hash=basis;
    entry.vertices=uint32_t(mesh.vertices.size());
    entry.indices=uint32_t(mesh.indices.size());
    entry.collision=uint32_t(chunk.collisionIndices.size());
    entry.collisionHash=chunk.collisionHash;
    Check(runs.size()<=128,"Too many materials in a region.");
    entry.slots=uint8_t(runs.size());
    ValidatePalette(chunk.palette);
    entry.coat0=uint8_t(chunk.palette.names[0].size());
    entry.coat1=uint8_t(chunk.palette.names[1].size());
    entry.overflow=uint8_t(chunk.palette.overflow);
    entry.bytes=entry.vertices*sizeof(Vertex)+4*(entry.indices+entry.collision)+entry.coat0+entry.coat1;
    for (const auto& run:runs) {
      Check(run.slot.size()<=192,"Material name is too long.");
      entry.bytes+=12+uint32_t(run.slot.size());
    }
    CheckEntry(entry,charge);
    auto write=[&](const void* p,size_t size) {
      if (!size) return;
      stream.write(static_cast<const char*>(p),std::streamsize(size));
      entry.hash=Hash(entry.hash,p,size);
    };
    write(mesh.vertices.data(),mesh.vertices.size()*sizeof(Vertex));
    write(mesh.indices.data(),mesh.indices.size()*4);
    write(chunk.collisionIndices.data(),chunk.collisionIndices.size()*4);
    for (const auto& run:runs) {
      const uint32_t slot[]={run.first,run.count,uint32_t(run.slot.size())};
      write(slot,sizeof slot);
      write(run.slot.data(),run.slot.size());
    }
    for (const auto& name:chunk.palette.names) write(name.data(),name.size());
    offset+=entry.bytes;
  };
  for (size_t i=0;i<chunks.size();++i) {
    auto& fine=entries[i];
    auto& base=entries[i+chunks.size()];
    const auto& chunk=chunks.at(fine.key);
    bool overflow=false;
    const auto runs=chunk.palette.Active()?chunk.terrainSlots:PaintRuns(chunk.mesh,field,chunk.terrainSlots,&overflow);
    Check(!overflow,"Terrain paint exceeds 128 ranges in a region. Reduce paint complexity.");
    record(fine,chunk,runs,total);
    ChunkMesh coarse;
    base.key=fine.key;
    if (MakeProxy(chunk,runs,header.spacing,coarse)) record(base,coarse,coarse.terrainSlots,baseTotal);
    else {
      base=fine; // store once, never enqueue this region for promotion
      CheckEntry(base,baseTotal);
    }
  }
  stream.seekp(0);
  header.manifest=Manifest(header,entries,lighting);
  stream.write(reinterpret_cast<const char*>(&header),sizeof header);
  if (!entries.empty()) stream.write(reinterpret_cast<const char*>(entries.data()),std::streamsize(entries.size()*sizeof(Entry)));
  if (!lighting.empty()) stream.write(reinterpret_cast<const char*>(lighting.data()),std::streamsize(lighting.size()));
  stream.close();
}
} // namespace

LevelTerrain BuildLevelTerrain(const Layout& layout,const std::vector<PaintStamp>& stamps)
{
  // The editor may preview a missing land. Never launch a game on that preview.
  for (const auto& shape:layout.shapes) if (FromLand(shape)) LandOf(shape);
  CaveMesher mesher;
  mesher.RequireTerrainBudget();
  mesher.Update(layout,stamps);
  if (!mesher.Error().empty()) throw std::runtime_error(mesher.Error());
  auto field=mesher.LastSdf();
  Check(bool(field),"Terrain field was not built.");
  RequireRockOf(layout,field.get());
  return {std::move(field),std::move(mesher).TakeChunks()};
}

uint64_t RegionCook::Revision(const Layout& layout,const std::vector<PaintStamp>& stamps)
{
  auto shapes=json(layout);
  for (auto& shape:shapes["shapes"]) shape["terrain"].erase("plants");
  const auto source=shapes.dump();
  uint64_t hash=Hash(basis,source.data(),source.size());
  for (const auto& stamp:stamps) {
    const auto paint=json(stamp).dump();
    hash=Hash(hash,paint.data(),paint.size());
  }
  // The cuts of buildings shape the rock as its own shapes do, and the layout file does not hold them. The name of
  // one is a label. A solid without a formula counts by what it was made from.
  for (const auto& cut:layout.fromBuildings) {
    auto entry=json(cut);
    entry.erase("name");
    for (size_t i=0;i<cut.primitives.size();++i)
      if (const auto& solid=cut.primitives[i].mesh) entry["primitives"][i]["solid"]=solid->Source();
    const auto text=entry.dump();
    hash=Hash(hash,text.data(),text.size());
  }
  // A mountain that is made from a solved land is that land, and the layout only names it: by its text or by its file.
  // The land counts by its id. A level whose mountain is not made yet has no revision, and this throws the reason.
  for (const auto& shape:layout.shapes) if (FromLand(shape)) {
    const uint64_t land=LandOf(shape)->id;
    hash=Hash(hash,&land,sizeof land);
    // The corrected cubic changes the surface and collision of solved mountains even with the same .land file.
    constexpr uint32_t samplerVersion=2;
    hash=Hash(hash,&samplerVersion,sizeof samplerVersion);
  }
  return hash;
}

bool RegionCook::Open(const std::string& package,uint64_t revision,std::string& error)
{
  error.clear();
  try {
    const auto size=fs::file_size(package);
    Check(size>=sizeof(Header) && size<=sizeof(Header)+maxLighting+2*(sizeof(Entry)*kTerrainChunks+kTerrainBytes),
          "Region package size is invalid.");
    std::ifstream stream(package,std::ios::binary);
    Header header;
    stream.read(reinterpret_cast<char*>(&header),sizeof header);
    Check(stream && header.code==magic,"Invalid region manifest.");
    Check(header.format==version,"Terrain package is out of date. Cook the regions again.");
    Check(header.chunkCells==kChunkCells && header.lightingBytes<=maxLighting && header.spacing>=.01f && header.spacing<=100.f &&
          header.count<=kTerrainChunks,"Invalid region manifest.");
    Check(header.revision==revision,"Cooked regions do not match this level.");
    std::vector<Entry> entries(2*header.count);
    const auto bytes=entries.size()*sizeof(Entry);
    if (bytes) stream.read(reinterpret_cast<char*>(entries.data()),std::streamsize(bytes));
    std::vector<uint8_t> lighting(header.lightingBytes);
    if (!lighting.empty()) stream.read(reinterpret_cast<char*>(lighting.data()),std::streamsize(lighting.size()));
    Check(stream && header.manifest==Manifest(header,entries,lighting),"Region manifest is damaged.");
    uint64_t offset=sizeof header+bytes+lighting.size(), total=0, baseTotal=0;
    for (size_t i=0;i<header.count;++i) {
      const auto& e=entries[i];
      const auto& base=entries[i+header.count];
      CheckEntry(e,total);
      CheckEntry(base,baseTotal);
      Check(base.coat0==e.coat0 && base.coat1==e.coat1 && base.overflow==e.overflow,
            "Inconsistent fallback palette.");
      Check(e.offset==offset && (!i || Earlier(entries[i-1].key,e.key)) &&
            e.key==base.key && base.bytes<=e.bytes,"Invalid region order or offset.");
      offset+=e.bytes;
      if (e.offset!=base.offset) {
        Check(base.offset==offset,"Invalid fallback offset.");
        offset+=base.bytes;
      } else Check(e==base,"Inconsistent shared region.");
    }
    Check(offset==size,"Region package is incomplete or has unexpected content.");
    std::vector<Entry> fallback(entries.begin()+header.count,entries.end());
    entries.resize(header.count);
    path_=package;
    base_=std::move(fallback);
    lighting_=std::move(lighting);
    entries_=std::move(entries);
    spacing_=header.spacing;
    manifest_=header.manifest;
    return true;
  } catch (const std::exception& e) { error=e.what(); return false; }
}

bool RegionCook::Read(size_t index,ChunkMesh& out,std::string& error) const
{
  return ReadFrom(entries_,index,out,error);
}

bool RegionCook::ReadBase(size_t index,ChunkMesh& out,std::string& error) const
{
  return ReadFrom(base_,index,out,error);
}

bool RegionCook::ReadFrom(const std::vector<Entry>& table,size_t index,ChunkMesh& out,std::string& error) const
{
  error.clear();
  try {
    Check(index<table.size(),"Unknown region.");
    const auto& e=table[index];
    std::ifstream stream(path_,std::ios::binary);
    stream.exceptions(std::ios::failbit|std::ios::badbit);
    Header header;
    stream.read(reinterpret_cast<char*>(&header),sizeof header);
    Check(header.manifest==manifest_ && header.code==magic && header.format==version,"Region package was replaced.");
    stream.seekg(std::streamoff(e.offset));
    size_t remaining=e.bytes;
    uint64_t hash=basis;
    auto read=[&](void* p,size_t size) {
      if (!size) return;
      Check(size<=remaining,"Region stream overrun.");
      stream.read(static_cast<char*>(p),std::streamsize(size));
      remaining-=size;
      hash=Hash(hash,p,size);
    };
    // All allocations are bounded by the already verified directory entry.
    ChunkMesh next;
    next.mesh.vertices.resize(e.vertices);
    next.mesh.indices.resize(e.indices);
    next.collisionIndices.resize(e.collision);
    next.collisionHash=e.collisionHash;
    read(next.mesh.vertices.data(),sizeof(Vertex)*e.vertices);
    read(next.mesh.indices.data(),4*e.indices);
    read(next.collisionIndices.data(),4*e.collision);
    next.terrainSlots.reserve(e.slots);
    uint32_t first=0;
    for (uint32_t i=0;i<e.slots;++i) {
      uint32_t slot[3];
      read(slot,sizeof slot);
      Check(slot[0]==first && slot[1] && slot[1]%3==0 && slot[1]<=e.indices-first && slot[2]<=192,
            "Invalid material range.");
      PaintRun run{first,slot[1],{}};
      run.slot.resize(slot[2]);
      read(run.slot.data(),run.slot.size());
      first+=slot[1];
      next.terrainSlots.push_back(std::move(run));
    }
    next.palette.overflow=e.overflow!=0;
    next.palette.names[0].resize(e.coat0);
    next.palette.names[1].resize(e.coat1);
    for (auto& name:next.palette.names) read(name.data(),name.size());
    Check((!e.slots || first==e.indices) && !remaining && hash==e.hash,"Damaged region payload.");
    ValidateChunk(next,e,spacing_);
    out=std::move(next);
    return true;
  } catch (const std::exception& e) { error=e.what(); return false; }
}

bool RegionCook::Cook(const std::string& package,const Layout& layout,const std::vector<PaintStamp>& stamps,
                      std::string& message,const Scene* scene,const ChunkMap* published,const CaveSdf* madeFrom)
{
  fs::path stage;
  try {
    Check(fs::path(package).extension()==".regions","Cooked data needs a .regions destination.");
    Check(stamps.size()<=PaintField::maxStamps,"Paint stamp budget exceeded.");
    const auto revision=Revision(layout,stamps); // stops here when a mountain is not made, before any rock is built
    stage=package+"."+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".partial";
    WritePackage(stage,layout,stamps,revision,scene,published,madeFrom);
    // Mesher and paint data are gone before checking one region at a time.
    RegionCook check;
    std::string error;
    if (!check.Open(stage.string(),revision,error)) throw std::runtime_error(error);
    for (size_t i=0;i<check.Entries().size();++i) {
      ChunkMesh chunk;
      if (!check.Read(i,chunk,error) || !check.ReadBase(i,chunk,error)) throw std::runtime_error(error);
    }
    message="Verified "+std::to_string(check.Entries().size())+" Carver regions in "+package;
    fs::rename(stage,package);
    return true;
  } catch (const std::exception& e) {
    std::error_code ec;
    if (!stage.empty()) fs::remove(stage,ec);
    message=e.what();
    return false;
  }
}
} // namespace cave::carver
