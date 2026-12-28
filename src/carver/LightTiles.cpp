#include "LightTiles.h"
#include "../../shaders/tile_depth.hlsli"
#include "BakeDirect.h"
#include <engine/scene/BakeFile.h>
#include <engine/core/Files.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <stdexcept>
#include <tuple>

namespace cave::carver {
// Bounded snapshot survives editor edits and disk-backed BVH paging.
// Chunk order, vertex order and topology are part of the receiver identity.
struct TerrainSnapshot {
  struct Point { glm::vec3 p,n; };
  using Face=std::array<uint32_t,3>;
  std::vector<TerrainRange> ranges;
  std::vector<MeshLightRange> imports;
  // Relative to the start of the compact mesh allocation. A brush fan
  // shares a trace record but retains all original GPU vertex slots.
  std::vector<uint16_t> canonical;
  unsigned carverCount=0,wallEnd=0;
  unsigned demand=0,demandFaces=0,demandChunks=0,selector=0;
  std::vector<Point> vertices;
  std::vector<Face> faces;
  uint64_t signature=0;
};
namespace {
using V=glm::vec3;
using Clock=std::chrono::steady_clock;
// Same RGBA8 binding, page hash and footprint as ReadPage in mesh.hlsl.
// 8 lookup slices, 60 slices for bounce one, 60 for all later bounces.
constexpr unsigned width=120, header=8, side=10, across=width/side, plane=across*across;
constexpr unsigned capacity=plane*((128-header)/2), maxSamples=64*capacity;
constexpr unsigned slots=32768, probes=16, batchSize=16384, blocked=~0u;
constexpr unsigned start=width*width*header;
constexpr uint64_t revision=bakefile::current;
constexpr size_t MiB=1u<<20;
static_assert(capacity<TILE_SHEET_FLAG);
static_assert(capacity==8640 && slots*12+capacity<=4*start);

struct Key {
  uint32_t cell,owner,face;
  bool operator==(const Key&) const = default;
  unsigned Hash() const {
    uint32_t h=cell^(owner*0x9e3779b9u)^(face*0x85ebca6bu);
    h=(h^(h>>16))*0x7feb352du;
    h=(h^(h>>15))*0x846ca68bu;
    return (h^(h>>16))&(slots-1);
  }
};
uint64_t Mix(uint64_t key,uint64_t v) {return (key^v)*1099511628211ull;}
uint64_t Mix(uint64_t key,V v) {
  for(int i=0;i<3;++i) key=Mix(key,std::bit_cast<uint32_t>(v[i]));
  return key;
}
uint64_t Digest(const void* data,size_t size,uint64_t key) {
  auto* bytes=static_cast<const uint8_t*>(data);
  for(size_t i=0;i<size;++i) key=Mix(key,bytes[i]);
  return key;
}
struct Record { V p,n; uint64_t seed; unsigned slot; };
struct Radiance { V first,second; float ao,variance; };
// Smooth arcs follow the average tangent. Parallel offsets must agree to
// the original precision, even if the surfaces are closer than one texel.
bool SameSheet(V p,V n,const Record& b,float step) {
  const auto delta=(p-b.p)/step;
  const float turn=glm::length(n-b.n);
  const float chord=std::abs(glm::dot(n+b.n,delta))*.5f;
  return glm::dot(n,b.n)>.78f && glm::dot(delta,delta)<7.f &&
         chord<=std::min(.18f,.005f+.55f*turn*glm::length(delta));
}
struct Page {
  Key key;
  uint32_t at[100]{};
  // Zero is a normal filtered page. Complex charts have a depth test
  // and optionally a second page drawn from unused atlas capacity.
  unsigned alternate=0, collisions=0;
  bool depthTest=false,sheet=false;
  // The second raster pass also visits small triangles that missed all
  // lattice centres. Such a triangle may be a competing sheet or a step.
  bool strict[100]{};
};
struct Entry { Key key{}; unsigned id=0; };
// Worst phases: planning + path checkpoint copy, then filtering + comparison
// data and one final atlas. Work buffers are released before serializing it.
constexpr size_t planBytes=sizeof(Record)*maxSamples+sizeof(Page)*capacity+sizeof(Entry)*slots+
                           TILE_DETAIL_LIMIT*4*sizeof(uint32_t);
static_assert(sizeof(Radiance)==32 && sizeof(TileViews::Sample)==16);
// Includes sorted ranges, one-ring accumulation, canonical indices and
// temporary sample IDs. Retain the existing 96 MiB planning ceiling.
constexpr unsigned importBudget=4096,importRanges=128,islandBudget=12000;
// Optional cut-wall draws share the import limit. The edge scratch lives
// only during capture, before tile planning and tracing run.
constexpr size_t refinedBytes=importBudget*(sizeof(Vertex)+12*sizeof(uint32_t))+importRanges*(sizeof(MeshData)+32);
constexpr uint16_t projected=65535;
// Import canonical indices remain relative to the compact import block.
// All indices that include the terrain offset must be wide.
static_assert(importBudget+islandBudget<projected);
constexpr size_t terrainSlotBytes=sizeof(TerrainSnapshot::Point)+4*sizeof(TerrainSnapshot::Face)+
                                  3*sizeof(unsigned)+9*sizeof(float)+2*sizeof(uint8_t);
static_assert(terrainSlotBytes*terrainLimit<=12*MiB);
constexpr float exitLimit=.05f,exitBias=.001f,exitFraction=.25f;
constexpr size_t terrainBytes=refinedBytes+(importBudget+islandBudget)*sizeof(uint16_t)+importRanges*(2*sizeof(MeshLightRange)+sizeof(const MeshData*))+terrainLimit*terrainSlotBytes+4096*2*sizeof(TerrainRange);
static_assert(planBytes+terrainBytes+maxSamples*sizeof(Radiance)*2+12*MiB<96*MiB);
static_assert(planBytes+terrainBytes+maxSamples*(sizeof(Radiance)+sizeof(TileViews::Sample)+8)+12*MiB<96*MiB);

// The collision list exists only during planning, before path storage.
static_assert(planBytes+terrainBytes+maxSamples*sizeof(Record)+capacity*100*4+2*MiB<96*MiB);
struct DetailSlot {
  uint32_t xy=0,z=0,owner=0,receiver=0;
};

struct Plan {
  std::vector<DetailSlot> details;
  unsigned detailCount=0;
  unsigned vertexCount=0,vertexRays=0;
  // 1 = candidate for continuous reconstruction. 2 = at least one
  // incident face requires the common traced endpoint, on both chunks.
  std::vector<uint8_t> curve;
  std::vector<unsigned> anchors;
  std::vector<Record> overlaps;
  std::vector<unsigned> pending;
  std::vector<Page> pages;
  std::vector<Entry> table;
  std::vector<Record> records;
  unsigned conflicts=0, band=8;

  Plan():table(slots) { pages.reserve(capacity); records.reserve(maxSamples); }
  const Page* Lookup(Key key) const {
    for(unsigned i=0,h=key.Hash();i<probes;++i) {
      const auto& e=table[(h+i)&(slots-1)];
      if(!e.id) break;
      if(e.key==key) return &pages[e.id-1];
    }
    return nullptr;
  }
  Page* Find(Key key,bool create) {
    for(unsigned i=0,h=key.Hash();i<probes;++i) {
      auto& e=table[(h+i)&(slots-1)];
      if(!e.id) {
        if(!create) return nullptr;
        if(pages.size()>=capacity) throw std::length_error("This level needs more lighting memory. Increase sample spacing.");
        pages.push_back({key});
        e={key,unsigned(pages.size())};
      }
      if(e.key==key) return &pages[e.id-1];
    }
    if(create) throw std::length_error("The lighting map is too crowded. Increase sample spacing.");
    return nullptr;
  }

  // One world lattice for all chunks. Runtime projection uses the triangle
  // plane, independent of material normals, UVs and per-vertex smoothing.
  void Insert(uint32_t owner,unsigned face,int u,int v,float z,V p,V n,float step,bool edge) {
    const unsigned x=u/8,y=v/8,d=unsigned(z)/band;
    const Key key{x+(y<<10)+(d<<20),owner,face};
    const bool coarse=band==8;
    auto* page=Find(key,!edge || !coarse);
    if(!page) return;
    const unsigned local=11+u%8+10*(v%8);
    auto& own=page->at[local];
    if(own==blocked) return;
    if(edge && own) {
      if(!owner && !SameSheet(p,n,records[own-1],step))
        page->strict[local]=page->depthTest=true;
      return;
    }
    if(own) {
      const auto& other=records[own-1];
      if(glm::length(other.p-p)<step*.0002f && glm::dot(other.n,n)>.96f) return;
      if(coarse) {
        page->depthTest=true;
        if(pending.empty()) pending.resize(capacity*100);
        if(!pending[other.slot]) {
          if(overlaps.empty()) overlaps.reserve(maxSamples);
          overlaps.push_back({p,n,Mix(other.seed,1),other.slot});
          pending[other.slot]=unsigned(overlaps.size());
          ++page->collisions;
          ++conflicts;
        } else {
          const auto& second=overlaps[pending[other.slot]-1];
          if(glm::length(second.p-p)>=step*.0002f || glm::dot(second.n,n)<=.96f) ++conflicts;
        }
        return;
      }
      page->depthTest=true;
      own=blocked;
      ++page->collisions;
      ++conflicts;
    } else {
      if(coarse && edge) {
        if(records.size()>=maxSamples) return;
        page->depthTest=true;
      }
      if(records.size()>=maxSamples) throw std::length_error("Too many lighting samples. Increase sample spacing.");
      uint64_t seed=Mix(Mix(Mix(bakefile::layered,owner),face),key.cell);
      const auto slot=unsigned(page-pages.data())*100+local;
      records.push_back({p,n,Mix(seed,local),slot});
      own=unsigned(records.size());
    }
  }

  // Never let the padding of one layer invalidate a sample on another.
  // Replicate only after all real receivers own their texels.
  void PadDepth(V origin,float step,bool guardLayers) {
    const float margin=std::min(float(band)*.49f,1.5f+.15f/step);
    for(unsigned i=0;i<records.size();++i) {
      const auto& rec=records[i];
      const auto local=rec.slot%100;
      const auto& page=pages[rec.slot/100];
      if(page.at[local]!=i+1) continue;
      const auto axis=page.key.face%3;
      const float depth=(rec.p[axis]-origin[axis])/step-(page.key.cell>>20)*band;
      for(int sign:{-1,1}) {
        if((sign<0 ? depth : band-depth)>margin) continue;
        Key neighbour=page.key;
        neighbour.cell+=sign*(1<<20);
        auto& dst=*Find(neighbour,true);
        auto& copy=dst.at[local];
        if(!copy) copy=i+1;
        else if(guardLayers && !page.key.owner &&
                (copy==blocked || !SameSheet(rec.p,rec.n,records[copy-1],step))) {
          // Real samples win. Neither side may relax its depth tolerance
          // if a second sheet tried to occupy the same projected cell.
          dst.strict[local]=dst.depthTest=true;
          auto& src=pages[rec.slot/100];
          src.strict[local]=src.depthTest=true;
        }
      }
    }
  }

  void AddLayers() {
    if(overlaps.empty()) return;
    // Base charts and depth padding have priority. Resolve the largest
    // number of ambiguous texels first, with a stable tiebreak for resume.
    std::vector<unsigned> order;
    for(unsigned i=0;i<pages.size();++i) if(pages[i].collisions) order.push_back(i);
    std::sort(order.begin(),order.end(),[&](unsigned a,unsigned b) {
      return pages[a].collisions==pages[b].collisions ? a<b : pages[a].collisions>pages[b].collisions;
    });
    const auto baseCount=pages.size();
    for(auto i:order) {
      if(pages.size()>=capacity || pages.size()-baseCount>=8190) break;
      auto& base=pages[i];
      pages.push_back({base.key});
      auto& layer=pages.back();
      base.alternate=unsigned(pages.size());
      layer.depthTest=true;
      for(unsigned l=0;l<100;++l) {
        const auto extra=pending[100*i+l];
        if(!extra || records.size()>=maxSamples) continue;
        auto r=overlaps[extra-1];
        r.slot=100*(base.alternate-1)+l;
        records.push_back(r);
        layer.at[l]=unsigned(records.size());
        --conflicts;
      }
    }
    std::vector<Record>().swap(overlaps);
    std::vector<unsigned>().swap(pending);
  }

  // A triangle can be much smaller than the requested spacing. Use only
  // unclaimed slices for a bounded set of additional traced surface points.
  void StartDetails(size_t triangles) {
    const unsigned freeLayers=60-(unsigned(pages.size())+plane-1)/plane-(vertexCount+width*width-1)/(width*width);
    if(!freeLayers || band!=8) return;
    const auto available=std::min({TILE_DETAIL_LIMIT,freeLayers*width*width/3,
                                   std::max(256u,4u*unsigned(triangles))});
    details.resize(std::bit_floor(available));
  }
  unsigned PhysicalPages() const {
    if(!detailCount && !vertexCount) return unsigned(pages.size());
    const auto slices=((detailCount?unsigned(details.size())*3:0u)+vertexCount+width*width-1)/(width*width);
    return ((unsigned(pages.size())+plane-1)/plane+slices)*plane;
  }

  void Gutters() {
    for(auto& page:pages) {
      for(int y=0;y<10;++y) for(int x=0;x<10;++x) {
        if(x>0 && x<9 && y>0 && y<9) continue;
        const int dx=(x==9)-(x==0),dy=(y==9)-(y==0);
        auto key=page.key;
        key.cell+=dx+dy*1024;
        if(auto* neighbour=Find(key,false)) {
          const bool layer=Find(page.key,false)!=&page;
          if(layer && !neighbour->alternate) continue;
          if(layer) neighbour=&pages[neighbour->alternate-1];
          // The receiving chart repacks this physical sample with its own
          // depth. No tap crosses directly into a differently encoded tile.
          page.at[y*10+x]=neighbour->at[(y-8*dy)*10+x-8*dx];
          if(band==8 && (neighbour->collisions || neighbour->alternate)) page.depthTest=true;
        }
      }
    }
  }
};

// Sample on the actual face, even when it only grazes the cell.
bool DetailCenter(V a,V b,V c,V cell,V& center) {
  // Clipping a triangle by six half-spaces yields at most nine vertices.
  std::array<V,12> poly{a,b,c},out;
  unsigned n=3;
  for(int k=0;k<6 && n;++k) {
    const int axis=k/2;
    const float sign=k%2?-1.f:1.f,limit=cell[axis]+k%2;
    unsigned m=0;
    for(unsigned j=0;j<n;++j) {
      const auto p=poly[j],q=poly[(j+1)%n];
      const auto u=sign*(p[axis]-limit),v=sign*(q[axis]-limit);
      if(u>=0 && m<out.size()) out[m++]=p;
      if(m<out.size() && ((u<0 && v>0) || (u>0 && v<0))) out[m++]=p+(q-p)*(u/(u-v));
    }
    std::copy_n(out.begin(),m,poly.begin());
    n=m;
  }
  if(n<3) return false;
  center=V(0);
  for(unsigned j=0;j<n;++j) center+=poly[j];
  center/=float(n);
  return glm::all(glm::equal(glm::floor(center),cell));
}

float Encode(float x,bool precise=true) {
  return std::clamp(std::log2(1+(precise?TILE_LOG_SCALE:64.f)*std::max(0.f,x))/(precise?TILE_LOG_STOPS:12.f),0.f,1.f);
}
float Decode(float x,bool precise) {
  return (std::exp2(x*(precise?TILE_LOG_STOPS:12.f))-1.f)/(precise?TILE_LOG_SCALE:64.f);
}
size_t Pixel(unsigned page,unsigned local) {
  return page/plane*width*width+(page/across%across*side+local/side)*width+page%across*side+local%side;
}
void Store(uint8_t* out,uint32_t word) {std::memcpy(out,&word,4);}
static_assert(std::endian::native==std::endian::little);

using CacheHeader=bakefile::Header;
constexpr size_t finalLimit=22*MiB, partialLimit=18*MiB;
static_assert(2*(finalLimit+partialLimit)<=128*MiB);

size_t Stride(unsigned count) {return size_t(width)*width*((count+plane-1)/plane);}
std::shared_ptr<SkyVolume> Atlas(V origin,float spacing,unsigned pages) {
  auto v=std::make_shared<SkyVolume>();
  v->origin=origin;
  v->cell=spacing;
  v->pageCount=pages;
  v->pageCapacity=capacity;
  v->layout=SurfaceLayout::BakedTiles;
  v->dims={width,width,header+2*((pages+plane-1)/plane)};
  v->texels.resize(4*(start+2*Stride(pages)));
  return v;
}

// Check expected sizes from the already validated scene, never file offsets.
// Each replacement is a complete prefix or final asset, including checksum.
class TileCache {
  std::string path;
  uint64_t key;
  uint64_t version=revision;
  unsigned count,pages;
  float spacing;
  uint32_t paths,depth;
  size_t Bytes(unsigned n,bool final) const {
    if(!final) return sizeof(CacheHeader)+sizeof(Radiance)*n;
    return sizeof(CacheHeader)+sizeof(TileViews::Sample)*n+4*(start+3*Stride(pages));
  }
public:
  TileCache(const std::string& file,uint64_t signature,unsigned samples,unsigned tiles,float step,const SurfelLighting& env):
      path(file),key(signature),count(samples),pages(tiles),spacing(step),paths(env.pathSamples),depth(env.pathDepth) {
    if(Bytes(count,true)>finalLimit || Bytes(count,false)>partialLimit)
      throw std::length_error("Tile cache budget exceeded");
    if(path.empty()) return;
    for(const auto& suffix:{"",".partial",".resume",".resume.partial"}) {
      auto name=path+suffix;
      if(std::filesystem::exists(name) && std::filesystem::file_size(name)>
           (std::string_view(suffix).starts_with(".resume")?partialLimit:finalLimit))
        throw std::length_error("Existing lighting cache exceeds disk guard");
    }
  }
  void ReadVersion(uint64_t saved) { version=saved; }
  bool Read(TileViews& views,SkyVolume& v,std::vector<Radiance>* partial=nullptr) const {
    if(path.empty()) return false;
    const bool final=!partial;
    std::ifstream in(path+(final?"":".resume"),std::ios::binary|std::ios::ate);
    if(!in) return false;
    const auto bytes=in.tellg();
    CacheHeader h{};
    in.seekg(0);
    if(!in.read(reinterpret_cast<char*>(&h),sizeof(h)) || h.version!=version || h.key!=key ||
       h.spacing!=spacing || h.paths!=paths || h.depth!=depth || h.complete!=unsigned(final) || h.pages!=pages || !h.count || h.count>count ||
       (final && h.count!=count) || size_t(bytes)!=Bytes(h.count,final)) return false;
    auto hash=Mix(Mix(Mix(key,h.count),h.conflicts),h.complete);
    auto read=[&](auto& dst) {
      const size_t n=dst.size()*sizeof(dst[0]);
      if(!in.read(reinterpret_cast<char*>(dst.data()),n)) return false;
      hash=Digest(dst.data(),n,hash);
      return true;
    };
    if(final) {
      views.values.resize(count);
      views.index.resize(Stride(pages));
      if(!read(views.values) || !read(views.index) || !read(v.texels) || hash!=h.digest) return false;
      if(!ValidSurfaceVolume(v) || (version<bakefile::layered && TileDetailSlots(v))) return false;
      if(version<bakefile::mapped && TerrainCount(v)) return false;
      if(version<bakefile::wideTerrain && TerrainCount(v)>legacyTerrainLimit) return false;
      const auto firstDetail=TerrainStart(v);
      for(auto id:views.index) if(id>count) return false;
      for(unsigned i=0;i<slots;++i) {
        uint32_t tag;
        std::memcpy(&tag,v.texels.data()+i*12+8,4);
        const auto code=tag>>19, page=tag&32767u;
        if((tag&TILE_SHEET_FLAG) && (version<bakefile::sheets || version>revision || code!=1 || (v.fineDepthBands && version<bakefile::guided))) return false;
        auto fits=[&](unsigned id){return id==0 || (id<=pages && Pixel(id-1,99)<firstDetail);};
        if(!fits(page) || (code>1 && !fits(pages+2-code)) || (code && (version<bakefile::layered || !page || code>pages+1 ||
           (code>1 && pages+2-code<=page)))) return false;
      }
      views.conflicts=h.conflicts;
      views.restored=true;
      v.occupiedCells=unsigned(std::count_if(views.index.begin(),views.index.end(),[](auto id){return id!=0;}));
    } else {
      partial->resize(h.count);
      if(!read(*partial) || hash!=h.digest) {partial->clear();return false;}
      views.resumed=h.count;
    }
    return true;
  }
  void Save(const TileViews& views,const SkyVolume& v,const std::atomic<bool>* cancel,
            const std::vector<Radiance>* partial=nullptr) const {
    if(path.empty() || (cancel && cancel->load())) return;
    const bool final=!partial;
    const auto n=final?count:unsigned(partial->size());
    const auto target=path+(final?"":".resume");
    const auto bytes=Bytes(n,final);
    if(std::filesystem::space(std::filesystem::absolute(target).parent_path()).available<bytes+256*MiB)
      throw std::runtime_error("Insufficient free disk for lighting checkpoint");
    std::vector<uint8_t> blob(bytes);
    auto hash=Mix(Mix(Mix(key,n),views.conflicts),final);
    size_t pos=sizeof(CacheHeader);
    auto append=[&](const auto& src) {
      const auto size=src.size()*sizeof(src[0]);
      if(size>bytes-pos) throw std::logic_error("Invalid lighting file layout");
      std::memcpy(blob.data()+pos,src.data(),size);
      pos+=size;
      hash=Digest(src.data(),size,hash);
    };
    if(final) {append(views.values);append(views.index);append(v.texels);}
    else append(*partial);
    const CacheHeader h{revision,key,hash,n,pages,views.conflicts,unsigned(final),spacing,paths,depth,0};
    std::memcpy(blob.data(),&h,sizeof(h));
    if(cancel && cancel->load()) return;
    if(pos!=bytes || !WriteFileAtomic(target,blob.data(),blob.size()))
      throw std::runtime_error("Could not publish lighting file "+target);
  }
};

// Reject neighbors outside the same local surface. This is also the
// cross-tile padding rule. Opposite sides have separate signed face IDs.
bool Compatible(const Record& a,const Record& b,float step) {
  const auto d=a.p-b.p;
  // On a curved surface either tangent can miss its neighbour, even
  // though the chord follows the average plane. A parallel step fails
  // this test because the two signed offsets reinforce one another.
  return glm::dot(a.n,b.n)>.55f && std::abs(glm::dot(a.n+b.n,d))<.52f*step &&
         glm::dot(d,d)<step*step*7;
}
bool SupportsCurve(const Plan& plan,const Record& a,float step) {
  const auto& src=plan.pages[a.slot/100];
  const auto at=int(a.slot%100);
  if(!src.sheet || src.strict[at]) return false;
  unsigned support=0;
  for(int d:{-11,-10,-9,-1,1,9,10,11}) {
    const auto other=src.at[at+d];
    if(!other) continue;
    if(other==blocked) return false;
    const auto& b=plan.records[other-1];
    const auto& adjoining=plan.pages[b.slot/100];
    if(adjoining.alternate || adjoining.collisions) return false;
    if(SameSheet(a.p,a.n,b,step)) ++support;
    // Two nearby, almost parallel planes can be distinct steps. A
    // sharply folded neighbour is not a donor for this projection.
    else if(glm::dot(a.n,b.n)>.99f || glm::dot(a.n,b.n)<.78f) return false;
  }
  return support>=2;
}
// Score candidates against the actual primary footprint before tracing.
// Dominant projection and signed owner match the shader. This is a
// placement estimate only. Packed depth is checked again at shading time.
float PrimarySupport(Plan& plan,unsigned owner,V p,V n,V q,float step) {
  const auto an=glm::abs(n);
  const unsigned axis=TileAxis(TileAxes(an.x,an.y,an.z));
  const auto u=(axis+1)%3,v=(axis+2)%3;
  glm::uvec3 tile=glm::uvec3(q)/8u;
  tile[axis]=unsigned(q[axis])/plan.band;
  auto* page=plan.Find({tile[u]+(tile[v]<<10)+(tile[axis]<<20),owner,axis+(n[axis]<0?3u:0u)},false);
  if(!page) return 0;
  const auto uv=glm::vec2(q[u],q[v])-8.f*glm::vec2(tile[u],tile[v])+.5f;
  const auto f=glm::fract(uv);
  float support=0;
  for(unsigned k=0;k<4;++k) {
    const auto at=unsigned(uv.x)+(k&1)+10*(unsigned(uv.y)+(k>>1));
    const auto id=page->at[at];
    if(!id || id==blocked) continue;
    const auto delta=glm::vec2(k&1,k>>1)-f;
    float plane=1;
    if(page->depthTest) {
      const auto& r=plan.records[id-1];
      if(glm::dot(n,r.n)<.55f) continue;
      // Evaluate both planes at the lattice centre, including taps
      // placed at a clipped face edge rather than the texel centre.
      const V d=(r.p-p)/step;
      const auto da=glm::vec2(d[u],d[v]);
      const auto a=-glm::vec2(n[u],n[v])/n[axis];
      const auto b=-glm::vec2(r.n[u],r.n[v])/r.n[axis];
      const float residual=std::abs(d[axis]+glm::dot(b,delta-da)-glm::dot(a,delta));
      plane=TilePlaneWeight(residual,std::abs(a.x)+std::abs(a.y),glm::dot(delta,delta),
                            page->sheet && !page->strict[at] && SupportsCurve(plan,r,step));
    }
    support+=TileTapWeight(std::abs(delta.x),std::abs(delta.y),plane);
  }
  return support;
}

// One bounded candidate per physical hash slot. Only the chosen receivers
// enter path storage. Release all ranking memory before allocating the atlas.
struct DetailChoices {
  struct Choice { V p,n; uint32_t priority=0; };
  static_assert(planBytes+terrainBytes+TILE_DETAIL_LIMIT*(sizeof(Choice)+sizeof(unsigned))+2*MiB<96*MiB);
  Plan& plan;
  std::vector<Choice> choices;
  explicit DetailChoices(Plan& target):plan(target),choices(target.details.size()) {}

  void Offer(unsigned owner,V p,V n,V local,float step,bool center) {
    const auto q=glm::uvec3(local);
    const unsigned xy=q.x+(q.y<<16),hash=TileDetailHash(xy,q.z,owner);
    const auto w=PrimarySupport(plan,owner,p,n,local/TILE_DETAIL_SCALE,step);
    // Prefer holes, then partial samples. Interleave distant cells of
    // equal need by hash, independent of the order of source chunks.
    // Keep an actual hole ahead of even a centred partial. The priority
    // byte tops out at 254, with hash ordering within each tier.
    const unsigned need=w==0 ? 217u : unsigned(120.f*(1.f-TileReliability(w))+
                                               60.f*(1.f-TilePrimaryWeight(w)));
    const unsigned priority=((1u+need+(center?36u:0u))<<24)|(hash>>8);
    unsigned replace=0,lowest=~0u;
    for(unsigned k=0;k<TILE_DETAIL_STEPS;++k) {
      const auto i=unsigned((hash+k)&(choices.size()-1));
      const auto& slot=plan.details[i];
      const auto& prev=choices[i];
      if(prev.priority && slot.xy==xy && slot.z==q.z && slot.owner==owner &&
         glm::dot(n,prev.n)>TILE_DETAIL_DOT &&
         std::abs(glm::dot((n+prev.n)*.5f,p-prev.p))<=TILE_DETAIL_DISTANCE*step/TILE_DETAIL_SCALE) {
        replace=i;
        lowest=prev.priority;
        break;
      }
      if(prev.priority<lowest) {lowest=prev.priority;replace=i;}
    }
    if(priority<=lowest) return;
    choices[replace]={p,n,priority};
    plan.details[replace]={xy,q.z,owner,0};
  }

  void Commit() {
    std::vector<unsigned> order;
    order.reserve(choices.size());
    for(unsigned i=0;i<choices.size();++i) if(choices[i].priority) order.push_back(i);
    std::sort(order.begin(),order.end(),[&](unsigned a,unsigned b) {
      if(choices[a].priority!=choices[b].priority) return choices[a].priority>choices[b].priority;
      const auto& x=plan.details[a];
      const auto& y=plan.details[b];
      if(x.owner!=y.owner) return x.owner<y.owner;
      if(x.z!=y.z) return x.z<y.z;
      if(x.xy!=y.xy) return x.xy<y.xy;
      return a<b;
    });
    for(auto i:order) {
      if(plan.detailCount>=choices.size()*4/5 || plan.records.size()>=maxSamples) break;
      // Direct anchors do not occupy hash slots. The shared work ceiling
      // still bounds additional rays even with ample atlas space.
      if(plan.detailCount+plan.vertexRays>=terrainLimit) break;
      auto& slot=plan.details[i];
      const auto seed=Mix(Mix(Mix(bakefile::layered,slot.owner),slot.xy),slot.z);
      plan.records.push_back({choices[i].p,choices[i].n,seed,blocked});
      slot.receiver=unsigned(plan.records.size());
      ++plan.detailCount;
    }
  }
};

// Anchors live between the last ordinary page and the fine detail table.
// They are addressed by the original mesh vertex even on simplified clusters.
V TerrainNormal(const TerrainSnapshot& src,const TerrainSnapshot::Face& f) {
  const auto& a=src.vertices[f[0]];
  const auto& b=src.vertices[f[1]];
  const auto& c=src.vertices[f[2]];
  const V cross=glm::cross(b.p-a.p,c.p-a.p);
  if(glm::dot(cross,cross)<=1e-18f) return {};
  return glm::normalize(cross)*(glm::dot(cross,a.n+b.n+c.n)<0?-1.f:1.f);
}
bool CurvedEdge(V a,V b) {return glm::dot(a,b)<.9999f;}
bool PlanTerrain(Plan& plan,const TerrainSnapshot& src,V origin,float step,const std::atomic<bool>* cancel) {
  const auto available=(60-(plan.pages.size()+plane-1)/plane)*width*width;
  for(const auto& r:src.ranges) {
    if(r.first+r.count>available || r.first+r.count>maxSamples-plan.records.size()) break;
    plan.vertexCount=r.first+r.count;
  }
  // Imported meshes must fit in full. Reserve the worst case (one ray
  // per vertex) before adding any part of a range.
  if(plan.vertexCount==src.carverCount) for(const auto& r:src.imports) {
    if(r.first+r.count>available || r.first+r.count>maxSamples-plan.records.size()) break;
    plan.vertexCount=r.first+r.count;
  }
  plan.anchors.resize(plan.vertexCount);
  plan.curve.resize(std::min(plan.vertexCount,src.carverCount));
  for(unsigned id=src.carverCount;id<plan.vertexCount;++id) {
    if(src.canonical[id-src.carverCount]==projected) continue;
    const auto root=src.carverCount+src.canonical[id-src.carverCount];
    if(id!=root) {plan.anchors[id]=plan.anchors[root];continue;}
    const auto& v=src.vertices[id];
    // UV splits can differ by roundoff. Match their sequences, never their values.
    const auto seed=Mix(Mix(bakefile::precise,glm::round(v.p*10000.f)),glm::round(v.n*10000.f));
    plan.records.push_back({v.p,v.n,seed,blocked});
    plan.anchors[id]=unsigned(plan.records.size());
    ++plan.vertexRays;
  }
  for(const auto& f:src.faces) {
    if(f[0]>=plan.vertexCount || f[0]>=src.carverCount) break;
    if(cancel && cancel->load()) return false;
    const V n=TerrainNormal(src,f);
    if(n==V(0)) continue;
    // Keep traced endpoints for coarse LODs and incomplete charts.
    // A well-supported bend may resolve the world lattice on leaves.
    // Require a single signed projection over the entire incident fan.
    const auto& a=src.vertices[f[0]];
    const auto& b=src.vertices[f[1]];
    const auto& c=src.vertices[f[2]];
    const bool curved=CurvedEdge(a.n,b.n) || CurvedEdge(b.n,c.n) || CurvedEdge(c.n,a.n);
    const auto dominant=[](V n) {
      const auto u=glm::abs(n);
      const auto axis=TileAxis(TileAxes(u.x,u.y,u.z));
      return axis+(n[axis]<0 ? 3u:0u);
    };
    const auto axis=dominant(n);
    bool stable=true;
    for(auto id:f) {
      const auto& v=src.vertices[id];
      if(dominant(v.n)!=axis || glm::dot(n,v.n)<.94f) stable=false;
    }
    for(auto id:f) {
      if(!stable) plan.curve[id]=2;
      else if(curved && !plan.curve[id]) plan.curve[id]=1;
      auto& index=plan.anchors[id];
      if(index) continue;
      const auto& v=src.vertices[id];
      if(!curved && PrimarySupport(plan,0,v.p,n,(v.p-origin)/step,step)>=TILE_FULL_SUPPORT) continue;
      // Trace on the air side. Coincident vertices share the same seed.
      plan.records.push_back({v.p,v.n,Mix(Mix(bakefile::mapped,v.p),v.n),blocked});
      index=unsigned(plan.records.size());
      ++plan.vertexRays;
    }
  }
  return true;
}

struct AnchorValue { uint8_t first[4],second[4]; };
static_assert(sizeof(AnchorValue)==8);
AnchorValue ReadAnchor(const SkyVolume& v,unsigned i) {
  AnchorValue a{};
  const auto* p=v.texels.data()+4*(start+TerrainStart(v)+i);
  std::memcpy(a.first,p,4);
  std::memcpy(a.second,p+Stride(v.pageCount)*4,4);
  return a;
}
void WriteAnchor(SkyVolume& v,unsigned i,const AnchorValue& a) {
  auto* p=v.texels.data()+4*(start+TerrainStart(v)+i);
  std::memcpy(p,a.first,4);
  std::memcpy(p+Stride(v.pageCount)*4,a.second,4);
}
AnchorValue PackAnchor(V first,V second,float ao) {
  AnchorValue a{};
  a.first[3]=255;
  a.second[3]=uint8_t(std::lround(glm::clamp(ao,0.f,1.f)*255));
  for(int j=0;j<3;++j) {
    a.first[j]=uint8_t(std::lround(Encode(first[j])*255));
    a.second[j]=uint8_t(std::lround(Encode(second[j])*255));
  }
  return a;
}
// Compare the difference of two independent means to their combined
// uncertainty. A short run which happened to miss all contributors reports
// zero mean AND zero sample variance. Use a finite-sample prior based on
// the pair, not a rule that black always wins. A pair of zeros stays zero.
float RangeWeight(const Radiance& a,const Radiance& b,unsigned paths) {
  const V x=a.first+a.second,y=b.first+b.second;
  const float energy=glm::dot(x,x)+glm::dot(y,y);
  if(energy<=0) return 0;
  // The uncertainty of a difference is the sum of the two variances of
  // the mean. Fade from two to three standard deviations. Keep genuinely
  // different illumination separate as the estimates converge.
  const float noise=std::min(energy,a.variance+b.variance)+energy/float(std::max(16u,paths));
  if(noise<=0) return 0;
  const float contrast=glm::dot(x-y,x-y)/noise;
  const float visibility=1.f-glm::smoothstep(.12f,.40f,std::abs(a.ao-b.ao));
  return visibility*(1.f-glm::smoothstep(4.f,9.f,contrast));
}

// A near opposing face blocks this receiver's air side. Zero radiance
// alone says nothing about contact. Use the same alpha-aware BVH as transport.
float ContactReach(float step) { return std::min(.03f,.125f*step); }
bool InContact(const WorldLighting& world,V p,V n,float step) {
  V hit{},unused{};
  float t=ContactReach(step);
  return world.ClosestSurface(p,n,t,hit,unused) && glm::dot(hit,n)<-.5f;
}

// Check actual receiver positions, not extended tangents stored in page
// gutters. A near-parallel second layer must never lend a curve its light.
bool ChartVisible(const Plan& plan,const WorldLighting& world,
                  const TerrainSnapshot::Point& a,const SkyVolume& v) {
  const auto an=glm::abs(a.n);
  const unsigned axis=TileAxis(TileAxes(an.x,an.y,an.z)),u=(axis+1)%3,w=(axis+2)%3;
  const V q=(a.p-v.origin)/v.cell;
  const unsigned x=unsigned(q[u])/8,y=unsigned(q[w])/8,z=unsigned(q[axis])/plan.band;
  const Key key{x+(y<<10)+(z<<20),0,axis+(a.n[axis]<0?3u:0u)};
  const auto* page=plan.Lookup(key);
  if(!page || page->collisions || page->alternate) return false;
  const unsigned at=unsigned(q[u]-8*x+.5f)+10*unsigned(q[w]-8*y+.5f);
  const float push=std::min(.018f,.04f*v.cell);
  for(unsigned d:{0u,1u,10u,11u}) {
    const auto id=page->at[at+d];
    if(!id) continue;
    if(id==blocked) return false;
    const auto& b=plan.records[id-1];
    if(!SameSheet(a.p,a.n,b,v.cell) || glm::dot(a.n,b.n)<.9f ||
       InContact(world,b.p,b.n,v.cell)) return false;
    const V startPoint=a.p+push*a.n,ray=b.p+push*b.n-startPoint;
    float len=glm::length(ray);
    if(len>.0002f && world.Occluded(startPoint,ray/len,len)) return false;
  }
  return true;
}

bool BakeTerrain(uint64_t format,const WorldLighting& world,const Plan& plan,const TerrainSnapshot& src,
                 const std::vector<Radiance>& light,TileViews& views,SkyVolume& v,const std::atomic<bool>* cancel,
                 const auto& buried) {
  const auto count=plan.vertexCount;
  if(!count) return true;
  auto* info=v.texels.data()+4*terrainCountWord;
  Store(info,count);
  std::memcpy(info+4,&src.signature,8);
  if(!ValidSurfaceVolume(v)) return false;
  const unsigned base=TerrainStart(v);
  // Missing entries must have zero weight in the interpolator.
  for(unsigned i=0;i<count;++i) WriteAnchor(v,i,{});
  views.tracedVertices=plan.vertexRays;
  // Prefer the most reliable incident plane when a vertex has no dedicated ray.
  std::vector<float> best(count);
  for(unsigned i=0;i<count;++i) if(const auto id=plan.anchors[i]) {
    const auto& a=light[id-1];
    WriteAnchor(v,i,PackAnchor(a.first,a.second,a.ao));
    views.index[base+i]=id;
    best[i]=2;
  }
  for(const auto& f:src.faces) {
    if(f[0]>=count) break;
    if(cancel && cancel->load()) return false;
    if(f[0]>=src.carverCount) break;
    const auto n=TerrainNormal(src,f);
    if(n==V(0)) continue;
    for(auto id:f) if(best[id]<1.f) {
      TileReconstruction fit;
      SurfelLight l;
      if(ReadSurfacePage(v,src.vertices[id].p,n,0,l,false,&fit) && fit.coverage>=.999f && fit.support>best[id]) {
        best[id]=fit.support;
        WriteAnchor(v,id,PackAnchor(l.first,l.second,l.accessibility));
      }
    }
  }
  // Missing entries may be filled once, but never donate. Traced anchors
  // retain their own accessibility through every pass.
  struct Sum { V a{},b{}; float ao=0,w=0; };
  static_assert(sizeof(Sum)==8*sizeof(float));
  std::vector<Sum> sums(count);
  std::vector<uint8_t> covered(count);
  const float strength=format>=bakefile::guided?std::clamp(views.smoothing,0.f,1.f):0.f;
  size_t range=0;
  for(unsigned i=0;i<count;++i) {
    if((i&255)==0 && cancel && cancel->load()) return false;
    const auto& a=src.vertices[i];
    while(range<src.imports.size() && i>=src.imports[range].first+src.imports[range].count) ++range;
    const auto owner=i<src.carverCount ? 0u:src.imports.at(range).owner;
    // A contact or buried endpoint cannot supply OR receive filtered
    // light. Use the actual trace position after intersection resolution.
    const auto id=plan.anchors[i];
    const Record rec=id ? plan.records[id-1]:Record{a.p,a.n,0,blocked};
    covered[i]=InContact(world,rec.p,rec.n,v.cell) || (strength>0 && buried(rec,owner));
  }
  // The seam representatives use global vertex addresses on both sides.
  // Repeated chunk endpoints share one centre and one incident edge set.
  const unsigned carver=std::min(count,src.carverCount);
  std::vector<unsigned> order(carver),root(carver);
  for(unsigned i=0;i<carver;++i) order[i]=root[i]=i;
  std::sort(order.begin(),order.end(),[&](unsigned a,unsigned b){
    const auto x=src.vertices[a].p,y=src.vertices[b].p;
    return std::tie(x.x,x.y,x.z,a)<std::tie(y.x,y.y,y.z,b);
  });
  for(unsigned first=0;first<carver;) {
    auto last=first+1;
    const auto& v0=src.vertices[order[first]];
    while(last<carver && src.vertices[order[last]].p==v0.p) ++last;
    unsigned chosen=order[first];
    bool compatible=last-first<=8;
    for(unsigned k=first+1;compatible && k<last;++k) {
      const auto id=order[k];
      for(unsigned j=first;j<k;++j)
        if(glm::dot(src.vertices[order[j]].n,src.vertices[id].n)<.98f ||
           covered[order[j]]!=covered[id]) compatible=false;
      if(best[id]>best[chosen]) chosen=id;
    }
    if(compatible) for(unsigned k=first;k<last;++k) root[order[k]]=chosen;
    first=last;
  }
  auto representative=[&](unsigned i)->unsigned {
    if(i<carver) return root[i];
    const auto id=src.canonical[i-src.carverCount];
    return id==projected ? i : src.carverCount+id;
  };
  // FilterAndPack has released both the packed taps and its second pass.
  // Charge the graph against this phase, including up to four faces per
  // vertex and three weights per face, under the same global ceiling.
  struct Bands { V first,second; };
  static_assert(planBytes+terrainBytes+maxSamples*(sizeof(Radiance)+sizeof(TileViews::Sample))+
                terrainLimit*(sizeof(Bands)+12*sizeof(float))+12*MiB<96*MiB);
  const bool diffuse=carver && strength>0 && format>=bakefile::continuous;
  if(diffuse && src.faces.size()>4*terrainLimit) return false;
  std::vector<float> links(diffuse ? 3*src.faces.size() : 0);
  // The original single pass for imports still uses topological valence.
  // Carver counts only edges which pass the visibility and range tests.
  if(strength>0) for(const auto& f:src.faces) {
    if(f[0]>=count) break;
    if(diffuse && f[0]<carver) continue;
    for(unsigned k=0;k<3;++k) {
      const auto i=representative(f[k]),j=representative(f[(k+1)%3]);
      if(i!=j && plan.anchors[i] && plan.anchors[j]) {
        sums[i].ao+=1;
        sums[j].ao+=1;
      }
    }
  }
  const float offset=std::min(.002f,.01f*v.cell);
  for(size_t face=0;face<src.faces.size();++face) {
    const auto& f=src.faces[face];
    if(f[0]>=count) break;
    if(cancel && cancel->load()) return false;
    for(unsigned k=0;k<3;++k) {
      const auto i=representative(f[k]),j=representative(f[(k+1)%3]);
      if(i==j || covered[i] || covered[j]) continue;
      const bool measured=plan.anchors[i] && plan.anchors[j];
      if(measured ? strength<=0 : bool(best[i])==bool(best[j])) continue;
      auto point=[&](unsigned id) {
        const auto& s=src.vertices[id];
        return plan.anchors[id] ? plan.records[plan.anchors[id]-1]:Record{s.p,s.n,0,blocked};
      };
      const auto a=point(i),b=point(j);
      const float agreement=glm::dot(a.n,b.n);
      if(agreement<.9f) continue;
      const V startPoint=a.p+offset*a.n,ray=b.p+offset*b.n-startPoint;
      float length=glm::length(ray);
      // The one-ring extent is defined by mesh topology, independent of
      // page spacing. Keep the old local bound for repairing missing taps.
      if(length<=.0001f || length>(measured ? std::max(1.f,v.cell):v.cell) ||
         !SameSheet(a.p,a.n,b,measured ? std::max(v.cell,length):v.cell) ||
         world.Occluded(startPoint,ray/length,length)) continue;
      const float weight=agreement*agreement;
      if(measured) {
        const auto& x=light[plan.anchors[i]-1];
        const auto& y=light[plan.anchors[j]-1];
        const float link=weight*RangeWeight(x,y,views.paths);
        if(diffuse && i<carver) {
          links[3*face+k]=link;
          sums[i].ao+=link;
          sums[j].ao+=link;
          continue;
        }
        const float amount=strength*link/(2.f+std::max(sums[i].ao,sums[j].ao));
        sums[i].a+=amount*y.first; sums[i].b+=amount*y.second; sums[i].w+=amount;
        sums[j].a+=amount*x.first; sums[j].b+=amount*x.second; sums[j].w+=amount;
      } else {
        const auto from=best[i]?i:j;
        auto& sum=sums[best[i]?j:i];
        Radiance donor{};
        if(plan.anchors[from]) donor=light[plan.anchors[from]-1];
        else {
          const auto packed=ReadAnchor(v,from);
          for(int c=0;c<3;++c) {
            donor.first[c]=Decode(packed.first[c]/255.f,true);
            donor.second[c]=Decode(packed.second[c]/255.f,true);
          }
          donor.ao=packed.second[3]/255.f;
        }
        sum.a+=weight*donor.first; sum.b+=weight*donor.second;
        sum.ao+=weight*donor.ao; sum.w+=weight;
      }
    }
  }
  if(diffuse) {
    std::vector<Bands> state(carver);
    // A seam inherits the most restrictive incident fan. A chart switch
    // may participate in the first exchange but cannot relay it further.
    for(unsigned i=0;i<carver;++i) {
      const auto r=root[i];
      if(plan.curve[i]==2 || src.vertices[i].n!=src.vertices[r].n) covered[r]=1;
      if(const auto id=plan.anchors[i]) {
        const auto& x=light[id-1];
        state[i]={x.first,x.second};
      }
    }
    // Symmetric Jacobi exchange. Each shared edge occurs twice and
    // retains two units of self weight. The larger weighted degree
    // bounds both rows, keeping the result convex and conserving flux.
    for(unsigned pass=0;pass<3;++pass) {
      for(unsigned i=0;i<carver;++i) if(plan.anchors[i]) {
        sums[i].a=sums[i].b=V(0);
        sums[i].w=0;
      }
      for(size_t face=0;face<src.faces.size();++face) {
        const auto& f=src.faces[face];
        if(f[0]>=carver) break;
        if((face&255)==0 && cancel && cancel->load()) return false;
        for(unsigned k=0;k<3;++k) {
          const float link=links[3*face+k];
          if(!(link>0)) continue;
          const auto i=root[f[k]],j=root[f[(k+1)%3]];
          float amount=strength*link/(2.f+std::max(sums[i].ao,sums[j].ao));
          if(pass) {
            if(covered[i] || covered[j]) continue;
            // Confidence always comes from the unfiltered paths. Fade
            // extra passes in from 10% to 40% relative standard error.
            const auto& a=light[plan.anchors[i]-1];
            const auto& b=light[plan.anchors[j]-1];
            const V x=a.first+a.second,y=b.first+b.second;
            const float energy=glm::dot(x,x)+glm::dot(y,y);
            if(!(energy>0)) continue;
            amount*=glm::smoothstep(.01f,.16f,(a.variance+b.variance)/energy);
          }
          sums[i].a+=amount*state[j].first;
          sums[i].b+=amount*state[j].second;
          sums[i].w+=amount;
          sums[j].a+=amount*state[i].first;
          sums[j].b+=amount*state[i].second;
          sums[j].w+=amount;
        }
      }
      for(unsigned i=0;i<carver;++i) if(plan.anchors[i]) {
        const auto& s=sums[i];
        const float keep=std::max(0.f,1.f-s.w);
        state[i]={s.a+keep*state[i].first,s.b+keep*state[i].second};
      }
    }
    for(unsigned i=0;i<carver;++i) if(plan.anchors[i]) {
      sums[i].a=state[i].first;
      sums[i].b=state[i].second;
      sums[i].w=1;
    }
  }
  for(unsigned i=0;i<count;++i) {
    const auto& s=sums[i];
    if(s.w<=0) continue;
    const auto id=plan.anchors[i];
    if(!id) ++views.repairedVertices;
    const auto a=id ? light[id-1] : Radiance{};
    const float retained=id?std::max(0.f,1.f-s.w):0.f;
    const float total=retained+s.w;
    const V first=(retained*a.first+s.a)/total,second=(retained*a.second+s.b)/total;
    WriteAnchor(v,i,PackAnchor(first,second,id?a.ao:s.ao/total));
    if(id) for(int c=0;c<3;++c)
      views.values[id-1].filtered[c]=uint16_t(std::lround(65535*Encode(first[c]+second[c])));
  }
  for(unsigned i=0;i<count;++i) {
    const auto chosen=representative(i);
    if(i==chosen) continue;
    WriteAnchor(v,i,ReadAnchor(v,chosen));
    views.index[base+i]=views.index[base+chosen];
    if(plan.anchors[i] && plan.anchors[chosen])
      for(int c=0;c<3;++c) views.values[plan.anchors[i]-1].filtered[c]=
        views.values[plan.anchors[chosen]-1].filtered[c];
  }
  // Reuse the now-idle ordering scratch. A chart switch or contact on
  // either side of a chunk seam must force both copies to the same policy.
  std::fill(order.begin(),order.end(),0);
  for(unsigned i=0;i<carver;++i) {
    const auto r=root[i];
    auto& status=order[r];
    if(covered[i] || src.vertices[i].n!=src.vertices[r].n || plan.curve[i]==2) status=2;
    else if(!status && plan.curve[i]==1) status=1;
  }
  for(unsigned i=0;i<carver;++i) if(root[i]==i && order[i]==1) {
    if((i&255)==0 && cancel && cancel->load()) return false;
    const auto& point=src.vertices[i];
    SurfelLight read;
    TileReconstruction fit;
    if(!ReadSurfacePage(v,point.p,point.n,0,read,false,&fit) ||
       fit.support<.60f || fit.rejected || !ChartVisible(plan,world,point,v)) {
      order[i]=2;
      continue;
    }
    // Bake the same supported world sample into the fallback at the
    // original endpoint. The diagnostic raw/filtered values still describe
    // independent path estimates, before this display reconstruction.
    if(diffuse && plan.anchors[i]) {
      const auto& x=light[plan.anchors[i]-1];
      const auto& s=sums[i];
      const Radiance tap{read.first,read.second,read.accessibility,0};
      const float share=.5f*strength*RangeWeight(x,tap,views.paths)*std::clamp(fit.support,0.f,1.f);
      WriteAnchor(v,i,PackAnchor(glm::mix(s.a,tap.first,share),glm::mix(s.b,tap.second,share),x.ao));
    }
  }
  for(unsigned i=0;i<carver;++i) if(views.index[base+i]) {
    if(root[i]!=i) WriteAnchor(v,i,ReadAnchor(v,root[i]));
    v.texels[4*(start+base+i)+3]=order[root[i]]==1 ? 253 : 254;
  }
  return true;
}

// A cache can still serve the original projected lighting after a vertex
// permutation. Only publish its mesh mapping against the exact topology.
bool CheckTerrain(const TerrainSnapshot& src,SkyVolume& v,TileViews& views,const std::atomic<bool>* cancel) {
  views.projectedChunks=src.demandChunks;
  const auto count=TerrainCount(v);
  if(!count || count>src.vertices.size()) return true;
  uint64_t saved;
  std::memcpy(&saved,v.texels.data()+4*(terrainCountWord+1),8);
  if(saved!=src.signature) return true;
  v.mappedImports.reserve(src.imports.size());
  for(const auto& r:src.imports) {
    if(r.first+r.count>count) break;
    bool valid=true;
    for(unsigned i=r.first;i<r.first+r.count;++i) {
      const auto a=ReadAnchor(v,i);
      const auto id=views.index[TerrainStart(v)+i];
      if(src.canonical[i-src.carverCount]==projected) {
        const AnchorValue empty{};
        if(id || std::memcmp(&a,&empty,sizeof(a))) {valid=false;break;}
      } else if(a.first[3]!=255 || !id) {valid=false;break;}
    }
    if(valid) v.mappedImports.push_back(r);
  }
  for(auto range:src.ranges) {
    if(range.first+range.count>count) break;
    double squares=0;
    float peak=0;
    unsigned tests=0;
    bool complete=true;
    for(unsigned tri=range.triangle;tri<range.triangle+range.faces;++tri) {
      if((tri&127)==0 && cancel && cancel->load()) return false;
      const auto& f=src.faces[tri];
      const auto n=TerrainNormal(src,f);
      if(n==V(0)) continue;
      V p{},first{},second{};
      for(auto id:f) {
        const auto x=ReadAnchor(v,id);
        if(x.first[3]<253) complete=false;
        p+=src.vertices[id].p;
        for(int c=0;c<3;++c) {
          // Use the vertex shader's units before interpolating the centroid.
          first[c]+=v.preciseBounce ? Decode(x.first[c]/255.f,true) : float(x.first[c]);
          second[c]+=v.preciseBounce ? Decode(x.second[c]/255.f,true) : float(x.second[c]);
        }
      }
      ++views.testedFaces;
      TileReconstruction fit;
      SurfelLight sample;
      if(!ReadSurfacePage(v,p/3.f,n,0,sample,true,&fit) || fit.coverage<.999f) {
        ++views.weakFaces;
        continue;
      }
      // Evaluate both formats in the same reference units so the new
      // quantizer cannot silently loosen the existing LOD admission gate.
      auto errorBand=[&](float mapped,float projected) {
        const float linear=v.preciseBounce ? mapped/3.f : Decode(mapped/765.f,false);
        return std::abs(Encode(linear,false)-Encode(projected,false));
      };
      float error=0;
      for(int c=0;c<3;++c)
        error=std::max({error,errorBand(first[c],sample.first[c]),errorBand(second[c],sample.second[c])});
      peak=std::max(peak,error);
      squares+=double(error)*error;
      ++tests;
    }
    range.lod=complete && tests && squares<=.05*.05*tests && peak<=.24f;
    views.lodChunks+=range.lod;
    v.terrain.push_back(range);
    views.mappedVertices+=range.count;
    --views.projectedChunks;
  }
  return true;
}

bool FilterAndPack(uint64_t format,const WorldLighting& world,const auto& buried,const Plan& plan,const std::vector<Radiance>& light,
    float strength,TileViews& views,SkyVolume& field,const std::atomic<bool>* cancel) {
  auto* bytes=field.texels.data();
  const size_t stride=Stride(field.pageCount);
  views.index.resize(stride);
  views.values.resize(light.size());
  for(unsigned i=0;i<slots;++i) {
    const auto& e=plan.table[i];
    Store(bytes+i*12,e.key.cell);
    Store(bytes+i*12+4,e.key.owner);
    // Code 1 selects depth-aware reconstruction. Codes 2+ refer to
    // extra layers counting backwards from the last physical page.
    unsigned code=0;
    if(e.id) {
      const auto& page=plan.pages[e.id-1];
      if(page.depthTest) code=page.alternate ? field.pageCount+2-page.alternate : 1;
    }
    const unsigned flag=e.id && plan.pages[e.id-1].sheet ? TILE_SHEET_FLAG:0u;
    Store(bytes+i*12+8,e.id|flag|(e.key.face<<16)|(code<<19));
  }
  // Filter once per unique receiver. A replicated band or gutter always
  // copies this result and therefore cannot pick a different set of paths.
  std::vector<std::array<uint8_t,8>> packed(light.size());
  // Use the temporary validity byte to classify each unique receiver once.
  // 0 = exposed, 1 = covered, 2 = covered at a safe interpolation edge.
  // Keep interior taps. Otherwise the middle of a narrow cavity could lose
  // its only valid sample, or the two sides of a wall could borrow light.
  if(format>=bakefile::contact) for(unsigned i=0;i<light.size();++i) {
    if((i&255)==0 && cancel && cancel->load()) return false;
    const auto& a=plan.records[i];
    if(a.slot==blocked) continue;
    if(InContact(world,a.p,a.n,field.cell) ||
       buried(a,plan.pages[a.slot/100].key.owner)) packed[i][3]=1;
  }
  auto canOmit=[&](const Record& a) {
    // Each bilinear footprint consists of four adjacent taps. Two samples
    // separated by a full intervening cell cannot be blended together.
    V open[8];
    int offsets[8];
    unsigned count=0,connected=0;
    unsigned links[8]{};
    auto clear=[&](V p,V q) {
      const V ray=q-p;
      float len=glm::length(ray);
      return len<=.0002f || !world.Occluded(p,ray/len,len);
    };
    for(int d:{-11,-10,-9,-1,1,9,10,11}) {
      const auto id=plan.pages[a.slot/100].at[int(a.slot%100)+d];
      if(!id || id==blocked || packed[id-1][3]) continue;
      const auto& b=plan.records[id-1];
      if(!Compatible(a,b,field.cell) || !SameSheet(a.p,a.n,b,field.cell)) continue;
      const V point=b.p+b.n*ContactReach(field.cell);
      for(unsigned k=0;k<count;++k) {
        const int gap=std::abs(d-offsets[k]);
        if(gap==1 || gap==9 || gap==10 || gap==11) {
          if(!clear(open[k],point)) return false;
          links[k]|=1u<<count;
          links[count]|=1u<<k;
        } else if(d==-offsets[k] && !clear(open[k],point)) {
          // Test at receiver height too. A thin separator crossing the
          // receiver must not turn into a bridge between two rooms.
          const V foot=a.p+.001f*a.n;
          if(!clear(foot,b.p+.001f*b.n)) return false;
          const auto& opposite=plan.records[plan.pages[a.slot/100].at[int(a.slot%100)-d]-1];
          if(!clear(foot,opposite.p+.001f*opposite.n)) return false;
        }
      }
      offsets[count]=d;
      open[count++]=point;
    }
    if(!count) return false;
    connected=1;
    for(unsigned pass=0;pass<count;++pass)
      for(unsigned i=0;i<count;++i) if(connected&(1u<<i)) connected|=links[i];
    return connected==(1u<<count)-1;
  };
  auto storeFiltered=[&](unsigned i,V first,V second) {
    for(int c=0;c<3;++c) {
      views.values[i].filtered[c]=uint16_t(std::lround(65535*Encode(first[c]+second[c])));
      packed[i][c]=uint8_t(std::lround(255*Encode(first[c])));
      packed[i][c+4]=uint8_t(std::lround(255*Encode(second[c])));
    }
  };
  // Retain just one extra pair of linear RGB bands. On the final
  // pass write directly to the display and diagnostic outputs.
  struct Bands { V first,second; };
  static_assert(planBytes+terrainBytes+maxSamples*(sizeof(Radiance)+sizeof(TileViews::Sample)+
                sizeof(Bands)+8)+12*MiB<96*MiB);
  const unsigned passes=strength>0 && format>=bakefile::continuous ? 2u:1u;
  std::vector<Bands> filtered(passes>1 ? light.size():0);
  for(unsigned pass=0;pass<passes;++pass) for(unsigned i=0;i<light.size();++i) {
    if((i&255)==0 && cancel && cancel->load()) return false;
    const auto& a=plan.records[i];
    const auto& center=light[i];
    if(!pass && packed[i][3] && canOmit(a)) packed[i][3]=2;
    auto bands=[&](unsigned j) {
      return pass ? filtered[j] : Bands{light[j].first,light[j].second};
    };
    const auto current=bands(i);
    V first{},second{};
    float total=1;
    if(strength>0 && a.slot!=blocked && !packed[i][3]) for(int d:{-11,-10,-9,-1,1,9,10,11}) {
      const auto id=plan.pages[a.slot/100].at[int(a.slot%100)+d];
      if(!id || id==blocked || id==i+1 || packed[id-1][3]) continue;
      const auto& b=plan.records[id-1];
      // A padded depth band or gutter can see an entry that does not
      // see it back. Never move energy over such one-way connections.
      if(plan.pages[b.slot/100].at[int(b.slot%100)-d]!=i+1) continue;
      if(!Compatible(a,b,field.cell) || !SameSheet(a.p,a.n,b,field.cell)) continue;
      const float push=std::min(.002f,.01f*field.cell);
      const auto from=a.p+a.n*push,to=b.p+b.n*push;
      const auto delta=i<id-1 ? to-from:from-to;
      float length=glm::length(delta);
      if(length<.0002f || world.Occluded(i<id-1 ? from:to,delta/length,length)) continue;
      const auto& adjacent=light[id-1];
      float weight=strength*RangeWeight(center,adjacent,views.paths)*
          (std::abs(d)==1 || std::abs(d)==10 ? .65f:.32f);
      if(pass) {
        // Fixed raw confidence. Never relay across a competing layer.
        const auto& left=plan.pages[a.slot/100];
        const auto& right=plan.pages[b.slot/100];
        if(left.strict[a.slot%100] || right.strict[b.slot%100] ||
           left.collisions || right.collisions || left.alternate || right.alternate) continue;
        const V x=center.first+center.second,y=adjacent.first+adjacent.second;
        const float energy=glm::dot(x,x)+glm::dot(y,y);
        if(!(energy>0)) continue;
        weight*=glm::smoothstep(.01f,.16f,(center.variance+adjacent.variance)/energy);
      }
      // Normalise against the full kernel even at rejected edges.
      // Reciprocal donor pairs then exchange equal energy.
      const float share=weight/(1.f+4.f*(.65f+.32f));
      total-=share;
      const auto neighbour=bands(id-1);
      first+=share*neighbour.first;
      second+=share*neighbour.second;
    }
    first+=total*current.first;
    second+=total*current.second;
    if(pass+1<passes) {
      filtered[i]={first,second};
      continue;
    }
    auto& sample=views.values[i];
    sample.variance=center.variance;
    for(int c=0;c<3;++c) {
      sample.raw[c]=uint16_t(std::lround(65535*Encode(center.first[c]+center.second[c])));
    }
    storeFiltered(i,first,second);
    packed[i][7]=uint8_t(std::lround(std::clamp(center.ao,0.f,1.f)*255));
  }
  // Fine receivers have no planar atlas slot. Gather in their own
  // world lattice, across chart seams, using immutable raw paths only.
  // Use the spare page scratch for the incident weight at each detail
  // vertex. The second traversal uses symmetric exchange, even at
  // contacts and holes. Visibility is tested only on that traversal.
  if(strength>0 && plan.detailCount) {
    const float cell=field.cell/TILE_DETAIL_SCALE;
    const float push=std::min(.002f,.01f*field.cell);
    // Detail receivers use the same contact guard as projected taps.
    for(unsigned s=0;s<plan.details.size();++s) {
      if((s&255)==0 && cancel && cancel->load()) return false;
      const auto& slot=plan.details[s];
      if(!slot.receiver) continue;
      const auto& a=plan.records[slot.receiver-1];
      if(InContact(world,a.p,a.n,field.cell) || buried(a,slot.owner)) packed[slot.receiver-1][3]=1;
    }
    const auto mask=unsigned(plan.details.size()-1);
    for(unsigned pass=0;pass<passes;++pass) for(unsigned s=0;s<plan.details.size();++s) {
      if((s&255)==0 && cancel && cancel->load()) return false;
      const auto& slot=plan.details[s];
      if(!slot.receiver || packed[slot.receiver-1][3]) continue;
      const unsigned i=slot.receiver-1;
      const auto& a=plan.records[i];
      const auto& center=light[i];
      V first=center.first,second=center.second;
      float total=1;
      const V from=a.p+a.n*push;
      const glm::ivec3 base(slot.xy&65535u,slot.xy>>16,slot.z);
      for(int z=-1;z<=1;++z) for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        if(!x && !y && !z) continue;
        const auto q=glm::uvec3(base+glm::ivec3(x,y,z));
        if(q.x>=65536 || q.y>=65536 || q.z>=65536) continue;
        const auto xy=q.x+(q.y<<16),h=TileDetailHash(xy,q.z,slot.owner);
        for(unsigned k=0;k<TILE_DETAIL_STEPS;++k) {
          const auto& other=plan.details[(h+k)&mask];
          if(!other.receiver || packed[other.receiver-1][3] || other.xy!=xy || other.z!=q.z || other.owner!=slot.owner) continue;
          const auto& b=plan.records[other.receiver-1];
          if(!Compatible(a,b,cell) || !SameSheet(a.p,a.n,b,cell)) continue;
          const auto d=(b.p-a.p)/cell;
          const float r2=glm::dot(d,d);
          if(r2>=4) continue;
          const unsigned j=other.receiver-1;
          const auto& donor=light[j];
          const float spatial=glm::dot(a.n,b.n)*(1.f-.25f*r2);
          const float weight=strength*spatial*spatial*RangeWeight(center,donor,views.paths);
          if(!(weight>0)) continue;
          if(pass+1<passes) { total+=weight; continue; }
          // Both directions query the same segment, including at grazing
          // triangles where finite precision can change a reverse ray.
          const auto to=b.p+b.n*push;
          const auto ray=i<j ? to-from : from-to;
          float length=glm::length(ray);
          if(length<.0002f || world.Occluded(i<j ? from:to,ray/length,length)) continue;
          if(pass) {
            const auto share=weight/std::max(filtered[i].first.x,filtered[j].first.x);
            first+=share*(donor.first-center.first);
            second+=share*(donor.second-center.second);
          } else {
            first+=weight*donor.first;
            second+=weight*donor.second;
            total+=weight;
          }
        }
      }
      if(pass+1<passes) filtered[i].first.x=total;
      else storeFiltered(i,glm::max(first/total,V(0)),glm::max(second/total,V(0)));
    }
  }
  for(unsigned p=0;p<plan.pages.size();++p) {
    const auto& page=plan.pages[p];
    for(unsigned l=0;l<100;++l) {
      auto id=page.at[l];
      if(!id || id==blocked || packed[id-1][3]==2) continue;
      // A discontinuity between same-facing steps is not interpolable in
      // this projection. Gutters use the same rule as the main chart.
      bool safe=true;
      const auto& a=plan.records[id-1];
      if(!page.depthTest) for(int d:{-11,-10,-9,-1,1,9,10,11}) {
        auto other=plan.pages[a.slot/100].at[int(a.slot%100)+d];
        if(!other || other==blocked) continue;
        const auto& b=plan.records[other-1];
        if(Compatible(a,b,field.cell)) continue;
        // Each incompatible pair needs just one invalid tap to prevent
        // blending. A consistent choice across copies avoids a double gap.
        if(a.seed<b.seed || (a.seed==b.seed && id<other)) {safe=false;break;}
      }
      if(!safe) continue;
      unsigned depth=0;
      if(page.depthTest) {
        // Extend the receiver tangent to the lattice center for edge taps.
        const auto axis=page.key.face%3,u=(axis+1)%3,v=(axis+2)%3;
        const auto q=(a.p-field.origin)/field.cell;
        const float du=float((page.key.cell&1023)*8+l%10)-.5f-q[u];
        const float dv=float(((page.key.cell>>10)&1023)*8+l/10)-.5f-q[v];
        const float z=q[axis]-(du*a.n[u]+dv*a.n[v])/a.n[axis]-float((page.key.cell>>20)*plan.band);
        if(z<TILE_DEPTH_MIN || z>11.f) continue;
        depth=TILE_DEPTH_BIAS+unsigned(std::lround((z-TILE_DEPTH_MIN)/TILE_DEPTH_STEP));
      }
      const auto pixel=Pixel(p,l);
      ++field.occupiedCells;
      ++bytes[slots*12+p];
      views.index[pixel]=id;
      auto* dst=bytes+4*(start+pixel);
      std::memcpy(dst,packed[id-1].data(),4);
      std::memcpy(dst+4*stride,packed[id-1].data()+4,4);
      dst[3]=255;
      if(depth) {
        dst[3]=uint8_t(depth>>3);
        const unsigned support=page.sheet && !page.strict[l] && SupportsCurve(plan,a,field.cell)?TILE_SHEET_TAP:0;
        const unsigned ao=unsigned(std::lround(dst[4*stride+3]*((page.sheet?15.f:31.f)/255)));
        dst[4*stride+3]=uint8_t(((depth&7)<<5)|support|ao);
      }
    }
  }
  if(plan.detailCount) {
    const uint32_t count=uint32_t(plan.details.size());
    Store(bytes+4*TILE_DETAIL_COUNT,count);
    for(unsigned i=0;i<count;++i) {
      const auto& slot=plan.details[i];
      if(!slot.receiver) continue;
      const auto& sample=plan.records[slot.receiver-1];
      const auto pos=glm::fract((sample.p-field.origin)/field.cell*TILE_DETAIL_SCALE);
      const auto xyz=glm::uvec3(glm::round(pos*63.f));
      auto n=sample.n/glm::dot(glm::abs(sample.n),V(1));
      if(n.z<0) n=V(std::copysign(1-std::abs(n.y),n.x),std::copysign(1-std::abs(n.x),n.y),0);
      const auto oct=glm::uvec2(glm::round((glm::vec2(n)*.5f+.5f)*127.f));
      const auto geometry=xyz.x|(xyz.y<<6)|(xyz.z<<12)|(oct.x<<18)|(oct.y<<25);
      const auto at=stride-3*count+3*i;
      auto* dst=bytes+4*(start+at);
      Store(dst,slot.xy);
      Store(dst+4,slot.z);
      Store(dst+4*stride,slot.owner);
      Store(dst+4*stride+4,geometry);
      std::memcpy(dst+8,packed[slot.receiver-1].data(),4);
      dst[11]=255;
      std::memcpy(dst+4*stride+8,packed[slot.receiver-1].data()+4,4);
      views.index[at+2]=slot.receiver;
      ++field.occupiedCells;
    }
  }
  return ValidSurfaceVolume(field);
}

// Vertices can share an address only on a smooth paired edge. The
// lighting method is a separate, coarser decision: a connected draw
// component must never interpolate a mixture of missing and valid IDs.
struct VertexSets {
  std::vector<unsigned> parent;
  explicit VertexSets(unsigned n):parent(n) { for(unsigned i=0;i<n;++i) parent[i]=i; }
  unsigned Root(unsigned i) {
    while(i!=parent[i]) {parent[i]=parent[parent[i]]; i=parent[i];}
    return i;
  }
  void Join(unsigned i,unsigned j) {
    i=Root(i); j=Root(j);
    parent[std::max(i,j)]=std::min(i,j);
  }
};

bool ReceiverIslands(const MeshData& mesh,const glm::mat4& model,bool generated,float step,
                     std::vector<uint16_t>& mask) {
  const auto count=unsigned(mesh.vertices.size());
  if(!count || count>islandBudget || mesh.indices.empty() || mesh.indices.size()%3 ||
     mesh.indices.size()>12*count || !(std::abs(glm::determinant(glm::mat3(model)))>1e-9f)) return false;
  const auto normal=glm::transpose(glm::inverse(glm::mat3(model)));
  struct Edge {unsigned a,b; bool reversed;};
  struct State { bool bent=false,tooLong=false; };
  static_assert(terrainBytes+islandBudget*(12*sizeof(Edge)+sizeof(State)+2*sizeof(V)+
                2*sizeof(unsigned)+sizeof(uint16_t))<96*MiB);
  VertexSets shared(count),component(count);
  std::vector<Edge> edges;
  edges.reserve(mesh.indices.size());
  std::vector<V> keys(count),normals(count);
  for(unsigned i=0;i<count;++i) {
    const auto& v=mesh.vertices[i];
    auto n=normal*v.normal;
    if(!glm::all(glm::lessThan(glm::abs(V(model*glm::vec4(v.position,1))),V(1.e7f))) ||
       !(glm::dot(n,n)>1e-12f) || !std::isfinite(glm::dot(n,n))) return false;
    normals[i]=glm::normalize(n);
    // Generated seams can differ by the rounding error of sin(2*pi).
    // Authored positions require exact agreement.
    keys[i]=generated ? glm::round(v.position*100000.f) : v.position;
  }
  auto point=[&](unsigned i){const auto& p=keys[i];return std::tie(p.x,p.y,p.z);};
  auto pair=[&](const Edge& e){return std::pair(point(e.a),point(e.b));};
  for(unsigned i=0;i<mesh.indices.size();++i) {
    auto a=mesh.indices[i],b=mesh.indices[i%3==2 ? i-2:i+1];
    if(a>=count || b>=count) return false;
    component.Join(a,b);
    if(point(a)==point(b)) {
      if(generated && glm::dot(normals[a],normals[b])>.96f) shared.Join(a,b);
      continue;
    }
    const bool reverse=point(b)<point(a);
    if(reverse) std::swap(a,b);
    edges.push_back({a,b,reverse});
  }
  std::sort(edges.begin(),edges.end(),[&](Edge a,Edge b){return pair(a)<pair(b);});
  for(size_t i=0,j;i<edges.size();i=j) {
    const auto a=edges[i];
    for(j=i+1;j<edges.size() && pair(a)==pair(edges[j]);++j) {}
    if(j!=i+2) continue;
    const auto b=edges[i+1];
    if(a.reversed==b.reversed || glm::dot(normals[a.a],normals[b.a])<=.96f ||
       glm::dot(normals[a.b],normals[b.b])<=.96f) continue;
    shared.Join(a.a,b.a); shared.Join(a.b,b.b);
    component.Join(a.a,b.a);
  }
  std::vector<State> parts(count);
  for(auto e:edges) {
    auto& s=parts[component.Root(e.a)];
    const V edge=glm::mat3(model)*(mesh.vertices[e.a].position-mesh.vertices[e.b].position);
    s.tooLong|=glm::dot(edge,edge)>4.f*step*step;
    s.bent|=CurvedEdge(normals[e.a],normals[e.b]);
  }
  bool any=false;
  mask.assign(count,projected);
  for(unsigned i=0;i<count;++i) {
    const auto& s=parts[component.Root(i)];
    if(s.bent && !s.tooLong) { mask[i]=uint16_t(shared.Root(i)); any=true; }
  }
  return any;
}

// The Boolean output is triangle soup. Join only two reversed edges
// of the same material in the same owner. Point contacts, non-manifold
// edges, cuts and hard creases must never exchange irradiance.
bool BrushFans(const MeshData& m,const Object& obj,float step,std::vector<unsigned>& parent,
               bool* allowSplit=nullptr,bool bothEnds=false) {
  struct Edge { unsigned a,b,slot; bool reverse; };
  const auto count=unsigned(m.vertices.size());
  parent.resize(count);
  std::vector<Edge> edges;
  edges.reserve(m.indices.size());
  auto key=[&](unsigned id) {
    const auto& p=m.vertices[id].position;
    return std::tie(p.x,p.y,p.z);
  };
  auto material=[&](unsigned f)->std::string_view {
    const auto& name=obj.faceMaterials.At(f);
    return name.empty()?obj.material:name;
  };
  unsigned slot=0,end=m.faceCounts[0];
  V lo(1e15f),hi(-1e15f);
  for(unsigned i=0;i<count;++i) parent[i]=i;
  for(unsigned i=0;i<m.indices.size();++i) {
    while(i>=end && slot<5) end+=m.faceCounts[++slot];
    auto a=m.indices[i],b=m.indices[i%3==2 ? i-2:i+1];
    if(a>=count || b>=count) return false;
    const auto p=m.vertices[a].position;
    if(!glm::all(glm::lessThan(glm::abs(p),V(1e15f))) ||
       (!allowSplit && !(glm::distance(p,m.vertices[b].position)<=step))) return false;
    lo=glm::min(lo,p);hi=glm::max(hi,p);
    if(key(a)==key(b)) continue;
    const bool reverse=key(b)<key(a);
    if(reverse) std::swap(a,b);
    edges.push_back({a,b,slot,reverse});
  }
  if(glm::any(glm::greaterThan(hi-lo,V(8*step)))) return false;
  auto pair=[&](Edge e){return std::pair(key(e.a),key(e.b));};
  std::sort(edges.begin(),edges.end(),[&](Edge a,Edge b){return pair(a)<pair(b);});
  auto root=[&](unsigned a) {
    while(parent[a]!=a) {parent[a]=parent[parent[a]];a=parent[a];}
    return a;
  };
  auto join=[&](unsigned a,unsigned b) {
    a=root(a);b=root(b);
    parent[std::max(a,b)]=std::min(a,b);
  };
  bool curved=false;
  for(size_t i=0,j;i<edges.size();i=j) {
    const auto a=edges[i];
    for(j=i+1;j<edges.size() && pair(a)==pair(edges[j]);++j) {}
    const bool paired=j==i+2 && a.reverse!=edges[i+1].reverse &&
                      material(a.slot)==material(edges[i+1].slot);
    if(allowSplit && glm::distance(m.vertices[a.a].position,m.vertices[a.b].position)>step) {
      // Never split an open boundary, a shared rim with another owner,
      // a non-manifold edge or a material seam.
      if(!paired) return false;
      *allowSplit=true;
    }
    if(!paired) continue;
    const auto b=edges[i+1];
    const float cosine=glm::dot(m.vertices[a.a].normal,m.vertices[b.a].normal);
    if(!(cosine>.92f) || (bothEnds && !(glm::dot(m.vertices[a.b].normal,m.vertices[b.b].normal)>.92f))) continue;
    curved|=cosine<.9999f;
    join(a.a,b.a);
    join(a.b,b.b);
  }
  for(unsigned i=0;i<count;++i) parent[i]=root(i);
  return curved;
}

// Subdivide each long edge in canonical endpoint order so the reversed
// mate computes exactly the same points. Walk the two sides of the thin
// triangle together, choosing the shorter next diagonal. The original
// planes, windings and material buckets stay intact.
std::shared_ptr<const MeshData> RefineEdges(const MeshData& source,float step,unsigned budget,
                                            unsigned& work,bool preserveNormals) {
  MeshData mesh;
  mesh.vertices=source.vertices;
  mesh.shading=source.shading;
  auto point=[&](unsigned i){return mesh.vertices[i].position;};
  auto distance=[&](unsigned i,unsigned j){return glm::distance(point(i),point(j));};
  auto segments=[&](unsigned i,unsigned j) {
    const auto length=distance(i,j);
    return length<=step ? 1u:unsigned(std::ceil(length/(.7f*step)));
  };
  auto along=[&](unsigned a,unsigned b,unsigned n,unsigned k) {
    if(k==n) return b;
    if(!mesh.shading.empty()) {
      const V u=mesh.shading[a],v=mesh.shading[b];
      mesh.shading.push_back(u==V(0) || v==V(0) ? V(0):glm::normalize(glm::mix(u,v,float(k)/float(n))));
    }
    auto p=point(a),q=point(b);
    V u=mesh.vertices[a].normal,v=mesh.vertices[b].normal;
    if(std::tie(p.x,p.y,p.z)>std::tie(q.x,q.y,q.z)) {
      std::swap(p,q);
      if(preserveNormals) std::swap(u,v);
      k=n-k;
    }
    const auto position=(glm::dvec3(p)*double(n-k)+glm::dvec3(q)*double(k))/double(n);
    if(preserveNormals && u!=v) {
      const V normal=(u*float(n-k)+v*float(k))/float(n);
      const float length=glm::dot(normal,normal);
      if(!(length>1.e-12f) || !std::isfinite(length)) return blocked;
      u=normal/std::sqrt(length);
    }
    mesh.vertices.push_back({V(position),u});
    return unsigned(mesh.vertices.size()-1);
  };
  unsigned first=0;
  for(unsigned f=0;f<6;++f) {
    const auto end=first+source.faceCounts[f];
    if(end>source.indices.size() || (end-first)%3) return {};
    const auto before=mesh.indices.size();
    for(;first<end;first+=3) {
      unsigned a=source.indices[first],b=source.indices[first+1],c=source.indices[first+2];
      // The base CA must be short. Broad triangles stay on projected pages.
      const auto ab=distance(a,b),bc=distance(b,c),ca=distance(c,a);
      if(ab<ca && ab<=bc) { std::swap(a,b); std::swap(b,c); }
      else if(bc<ca) { std::swap(b,c); std::swap(a,b); }
      if(distance(c,a)>step) return {};
      const auto winding=preserveNormals ? glm::cross(point(b)-point(a),point(c)-point(a))
                                         : mesh.vertices[a].normal;
      const auto left=segments(a,b),right=segments(c,b);
      if(mesh.vertices.size()+left+right-2>budget) return {};
      unsigned l=a,r=c,i=1,j=1;
      unsigned nextL=along(a,b,left,i),nextR=along(c,b,right,j);
      for(;;) {
        if(nextL==blocked || nextR==blocked || ++work>1000000 || mesh.indices.size()+3>12*budget) return {};
        const bool advanceLeft=j==right || (i<left && distance(nextL,r)<=distance(l,nextR));
        const auto tip=advanceLeft ? nextL:nextR;
        const auto area=glm::cross(point(tip)-point(l),point(r)-point(l));
        if(!(glm::dot(area,winding)>0)) return {};
        mesh.indices.insert(mesh.indices.end(),{l,tip,r});
        if(tip==b) break;
        if(advanceLeft) { l=tip; nextL=along(a,b,left,++i); }
        else { r=tip; nextR=along(c,b,right,++j); }
      }
    }
    mesh.faceCounts[f]=unsigned(mesh.indices.size()-before);
  }
  if(first!=source.indices.size() || mesh.indices.size()>12*mesh.vertices.size()) return {};
  // Do not retain vector growth capacity in the snapshot.
  return std::make_shared<const MeshData>(mesh);
}
} // namespace

void WorldLighting::CaptureTerrain(const ChunkMap& chunks,const Scene* scene,float spacing,
                                   const CaveSdf* field,uint64_t version) {
  // A read-only restore must reproduce the original subset and offsets.
  const unsigned slotLimit=version>=bakefile::wideTerrain ? terrainLimit : legacyTerrainLimit;
  const bool legacyOrder=version<bakefile::curves;
  terrain_.reset();
  if(chunks.size()>4096) return;
  auto data=std::make_shared<TerrainSnapshot>();
  auto& ranges=data->ranges;
  ranges.reserve(chunks.size());
  for(const auto& [key,c]:chunks) {
    const auto& m=c.mesh;
    if(!m.indices.empty() && !m.vertices.empty() && m.indices.size()%3==0 &&
       m.vertices.size()<=slotLimit && m.indices.size()/3<=4*slotLimit)
      ranges.push_back({key.x,key.y,key.z,0,unsigned(m.vertices.size()),0,unsigned(m.indices.size()/3)});
  }
  std::sort(ranges.begin(),ranges.end(),[](const auto& a,const auto& b) {
    return std::tie(a.x,a.y,a.z)<std::tie(b.x,b.y,b.z);
  });
  // A cutout can separate points joined by an index edge. Keep such
  // chunks on projected receivers, even when only one paint run is masked.
  for(const auto& [key,part]:sources_) {
    if(key.source!=SurfelSource::Carver || materials_[part.material].params.variation.w<1) continue;
    const auto xyz=std::tie(key.x,key.y,key.z);
    const auto it=std::lower_bound(ranges.begin(),ranges.end(),xyz,[](const TerrainRange& r,const auto& k) {
      return std::tie(r.x,r.y,r.z)<k;
    });
    if(it!=ranges.end() && std::tie(it->x,it->y,it->z)==xyz) it->count=0;
  }
  std::erase_if(ranges,[](const TerrainRange& r){return r.count==0;});
  // A coarse world lattice can fit just one or two samples across a
  // whole round object. Capture original vertices while geometry is live.
  // Count only accepted imports against the shared snapshot budget.
  unsigned reserved=0,reservedFaces=0;
  std::array<const MeshData*,importRanges> meshes{};
  auto& imports=data->imports;
  if(scene && spacing>0) {
    imports.reserve(importRanges);
    auto& canonical=data->canonical;
    canonical.reserve(importBudget+islandBudget);
    std::vector<uint16_t> mask;
    unsigned work=0;
    for(const auto& o:scene->objects) {
      if(imports.size()==importRanges || reserved==importBudget || work>1000000) break;
      if(!o.id || o.brushType!=BrushType::Standalone || o.model.empty() ||
         o.mobility!=Mobility::Static || !o.affectsGI) continue;
      const auto* asset=FindModel(*scene,o.model);
      const auto* m=asset ? asset->Geometry():nullptr;
      if(!m || m->skin || m->vertices.empty() || m->vertices.size()>importBudget-reserved ||
         m->indices.empty() || m->indices.size()%3 || m->indices.size()/3>4*m->vertices.size()) continue;
      work+=unsigned(m->indices.size()+m->vertices.size());
      bool eligible=true;
      size_t indices=0;
      for(size_t k=0;k<asset->slots.size();++k) {
        if(!asset->slots[k].count) continue;
        auto it=sources_.find({SurfelSource::Standalone,o.id,int(k)});
        if(it==sources_.end()) {eligible=false;break;}
        const auto& p=materials_[it->second.material].params;
        if(p.tint.a<1 || p.variation.w<0 || p.variation.w>=1) {eligible=false;break;}
        indices+=asset->slots[k].count;
      }
      if(!eligible || indices!=m->indices.size()) continue;
      const auto model=ToMatrix(o.transform);
      const auto normal=glm::transpose(glm::inverse(glm::mat3(model)));
      V lo(1.e15f),hi(-1.e15f);
      for(const auto& v:m->vertices) {
        const V p(model*glm::vec4(v.position,1)),n=normal*v.normal;
        if(!glm::all(glm::lessThan(glm::abs(p),V(1.e15f))) ||
           !(glm::dot(n,n)>1.e-12f) || !std::isfinite(glm::dot(n,n))) {eligible=false;break;}
        lo=glm::min(lo,p);hi=glm::max(hi,p);
      }
      if(!eligible || glm::any(glm::greaterThan(hi-lo,V(8*spacing)))) continue;
      bool curved=false;
      for(size_t j=0;j<m->indices.size();++j) {
        auto a=m->indices[j],b=m->indices[j%3==2 ? j-2:j+1];
        if(a>=m->vertices.size() || b>=m->vertices.size()) {eligible=false;break;}
        const auto& v=m->vertices[a];
        const auto& w=m->vertices[b];
        if(glm::length(glm::mat3(model)*(v.position-w.position))>spacing) {eligible=false;break;}
        curved|=glm::dot(glm::normalize(normal*v.normal),glm::normalize(normal*w.normal))<.9999f;
      }
      if(!eligible || !curved) continue;
      // Run the same component test for protected compact imports.
      // Preserve the original unsplit mapping for old cache signatures.
      if(version>=bakefile::contact) {
        if(asset->slots.size()!=1 || !ReceiverIslands(*m,model,false,spacing,mask)) continue;
        for(auto p:mask) canonical.push_back(p==projected ? projected : uint16_t(reserved+p));
      } else for(unsigned i=0;i<m->vertices.size();++i) canonical.push_back(uint16_t(reserved+i));
      meshes[imports.size()]=m;
      imports.push_back({o.id,reserved,unsigned(m->vertices.size()),std::hash<std::string>{}(asset->revision),model});
      reserved+=unsigned(m->vertices.size());
      reservedFaces+=unsigned(m->indices.size()/3);
    }
    if(version>=bakefile::brushes) {
      const auto geometry=scene->Geometry();
      std::vector<unsigned> parent;
      const bool general=version>=bakefile::contact;
      // First preserve compact owners. Long edges can only
      // consume remaining slots, never displace an already mapped brush.
      auto collect=[&](bool refine) {
        for(const auto* solid:geometry->Solids(scene->objects)) {
          const auto& obj=*solid;
          if(refine && !general && obj.shape!=PrimitiveShape::Cylinder) continue;
          if(imports.size()==importRanges || reserved==importBudget || work>1000000) break;
          if(!obj.id || obj.brushType==BrushType::Standalone || !obj.affectsGI) continue;
          const auto it=sources_.find({SurfelSource::CSG,obj.id});
          const auto mesh=geometry->surfaces.find(obj.id);
          if(it==sources_.end() || mesh==geometry->surfaces.end()) continue;
          const auto& m=*mesh->second;
          if(m.vertices.empty() || m.vertices.size()>importBudget-reserved ||
             m.indices.size()!=m.vertices.size() || m.indices.size()%3) continue;
          bool opaque=true;
          for(int f=0;f<(obj.faceMaterials.Any()?6:1);++f) {
            const auto& p=materials_[it->second.material+f].params;
            if(p.tint.a<1 || p.variation.w<0 || p.variation.w>=1) {opaque=false;break;}
          }
          work+=unsigned(m.vertices.size()+m.indices.size());
          bool longEdges=false;
          if(!opaque || !BrushFans(m,obj,spacing,parent,refine ? &longEdges:nullptr,general)) continue;
          std::shared_ptr<const MeshData> wall;
          if(refine) {
            if(!longEdges) continue;
            wall=RefineEdges(m,spacing,importBudget-reserved,work,general);
            if(!wall || !BrushFans(*wall,obj,spacing,parent,nullptr,general)) continue;
          }
          const auto* draw=wall ? wall.get():&m;
          meshes[imports.size()]=draw;
          imports.push_back({obj.id,reserved,unsigned(draw->vertices.size()),0,glm::mat4(1),true,mesh->second,wall});
          for(auto id:parent) canonical.push_back(uint16_t(reserved+id));
          reserved+=unsigned(draw->vertices.size());
          reservedFaces+=unsigned(draw->indices.size()/3);
        }
      };
      collect(false);
      if(version>=bakefile::walls && work<=1000000) collect(true);
    }
  }
  data->demandChunks=unsigned(ranges.size());
  for(const auto& r:ranges) {
    data->demand+=r.count;
    data->demandFaces+=r.faces;
  }
  if(!legacyOrder && (data->demand+reserved>slotLimit || data->demandFaces+reservedFaces>4*slotLimit)) {
    // The same grid contains the outside shell and the tunnel inside it.
    // Spend scarce vertex slots on curved, carved surfaces before shell
    // chunks. ExteriorAir tests the field before excavation, so a passage
    // open to daylight still qualifies. No normals or rays are shared.
    data->selector=1;
    const auto n=ranges.size();
    std::vector<unsigned> rank(n);
    for(size_t i=0;i<n;++i) {
      const auto& r=ranges[i];
      const auto& m=chunks.at({r.x,r.y,r.z}).mesh;
      unsigned inside=0,bent=0;
      // Bound work on the editor thread even for large scenes.
      const unsigned probes=std::min(64u,r.count);
      for(unsigned k=0;k<probes;++k) {
        const auto& v=m.vertices[(k*r.count+r.count/2)/probes];
        if(field && !field->ExteriorAir(v.position+v.normal*std::min(.08f,spacing*.125f))) ++inside;
        const auto tri=3*((k*r.faces+r.faces/2)/probes);
        for(unsigned edge=0;edge<3;++edge) {
          const auto a=m.indices[tri+edge],b=m.indices[tri+(edge+1)%3];
          if(a>=r.count || b>=r.count) return;
          if(glm::dot(m.vertices[a].normal,m.vertices[b].normal)<.9999f) {++bent;break;}
        }
      }
      rank[i]=1+(inside?1024:0)+128*inside/probes+64*bent/probes+(bent?128:0);
    }
    // Grow coherent regions. Ties follow the original sorted key, independent
    // of hash insertion order. A chunk that cannot fit never blocks smaller ones.
    constexpr unsigned picked=~0u;
    unsigned used=reserved,usedFaces=reservedFaces;
    for(;;) {
      size_t next=n;
      unsigned score=0;
      for(size_t i=0;i<n;++i) {
        if(rank[i]==picked || rank[i]<=score) continue;
        if(used+ranges[i].count>slotLimit || usedFaces+ranges[i].faces>4*slotLimit) continue;
        next=i;
        score=rank[i];
      }
      if(next==n) break;
      rank[next]=picked;
      const auto& r=ranges[next];
      used+=r.count;
      usedFaces+=r.faces;
      for(size_t i=0;i<n;++i) if(rank[i]!=picked) {
        const auto& q=ranges[i];
        if(std::abs(int64_t(q.x)-r.x)+std::abs(int64_t(q.y)-r.y)+std::abs(int64_t(q.z)-r.z)==1)
          rank[i]+=48;
      }
    }
    for(size_t i=0;i<n;++i) if(rank[i]!=picked) ranges[i].count=0;
    std::erase_if(ranges,[](const auto& r){return !r.count;});
  }
  unsigned total=0,faces=0,accepted=0;
  for(auto& r:ranges) {
    if(total+r.count+reserved>slotLimit || faces+r.faces+reservedFaces>4*slotLimit) break;
    ++accepted;
    r.first=total; r.triangle=faces;
    total+=r.count; faces+=r.faces;
  }
  data->wallEnd=total+reserved;
  // Use spare addresses for complete static draws. A flat island may
  // keep projected lighting even when another island needs vertex samples.
  if(scene && version>=bakefile::contact && spacing>0 && total+reserved<slotLimit) {
    struct Candidate { const Object* object; double area; };
    std::vector<Candidate> candidates;
    constexpr unsigned candidateLimit=65536;
    candidates.reserve(std::min<size_t>(candidateLimit,scene->objects.size()));
    for(const auto& o:scene->objects) {
      if(candidates.size()==candidateLimit) break;
      if(!o.id || o.brushType!=BrushType::Standalone || !o.affectsGI || o.mobility!=Mobility::Static) continue;
      const auto part=sources_.find({SurfelSource::Standalone,o.id});
      if(part!=sources_.end() && std::isfinite(part->second.area))
        candidates.push_back({&o,part->second.area});
    }
    // Large receivers should not lose their samples to small details
    // because of the order in which the level was authored.
    std::sort(candidates.begin(),candidates.end(),[](Candidate a,Candidate b){
      return a.area==b.area ? a.object->id<b.object->id : a.area>b.area;
    });
    unsigned extra=0,work=0;
    std::vector<uint16_t> mask;
    for(const auto& candidate:candidates) {
      if(imports.size()==importRanges || extra==islandBudget || work>=1000000) break;
      const auto& o=*candidate.object;
      const bool generated=o.model.empty();
      const auto* asset=generated ? nullptr:FindModel(*scene,o.model);
      if(!generated && (!asset || asset->slots.size()!=1 ||
         std::any_of(imports.begin(),imports.end(),[&](const auto& r){return r.owner==o.id;}))) continue;
      const auto* m=generated ? &UnitMesh(o.shape):asset->Geometry();
      if(!m || m->skin || m->vertices.empty() || m->vertices.size()>islandBudget-extra ||
         m->indices.size()>12*m->vertices.size()) continue;
      const auto count=unsigned(m->vertices.size()),tris=unsigned(m->indices.size()/3);
      if(total+reserved+count>slotLimit || faces+reservedFaces+tris>4*slotLimit) continue;
      const auto part=sources_.find({SurfelSource::Standalone,o.id});
      if(part==sources_.end()) continue;
      const auto& params=materials_[part->second.material].params;
      if(params.tint.a<1 || params.variation.w<0 || params.variation.w>=1) continue;
      const auto model=ToMatrix(o.transform);
      work+=count+3*tris;
      if(work>1000000) break;
      // A mapped imported draw retains its full indices. Protect the
      // existing cluster LODs for large assets.
      if(!generated) {
        V lo(1e15f),hi(-1e15f);
        for(const auto& v:m->vertices) {
          const V p(model*glm::vec4(v.position,1));
          lo=glm::min(lo,p);hi=glm::max(hi,p);
        }
        if(glm::any(glm::greaterThan(hi-lo,V(8*spacing)))) continue;
      }
      if(generated && !(glm::determinant(glm::mat3(model))>1e-9f)) continue;
      if(!ReceiverIslands(*m,model,generated,spacing,mask)) continue;
      meshes[imports.size()]=m;
      const size_t rev=generated?1u+unsigned(o.shape):std::hash<std::string>{}(asset->revision);
      imports.push_back({o.id,reserved,count,rev,model,false,{},{},generated?m:nullptr});
      for(auto p:mask) data->canonical.push_back(p==projected ? projected : uint16_t(reserved+p));
      extra+=count; reserved+=count; reservedFaces+=tris;
    }
  }
  if(!total && !reserved) return;
  data->carverCount=total;
  data->vertices.reserve(total+reserved);
  data->faces.reserve(faces+reservedFaces);
  auto hash=Mix(bakefile::mapped,total);
  if(data->selector) hash=Mix(hash,data->selector);
  for(auto& r:ranges) {
    if(data->vertices.size()==total) break;
    const auto& mesh=chunks.at({r.x,r.y,r.z}).mesh;
    hash=Mix(Mix(Mix(Mix(hash,r.x),r.y),r.z),r.count);
    for(const auto& v:mesh.vertices) {
      const float norm=glm::dot(v.normal,v.normal);
      if(!(norm>1e-12f) || !std::isfinite(norm) || !glm::all(glm::lessThan(glm::abs(v.position),V(1e15f)))) return;
      data->vertices.push_back({v.position,v.normal/std::sqrt(norm)});
      hash=Mix(Mix(hash,v.position),v.normal);
    }
    for(size_t i=0;i<mesh.indices.size();i+=3) {
      TerrainSnapshot::Face face;
      for(unsigned j=0;j<3;++j) {
        const auto id=mesh.indices[i+j];
        if(id>=r.count) return;
        face[j]=id+r.first;
        hash=Mix(hash,id);
      }
      data->faces.push_back(face);
    }
  }
  ranges.resize(accepted);
  for(size_t i=0;i<imports.size();++i) {
    auto& r=imports[i];
    const auto& mesh=*meshes[i];
    r.first+=total;
    const auto normal=glm::transpose(glm::inverse(glm::mat3(r.model)));
    hash=Mix(Mix(hash,r.owner),r.count);
    const bool islands=version>=bakefile::contact && !r.brush;
    if(islands) {
      hash=Mix(hash,r.unit?1u:0u);
      hash=Mix(hash,r.revision);
      for(unsigned j=0;j<r.count;++j) hash=Mix(hash,data->canonical[r.first-total+j]);
      for(auto id:mesh.indices) hash=Mix(hash,id);
    }
    for(const auto& v:mesh.vertices) {
      const V p(r.model*glm::vec4(v.position,1)),n=glm::normalize(normal*v.normal);
      data->vertices.push_back({p,n});
      hash=Mix(Mix(hash,p),n);
    }
    if(r.brush || islands) {
      std::vector<V> sums(r.count,V(0));
      for(unsigned j=r.first;j<r.first+r.count;++j) {
        if(data->canonical[j-total]==projected) continue;
        const auto root=total+data->canonical[j-total];
        sums[root-r.first]+=data->vertices[j].n;
        hash=Mix(hash,root);
      }
      for(unsigned j=r.first;j<r.first+r.count;++j) {
        if(data->canonical[j-total]==projected) continue;
        const auto root=total+data->canonical[j-total];
        const auto n=sums[root-r.first];
        if(glm::dot(n,n)>1e-8f) data->vertices[j].n=glm::normalize(n);
      }
    }
    for(size_t j=0;j<mesh.indices.size();j+=3) {
      if(data->canonical[r.first-total+mesh.indices[j]]==projected) continue;
      TerrainSnapshot::Face face;
      for(unsigned k=0;k<3;++k) {
        face[k]=total+data->canonical[r.first-total+mesh.indices[j+k]];
        hash=Mix(hash,face[k]);
      }
      if(islands && (face[0]==face[1] || face[1]==face[2] || face[2]==face[0])) continue;
      data->faces.push_back(face);
    }
  }
  data->signature=hash;
  terrain_=std::move(data);
}

std::shared_ptr<const SkyVolume> TileDiagnostic(const SurfelSet& set,int mode) {
  const auto choice=TileView(mode);
  if(!set.tiles || !set.preview || (choice!=TileView::Raw && choice!=TileView::Filtered &&
      choice!=TileView::Variance && choice!=TileView::Loss)) return set.preview;
  const auto& views=*set.tiles;
  auto volume=std::make_shared<SkyVolume>(*set.preview);
  const auto stride=Stride(volume->pageCount);
  if(!ValidSurfaceVolume(*volume) || views.index.size()!=stride) return set.preview;
  const auto base=TerrainStart(*volume);
  const auto end=base+TerrainCount(*volume);
  for(size_t i=0;i<stride;++i) {
    const auto id=views.index[i];
    if(choice==TileView::Loss) {
      // Compare energy before and after storage, independent of exposure,
      // normal maps or light intensity. Leave depth, AO and table words intact.
      const bool vertex=i>=base && i<end;
      if(!vertex && (!id || id>views.values.size())) continue;
      auto* dst=volume->texels.data()+4*(start+i);
      std::array<uint8_t,3> rgb{80,80,80};
      if(id && id<=views.values.size() && (!vertex || volume->preciseBounce)) {
        float ref=0,stored=0;
        for(int c=0;c<3;++c) {
          ref+=Decode(views.values[id-1].filtered[c]/65535.f,volume->preciseBounce);
          stored+=Decode(dst[c]/255.f,volume->preciseBounce)+Decode(dst[4*stride+c]/255.f,volume->preciseBounce);
        }
        if(!ref) rgb={0,0,0};
        else if(!stored) rgb={255,20,10};
        else if(stored<ref*.90f) rgb={255,184,10};
        else rgb={32,220,96};
      }
      std::copy(rgb.begin(),rgb.end(),dst);
      continue;
    }
    if(!id || id>views.values.size()) {
      // A projected vertex can be valid without its own trace record.
      // Its two packed bands are not the high/low bytes of a diagnostic.
      if(i>=base && i<end) {
        auto* dst=volume->texels.data()+4*(start+i);
        if(dst[3]) for(int c=0;c<3;++c) {
          const float sum=Decode(dst[c]/255.f,volume->preciseBounce)+
                          Decode(dst[4*stride+c]/255.f,volume->preciseBounce);
          const unsigned value=choice==TileView::Variance ? 0u :
              unsigned(std::lround(65535*Encode(sum,volume->preciseBounce)));
          dst[c]=uint8_t(value>>8);
          dst[4*stride+c]=uint8_t(value);
        }
      }
      continue;
    }
    const auto& sample=views.values[id-1];
    auto* dst=volume->texels.data()+4*(start+i);
    for(int c=0;c<3;++c) {
      const auto value=choice==TileView::Variance ? uint16_t(std::lround(65535*Encode(sample.variance,volume->preciseBounce))) :
                       choice==TileView::Raw ? sample.raw[c] : sample.filtered[c];
      // Split high and low bytes. Each tap is decoded before weighting.
      dst[c]=uint8_t(value>>8);
      dst[4*stride+c]=uint8_t(value);
    }
  }
  return volume;
}

std::shared_ptr<SurfelSet> WorldLighting::BakeTiles(float spacing,const SurfelLighting& env,
    const std::atomic<bool>* cancel,std::atomic<unsigned>* progress) {
  const auto begin=Clock::now();
  auto stopped=[&]{return cancel && cancel->load();};
  if(stopped()) return {};
  if(!env.tiles || !triangleCount_) throw std::invalid_argument("No static receivers for tiled lighting");
  const auto& request=*env.tiles;
  const auto& path=request.cache;
  CacheHeader saved{};
  const bool hasSaved=!path.empty() && !request.planOnly && bakefile::ReadHeader(path,saved);
  if(request.readOnly && !hasSaved)
    throw std::runtime_error("Cannot read the saved lighting. Bake again.");
  if(request.readOnly && request.matchSettings &&
     (std::abs(saved.spacing-spacing)>.00001f || saved.paths!=env.pathSamples || saved.depth!=env.pathDepth))
    throw std::runtime_error("The saved lighting uses different settings.");
  const bool legacy=request.readOnly && saved.version==bakefile::legacy;
  const float step=request.readOnly?saved.spacing:spacing;
  const unsigned paths=request.readOnly?saved.paths:env.pathSamples;
  const unsigned depth=request.readOnly?saved.depth:env.pathDepth;
  if(!(step>=.04999f && step<=10) || !paths || paths>4096 || !depth || depth>12 ||
     !std::isfinite(env.smoothing)) throw std::invalid_argument("Invalid tile bake settings");
  if(glm::any(glm::greaterThan((bounds_.max-bounds_.min)/step,V(8150))) ||
     glm::any(glm::greaterThan(glm::abs(bounds_.min)/step,V(4000000))))
    throw std::length_error("World exceeds tile coordinate range");
  // Reserve a band beyond each extreme. Offset to put level floors near
  // the middle of a band rather than at the wrap boundary.
  const V origin=(glm::floor(bounds_.min/step)-V(12))*step;
  auto result=std::make_shared<SurfelSet>();
  result->targetSpacing=step;
  result->pathSamples=paths;
  result->pathDepth=depth;
  result->completedPasses=1;
  auto views=std::make_shared<TileViews>();
  result->tiles=views;
  views->smoothing=env.smoothing; views->paths=paths;
  const bool fine=!legacy && step<=.5f && glm::all(glm::lessThan((bounds_.max-bounds_.min)/step,V(4070)));
  const auto format=request.readOnly?saved.version:revision;
  auto key=Mix(Mix(Mix(format,origin),std::bit_cast<uint32_t>(step)),paths);
  key=Mix(key,depth);
  for(auto v:{env.sunDirection,env.sunlight,env.skyTop,env.skyHorizon,env.ground}) key=Mix(key,v);
  for(auto l:bake::Emitters(env)) {
    for(auto v:{l.position,l.flux,l.direction,V(l.range,l.outer,l.inner)}) key=Mix(key,v);
    key=Mix(key,l.shadows);
  }
  for(const auto& [owner,part]:sources_) {
    key=Mix(Mix(Mix(key,part.signature),unsigned(owner.source)),owner.id);
    key=Mix(Mix(Mix(key,owner.x),owner.y),owner.z);
    result->area+=part.area*(part.surface==Surface::Sheet?2:1);
  }
  // The detail lattice affects the sequence of saved receivers.
  if(format>=bakefile::layered && !fine) key=Mix(key,format>=bakefile::filtered?4u:2u);
  const bool meshes=format>=bakefile::precise && terrain_ && !terrain_->imports.empty();
  if(meshes) key=Mix(key,terrain_->signature);
  if(format>=bakefile::curves && fine) key=Mix(key,0x44455054u);
  if(format>=bakefile::contact) {
    key=Mix(key,0x49534c31u);
    key=Mix(key,V(exitLimit,exitBias,exitFraction));
  }
  // A smoothing adjustment can reuse the same raw checkpoint.
  // Checkpoints are specific to the hemisphere sampler as well as the layout.
  if(format>=bakefile::guided) key=Mix(key,request.guideSun ? 0x4d495331u : 0x434f5331u);
  const auto traceKey=Mix(terrain_ && !meshes ? Mix(key,terrain_->signature) : key,format>=bakefile::continuous ? 0x534f4234u : 0x534f4233u);
  // Changing just the denoiser must not discard completed path batches.
  if(format>=bakefile::filtered) {
    const bool wallFilter=meshes && terrain_->imports.back().refined;
    key=Mix(key,format>=bakefile::continuous ? 11u : format>=bakefile::guided ? 10u : format>=bakefile::contact ? 9u : wallFilter ? 6u : format>=bakefile::curves ? 5u : meshes ? 3u : format>=bakefile::precise ? 2u:1u);
  }
  key=Mix(key,std::bit_cast<uint32_t>(env.smoothing));
  SurfelLighting settings=env;
  settings.pathSamples=paths;
  settings.pathDepth=depth;
  if(hasSaved && saved.key==key) {
    auto volume=Atlas(origin,step,saved.pages);
    TileCache cache(path,key,saved.count,saved.pages,step,settings);
    cache.ReadVersion(format);
    volume->fineDepthBands=fine;
    volume->preciseBounce=format>=bakefile::precise;
    const bool ready=cache.Read(*views,*volume);
    if(ready && terrain_ && !CheckTerrain(*terrain_,*volume,*views,cancel)) return {};
    if(ready && (request.readOnly || !terrain_ || views->mappedVertices || !volume->mappedImports.empty())) {
      result->preview=volume;
      views->seconds=std::chrono::duration<double>(Clock::now()-begin).count();
      if(progress) progress->store(100);
      return stopped()?nullptr:result;
    }
    views=std::make_shared<TileViews>();
    result->tiles=views;
    views->smoothing=env.smoothing; views->paths=paths;
  }
  if(request.readOnly) throw std::runtime_error("The level changed or the saved lighting is damaged. Bake again.");
  Plan plan;
  plan.band=fine?4:8;
  uint64_t work=0;
  // Fill texels whose centers miss a small curved triangle only after
  // the exact center pass. Sample the surface itself, never empty space.
  for(int pass=0;pass<2;++pass) {
    const bool edge=pass==1;
    if(edge && !fine) plan.PadDepth(origin,step,format>=bakefile::guided);
    for(const auto& [owner,part]:sources_) {
      const uint32_t id=owner.source==SurfelSource::Carver?0:owner.id;
      for(uint32_t i=0;i<part.end;++i) {
        if((i&127)==0 && stopped()) return {};
        const auto t=At(part,i);
        if(t.airNormal==V(0)) continue;
        V a=(t.a-origin)/step,b=(t.b-origin)/step,c=(t.c-origin)/step;
        const V lo=glm::min(a,glm::min(b,c)),hi=glm::max(a,glm::max(b,c));
        const auto normal=glm::abs(t.airNormal);
        for(unsigned axis=0;axis<3;++axis) {
          // Extra projections near 45 degrees absorb a change in geometric
          // dominant axis at a tie or after simplification.
          const float dominant=std::max({normal.x,normal.y,normal.z});
          if(fine ? normal[axis]<.65f*dominant : normal[axis]+.06f<dominant) continue;
          const unsigned u=(axis+1)%3,v=(axis+2)%3;
          const float pad=edge?.51f:.00001f;
          const int x0=int(std::ceil(lo[u]-.5f-pad)),x1=int(std::floor(hi[u]-.5f+pad));
          const int y0=int(std::ceil(lo[v]-.5f-pad)),y1=int(std::floor(hi[v]-.5f+pad));
          if(x1<x0 || y1<y0) continue;
          work+=uint64_t(x1-x0+1)*(y1-y0+1);
          if(work>64000000) throw std::length_error("The level is too detailed for this spacing. Increase sample spacing.");
          const auto ab=b-a,ac=c-a;
          const double den=double(ab[u])*ac[v]-double(ab[v])*ac[u];
          if(std::abs(den)<1e-14) continue;
          for(int y=y0;y<=y1;++y) {
            if(stopped()) return {};
            for(int x=x0;x<=x1;++x) {
              const double du=x+.5-a[u],dv=y+.5-a[v];
              const double s=(du*ac[v]-dv*ac[u])/den,r=(ab[u]*dv-ab[v]*du)/den;
              const bool outside=s<-.000001 || r<-.000001 || s+r>1.000001;
              if(edge!=outside) continue;
              V q=a+float(s)*ab+float(r)*ac;
              if(edge) {
                float best=.51f*.51f;
                auto project=[&](V p,V e) {
                  const glm::vec2 d(e[u],e[v]),delta(x+.5f-p[u],y+.5f-p[v]);
                  const float t=std::clamp(glm::dot(d,delta)/std::max(glm::dot(d,d),1e-15f),0.f,1.f);
                  const auto gap=delta-t*d;
                  if(glm::dot(gap,gap)<best) {
                    best=glm::dot(gap,gap);
                    // Stay a fraction inside the triangle at a hard crease.
                    q=glm::mix(p+t*e,(a+b+c)/3.f,.0001f);
                  }
                };
                project(a,ab); project(a,ac); project(b,c-b);
                if(best>=.51f*.51f) continue;
              }
              const float z=q[axis];
              const auto p=origin+q*step;
              auto insert=[&](V n) {
                if(materials_[t.material].params.variation.w>=1 && !SampleMaterial(t,p,n).covered) return;
                plan.Insert(id,axis+(n[axis]<0?3:0),x,y,z,p,n,step,edge);
              };
              insert(t.airNormal);
              if(t.surface==Surface::Sheet) insert(-t.airNormal);
            }
          }
        }
      }
    }
  }
  if(fine) plan.PadDepth(origin,step,format>=bakefile::guided);
  else plan.AddLayers();
  plan.Gutters();
  // Fine bands can also contain two close, same-facing planes. Give
  // discontinuities the same depth test before trusting any projected tap.
  for(auto& page:plan.pages) {
    if(page.depthTest) continue;
    for(int y=1;y<=8 && !page.depthTest;++y) for(int x=1;x<=8;++x) {
      const int at=10*y+x;
      const auto id=page.at[at];
      if(!id || id==blocked) continue;
      for(int d:{-11,-10,-9,-1,1,9,10,11}) {
        const auto other=page.at[at+d];
        if(!other || other==blocked) continue;
        const auto& a=plan.records[id-1];
        const auto& b=plan.records[other-1];
        if(!Compatible(a,b,step) || std::abs(glm::dot(a.n+b.n,a.p-b.p))>.02f*step) {
          page.depthTest=true;
          break;
        }
      }
    }
  }
  // Only base pages with one signed, unambiguous Carver layer qualify.
  // A copied gutter tap requires qualification on its source page too.
  if(!fine || format>=bakefile::guided) for(const auto& entry:plan.table) if(entry.id && !entry.key.owner) {
    auto& page=plan.pages[entry.id-1];
    if(format>=bakefile::guided) {
      // Padding across a depth band and a gutter can bring a second
      // surface into a tap's *destination* bilinear footprint. Check
      // this independently of support at the original receiver.
      for(int at=0;at<100;++at) {
        const auto id=page.at[at];
        if(!id || id==blocked) continue;
        const auto& a=plan.records[id-1];
        const int x=at%10,y=at/10;
        for(int j=std::max(0,y-1);j<=std::min(9,y+1) && !page.strict[at];++j)
          for(int i=std::max(0,x-1);i<=std::min(9,x+1);++i) {
            const auto other=page.at[10*j+i];
            if(!other || other==id) continue;
            if(other==blocked || !SameSheet(a.p,a.n,plan.records[other-1],step)) {
              page.strict[at]=page.depthTest=true;
              break;
            }
          }
      }
    }
    page.sheet=page.depthTest && !page.collisions && !page.alternate;
  }
  if(terrain_ && !PlanTerrain(plan,*terrain_,origin,step,cancel)) return {};
  plan.StartDetails(triangleCount_);
  if(!plan.details.empty()) {
    DetailChoices candidates(plan);
    uint64_t detailWork=0;
    constexpr uint64_t maxWork=4000000;
    for(int pass=0;pass<2;++pass) {
      for(const auto& [owner,part]:sources_) {
        const uint32_t id=owner.source==SurfelSource::Carver?0:owner.id;
        for(uint32_t i=0;i<part.end;++i) {
          if((i&127)==0 && stopped()) return {};
          if(detailWork>=maxWork) break;
          const auto t=At(part,i);
          if(t.airNormal==V(0)) continue;
          const auto a=(t.a-origin)/step*TILE_DETAIL_SCALE,b=(t.b-origin)/step*TILE_DETAIL_SCALE,
                     c=(t.c-origin)/step*TILE_DETAIL_SCALE;
          const auto lo=glm::ivec3(glm::floor(glm::min(a,glm::min(b,c))));
          const auto hi=glm::ivec3(glm::floor(glm::max(a,glm::max(b,c))));
          if(glm::any(glm::greaterThan(hi-lo,glm::ivec3(5)))) continue;
          auto add=[&](V q) {
            const auto p=origin+q*(step/TILE_DETAIL_SCALE);
            if(materials_[t.material].params.variation.w>=1 && !SampleMaterial(t,p,t.airNormal).covered) return;
            candidates.Offer(id,p,t.airNormal,q,step,pass==0);
            if(t.surface==Surface::Sheet) candidates.Offer(id,p,-t.airNormal,q,step,pass==0);
          };
          if(!pass) {
            add((a+b+c)/3.f);
            continue;
          }
          if(lo==hi) continue;
          for(int z=lo.z;z<=hi.z;++z) for(int y=lo.y;y<=hi.y;++y) for(int x=lo.x;x<=hi.x && detailWork<maxWork;++x) {
            ++detailWork;
            const V cell(x,y,z);
            V center;
            if(DetailCenter(a,b,c,cell,center)) add(center);
          }
        }
      }
    }
    candidates.Commit();
  }
  if(plan.records.empty()) throw std::runtime_error("No surfaces sampled. Reduce sample spacing.");
  views->conflicts=plan.conflicts;
  const unsigned count=unsigned(plan.records.size()),pages=plan.PhysicalPages();
  TileCache cache(path,key,count,pages,step,settings);
  auto field=Atlas(origin,step,pages);
  field->fineDepthBands=fine;
  field->preciseBounce=true;
  result->preview=field;
  if(request.planOnly) {
    if(terrain_) {
      views->projectedChunks=terrain_->demandChunks;
      for(const auto& r:terrain_->ranges)
        if(r.first+r.count<=plan.vertexCount) --views->projectedChunks;
    }
    views->values.resize(count);
    return result;
  }
  if(!Prepare(cancel)) return {};
  std::vector<Radiance> raw;
  raw.reserve(count);
  TileCache checkpoint(path,traceKey,count,pages,step,settings);
  checkpoint.Read(*views,*field,&raw);
  // A wall can extend into the floor or overlap another brush. Confirm
  // that two different directions exit the same *other* solid before
  // classifying a point as buried. Sheets and sky misses never count.
  auto buried=[&](const Record& a,uint32_t owner,unsigned required=blocked) {
    const auto u=glm::normalize(glm::cross(a.n,std::abs(a.n.y)<.9f ? V(0,1,0):V(1,0,0)));
    const auto v=glm::cross(a.n,u);
    const V startPoint=a.p+exitBias*a.n;
    unsigned hits[8],count=0;
    for(V dir:{u,-u,v,-v,.70710678f*(u+v),.70710678f*(u-v),-.70710678f*(u+v),-.70710678f*(u-v)}) {
      V inv{},normal{};
      for(int j=0;j<3;++j) if(dir[j]!=0) inv[j]=1.f/dir[j];
      bool inside=false;
      unsigned batch=0;
      float len=std::min(.6f,step);
      if(!Trace(0,startPoint,dir,inv,len,&normal,nullptr,&inside,&batch) || !inside) continue;
      if(required!=blocked && required!=batch) continue;
      for(unsigned i=0;i<count;++i) if(hits[i]==batch) {
        // sources_ is ordered by batch. A standalone may have several slots.
        if(owner) for(auto kind:{SurfelSource::Standalone,SurfelSource::CSG}) {
          auto it=sources_.lower_bound({kind,owner});
          if(it!=sources_.end() && it->first.source==kind && it->first.id==owner &&
             batch>=it->second.batch) {
            const auto next=sources_.lower_bound({kind,owner+1});
            if(next==sources_.end() || batch<next->second.batch) return false;
          }
        }
        return true;
      }
      hits[count++]=batch;
    }
    return false;
  };
  // Intersections can bury the endpoint of a visible edge. Find the first
  // exit onto that same edge before spending paths. Require a second
  // geometric confirmation and an unobstructed remainder to the neighbour.
  // Never move a sample across a front face or choose by its brightness.
  if(format>=bakefile::contact && terrain_ && plan.vertexCount && raw.size()<count) {
    const auto& src=*terrain_;
    const float limit=std::min(exitFraction*step,exitLimit);
    // Allocated before tracing and filtering, within the one-ring scratch.
    struct Move { V delta{}; unsigned batch=blocked; bool ambiguous=false; };
    static_assert(sizeof(Move)<=8*sizeof(float));
    std::vector<Move> moves(plan.vertexCount);
    size_t range=0;
    for(const auto& face:src.faces) {
      if(face[0]>=plan.vertexCount) break;
      if(stopped()) return {};
      while(range<src.imports.size() && face[0]>=src.imports[range].first+src.imports[range].count) ++range;
      const unsigned owner=face[0]<src.carverCount ? 0:src.imports.at(range).owner;
      for(unsigned k=0;k<3;++k) {
        const auto id=face[k];
        if(!plan.anchors[id] || plan.anchors[id]<=raw.size()) continue;
        const auto& a=plan.records[plan.anchors[id]-1];
        auto& move=moves[id];
        for(unsigned side:{1u,2u}) {
          if(move.ambiguous) break;
          const auto& b=src.vertices[face[(k+side)%3]];
          const V edge=b.p-a.p;
          const float length=glm::length(edge);
          if(length<=3*exitBias || length>2*step || glm::dot(a.n,b.n)<.96f) continue;
          const V dir=edge/length,origin=a.p+exitBias*a.n;
          V inv{},n{};
          for(int i=0;i<3;++i) if(dir[i]!=0) inv[i]=1.f/dir[i];
          bool inside=false;
          unsigned batch=0;
          float t=std::min(limit,length)-2*exitBias;
          if(!Trace(0,origin,dir,inv,t,&n,nullptr,&inside,&batch) || !inside) continue;
          if(!buried(a,owner,batch)) continue;
          const V delta=dir*(t+2*exitBias);
          float rest=length-t-.0002f;
          if(Occluded(origin+dir*(t+.0002f),dir,rest) ||
             InContact(*this,a.p+delta,a.n,step) || buried({a.p+delta,a.n,0,0},owner)) continue;
          if(move.batch!=blocked && (move.batch!=batch || glm::dot(move.delta,dir)<=0))
            move.ambiguous=true;
          else if(move.batch==blocked || glm::dot(delta,delta)<glm::dot(move.delta,move.delta))
            move={delta,batch,false};
        }
      }
    }
    for(unsigned i=0;i<moves.size();++i) if(moves[i].batch!=blocked && !moves[i].ambiguous)
      plan.records[plan.anchors[i]-1].p+=moves[i].delta;
  }
  static_assert(planBytes+terrainBytes+maxSamples*sizeof(Radiance)*2+12*MiB+512*1024<96*MiB);
  auto sunGuide=raw.size()<count && format>=bakefile::guided && request.guideSun ? BuildSunGuide(settings,cancel) : nullptr;
  while(raw.size()<count) {
    if(stopped()) return {};
    const size_t size=std::min(size_t(batchSize),count-raw.size());
    SurfelSet block;
    block.count=size;
    auto batch=std::make_shared<SurfelBatch>();
    batch->samples.reserve(size);
    std::vector<uint64_t> seeds;
    seeds.reserve(size);
    for(size_t j=raw.size();j<raw.size()+size;++j) {
      const auto& rec=plan.records[j];
      batch->samples.push_back({rec.p,rec.n,step*step});
      seeds.push_back(rec.seed);
    }
    block.batches.push_back(batch);
    block.lighting.resize(1);
    block.lighting.front().resize(size);
    if(!TraceDiffuse(block,settings,cancel,progress,seeds.data(),raw.size(),count,sunGuide.get())) return {};
    for(const auto& l:block.lighting.front()) raw.push_back({l.first,l.second,l.accessibility,l.variance});
    // Keep an early restart point. For long jobs amortize prefix writes.
    if(raw.size()==count || raw.size()==batchSize || raw.size()%(batchSize*3)==0)
      checkpoint.Save(*views,*field,cancel,&raw);
    if(progress) progress->store(unsigned(98*raw.size()/count));
  }
  sunGuide.reset();
  if(!FilterAndPack(format,*this,buried,plan,raw,std::clamp(env.smoothing,0.f,1.f),*views,*field,cancel) || stopped()) return {};
  if(terrain_ && (!BakeTerrain(format,*this,plan,*terrain_,raw,*views,*field,cancel,buried) ||
                  !CheckTerrain(*terrain_,*field,*views,cancel))) return {};
  if(!ValidSurfaceVolume(*field) || !field->occupiedCells)
    throw std::runtime_error("No usable tile coverage. Check the spacing or overlapping surfaces.");
  std::vector<Radiance>().swap(raw);
  cache.Save(*views,*field,cancel);
  if(stopped()) return {};
  if(progress) progress->store(100);
  views->seconds=std::chrono::duration<double>(Clock::now()-begin).count();
  return result;
}
} // namespace cave::carver
