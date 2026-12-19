#pragma once
#include "Gpu.h"
#include "ForwardGrid.h"
#include <engine/scene/Material.h>
#include <array>
#include <cstring>

namespace cave {
struct DrawItem;
struct DrivenSettings {
  bool camera=false, hiz=false, lod=false, shadows=false, lights=false;
  float error=1.f;
  bool isolateFog=false,isolateLocal=false,isolateSun=false;
  bool skipDirect=false,skipBounce=false,skipMaps=false,skipFilter=false;
  bool fastPCSS=false, useBounds=true;
  bool showTiles=false;
  int lightView=0;
  bool Enabled() const {return camera || shadows || lights;}
};
struct DrivenStats {
  unsigned records=0,clusters=0,alternates=0,changed=0,commands=0,shadowCommands=0,groups=0;
  bool hiz=false,lights=false,overflow=false;
  unsigned lamps=0,points=0,spots=0;
  const char* status="CPU reference";
};

struct SceneRecord {
  glm::mat4 model,normal;
  glm::vec4 lo,hi;
  glm::uvec4 draw; // first/count, coarse first/count
  glm::uvec4 group; // count, next, owner, active camera head
  MaterialParams material;
};
static_assert(sizeof(SceneRecord)==320);
struct SceneSpan {unsigned first=0,count=0;};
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
  // Every remapped group must start from a nonempty singleton slot.
  // Do not publish partial chains if a draw ever becomes ineligible.
  bool Link(const unsigned* members,unsigned count) {
    if (!count || count>16 || used>records.size()) return false;
    for(unsigned i=0;i<count;++i) {
      if(members[i]>=used || records[members[i]].group.x!=1) return false;
      for(unsigned j=0;j<i;++j) if(members[j]==members[i]) return false;
    }
    for(unsigned i=0;i<count;++i) {
      auto& group=records[members[i]].group;
      group.x=i ? 0 : count;
      group.y=i+1<count ? members[i+1] : 0;
    }
    return true;
  }
  static bool Coarse(float nearW,float error,float scale,float pixels) {
    return nearW>0 && error>0 && error*scale<=nearW*pixels;
  }
};
struct DrivenScene {
  static constexpr unsigned slots=SceneTable::limit, views=9;
  static constexpr unsigned recordBytes=slots*sizeof(SceneRecord);
  static constexpr unsigned commandBytes=slots*views*20, idBytes=slots*16*4;
  static constexpr unsigned pyramidBytes=(240*136+60*34)*4;
  static constexpr unsigned gridBytes=256*64+sizeof(ForwardGrid);
  static constexpr unsigned total=3*recordBytes+commandBytes+idBytes+pyramidBytes+gridBytes;
  static_assert(total+4*1024*1024<16*1024*1024);
  DrivenSettings options;
  DrivenStats stats;
  SceneTable table;
  const DrawItem* base=nullptr;
  bool ready=false,failed=false,active=false,shadowPath=false;
  SDL_GPUBuffer *scene=nullptr,*commands=nullptr,*ids=nullptr,*depth=nullptr,*grid=nullptr;
  SDL_GPUTransferBuffer* staging[2]{};
  SDL_GPUComputePipeline *cull=nullptr,*reduce=nullptr,*cluster=nullptr;
  SDL_GPUGraphicsPipeline *mesh=nullptr,*prepass=nullptr;
  std::vector<SceneRecord> resident;
  unsigned nextView=1;
  void Release(Gpu& gpu);
  bool Init(Gpu& gpu);
  bool Upload(Gpu& gpu,SDL_GPUCommandBuffer* cmd,unsigned frame);
  void Cull(SDL_GPUCommandBuffer* cmd,const glm::mat4& vp,unsigned view,
            const SDL_GPUViewport& viewport,float scale,bool useDepth);
  void Pyramid(SDL_GPUCommandBuffer* cmd,SDL_GPUTexture* texture,SDL_GPUSampler* sampler,const SDL_GPUViewport& viewport);
  void Lights(SDL_GPUCommandBuffer* cmd,SDL_GPUBuffer* source,glm::vec3 eye,unsigned count);
  SceneSpan Span(const DrawItem& item) const;
  int ShadowView(SDL_GPUCommandBuffer* cmd,const glm::mat4& vp);
};
} // namespace cave
