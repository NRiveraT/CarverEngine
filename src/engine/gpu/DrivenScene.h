#pragma once
#include "Gpu.h"
#include "ClusterLod.h"
#include "DepthPyramid.h"
#include "ForwardGrid.h"
#include "RenderQuality.h"
#include <engine/scene/Material.h>
#include <array>
#include <cstring>
#include <span>

namespace cave {
struct DrawItem;
struct DrivenSettings : RenderPathQuality {
  bool isolateFog=false,isolateLocal=false,isolateSun=false;
  bool skipDirect=false,skipBounce=false,skipMaps=false,skipFilter=false;
  bool showTiles=false;
  bool multidraw=true;
  bool drawCounts=true; // the GPU also says where each run's visible draws end
  bool viewSlices=true; // direct light looks lamps up per slice of the view
  bool lampMask=true; // lamps filter their shadow maps before the opaque draws
  bool halfLamps=true; // that pass starts at half resolution and refines shadow edges
  // Depth for what the last frame saw, then a depth hierarchy, then depth for
  // only what that uncovers. Off: the whole depth pass costs 0.05 ms on an RTX
  // 4070 SUPER, so there was nothing to win in BobOmb or Sponza.
  bool twoPhase=false;
  int lightView=0;
  bool clusterView=false,freezeClusters=false,clusterColors=true;
  bool Enabled() const {return camera || shadows || lights;}
};
struct DrawTotals {
  unsigned objects=0,clusters=0,triangles=0;
};
struct DrivenStats {
  // What the GPU was given for the camera, and what it found in view and still visible
  // after the depth test. It counts as it culls. Its answer is two frames old.
  DrawTotals sent,inView,kept;
  bool counted=false; // the last two hold an answer
  unsigned records=0,clusters=0,alternates=0,changed=0,commands=0,shadowCommands=0,groups=0;
  bool hiz=false,lights=false;
  bool cameraActive=false;
  unsigned terrainSplits=0, drawnRanges=0, partial=0, noClusters=0, transformed=0, excluded=0, batched=0;
  unsigned maskedCommands=0,glassCommands=0,shadowSingles=0,declined=0,unplaced=0,parents=0;
  unsigned multidraws=0,multidrawSlots=0;
  bool twoPhase=false;
  unsigned lamps=0,points=0,spots=0,distanceCulled=0,shadowsCulled=0;
  unsigned overBudget=0; // lamps left out because the frame has no room for more
  const char* status="CPU reference";
};

struct SceneRecord {
  glm::mat4 model,normal;
  glm::vec4 lo,hi;
  glm::uvec4 draw; // first/count, coarse first/count
  glm::uvec4 group; // count, instance link or parent+1, owner, active camera head
};
static_assert(sizeof(SceneRecord)==192);
// Per-item pixel shader inputs. Items with equal bytes share a draw.
struct SceneShading {
  glm::vec4 albedo,flags;
  glm::uvec4 owner;
  MaterialInstance surface;
  glm::vec4 snowLimits;
  MaterialParams coat0,coat1;
};
static_assert(sizeof(SceneShading)==512);
struct SceneSpan {
  unsigned first=0,count=0;
  // A multidraw has a single vertex uniform. Only the inspector needs a
  // distinct remap slot per range. Render and shadow paths stay batched.
  bool PerRange(bool inspecting) const {return inspecting && count>1;}
  bool UsesRemap(bool inspecting) const {return count==1 || PerRange(inspecting);}
  SceneSpan Range(unsigned j) const {return j<count ? SceneSpan{first+j,1} : SceneSpan{};}
};
struct SceneTable {
  // Slots grow by doubling with the level. The maps in DrivenScene::multi and
  // the remap in ids pack a slot into 16 bits.
  static constexpr unsigned minimum=4096, maximum=65536;
  static constexpr unsigned Fit(size_t wanted) {
    unsigned n=minimum;
    while(n<wanted && n<maximum) n*=2;
    return n;
  }
  unsigned capacity=minimum;
  std::vector<SceneRecord> records;
  std::vector<SceneSpan> spans;
  unsigned used=0;
  void Begin(size_t items) {
    used=0;
    spans.assign(items,{});
  }
  bool Reserve(unsigned item,unsigned count) {
    if(item>=spans.size() || !count || count>capacity-used) return false;
    spans[item]={used,count};
    used+=count;
    return true;
  }
  // Keep headroom for later items. Never reserve half a cluster hierarchy.
  unsigned ReserveDraw(unsigned item,unsigned requested,unsigned following) {
    if(!requested || following>=capacity-used) return 0;
    const auto n=requested<=capacity-used-following ? requested : 1u;
    return Reserve(item,n) ? n : 0;
  }
  // Every remapped group must start from a nonempty singleton slot.
  // Do not publish partial chains if a draw ever becomes ineligible.
  bool Link(const unsigned* members,unsigned count) {
    if (!count || count>16 || used>records.size()) return false;
    for(unsigned i=0;i<count;++i) {
      if(members[i]>=used || records[members[i]].group.x!=1 || records[members[i]].hi.w!=0) return false;
      for(unsigned j=0;j<i;++j) if(members[j]==members[i]) return false;
    }
    for(unsigned i=0;i<count;++i) {
      auto& group=records[members[i]].group;
      group.x=i ? 0 : count;
      group.y=i+1<count ? members[i+1] : 0;
    }
    return true;
  }
  // group.w is shared with scene_cull.hlsl. Camera linkage is independent
  // of preserving the receiver geometry, even for unlinked fallback draws.
  static constexpr unsigned linked=1, keepLeaves=2;
  // Both indirect and direct draws use vertex_offset=0. Packed pages
  // rebase their indices at upload, including for local vertex zero.
  // terrain_vertex.hlsli uses the same bias.
  static constexpr unsigned vertexBias=MeshPoolVertices+1;
  static constexpr unsigned TerrainCode(unsigned base,unsigned pageFirst) {
    return base+vertexBias-pageFirst;
  }
  static constexpr unsigned ClusterFlags(bool staticSurface,bool bakedTiles,bool mappedLod=false) {
    return staticSurface && bakedTiles && !mappedLod ? keepLeaves : 0;
  }
  // A multi-draw shares one uniform. Split at the first parent only when
  // all leaf commands precede all parents. Zero keeps the original draw.
  unsigned TerrainSplit(SceneSpan range,bool lod) const {
    if(!lod || range.count<2 || range.first>=used || range.count>used-range.first ||
       used>records.size() || (records[range.first].group.w&keepLeaves)) return 0;
    unsigned cut=0;
    while(cut<range.count && records[range.first+cut].hi.w==1.f) ++cut;
    if(!cut || cut==range.count) return 0;
    for(unsigned i=cut;i<range.count;++i) if(!(records[range.first+i].hi.w>1.f)) return 0;
    return cut;
  }
  static bool Coarse(float nearW,float error,float scale,float pixels) {
    return nearW>0 && error>0 && error*scale<=nearW*pixels;
  }
};
struct DrivenScene {
  static constexpr unsigned totalsBytes=2*sizeof(DrawTotals); // in view, then kept
  static constexpr unsigned views=13; // the camera, every sun map and the six faces of a lamp. lateView in scene_cull.hlsl
  // Buffer sizes for a slot count. Word offsets in multi: commands per view,
  // last frame's visibility, draw counts (a block of runs per view, then the
  // camera's segments), the run and segment of each slot, and the camera's totals.
  // scene_cull.hlsl derives the same offsets from the slot count it is given.
  struct Layout {
    unsigned slots;
    constexpr unsigned RecordBytes() const {return slots*unsigned(sizeof(SceneRecord));}
    constexpr unsigned ViewBytes() const {return slots*20;}
    constexpr unsigned CommandBytes() const {return views*ViewBytes();}
    constexpr unsigned IdBytes() const {return slots*16*4;}
    constexpr unsigned CountAt() const {return slots*((views+1)*5+1);}
    constexpr unsigned MapAt() const {return CountAt()+slots*(views+2);}
    constexpr unsigned TotalsAt() const {return MapAt()+2*slots;}
    constexpr unsigned MultiBytes() const {return TotalsAt()*4+totalsBytes;}
    constexpr unsigned StagingBytes() const {return RecordBytes()+2*slots*4;}
    constexpr unsigned Total() const {return RecordBytes()+CommandBytes()+MultiBytes()+IdBytes()+2*StagingBytes();}
  };
  static constexpr unsigned gridBytes=256*64+sizeof(ForwardGrid)+ViewSlices::cells*32;
  DrivenSettings options;
  // The camera that decides what is drawn, and at which detail.
  struct View {
    glm::mat4 vp{1};
    glm::vec3 eye{0};
    glm::uvec2 size{0}; // pixels
    float scale=0;      // pixels a metre covers one metre away
  };
  // This frame's camera, unless frozen: then the one that was, with the depth it saw,
  // while the picture follows the live camera.
  View culling;
  bool frozen=false;
  bool depthReady=false; // the pyramid holds what the culling camera sees
  DrivenStats stats;
  SceneTable table;
  const DrawItem* base=nullptr;
  bool ready=false,failed=false,active=false,shadowPath=false;
  SDL_GPUBuffer *depth=nullptr,*grid=nullptr;
  unsigned depthCells=0; // room in depth
  SDL_GPUComputePipeline *cull=nullptr,*reduce=nullptr,*cluster=nullptr;
  SDL_GPUGraphicsPipeline *prepass=nullptr,*depthMulti=nullptr;
  // Consecutive slots that share buffers and every per-pass decision. One
  // indirect call draws a run, and the GPU zeroes the hidden records.
  struct Run {
    unsigned item; // index of the first item, for its buffers
    unsigned first,count;
    bool fixed,casts,solid,shell,refined;
    glm::vec3 lo,hi; // world bounds of every record in the run
    unsigned order=0,members=0; // range in the sorted item list
    unsigned indices=0;
  };
  // Shared buffers would otherwise put most of a level in one run. A light
  // face skips whole runs by their bounds, so keep them small enough to miss.
  static constexpr unsigned runLimit=512;
  std::vector<Run> runs;
  enum : uint8_t {InRun=1,Shell=2,Refined=4};
  std::vector<uint8_t> member; // per draw item
  std::vector<unsigned> order;
  std::vector<std::pair<unsigned,unsigned>> dirty; // sorted slot ranges to compare
  std::vector<SceneRecord> resident;
  std::vector<SceneShading> shading; // per draw item
  // Part of a run with one material, drawn by one indirect call.
  struct Segment {unsigned run,item,first,count;};
  std::vector<Segment> segments;
  unsigned nextView=1;
  enum Phase : unsigned {Whole,Recull,Early,ZeroCamera,ZeroAll}; // control.z in scene_cull.hlsl
  struct Parameters {glm::mat4 vp;glm::uvec4 control;glm::vec4 screen;glm::uvec4 counting;};
  void Release(Gpu& gpu);
  // Buffers whose size follows the slot count, as one set.
  struct Storage {
    SDL_GPUBuffer *scene=nullptr,*commands=nullptr,*multi=nullptr,*ids=nullptr;
    SDL_GPUTransferBuffer* staging[2]{};
  };
  static bool Create(Gpu& gpu,Layout size,Storage& out);
  static void Destroy(Gpu& gpu,Storage& storage);
  Storage storage;
  bool Init(Gpu& gpu);
  Layout Size() const {return {table.capacity};}
  unsigned Slots() const {return table.capacity;}
  // Make room for a rebuilt table. Call before this frame's Upload. Without the
  // memory the table keeps its size and only the surplus draws go one by one.
  void Grow(Gpu& gpu,size_t wanted);
  bool Upload(Gpu& gpu,SDL_GPUCommandBuffer* cmd,unsigned frame);
  void Split(); // rebuild segments from the runs and shading
  std::vector<uint32_t> places; // the slot map on the GPU
  bool counting=false; // this frame's culls write draw counts
  // Slot map, zeroed counts. Call after Upload and Split, before any Cull.
  bool PrepareCounts(Gpu& gpu,SDL_GPUCommandBuffer* cmd,unsigned frame);
  void Dispatch(SDL_GPUCommandBuffer* cmd,const void* parameters,unsigned size,unsigned groups);
  // Draws up to count commands of a view. Block and index name its counter.
  void DrawRange(SDL_GPURenderPass* pass,unsigned firstCommand,unsigned count,unsigned block,unsigned index) const;
  // View 0 is the camera. Recull takes what a first look kept and drops what the pyramid
  // hides, so it needs depthReady.
  void Cull(SDL_GPUCommandBuffer* cmd,const View& from,unsigned view,Phase phase,bool shell=false);
  // Room for the pyramid of a view this size, or false where memory is short.
  bool FitDepth(Gpu& gpu,glm::uvec2 view);
  // The pyramid of the camera's finished depth pass (shaders/depth_pyramid.hlsli). Call
  // FitDepth first.
  void Pyramid(SDL_GPUCommandBuffer* cmd,SDL_GPUTexture* texture,SDL_GPUSampler* sampler,const SDL_GPUViewport& viewport);
  // The camera's totals on their way back, one copy per frame in flight. Read them once
  // that frame's fence has signalled.
  SDL_GPUTransferBuffer* totals[2]{};
  enum class Answer : uint8_t {None,Whole,Tested};
  Answer pending[2]{};
  bool SendTotals(SDL_GPUCommandBuffer* cmd,unsigned frame);
  void ReadTotals(Gpu& gpu,unsigned frame);
  void Lights(SDL_GPUCommandBuffer* cmd,SDL_GPUBuffer* source,glm::vec3 eye,unsigned count,
              const DistantLightDomain& domain,const ViewSlices&);
  SceneSpan Span(const DrawItem& item) const;
  int ShadowView(SDL_GPUCommandBuffer* cmd,const glm::mat4& vp,bool shell);
};
static_assert(DrivenScene::Layout{SceneTable::minimum}.Total()+DrivenScene::gridBytes+
              ClusterLod::indexBudget+ClusterLod::importBudget<16*1024*1024);
} // namespace cave
