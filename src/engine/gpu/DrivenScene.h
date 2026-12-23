#pragma once
#include "Gpu.h"
#include "ClusterLod.h"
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
  // Depth for what the last frame saw, then a depth hierarchy, then depth for
  // only what that uncovers. Off: the whole depth pass costs 0.05 ms on an RTX
  // 4070 SUPER, so there was nothing to win in BobOmb or Sponza.
  bool twoPhase=false;
  // Camera and world-space grids have fixed record budgets. Only the
  // screen-depth hierarchy indexes a viewport-sized set of cells.
  static bool FitsPyramid(float w,float h) {return w>0 && h>0 && w<=3840 && h<=2160;}
  int lightView=0;
  bool clusterView=false,freezeClusters=false,clusterColors=true;
  bool Enabled() const {return camera || shadows || lights;}
};
struct DrivenStats {
  unsigned records=0,clusters=0,alternates=0,changed=0,commands=0,shadowCommands=0,groups=0;
  bool hiz=false,lights=false,overflow=false;
  bool cameraActive=false,largeView=false;
  unsigned terrainSplits=0, drawnRanges=0, partial=0, noClusters=0, transformed=0, excluded=0, batched=0;
  unsigned maskedCommands=0,glassCommands=0,shadowSingles=0,declined=0,parents=0;
  unsigned multidraws=0,multidrawSlots=0;
  bool twoPhase=false;
  unsigned lamps=0,points=0,spots=0,distanceCulled=0,shadowsCulled=0;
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
  static constexpr unsigned limit=4096;
  std::vector<SceneRecord> records;
  std::vector<SceneSpan> spans;
  unsigned used=0;
  void Begin(size_t items) {
    used=0;
    spans.assign(items,{});
  }
  bool Reserve(unsigned item,unsigned count) {
    if(item>=spans.size() || !count || count>limit-used) return false;
    spans[item]={used,count};
    used+=count;
    return true;
  }
  // Keep headroom for later items. Never reserve half a cluster hierarchy.
  unsigned ReserveDraw(unsigned item,unsigned requested,unsigned following) {
    if(!requested || following>=limit-used) return 0;
    const auto n=requested<=limit-used-following ? requested : 1u;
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
  static constexpr unsigned slots=SceneTable::limit, views=9;
  static constexpr unsigned recordBytes=slots*sizeof(SceneRecord);
  static constexpr unsigned commandBytes=slots*views*20, multiBytes=slots*((views+1)*20+4), idBytes=slots*16*4;
  static constexpr unsigned pyramidBytes=(480*272+120*68)*4;
  static constexpr unsigned gridBytes=256*64+sizeof(ForwardGrid);
  static constexpr unsigned total=3*recordBytes+commandBytes+multiBytes+idBytes+pyramidBytes+gridBytes;
  static_assert(total+ClusterLod::indexBudget+ClusterLod::importBudget<16*1024*1024);
  DrivenSettings options;
  // Freeze visibility and LOD only. Rasterization still uses the live camera.
  glm::mat4 frozenVP{1};
  float frozenScale=0;
  bool frozen=false;
  DrivenStats stats;
  SceneTable table;
  const DrawItem* base=nullptr;
  bool ready=false,failed=false,active=false,shadowPath=false;
  SDL_GPUBuffer *scene=nullptr,*commands=nullptr,*multi=nullptr,*ids=nullptr,*depth=nullptr,*grid=nullptr;
  SDL_GPUTransferBuffer* staging[2]{};
  SDL_GPUComputePipeline *cull=nullptr,*reduce=nullptr,*cluster=nullptr;
  SDL_GPUGraphicsPipeline *mesh=nullptr,*prepass=nullptr,*depthMulti=nullptr,*shadowMulti=nullptr;
  // Colour over the prepass: general, lit and probe-lit pixel shaders.
  SDL_GPUGraphicsPipeline *color=nullptr,*colorLit=nullptr,*colorProbe=nullptr;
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
  enum Phase : unsigned {Whole,Recull,Early}; // control.z in scene_cull.hlsl
  void Release(Gpu& gpu);
  bool Init(Gpu& gpu);
  bool Upload(Gpu& gpu,SDL_GPUCommandBuffer* cmd,unsigned frame);
  void Split(); // rebuild segments from the runs and shading
  void Cull(SDL_GPUCommandBuffer* cmd,const glm::mat4& vp,unsigned view,
            const SDL_GPUViewport& viewport,float scale,Phase phase,bool shell=false);
  void Pyramid(SDL_GPUCommandBuffer* cmd,SDL_GPUTexture* texture,SDL_GPUSampler* sampler,const SDL_GPUViewport& viewport);
  void Lights(SDL_GPUCommandBuffer* cmd,SDL_GPUBuffer* source,glm::vec3 eye,unsigned count,
              const DistantLightDomain& domain);
  SceneSpan Span(const DrawItem& item) const;
  int ShadowView(SDL_GPUCommandBuffer* cmd,const glm::mat4& vp,bool shell);
};
} // namespace cave
