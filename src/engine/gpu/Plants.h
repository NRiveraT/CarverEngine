#pragma once
// Grass, flowers and leaves that the graphics card places and shapes by itself. The CPU only lists the
// squares of ground in view (engine/scene/PlantGround.h) and how many plants each may hold;
// shaders/plant_place.hlsl puts them there and drops what cannot be seen, and one indirect call per shape
// draws the rest.
#include "DrivenScene.h"
#include "PlantPace.h"
#include "RangeHeap.h"
#include <engine/scene/PlantGround.h>
#include <map>
#include <optional>

namespace cave {
struct RenderSettings;
struct FrameUniforms;

struct PlantOptions {
  int wanted=-1;                  // plants that the camera should see: 0 none, -1 as many as "level" gives
  float level=1.f;                // density and distance, 1 hides the ground of a flat meadow
  bool depth=false;               // draw them into the depth pass too
  bool showLists=false;           // one colour per shape
  std::optional<double> time;     // seconds, for frames that must be equal
  std::vector<glm::vec4> feet;    // whatever walks through them: position and radius
};

struct PlantStats {
  bool on=false,counted=false;
  unsigned pieces=0,tiles=0,seen=0; // squares of 16 m in the level, tiles near the camera, and in view this frame
  unsigned placed=0;              // plants the graphics card had to decide about
  unsigned asked=0;               // those on tiles that nothing hides. This and the next are two frames old
  unsigned lists[4]{},flowers=0;  // drawn: single blades, tufts of three, those far away, whole flowers and leaves. Far flowers are in the third
  unsigned Drawn() const {return lists[0]+lists[1]+lists[2]+lists[3];}
  unsigned Triangles() const;
  float level=0,wide=0,reach=0;   // the budget in use: least width in pixels, metres
  float sendMs=0,listMs=0;        // CPU: sending changed ground, and this frame's list
  double area=0;                  // square metres with plants in the level
  uint64_t bytes=0;               // graphics memory
  const char* status="Off";
};

namespace plant {
struct Record {glm::vec3 root; uint32_t size,lean,before,look,light;};
static_assert(sizeof(Record)==32);
// The blocks of plant_place.hlsl, plant_push.hlsl, plant.hlsl and plant_motion.hlsl.
struct Place {
  glm::mat4 viewProj;
  glm::vec4 eye,wind,budget,travel,shapes,push;
  glm::uvec4 regions,view;
};
constexpr unsigned pushSide=256,mostFeet=64; // PushSide in plant_push.hlsli
struct Push {glm::vec4 window,settings,feet[mostFeet],moves[mostFeet];};
struct Draw {
  glm::mat4 viewProj;
  glm::vec4 eye,sunDir,sunColor,skyTop,lowLight,cloudBand,cloudPlace;
  glm::uvec4 list;
  glm::vec4 limits;
};
struct Motion {glm::mat4 raster,now,before; glm::vec4 eye; glm::uvec4 list; glm::vec4 size;};
// The vertices and indices of one plant in each list.
constexpr unsigned corners[4]={9,15,9,77},indices[4]={21,27,9,144};
} // namespace plant

struct Plants {
  PlantOptions options;
  PlantStats stats;
  PlantPace pace;

  std::shared_ptr<const plant::Ground> ground; // of the level as it is now, null for none

  void Release(Gpu& gpu);
  // Sends what changed of the ground near the camera, chooses this frame's tiles and uploads the list.
  // False only for a failed GPU call.
  bool Prepare(Gpu& gpu,SDL_GPUCommandBuffer* cmd,unsigned frame,const PlantSettings& settings,const DrivenScene::View& from,
               float pixel,double seconds,SDL_GPUTextureFormat color);
  // What grows where, for the shaders of the ground. Null while nothing does.
  SDL_GPUBuffer* Cover() const {return ground && !ground->Empty() ? cover_ : nullptr;}
  // Decides about every plant. "depth" is the pyramid of the finished depth pass, or null.
  bool Place(SDL_GPUCommandBuffer* cmd,unsigned frame,const FrameUniforms& fu,SDL_GPUTexture* sunMap,SDL_GPUSampler* sampler,
             SDL_GPUBuffer* depth,bool usable);
  struct Light {glm::vec4 band{0},place{0}; SDL_GPUBuffer* sun=nullptr;}; // of the clouds
  // Three uses of the same list: colour, depth alone and motion.
  // "air" is what the sky pixel shader reads: fog and clouds.
  void DrawColor(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const FrameUniforms& fu,const Light& light,
                 const SDL_GPUTextureSamplerBinding* air);
  void DrawDepth(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const FrameUniforms& fu,const Light& light);
  void DrawMotion(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,const glm::mat4& raster,const glm::mat4& now,const glm::mat4& before,
                  const SDL_GPUTextureSamplerBinding& depth);
  bool Ready() const {return stats.on && stats.placed>0;}
  bool Moving() const {return Ready() && motion_;}
  void Read(Gpu& gpu,unsigned frame); // the counts of a frame whose fence has signalled

private:
  struct Job {uint32_t tile,first,count,list;};
  bool Init(Gpu& gpu,SDL_GPUTextureFormat color);
  bool SendGround(Gpu& gpu,SDL_GPUCommandBuffer* cmd,glm::vec3 eye,float reach);
  // The plants all tiles in view may hold at a budget. Fills "seen_" when asked.
  struct Budget {float pixel=0,wide=0,cover=0,reach=0,split=10;}; // for all looks
  double Count(const DrivenScene::View& from,const Budget& budget,bool list);
  Budget BudgetAt(float level,float pixel) const;
  uint64_t GroundBytes() const;
  void Submit(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,void* block,unsigned size,glm::uvec4& list,unsigned lists);
  void FillDraw(plant::Draw& block,const FrameUniforms& fu,const Light& light) const;

  // Ground on the graphics card: tiles of the squares near the camera, and the picture of all of it.
  struct Resident {std::shared_ptr<const plant::Piece> piece; uint32_t first;};
  std::map<const plant::Piece*,Resident> residents_;
  RangeHeap heap_;                // of tiles
  uint32_t tileRoom_=0;
  struct Page {std::shared_ptr<const plant::CoverPage> page; uint32_t slot;};
  std::map<std::pair<int,int>,Page> pages_;
  std::vector<uint32_t> freePages_;
  uint32_t landRoom_=0,lookRoom_=0,tableRoom_=0,pageRoom_=0; // rows, looks, rows, pages
  uint64_t sent_=0;               // version of the ground
  std::vector<PlantLook> looks_;  // each once
  std::vector<uint32_t> lookOf_;  // of each land
  bool failed_=false,ready_=false;
  Budget budget_;
  double travel_=-1;              // metres the gusts have come
  plant::Place place_{};
  struct Seen {float away; uint32_t tile; uint32_t blades,flowers,herbs;};
  std::vector<Seen> seen_;
  std::vector<Job> jobs_;
  unsigned regions_[4]{},dispatched_=0;
  float nearShape_=6,middleShape_=17,flowerShape_=9,herbReach_=18; // metres
  float steer_=1,ratio_=.8f;      // the level that shows the wanted number, and drawn plants per planned one
  double planned_[2]{};           // what the frames on the way were planned to show
  struct Answer {bool known=false; unsigned lists[4]{},asked=0,flowers=0;} answer_;
  double last_=-1;
  glm::ivec2 window_{0};
  bool pushOn_=false,forget_=true;
  std::vector<glm::vec4> feet_,moves_;
  SDL_GPUComputePipeline *grow_=nullptr,*push_=nullptr,*count_=nullptr;
  SDL_GPUGraphicsPipeline *color_=nullptr,*depth_=nullptr,*motion_=nullptr;
  SDL_GPUBuffer *tiles_=nullptr,*samples_=nullptr,*jobsBuffer_=nullptr,*plants_=nullptr,*counts_=nullptr,*draws_=nullptr,
      *pushed_=nullptr,*shape_=nullptr,*cover_=nullptr;
  uint32_t jobsRoom_=0,plantsRoom_=0,shapeFirst_[4]{};
  bool shapeSent_=false;
  SDL_GPUTransferBuffer *staging_[2]{},*answers_[2]{};
  uint32_t stagingRoom_[2]{};
  bool pending_[2]{};
  uint64_t bytes_=0;
};
} // namespace cave
