#define CARVER_GPU_API_RAW
#include "VulkanGpu.h"
#include "../GpuTimingApi.h"
#include "Formats.h"

#include <mutex>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <vector>

// How it works
//
// Order. Between passes every texture is in its default state (Use), decided
// by its usage flags, and every buffer is readable by everything. A pass moves
// what it writes out of that state and back. So command buffers may be recorded
// in one order and submitted in another, and no state is tracked across them.
//
// Lifetime. Each command buffer takes a serial when acquired and is active
// until the GPU finishes it. A released object waits in the graveyard until no
// command buffer that could have used it is active.
//
// Uniforms. A push copies into the command buffer's own memory and moves a
// dynamic offset. Descriptor sets change only when bindings do.
//
// All calls come from the render thread, as they do with the SDL backend.

namespace cave::vk {
namespace {

constexpr uint32_t maxSamplers=16,maxStorage=8,maxUniforms=4,maxTargets=8,uniformRange=4096;
constexpr VkDeviceSize uniformChunk=256*1024;
constexpr uint32_t framesInFlight=2;

constexpr VkPipelineStageFlags2 shaderStages=VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT|
  VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
// Everything that can touch a buffer.
constexpr VkPipelineStageFlags2 bufferStages=shaderStages|VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT|
  VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT|VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
constexpr VkAccessFlags2 anyAccess=VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT;
// Where a frame first touches the swapchain image, so where it waits for it.
constexpr VkPipelineStageFlags2 swapchainStages=VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT|
  VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;

static_assert(std::size(textureFormats)==SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT+1);
static_assert(textureFormats[SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM]==VK_FORMAT_B8G8R8A8_UNORM);
static_assert(textureFormats[SDL_GPU_TEXTUREFORMAT_D32_FLOAT]==VK_FORMAT_D32_SFLOAT);
static_assert(textureFormats[SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB]==VK_FORMAT_R8G8B8A8_SRGB);
static_assert(textureFormats[SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB]==VK_FORMAT_BC1_RGBA_SRGB_BLOCK);
static_assert(textureFormats[SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB]==VK_FORMAT_BC3_SRGB_BLOCK);
static_assert(std::size(vertexFormats)==SDL_GPU_VERTEXELEMENTFORMAT_HALF4+1);
static_assert(vertexFormats[SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3]==VK_FORMAT_R32G32B32_SFLOAT);
static_assert(topologies[SDL_GPU_PRIMITIVETYPE_POINTLIST]==VK_PRIMITIVE_TOPOLOGY_POINT_LIST);
static_assert(compareOps[SDL_GPU_COMPAREOP_ALWAYS]==VK_COMPARE_OP_ALWAYS);
static_assert(blendOps[SDL_GPU_BLENDOP_MAX]==VK_BLEND_OP_MAX);
static_assert(blendFactors[SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE]==VK_BLEND_FACTOR_SRC_ALPHA_SATURATE);

struct Use {
  VkImageLayout layout=VK_IMAGE_LAYOUT_UNDEFINED;
  VkPipelineStageFlags2 stages=0;
  VkAccessFlags2 reads=0,writes=0;
};
constexpr Use sampledUse{VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,shaderStages,VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,0};
constexpr Use colorUse{VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
  VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT,VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
constexpr Use depthUse{VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
  VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
  VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
constexpr Use storageUse{VK_IMAGE_LAYOUT_GENERAL,VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
  VK_ACCESS_2_SHADER_STORAGE_READ_BIT,VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
constexpr Use copyFromUse{VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT,0};
constexpr Use copyToUse{VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,0,VK_ACCESS_2_TRANSFER_WRITE_BIT};
constexpr Use presentUse{VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,swapchainStages,0,0};

bool Check(VkResult result,const char* what)
{
  if (result==VK_SUCCESS) return true;
  SDL_SetError("Vulkan: %s failed (%d)",what,int(result));
  SDL_Log("%s",SDL_GetError());
  return false;
}

struct Backing {
  VkBuffer buffer=VK_NULL_HANDLE;
  VmaAllocation memory=VK_NULL_HANDLE;
  uint8_t* mapped=nullptr;
  uint64_t lastUse=0; // serial of the newest command buffer that referenced it
};

// Several backings exist only after a write with cycle=true met one in use.
struct Buffer {
  std::vector<std::unique_ptr<Backing>> backings;
  Backing* active=nullptr;
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  VmaAllocationCreateInfo memory{};
  uint64_t writtenInPass=0; // copy pass that last wrote it
};

struct LayoutKey {
  VkShaderStageFlags stages=0;
  uint32_t samplers=0,reads=0,writeTextures=0,writeBuffers=0,uniforms=0;
  bool table=false; // also reads the texture table
  auto operator<=>(const LayoutKey&) const=default;
};

struct Sub {
  SDL_GPUTexture* texture;
  uint32_t level,layer;
};

struct UniformSlot {
  VkBuffer buffer=VK_NULL_HANDLE;
  uint32_t offset=0;
};

// Bindings of one shader stage.
struct StageState {
  std::array<VkDescriptorImageInfo,maxSamplers> samplers{};
  std::array<VkDescriptorBufferInfo,maxStorage> buffers{};
  std::array<UniformSlot,maxUniforms> uniforms{};
  bool resourcesDirty=true,uniformsDirty=true;
};

struct UniformSet {
  VkDescriptorSetLayout layout;
  std::array<VkBuffer,maxUniforms> buffers;
  VkDescriptorSet set;
};

struct Pipeline {
  VkPipeline pipeline=VK_NULL_HANDLE;
  VkPipelineLayout layout=VK_NULL_HANDLE;
  std::array<VkDescriptorSetLayout,5> sets{}; // the last is the texture table or null
  // Per stage: graphics has vertex then fragment, compute only the first.
  std::array<LayoutKey,2> stages{};
};

struct Swapchain {
  SDL_Window* window=nullptr;
  VkSurfaceKHR surface=VK_NULL_HANDLE;
  VkSwapchainKHR handle=VK_NULL_HANDLE;
  VkPresentModeKHR mode=VK_PRESENT_MODE_FIFO_KHR;
  VkExtent2D extent{};
  std::vector<std::unique_ptr<SDL_GPUTexture>> images;
  std::vector<VkSemaphore> rendered; // one per image: presentation has no fence to reuse it by
  std::array<VkSemaphore,framesInFlight> acquired{};
  std::array<uint64_t,framesInFlight> submitted{};
  uint32_t frame=0;
  bool stale=true;
};

} // namespace
} // namespace cave::vk

using namespace cave::vk;

struct SDL_GPUBuffer : Buffer {};
struct SDL_GPUTransferBuffer : Buffer {};
struct SDL_GPUSampler {VkSampler sampler;};
struct SDL_GPUFence {uint64_t value;};
struct SDL_GPUGraphicsPipeline : Pipeline {};
struct SDL_GPUComputePipeline : Pipeline {};

struct SDL_GPUShader {
  VkShaderModule module;
  std::string entry;
  LayoutKey resources;
  std::string name;
};

struct SDL_GPUTexture {
  VkImage image=VK_NULL_HANDLE;
  VmaAllocation memory=VK_NULL_HANDLE;
  VkFormat format=VK_FORMAT_UNDEFINED;
  VkImageAspectFlags aspect=VK_IMAGE_ASPECT_COLOR_BIT;
  uint32_t width=0,height=0,depth=1,layers=1,levels=1;
  bool volume=false;
  bool fresh=false; // a swapchain image whose contents are undefined since acquisition
  Use home=sampledUse;
  VkImageView sampled=VK_NULL_HANDLE;
  std::map<uint64_t,VkImageView> views; // attachments and storage, created on first use
};

struct SDL_GPUCommandBuffer {
  SDL_GPUDevice* device=nullptr;
  VkCommandPool pool=VK_NULL_HANDLE;
  VkCommandBuffer cmd=VK_NULL_HANDLE;
  VkCommandBuffer prelude=VK_NULL_HANDLE; // first transitions of new textures, submitted ahead of cmd
  uint64_t serial=0,value=0;

  std::vector<VkDescriptorPool> pools;
  size_t pool_=0;
  std::vector<Backing> chunks;
  size_t chunk=0;
  VkDeviceSize chunkUsed=0;
  std::vector<UniformSet> uniformSets;

  std::vector<VkImageMemoryBarrier2> barriers;
  std::vector<Sub> open; // subresources the current pass moved out of their home state
  Use openUse;           // the state they are in (color and storage passes, copies)
  SDL_GPUTexture* depth=nullptr;
  uint32_t depthLevel=0,depthLayer=0;
  bool bufferWrites=false,hostReads=false;
  uint64_t copyPass=0;

  std::array<StageState,3> stages; // vertex, fragment, compute
  std::vector<VkDescriptorImageInfo> writeTextures;
  std::vector<VkDescriptorBufferInfo> writeBuffers;
  bool writesDirty=false;
  const Pipeline* graphics=nullptr;
  const Pipeline* compute=nullptr;
  VkPipelineLayout boundLayout=VK_NULL_HANDLE;
  std::array<VkDescriptorSet,4> sets{};
  std::array<VkDescriptorSetLayout,4> setLayouts{};
  bool lost=false; // recording failed: submit nothing

  int image=-1; // acquired swapchain image
  uint32_t frame=0;
};

struct SDL_GPUDevice {
  VkInstance instance=VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT messenger=VK_NULL_HANDLE;
  VkPhysicalDevice physical=VK_NULL_HANDLE;
  VkPhysicalDeviceProperties properties{};
  VkDevice device=VK_NULL_HANDLE;
  VkQueue queue=VK_NULL_HANDLE;
  uint32_t family=0;
  uint32_t timestampBits=0;
  VmaAllocator allocator=VK_NULL_HANDLE;
  VkPipelineCache cache=VK_NULL_HANDLE;
  std::mutex layoutLock; // pipelines may be created on several threads
  std::mutex cacheLock;
  std::chrono::steady_clock::time_point cacheSaved{};
  VkSemaphore timeline=VK_NULL_HANDLE;
  uint64_t submitted=0,completed=0;
  uint64_t serial=0,copyPass=0;
  unsigned errors=0,warnings=0;
  bool debug=false,loader=false;
  bool drawCounts=false; // drawIndirectCount
  SDL_PropertiesID props=0;

  std::map<LayoutKey,VkDescriptorSetLayout> setLayouts;
  std::map<std::array<VkDescriptorSetLayout,5>,VkPipelineLayout> layouts;
  // One set for every texture a shader may index. Entries change while the set
  // is bound, and unused ones stay empty.
  VkDescriptorPool tablePool=VK_NULL_HANDLE;
  VkDescriptorSetLayout tableLayout=VK_NULL_HANDLE;
  VkDescriptorSet table=VK_NULL_HANDLE;

  std::vector<std::unique_ptr<SDL_GPUCommandBuffer>> commands;
  std::vector<SDL_GPUCommandBuffer*> idle;
  std::deque<SDL_GPUCommandBuffer*> pending; // in submission order
  std::set<uint64_t> active;                 // serials acquired and not finished

  struct Grave {uint64_t serial;std::function<void()> destroy;};
  std::deque<Grave> graves;

  struct NewTexture {VkImage image;VkImageAspectFlags aspect;Use home;};
  std::vector<NewTexture> newTextures;
  Swapchain swapchain;
};

namespace cave::vk {
namespace {

// ---------------------------------------------------------------------------
// Lifetime

uint64_t OldestActive(const SDL_GPUDevice& d) { return d.active.empty() ? UINT64_MAX : *d.active.begin(); }

void Bury(SDL_GPUDevice& d,std::function<void()> destroy)
{
  if (d.active.empty()) destroy();
  else d.graves.push_back({d.serial,std::move(destroy)});
}

void Recycle(SDL_GPUDevice& d,SDL_GPUCommandBuffer* c)
{
  vkResetCommandPool(d.device,c->pool,0);
  for (auto pool:c->pools) vkResetDescriptorPool(d.device,pool,0);
  c->pool_=c->chunk=0;
  c->chunkUsed=0;
  c->uniformSets.clear();
  d.active.erase(c->serial);
  d.idle.push_back(c);
}

// Finishes completed command buffers, then destroys what they kept alive.
void Collect(SDL_GPUDevice& d)
{
  uint64_t value=0;
  if (vkGetSemaphoreCounterValue(d.device,d.timeline,&value)==VK_SUCCESS) d.completed=value;
  while (!d.pending.empty() && d.pending.front()->value<=d.completed) {
    Recycle(d,d.pending.front());
    d.pending.pop_front();
  }
  while (!d.graves.empty() && d.graves.front().serial<OldestActive(d)) {
    auto destroy=std::move(d.graves.front().destroy);
    d.graves.pop_front();
    destroy();
  }
}

bool WaitFor(SDL_GPUDevice& d,uint64_t value)
{
  if (value>d.completed) {
    VkSemaphoreWaitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    info.semaphoreCount=1;
    info.pSemaphores=&d.timeline;
    info.pValues=&value;
    if (!Check(vkWaitSemaphores(d.device,&info,UINT64_MAX),"waiting for the GPU")) return false;
  }
  Collect(d);
  return true;
}

// ---------------------------------------------------------------------------
// Barriers

VkImageMemoryBarrier2 Barrier(const SDL_GPUTexture& t,uint32_t level,uint32_t layer,const Use& from,const Use& to)
{
  VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  b.srcStageMask=from.stages;
  b.srcAccessMask=from.writes;
  b.dstStageMask=to.stages;
  b.dstAccessMask=to.reads|to.writes;
  b.oldLayout=from.layout;
  b.newLayout=to.layout;
  b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
  b.image=t.image;
  b.subresourceRange={t.aspect,level,1,layer,1};
  return b;
}

void Leave(SDL_GPUCommandBuffer& c,SDL_GPUTexture& t,uint32_t level,uint32_t layer,const Use& to,bool discard=false)
{
  auto b=Barrier(t,level,layer,t.home,to);
  if (discard || t.fresh) b.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
  t.fresh=false;
  c.barriers.push_back(b);
}

void Return(SDL_GPUCommandBuffer& c,SDL_GPUTexture& t,uint32_t level,uint32_t layer,const Use& from)
{
  c.barriers.push_back(Barrier(t,level,layer,from,t.home));
}

void Flush(SDL_GPUCommandBuffer& c,const VkMemoryBarrier2* memory=nullptr)
{
  if (c.barriers.empty() && !memory) return;
  VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  info.memoryBarrierCount=memory ? 1 : 0;
  info.pMemoryBarriers=memory;
  info.imageMemoryBarrierCount=uint32_t(c.barriers.size());
  info.pImageMemoryBarriers=c.barriers.data();
  vkCmdPipelineBarrier2(c.cmd,&info);
  c.barriers.clear();
}

VkMemoryBarrier2 BufferBarrier(VkPipelineStageFlags2 from,VkAccessFlags2 writes,VkPipelineStageFlags2 to,VkAccessFlags2 access)
{
  return {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,nullptr,from,writes,to,access};
}

// ---------------------------------------------------------------------------
// Buffers

std::unique_ptr<Backing> NewBacking(SDL_GPUDevice& d,const VkBufferCreateInfo& info,const VmaAllocationCreateInfo& memory)
{
  auto b=std::make_unique<Backing>();
  VmaAllocationInfo result{};
  if (!Check(vmaCreateBuffer(d.allocator,&info,&memory,&b->buffer,&b->memory,&result),"buffer allocation")) return nullptr;
  b->mapped=static_cast<uint8_t*>(result.pMappedData);
  return b;
}

template<class T> T* NewBuffer(SDL_GPUDevice& d,uint32_t size,VkBufferUsageFlags usage,const VmaAllocationCreateInfo& memory)
{
  auto b=std::make_unique<T>();
  b->info.size=size;
  b->info.usage=usage;
  b->memory=memory;
  auto backing=NewBacking(d,b->info,memory);
  if (!backing) return nullptr;
  b->active=backing.get();
  b->backings.push_back(std::move(backing));
  return b.release();
}

void DeleteBuffer(SDL_GPUDevice* d,Buffer& b)
{
  std::vector<std::pair<VkBuffer,VmaAllocation>> all;
  for (auto& x:b.backings) all.push_back({x->buffer,x->memory});
  Bury(*d,[d,all=std::move(all)] {
    for (auto& [buffer,memory]:all) vmaDestroyBuffer(d->allocator,buffer,memory);
  });
}

// Leaves earlier commands their copy of the contents. False when memory ran out.
bool Cycle(SDL_GPUDevice& d,Buffer& b)
{
  const auto busy=[&](const Backing& x) {return x.lastUse && x.lastUse>=OldestActive(d);};
  if (!busy(*b.active)) return true;
  for (auto& x:b.backings) if (!busy(*x)) {b.active=x.get();return true;}
  auto backing=NewBacking(d,b.info,b.memory);
  if (!backing) return false;
  b.active=backing.get();
  b.backings.push_back(std::move(backing));
  return true;
}

VkBuffer Touch(SDL_GPUCommandBuffer& c,Buffer& b)
{
  b.active->lastUse=std::max(b.active->lastUse,c.serial);
  return b.active->buffer;
}

// ---------------------------------------------------------------------------
// Textures

VkImageView NewView(SDL_GPUDevice& d,const SDL_GPUTexture& t,VkImageViewType type,VkImageAspectFlags aspect,
                    uint32_t level,uint32_t levels,uint32_t layer,uint32_t layers)
{
  VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  info.image=t.image;
  info.viewType=type;
  info.format=t.format;
  info.subresourceRange={aspect,level,levels,layer,layers};
  VkImageView view=VK_NULL_HANDLE;
  Check(vkCreateImageView(d.device,&info,nullptr,&view),"image view");
  return view;
}

// One mip of one layer, or of one slice of a volume.
VkImageView TargetView(SDL_GPUDevice& d,SDL_GPUTexture& t,uint32_t level,uint32_t layer)
{
  auto& view=t.views[uint64_t(level)<<32|layer];
  if (!view) view=NewView(d,t,VK_IMAGE_VIEW_TYPE_2D,t.aspect,level,1,layer,1);
  return view;
}

// One mip as storage. A volume binds all its slices.
VkImageView StorageView(SDL_GPUDevice& d,SDL_GPUTexture& t,uint32_t level,uint32_t layer)
{
  if (!t.volume) return TargetView(d,t,level,layer);
  auto& view=t.views[uint64_t(1)<<63|level];
  if (!view) view=NewView(d,t,VK_IMAGE_VIEW_TYPE_3D,t.aspect,level,1,0,1);
  return view;
}

void DestroyViews(SDL_GPUDevice& d,SDL_GPUTexture& t)
{
  if (t.sampled) vkDestroyImageView(d.device,t.sampled,nullptr);
  for (auto& [key,view]:t.views) if (view) vkDestroyImageView(d.device,view,nullptr);
  t.sampled=VK_NULL_HANDLE;
  t.views.clear();
}

// ---------------------------------------------------------------------------
// Layouts and descriptor sets

VkDescriptorSetLayout SetLayout(SDL_GPUDevice& d,const LayoutKey& key)
{
  std::scoped_lock lock(d.layoutLock);
  auto& layout=d.setLayouts[key];
  if (layout) return layout;
  std::vector<VkDescriptorSetLayoutBinding> bindings;
  const auto add=[&](uint32_t count,VkDescriptorType type) {
    for (uint32_t i=0;i<count;++i) bindings.push_back({uint32_t(bindings.size()),type,1,key.stages,nullptr});
  };
  add(key.samplers,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
  add(key.reads,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
  add(key.writeTextures,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
  add(key.writeBuffers,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
  add(key.uniforms,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);
  VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  info.bindingCount=uint32_t(bindings.size());
  info.pBindings=bindings.data();
  Check(vkCreateDescriptorSetLayout(d.device,&info,nullptr,&layout),"descriptor set layout");
  return layout;
}

VkPipelineLayout PipelineLayout(SDL_GPUDevice& d,const std::array<VkDescriptorSetLayout,5>& sets,uint32_t count)
{
  std::scoped_lock lock(d.layoutLock);
  auto& layout=d.layouts[sets];
  if (layout) return layout;
  VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  info.setLayoutCount=count;
  info.pSetLayouts=sets.data();
  Check(vkCreatePipelineLayout(d.device,&info,nullptr,&layout),"pipeline layout");
  return layout;
}

constexpr uint32_t tableSize=1024;

// Without a table the renderer keeps to texture arrays.
void MakeTable(SDL_GPUDevice& d)
{
  const VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,tableSize,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
  const VkDescriptorBindingFlags flags=VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT|VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT|
                                       VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
  VkDescriptorSetLayoutBindingFlagsCreateInfo each{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
  each.bindingCount=1;
  each.pBindingFlags=&flags;
  VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,&each};
  layout.flags=VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
  layout.bindingCount=1;
  layout.pBindings=&binding;
  const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,tableSize};
  VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pool.flags=VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
  pool.maxSets=1;
  pool.poolSizeCount=1;
  pool.pPoolSizes=&size;
  if (!Check(vkCreateDescriptorSetLayout(d.device,&layout,nullptr,&d.tableLayout),"texture table layout") ||
      !Check(vkCreateDescriptorPool(d.device,&pool,nullptr,&d.tablePool),"texture table pool")) return;
  VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  set.descriptorPool=d.tablePool;
  set.descriptorSetCount=1;
  set.pSetLayouts=&d.tableLayout;
  Check(vkAllocateDescriptorSets(d.device,&set,&d.table),"texture table");
}

VkDescriptorSet NewSet(SDL_GPUCommandBuffer& c,VkDescriptorSetLayout layout)
{
  auto& d=*c.device;
  for (;;) {
    const bool created=c.pool_==c.pools.size();
    if (created) {
      constexpr uint32_t sets=512;
      const VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,sets*8},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,sets*4},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,64},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,sets*2}};
      VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
      info.maxSets=sets;
      info.poolSizeCount=uint32_t(std::size(sizes));
      info.pPoolSizes=sizes;
      VkDescriptorPool pool=VK_NULL_HANDLE;
      if (!Check(vkCreateDescriptorPool(d.device,&info,nullptr,&pool),"descriptor pool")) return VK_NULL_HANDLE;
      c.pools.push_back(pool);
    }
    VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    info.descriptorPool=c.pools[c.pool_];
    info.descriptorSetCount=1;
    info.pSetLayouts=&layout;
    VkDescriptorSet set=VK_NULL_HANDLE;
    const auto result=vkAllocateDescriptorSets(d.device,&info,&set);
    if (result==VK_SUCCESS) return set;
    if (created) {Check(result,"descriptor set");return VK_NULL_HANDLE;}
    ++c.pool_;
  }
}

VkWriteDescriptorSet Write(VkDescriptorSet set,uint32_t binding,uint32_t count,VkDescriptorType type,
                           const VkDescriptorImageInfo* images,const VkDescriptorBufferInfo* buffers)
{
  // A count above one runs on into the following bindings of the same type.
  return {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,set,binding,0,count,type,images,buffers,nullptr};
}

VkDescriptorSet ResourceSet(SDL_GPUCommandBuffer& c,const LayoutKey& key,VkDescriptorSetLayout layout,const StageState& s)
{
  for (uint32_t i=0;i<key.samplers;++i) if (!s.samplers[i].imageView) {SDL_SetError("Sampler %u is not bound",i);return VK_NULL_HANDLE;}
  for (uint32_t i=0;i<key.reads;++i) if (!s.buffers[i].buffer) {SDL_SetError("Storage buffer %u is not bound",i);return VK_NULL_HANDLE;}
  const auto set=NewSet(c,layout);
  if (!set) return set;
  VkWriteDescriptorSet writes[2];
  uint32_t count=0;
  if (key.samplers) writes[count++]=Write(set,0,key.samplers,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,s.samplers.data(),nullptr);
  if (key.reads) writes[count++]=Write(set,key.samplers,key.reads,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,nullptr,s.buffers.data());
  vkUpdateDescriptorSets(c.device->device,count,writes,0,nullptr);
  return set;
}

VkDescriptorSet OutputSet(SDL_GPUCommandBuffer& c,const LayoutKey& key,VkDescriptorSetLayout layout)
{
  if (key.writeTextures>c.writeTextures.size() || key.writeBuffers>c.writeBuffers.size()) {
    SDL_SetError("The compute pass has fewer outputs than its pipeline");
    return VK_NULL_HANDLE;
  }
  const auto set=NewSet(c,layout);
  if (!set) return set;
  VkWriteDescriptorSet writes[2];
  uint32_t count=0;
  if (key.writeTextures) writes[count++]=Write(set,0,key.writeTextures,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,c.writeTextures.data(),nullptr);
  if (key.writeBuffers) writes[count++]=Write(set,key.writeTextures,key.writeBuffers,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,nullptr,c.writeBuffers.data());
  vkUpdateDescriptorSets(c.device->device,count,writes,0,nullptr);
  return set;
}

bool PushUniform(SDL_GPUCommandBuffer& c,StageState& s,uint32_t slot,const void* data,uint32_t bytes)
{
  if (slot>=maxUniforms || bytes>uniformRange) {c.lost=true;return SDL_SetError("Uniform data exceeds its slot");}
  auto& d=*c.device;
  const auto align=std::max<VkDeviceSize>(d.properties.limits.minUniformBufferOffsetAlignment,16);
  // The descriptor always spans uniformRange, so that much must follow the offset.
  if (c.chunk<c.chunks.size() && c.chunkUsed+uniformRange>uniformChunk) {++c.chunk;c.chunkUsed=0;}
  if (c.chunk==c.chunks.size()) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=uniformChunk;
    info.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    VmaAllocationCreateInfo memory{};
    memory.usage=VMA_MEMORY_USAGE_AUTO;
    memory.flags=VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT|VMA_ALLOCATION_CREATE_MAPPED_BIT;
    memory.requiredFlags=VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    auto chunk=NewBacking(d,info,memory);
    if (!chunk) {c.lost=true;return false;}
    c.chunks.push_back(*chunk);
    c.chunkUsed=0;
  }
  auto& chunk=c.chunks[c.chunk];
  if (bytes) std::memcpy(chunk.mapped+c.chunkUsed,data,bytes);
  s.uniforms[slot]={chunk.buffer,uint32_t(c.chunkUsed)};
  s.uniformsDirty=true;
  c.chunkUsed+=(std::max<VkDeviceSize>(bytes,1)+align-1)/align*align;
  return true;
}

VkDescriptorSet UniformBuffers(SDL_GPUCommandBuffer& c,uint32_t count,VkDescriptorSetLayout layout,const StageState& s)
{
  std::array<VkBuffer,maxUniforms> buffers{};
  for (uint32_t i=0;i<count;++i) buffers[i]=s.uniforms[i].buffer;
  for (auto& x:c.uniformSets) if (x.layout==layout && x.buffers==buffers) return x.set;
  const auto set=NewSet(c,layout);
  if (!set) return set;
  VkDescriptorBufferInfo infos[maxUniforms];
  for (uint32_t i=0;i<count;++i) infos[i]={buffers[i],0,uniformRange};
  const auto write=Write(set,0,count,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,nullptr,infos);
  vkUpdateDescriptorSets(c.device->device,1,&write,0,nullptr);
  c.uniformSets.push_back({layout,buffers,set});
  return set;
}

// Sets an incompatible layout disturbs must be bound again, though not rebuilt.
void UseLayout(SDL_GPUCommandBuffer& c,const Pipeline& p,std::array<bool,5>& bind)
{
  if (c.boundLayout!=p.layout) bind.fill(true);
  c.boundLayout=p.layout;
}

bool BindUniforms(SDL_GPUCommandBuffer& c,VkPipelineBindPoint point,const Pipeline& p,uint32_t index,uint32_t count,StageState& s,bool bind)
{
  if (!count || !(bind || s.uniformsDirty)) return true;
  // A slot never pushed reads zeroes rather than another draw's data.
  for (uint32_t i=0;i<count;++i) if (!s.uniforms[i].buffer) {
    static constexpr uint8_t zeroes[uniformRange]{};
    if (!PushUniform(c,s,i,zeroes,uniformRange)) return false;
  }
  const auto set=UniformBuffers(c,count,p.sets[index],s);
  if (!set) return false;
  uint32_t offsets[maxUniforms];
  for (uint32_t i=0;i<count;++i) offsets[i]=s.uniforms[i].offset;
  vkCmdBindDescriptorSets(c.cmd,point,p.layout,index,1,&set,count,offsets);
  s.uniformsDirty=false;
  return true;
}

bool PrepareDraw(SDL_GPUCommandBuffer& c)
{
  if (!c.graphics || c.lost) return false;
  const auto& p=*c.graphics;
  std::array<bool,5> bind{};
  UseLayout(c,p,bind);
  if (p.sets[4] && bind[4])
    vkCmdBindDescriptorSets(c.cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p.layout,4,1,&c.device->table,0,nullptr);
  for (uint32_t stage=0;stage<2;++stage) {
    const auto& key=p.stages[stage];
    auto& s=c.stages[stage];
    const auto index=stage*2;
    if (key.samplers+key.reads) {
      if (s.resourcesDirty || c.setLayouts[index]!=p.sets[index]) {
        c.sets[index]=ResourceSet(c,key,p.sets[index],s);
        c.setLayouts[index]=p.sets[index];
        if (!c.sets[index]) {c.lost=true;return false;}
        s.resourcesDirty=false;
        bind[index]=true;
      }
      if (bind[index]) vkCmdBindDescriptorSets(c.cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p.layout,index,1,&c.sets[index],0,nullptr);
    }
    if (!BindUniforms(c,VK_PIPELINE_BIND_POINT_GRAPHICS,p,index+1,key.uniforms,s,bind[index+1])) {c.lost=true;return false;}
  }
  return true;
}

bool PrepareDispatch(SDL_GPUCommandBuffer& c)
{
  if (!c.compute || c.lost) return false;
  const auto& p=*c.compute;
  const auto& key=p.stages[0];
  auto& s=c.stages[2];
  std::array<bool,5> bind{};
  UseLayout(c,p,bind);
  const auto set=[&](uint32_t index,bool dirty,auto make) {
    if (dirty || c.setLayouts[index]!=p.sets[index]) {
      c.sets[index]=make();
      c.setLayouts[index]=p.sets[index];
      bind[index]=true;
    }
    if (!c.sets[index]) return false;
    if (bind[index]) vkCmdBindDescriptorSets(c.cmd,VK_PIPELINE_BIND_POINT_COMPUTE,p.layout,index,1,&c.sets[index],0,nullptr);
    return true;
  };
  bool ok=true;
  if (key.samplers+key.reads) ok&=set(0,s.resourcesDirty,[&]{return ResourceSet(c,key,p.sets[0],s);});
  if (key.writeTextures+key.writeBuffers) ok&=set(1,c.writesDirty,[&]{return OutputSet(c,key,p.sets[1]);});
  ok=ok && BindUniforms(c,VK_PIPELINE_BIND_POINT_COMPUTE,p,2,key.uniforms,s,bind[2]);
  s.resourcesDirty=c.writesDirty=false;
  c.lost|=!ok;
  return ok;
}

// Bindings end with their pass. Pushed uniforms last for the command buffer.
void ResetBindings(SDL_GPUCommandBuffer& c,uint32_t first,uint32_t last)
{
  for (auto i=first;i<=last;++i) {
    auto& s=c.stages[i];
    s.samplers={};
    s.buffers={};
    s.resourcesDirty=s.uniformsDirty=true;
  }
  c.boundLayout=VK_NULL_HANDLE;
  c.sets={};
  c.setLayouts={};
}

// ---------------------------------------------------------------------------
// Device

VKAPI_ATTR VkBool32 VKAPI_CALL OnMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,VkDebugUtilsMessageTypeFlagsEXT type,
                                         const VkDebugUtilsMessengerCallbackDataEXT* data,void* user)
{
  auto& d=*static_cast<SDL_GPUDevice*>(user);
  // General messages are the loader's, usually about somebody else's layer.
  if (!(type&(VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT))) return VK_FALSE;
  const bool error=severity&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
  const auto count=error ? ++d.errors : ++d.warnings;
  if (count<=20) SDL_Log("Vulkan %s: %s",error ? "ERROR" : "warning",data->pMessage);
  return VK_FALSE;
}

bool HasExtension(const std::vector<VkExtensionProperties>& list,const char* name)
{
  return std::any_of(list.begin(),list.end(),[&](auto& x){return !std::strcmp(x.extensionName,name);});
}

VkInstance NewInstance(bool debug,SDL_GPUDevice* user)
{
  uint32_t supported=0;
  if (!vkEnumerateInstanceVersion || vkEnumerateInstanceVersion(&supported)!=VK_SUCCESS || supported<VK_API_VERSION_1_3) {
    SDL_SetError("The Vulkan loader is older than 1.3");
    return VK_NULL_HANDLE;
  }
  Uint32 count=0;
  const char* const* needed=SDL_Vulkan_GetInstanceExtensions(&count);
  if (!needed) return VK_NULL_HANDLE;
  std::vector<const char*> extensions(needed,needed+count);

  const char* layer="VK_LAYER_KHRONOS_validation";
  if (debug) {
    uint32_t n=0;
    vkEnumerateInstanceLayerProperties(&n,nullptr);
    std::vector<VkLayerProperties> layers(n);
    vkEnumerateInstanceLayerProperties(&n,layers.data());
    debug=std::any_of(layers.begin(),layers.end(),[&](auto& x){return !std::strcmp(x.layerName,layer);});
    if (!debug) SDL_Log("Vulkan validation layer not installed. Continuing without it.");
  }
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName=app.pEngineName="CarverEngine";
  app.apiVersion=VK_API_VERSION_1_3;
  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo=&app;
  VkDebugUtilsMessengerCreateInfoEXT messenger{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
  // Also reports a pass that forgot a barrier, which costs images, not crashes.
  const VkBool32 on=VK_TRUE;
  const VkLayerSettingEXT settings[]={{layer,"validate_sync",VK_LAYER_SETTING_TYPE_BOOL32_EXT,1,&on},
    {layer,"syncval_shader_accesses_heuristic",VK_LAYER_SETTING_TYPE_BOOL32_EXT,1,&on}};
  VkLayerSettingsCreateInfoEXT features{VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT};
  if (debug) {
    extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    messenger.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    messenger.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    messenger.pfnUserCallback=OnMessage;
    messenger.pUserData=user;
    features.settingCount=uint32_t(std::size(settings));
    features.pSettings=settings;
    uint32_t n=0;
    vkEnumerateInstanceExtensionProperties(layer,&n,nullptr);
    std::vector<VkExtensionProperties> offered(n);
    vkEnumerateInstanceExtensionProperties(layer,&n,offered.data());
    if (HasExtension(offered,VK_EXT_LAYER_SETTINGS_EXTENSION_NAME)) {
      extensions.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
      info.pNext=&features;
    } else SDL_Log("Vulkan validation layer too old for synchronization checks");
    info.enabledLayerCount=1;
    info.ppEnabledLayerNames=&layer;
  }
  info.enabledExtensionCount=uint32_t(extensions.size());
  info.ppEnabledExtensionNames=extensions.data();
  VkInstance instance=VK_NULL_HANDLE;
  if (!Check(vkCreateInstance(&info,nullptr,&instance),"instance")) return VK_NULL_HANDLE;
  volkLoadInstance(instance);
  if (debug) Check(vkCreateDebugUtilsMessengerEXT(instance,&messenger,nullptr,&user->messenger),"debug messenger");
  return instance;
}

// What one GPU offers. The backend needs little, so that the laptop is not
// ruled out by features only later work uses.
struct Adapter {
  VkPhysicalDevice physical=VK_NULL_HANDLE;
  VkPhysicalDeviceProperties properties{};
  VkPhysicalDeviceFeatures features{};
  VkPhysicalDeviceVulkan12Features features12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  VkPhysicalDeviceVulkan13Features features13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  std::vector<VkExtensionProperties> extensions;
  std::vector<VkQueueFamilyProperties> families;
  uint32_t family=UINT32_MAX;
  std::string missing; // empty when usable
  bool rayQuery=false;

  bool AsyncCompute() const {
    return std::any_of(families.begin(),families.end(),[](auto& f){
      return (f.queueFlags&VK_QUEUE_COMPUTE_BIT) && !(f.queueFlags&VK_QUEUE_GRAPHICS_BIT);});
  }
  int Rank() const {
    return properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 :
           properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 :
           properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU ? 1 : 0;
  }
};

Adapter Inspect(VkInstance instance,VkPhysicalDevice physical)
{
  Adapter a;
  a.physical=physical;
  vkGetPhysicalDeviceProperties(physical,&a.properties);
  uint32_t n=0;
  vkEnumerateDeviceExtensionProperties(physical,nullptr,&n,nullptr);
  a.extensions.resize(n);
  vkEnumerateDeviceExtensionProperties(physical,nullptr,&n,a.extensions.data());
  vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,nullptr);
  a.families.resize(n);
  vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,a.families.data());
  for (uint32_t i=0;i<n && a.family==UINT32_MAX;++i) {
    constexpr VkQueueFlags both=VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT;
    if ((a.families[i].queueFlags&both)==both && SDL_Vulkan_GetPresentationSupport(instance,physical,i)) a.family=i;
  }
  if (a.properties.apiVersion<VK_API_VERSION_1_3) {a.missing="Vulkan 1.3";return a;}

  VkPhysicalDeviceAccelerationStructureFeaturesKHR structures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
  VkPhysicalDeviceRayQueryFeaturesKHR rays{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
  const bool traces=HasExtension(a.extensions,VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) &&
                    HasExtension(a.extensions,VK_KHR_RAY_QUERY_EXTENSION_NAME);
  VkPhysicalDeviceFeatures2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&a.features12};
  a.features12.pNext=&a.features13;
  if (traces) {
    a.features13.pNext=&structures;
    structures.pNext=&rays;
  }
  vkGetPhysicalDeviceFeatures2(physical,&all);
  a.features=all.features;
  a.features12.pNext=a.features13.pNext=nullptr;
  a.rayQuery=traces && structures.accelerationStructure && rays.rayQuery;

  const auto need=[&](bool have,const char* name) {
    if (!have) a.missing+=(a.missing.empty() ? "" : ", ")+std::string(name);
  };
  need(a.family!=UINT32_MAX,"a graphics queue that can present");
  need(HasExtension(a.extensions,VK_KHR_SWAPCHAIN_EXTENSION_NAME),"swapchain");
  need(a.features12.timelineSemaphore,"timelineSemaphore");
  need(a.features13.dynamicRendering,"dynamicRendering");
  need(a.features13.synchronization2,"synchronization2");
  // The GPU culled passes. SDL's backend needs the same two.
  need(a.features.multiDrawIndirect,"multiDrawIndirect");
  need(a.features.drawIndirectFirstInstance,"drawIndirectFirstInstance");
  return a;
}

std::vector<Adapter> Adapters(VkInstance instance)
{
  uint32_t n=0;
  vkEnumeratePhysicalDevices(instance,&n,nullptr);
  std::vector<VkPhysicalDevice> devices(n);
  vkEnumeratePhysicalDevices(instance,&n,devices.data());
  std::vector<Adapter> out;
  for (auto x:devices) out.push_back(Inspect(instance,x));
  return out;
}

bool LoadLoader()
{
  if (!SDL_Vulkan_LoadLibrary(nullptr)) return false;
  volkInitializeCustom(reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr()));
  return true;
}

std::filesystem::path CachePath()
{
  char* folder=SDL_GetPrefPath("CarverEngine","CarverEngine");
  if (!folder) return {};
  auto path=std::filesystem::path(reinterpret_cast<const char8_t*>(folder))/"vulkan_pipelines_preview.bin";
  SDL_free(folder);
  return path;
}

// Drivers should reject another GPU's or driver's cache themselves. Not all do.
bool CacheMatches(const VkPhysicalDeviceProperties& p,const std::vector<char>& bytes)
{
  VkPipelineCacheHeaderVersionOne header{};
  if (bytes.size()<sizeof(header)) return false;
  std::memcpy(&header,bytes.data(),sizeof(header));
  return header.headerVersion==VK_PIPELINE_CACHE_HEADER_VERSION_ONE && header.vendorID==p.vendorID &&
         header.deviceID==p.deviceID && !std::memcmp(header.pipelineCacheUUID,p.pipelineCacheUUID,VK_UUID_SIZE);
}

void LoadCache(SDL_GPUDevice& d)
{
  // A cache only ever gains entries, also for shaders that have changed since,
  // and the driver keeps all of it in memory. Every pipeline together takes
  // about 8 MiB. Far beyond that, start again with the ones still in use.
  constexpr uintmax_t limit=32ull<<20;
  const auto path=CachePath();
  std::error_code error;
  std::vector<char> bytes;
  if (const auto size=std::filesystem::file_size(path,error);!error && size<=limit) {
    std::ifstream file(path,std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(file),{});
  }
  if (!CacheMatches(d.properties,bytes)) bytes.clear();
  VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  info.initialDataSize=bytes.size();
  info.pInitialData=bytes.data();
  if (vkCreatePipelineCache(d.device,&info,nullptr,&d.cache)!=VK_SUCCESS) d.cache=VK_NULL_HANDLE;
}

void SaveCache(SDL_GPUDevice& d)
{
  size_t size=0;
  if (!d.cache || vkGetPipelineCacheData(d.device,d.cache,&size,nullptr)!=VK_SUCCESS || !size) return;
  std::vector<char> bytes(size);
  if (vkGetPipelineCacheData(d.device,d.cache,&size,bytes.data())!=VK_SUCCESS) return;
  const auto path=CachePath();
  if (path.empty()) return;
  // Replace whole files only: a second instance may be reading.
  auto part=path;
  part+=".tmp";
  {
    std::ofstream file(part,std::ios::binary|std::ios::trunc);
    if (!file.write(bytes.data(),std::streamsize(size))) return;
  }
  std::error_code error;
  std::filesystem::rename(part,path,error);
  if (error) std::filesystem::remove(part,error);
}

// The first start with new shaders compiles for a long time. What is finished is kept on the way, so a start that ends
// early does not begin again from nothing.
void KeepFinished(SDL_GPUDevice& d,const char* name,std::chrono::steady_clock::time_point began)
{
  using namespace std::chrono;
  const auto took=steady_clock::now()-began;
  if (took<20ms) return; // it was in the cache
  if (took>1s) SDL_Log("The graphics driver compiled %s in %.1f s",name,duration<double>(took).count());
  std::unique_lock lock(d.cacheLock,std::defer_lock);
  // Long work is always kept, short work every two seconds.
  if (took>500ms) lock.lock();
  else if (!lock.try_lock() || steady_clock::now()-d.cacheSaved<2s) return;
  SaveCache(d);
  d.cacheSaved=steady_clock::now();
}

const CarverGpuTimingApi& TimingApi();

void SDLCALL DestroyDevice(SDL_GPUDevice* d)
{
  if (!d) return;
  if (d->device) {
    vkDeviceWaitIdle(d->device);
    Collect(*d);
    // Whatever was acquired and never submitted cannot run any more.
    for (auto& grave:d->graves) grave.destroy();
    d->graves.clear();
    for (auto& c:d->commands) {
      for (auto pool:c->pools) vkDestroyDescriptorPool(d->device,pool,nullptr);
      for (auto& chunk:c->chunks) vmaDestroyBuffer(d->allocator,chunk.buffer,chunk.memory);
      vkDestroyCommandPool(d->device,c->pool,nullptr);
    }
    for (auto& [key,layout]:d->layouts) vkDestroyPipelineLayout(d->device,layout,nullptr);
    for (auto& [key,layout]:d->setLayouts) vkDestroyDescriptorSetLayout(d->device,layout,nullptr);
    if (d->tablePool) vkDestroyDescriptorPool(d->device,d->tablePool,nullptr);
    if (d->tableLayout) vkDestroyDescriptorSetLayout(d->device,d->tableLayout,nullptr);
    SaveCache(*d);
    if (d->cache) vkDestroyPipelineCache(d->device,d->cache,nullptr);
    if (d->timeline) vkDestroySemaphore(d->device,d->timeline,nullptr);
    if (d->allocator) vmaDestroyAllocator(d->allocator);
    vkDestroyDevice(d->device,nullptr);
  }
  if (d->messenger) {
    vkDestroyDebugUtilsMessengerEXT(d->instance,d->messenger,nullptr);
    SDL_Log("Vulkan validation: %u errors, %u warnings",d->errors,d->warnings);
  }
  if (d->instance) vkDestroyInstance(d->instance,nullptr);
  if (d->loader) SDL_Vulkan_UnloadLibrary();
  if (d->props) SDL_DestroyProperties(d->props);
  delete d;
}

bool pretendNoGpu=false; // PretendNoGpu

bool Start(SDL_GPUDevice& d)
{
  if (!LoadLoader()) return false;
  d.loader=true;
  d.instance=NewInstance(d.debug,&d);
  if (!d.instance) return false;

  auto adapters=Adapters(d.instance);
  if (pretendNoGpu) adapters.clear();
  const Adapter* best=nullptr;
  for (auto& a:adapters) if (a.missing.empty() && (!best || a.Rank()>best->Rank())) best=&a;
  if (!best) {
    std::string why;
    for (auto& a:adapters) why+=std::string(why.empty() ? "" : "; ")+a.properties.deviceName+" lacks "+a.missing;
    if (pretendNoGpu) why="Every GPU is left out for a test (--carver-debug novulkan)";
    return SDL_SetError("No GPU can run the Vulkan backend. %s",why.c_str());
  }
  d.physical=best->physical;
  d.properties=best->properties;
  d.family=best->family;
  d.timestampBits=best->families[d.family].timestampValidBits;

  // Optional here means SDL's backend also carries on without it.
  VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  auto& f=features.features;
  f.multiDrawIndirect=f.drawIndirectFirstInstance=VK_TRUE;
  f.samplerAnisotropy=best->features.samplerAnisotropy;
  f.depthClamp=best->features.depthClamp;
  f.fillModeNonSolid=best->features.fillModeNonSolid;
  f.independentBlend=best->features.independentBlend;
  f.textureCompressionBC=best->features.textureCompressionBC;
  f.fragmentStoresAndAtomics=best->features.fragmentStoresAndAtomics;
  f.vertexPipelineStoresAndAtomics=best->features.vertexPipelineStoresAndAtomics;
  f.shaderStorageImageWriteWithoutFormat=best->features.shaderStorageImageWriteWithoutFormat;
  f.shaderStorageImageReadWithoutFormat=best->features.shaderStorageImageReadWithoutFormat;
  f.shaderStorageImageExtendedFormats=best->features.shaderStorageImageExtendedFormats;
  VkPhysicalDeviceVulkan12Features features12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  features12.timelineSemaphore=VK_TRUE;
  features12.drawIndirectCount=best->features12.drawIndirectCount;
  d.drawCounts=best->features12.drawIndirectCount;
  const auto& have=best->features12;
  const bool table=have.runtimeDescriptorArray && have.shaderSampledImageArrayNonUniformIndexing &&
    have.descriptorBindingSampledImageUpdateAfterBind && have.descriptorBindingPartiallyBound &&
    have.descriptorBindingUpdateUnusedWhilePending && best->properties.limits.maxBoundDescriptorSets>=5;
  features12.runtimeDescriptorArray=features12.shaderSampledImageArrayNonUniformIndexing=
    features12.descriptorBindingSampledImageUpdateAfterBind=features12.descriptorBindingPartiallyBound=
    features12.descriptorBindingUpdateUnusedWhilePending=table;
  VkPhysicalDeviceVulkan13Features features13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  features13.dynamicRendering=features13.synchronization2=VK_TRUE;
  features13.shaderDemoteToHelperInvocation=best->features13.shaderDemoteToHelperInvocation;
  features13.maintenance4=best->features13.maintenance4;
  features.pNext=&features12;
  features12.pNext=&features13;

  const float priority=1;
  VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queue.queueFamilyIndex=d.family;
  queue.queueCount=1;
  queue.pQueuePriorities=&priority;
  const char* extensions[]={VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&features};
  info.queueCreateInfoCount=1;
  info.pQueueCreateInfos=&queue;
  info.enabledExtensionCount=1;
  info.ppEnabledExtensionNames=extensions;
  if (!Check(vkCreateDevice(d.physical,&info,nullptr,&d.device),"device")) return false;
  volkLoadDevice(d.device);
  vkGetDeviceQueue(d.device,d.family,0,&d.queue);

  VmaAllocatorCreateInfo allocator{};
  allocator.flags=VMA_ALLOCATOR_CREATE_EXTERNALLY_SYNCHRONIZED_BIT;
  allocator.vulkanApiVersion=VK_API_VERSION_1_3;
  allocator.instance=d.instance;
  allocator.physicalDevice=d.physical;
  allocator.device=d.device;
  // The default 256 MiB blocks would trip MemoryBudget's growth limit for a few small buffers.
  allocator.preferredLargeHeapBlockSize=16ull*1024*1024;
  VmaVulkanFunctions functions{};
  if (!Check(vmaImportVulkanFunctionsFromVolk(&allocator,&functions),"allocator functions")) return false;
  allocator.pVulkanFunctions=&functions;
  if (!Check(vmaCreateAllocator(&allocator,&d.allocator),"allocator")) return false;

  VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
  type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
  VkSemaphoreCreateInfo timeline{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&type};
  if (!Check(vkCreateSemaphore(d.device,&timeline,nullptr,&d.timeline),"timeline semaphore")) return false;
  LoadCache(d);
  if (table) MakeTable(d);

  d.props=SDL_CreateProperties();
  SDL_SetStringProperty(d.props,SDL_PROP_GPU_DEVICE_NAME_STRING,d.properties.deviceName);
  SDL_SetPointerProperty(d.props,CARVER_GPU_TIMING_API_V1,const_cast<CarverGpuTimingApi*>(&TimingApi()));
  return true;
}

SDL_GPUDevice* SDLCALL CreateDevice(SDL_GPUShaderFormat formats,bool debug,const char*)
{
  if (!(formats&SDL_GPU_SHADERFORMAT_SPIRV)) {SDL_SetError("The Vulkan backend needs SPIR-V shaders");return nullptr;}
  auto* d=new SDL_GPUDevice;
  d->debug=debug;
  if (Start(*d)) return d;
  const std::string error=SDL_GetError();
  DestroyDevice(d);
  SDL_SetError("%s",error.c_str());
  return nullptr;
}

const char* SDLCALL DeviceDriver(SDL_GPUDevice*) { return "vulkan"; }
SDL_GPUShaderFormat SDLCALL ShaderFormats(SDL_GPUDevice*) { return SDL_GPU_SHADERFORMAT_SPIRV; }
SDL_PropertiesID SDLCALL DeviceProperties(SDL_GPUDevice* d) { return d->props; }

// ---------------------------------------------------------------------------
// Objects

SDL_GPUBuffer* SDLCALL CreateBuffer(SDL_GPUDevice* d,const SDL_GPUBufferCreateInfo* info)
{
  VkBufferUsageFlags usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if (info->usage&SDL_GPU_BUFFERUSAGE_VERTEX) usage|=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  if (info->usage&SDL_GPU_BUFFERUSAGE_INDEX) usage|=VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
  if (info->usage&SDL_GPU_BUFFERUSAGE_INDIRECT) usage|=VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
  if (info->usage&(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ|
                   SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE)) usage|=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  VmaAllocationCreateInfo memory{};
  memory.usage=VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  return NewBuffer<SDL_GPUBuffer>(*d,info->size,usage,memory);
}

SDL_GPUTransferBuffer* SDLCALL CreateTransferBuffer(SDL_GPUDevice* d,const SDL_GPUTransferBufferCreateInfo* info)
{
  const bool upload=info->usage==SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  VmaAllocationCreateInfo memory{};
  memory.usage=VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
  memory.flags=VMA_ALLOCATION_CREATE_MAPPED_BIT|(upload ? VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT :
                                                          VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
  // Loading makes large ones for a single copy. In shared memory one small lasting
  // buffer beside them would keep all of it. On its own it is returned at once.
  if (info->size>=1024*1024) memory.flags|=VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
  return NewBuffer<SDL_GPUTransferBuffer>(*d,info->size,
      upload ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT : VK_BUFFER_USAGE_TRANSFER_DST_BIT,memory);
}

void SDLCALL ReleaseBuffer(SDL_GPUDevice* d,SDL_GPUBuffer* b) { if (b) {DeleteBuffer(d,*b);delete b;} }
void SDLCALL ReleaseTransferBuffer(SDL_GPUDevice* d,SDL_GPUTransferBuffer* b) { if (b) {DeleteBuffer(d,*b);delete b;} }

void* SDLCALL MapTransferBuffer(SDL_GPUDevice* d,SDL_GPUTransferBuffer* b,bool cycle)
{
  if (cycle && !Cycle(*d,*b)) return nullptr;
  vmaInvalidateAllocation(d->allocator,b->active->memory,0,VK_WHOLE_SIZE);
  return b->active->mapped;
}

void SDLCALL UnmapTransferBuffer(SDL_GPUDevice* d,SDL_GPUTransferBuffer* b)
{
  vmaFlushAllocation(d->allocator,b->active->memory,0,VK_WHOLE_SIZE);
}

VkImageUsageFlags ImageUsage(SDL_GPUTextureUsageFlags usage)
{
  VkImageUsageFlags out=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  if (usage&SDL_GPU_TEXTUREUSAGE_SAMPLER) out|=VK_IMAGE_USAGE_SAMPLED_BIT;
  if (usage&SDL_GPU_TEXTUREUSAGE_COLOR_TARGET) out|=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if (usage&SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) out|=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
  if (usage&(SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE))
    out|=VK_IMAGE_USAGE_STORAGE_BIT;
  return out;
}

// Attachments of single slices need the compatible flag on volumes.
VkImageCreateFlags ImageFlags(SDL_GPUTextureType type,SDL_GPUTextureUsageFlags usage)
{
  if (type==SDL_GPU_TEXTURETYPE_CUBE || type==SDL_GPU_TEXTURETYPE_CUBE_ARRAY) return VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
  return type==SDL_GPU_TEXTURETYPE_3D && usage&SDL_GPU_TEXTUREUSAGE_COLOR_TARGET ? VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT : 0;
}

bool SDLCALL TextureSupportsFormat(SDL_GPUDevice* d,SDL_GPUTextureFormat format,SDL_GPUTextureType type,SDL_GPUTextureUsageFlags usage)
{
  if (size_t(format)>=std::size(textureFormats)) return false;
  VkImageFormatProperties properties;
  return vkGetPhysicalDeviceImageFormatProperties(d->physical,textureFormats[format],
      type==SDL_GPU_TEXTURETYPE_3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,VK_IMAGE_TILING_OPTIMAL,
      ImageUsage(usage),ImageFlags(type,usage),&properties)==VK_SUCCESS;
}

SDL_GPUTexture* SDLCALL CreateTexture(SDL_GPUDevice* d,const SDL_GPUTextureCreateInfo* info)
{
  constexpr auto unsupported=SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ|SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ;
  if (size_t(info->format)>=std::size(textureFormats) || info->usage&unsupported || info->sample_count!=SDL_GPU_SAMPLECOUNT_1) {
    SDL_SetError("Texture format, read-only storage or multisampling not supported by the Vulkan backend");
    return nullptr;
  }
  auto t=std::make_unique<SDL_GPUTexture>();
  t->volume=info->type==SDL_GPU_TEXTURETYPE_3D;
  t->format=textureFormats[info->format];
  t->width=info->width;
  t->height=info->height;
  (t->volume ? t->depth : t->layers)=info->layer_count_or_depth;
  t->levels=info->num_levels;
  switch (info->format) {
    case SDL_GPU_TEXTUREFORMAT_D16_UNORM: case SDL_GPU_TEXTUREFORMAT_D24_UNORM: case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
      t->aspect=VK_IMAGE_ASPECT_DEPTH_BIT;break;
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT: case SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT:
      t->aspect=VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT;break;
    default: break;
  }
  t->home=info->usage&SDL_GPU_TEXTUREUSAGE_SAMPLER ? sampledUse : info->usage&SDL_GPU_TEXTUREUSAGE_COLOR_TARGET ? colorUse :
          info->usage&SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET ? depthUse : storageUse;

  VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  image.flags=ImageFlags(info->type,info->usage);
  image.imageType=t->volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
  image.format=t->format;
  image.extent={t->width,t->height,t->depth};
  image.mipLevels=t->levels;
  image.arrayLayers=t->layers;
  image.samples=VK_SAMPLE_COUNT_1_BIT;
  image.usage=ImageUsage(info->usage);
  VmaAllocationCreateInfo memory{};
  memory.usage=VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  // Targets are resized as a group. Giving them their own memory returns it at once.
  if (info->usage&(SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
    memory.flags=VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
  if (!Check(vmaCreateImage(d->allocator,&image,&memory,&t->image,&t->memory,nullptr),"texture allocation")) return nullptr;
  if (info->usage&SDL_GPU_TEXTUREUSAGE_SAMPLER) {
    const auto type=info->type==SDL_GPU_TEXTURETYPE_3D ? VK_IMAGE_VIEW_TYPE_3D :
                    info->type==SDL_GPU_TEXTURETYPE_CUBE ? VK_IMAGE_VIEW_TYPE_CUBE :
                    info->type==SDL_GPU_TEXTURETYPE_CUBE_ARRAY ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY :
                    info->type==SDL_GPU_TEXTURETYPE_2D_ARRAY ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    t->sampled=NewView(*d,*t,type,t->aspect&~VK_IMAGE_ASPECT_STENCIL_BIT,0,t->levels,0,t->layers);
    if (!t->sampled) {vmaDestroyImage(d->allocator,t->image,t->memory);return nullptr;}
  }
  d->newTextures.push_back({t->image,t->aspect,t->home});
  return t.release();
}

void SDLCALL ReleaseTexture(SDL_GPUDevice* d,SDL_GPUTexture* t)
{
  if (!t) return;
  Bury(*d,[d,t] {
    std::erase_if(d->newTextures,[&](auto& x){return x.image==t->image;});
    DestroyViews(*d,*t);
    vmaDestroyImage(d->allocator,t->image,t->memory);
    delete t;
  });
}

bool SDLCALL HasTextureTable(SDL_GPUDevice* d) { return d->table!=VK_NULL_HANDLE; }

void SDLCALL SetTableTexture(SDL_GPUDevice* d,Uint32 slot,SDL_GPUTexture* t)
{
  if (!d->table || !t || !t->sampled || slot>=tableSize) return;
  const VkDescriptorImageInfo image{VK_NULL_HANDLE,t->sampled,t->home.layout};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet=d->table;
  write.dstArrayElement=slot;
  write.descriptorCount=1;
  write.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
  write.pImageInfo=&image;
  vkUpdateDescriptorSets(d->device,1,&write,0,nullptr);
}

SDL_GPUSampler* SDLCALL CreateSampler(SDL_GPUDevice* d,const SDL_GPUSamplerCreateInfo* info)
{
  VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  s.magFilter=info->mag_filter==SDL_GPU_FILTER_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  s.minFilter=info->min_filter==SDL_GPU_FILTER_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  s.mipmapMode=info->mipmap_mode==SDL_GPU_SAMPLERMIPMAPMODE_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
  s.addressModeU=addressModes[info->address_mode_u];
  s.addressModeV=addressModes[info->address_mode_v];
  s.addressModeW=addressModes[info->address_mode_w];
  s.mipLodBias=info->mip_lod_bias;
  s.anisotropyEnable=info->enable_anisotropy;
  s.maxAnisotropy=info->max_anisotropy;
  s.compareEnable=info->enable_compare;
  s.compareOp=compareOps[info->compare_op];
  s.minLod=info->min_lod;
  s.maxLod=info->max_lod;
  VkSampler sampler=VK_NULL_HANDLE;
  if (!Check(vkCreateSampler(d->device,&s,nullptr,&sampler),"sampler")) return nullptr;
  return new SDL_GPUSampler{sampler};
}

void SDLCALL ReleaseSampler(SDL_GPUDevice* d,SDL_GPUSampler* s)
{
  if (s) Bury(*d,[d,s]{vkDestroySampler(d->device,s->sampler,nullptr);delete s;});
}

VkShaderModule Module(SDL_GPUDevice& d,const Uint8* code,size_t bytes)
{
  // The caller's bytes need not be aligned for 32-bit words.
  std::vector<uint32_t> words(bytes/4);
  std::memcpy(words.data(),code,words.size()*4);
  VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  info.codeSize=words.size()*4;
  info.pCode=words.data();
  VkShaderModule module=VK_NULL_HANDLE;
  Check(vkCreateShaderModule(d.device,&info,nullptr,&module),"shader module");
  return module;
}

SDL_GPUShader* SDLCALL CreateShader(SDL_GPUDevice* d,const SDL_GPUShaderCreateInfo* info)
{
  if (info->num_samplers>maxSamplers || info->num_storage_buffers>maxStorage || info->num_uniform_buffers>maxUniforms ||
      info->num_storage_textures) {
    SDL_SetError("Shader bindings exceed the Vulkan backend's limits");
    return nullptr;
  }
  const auto module=Module(*d,info->code,info->code_size);
  if (!module) return nullptr;
  LayoutKey key;
  key.stages=info->stage==SDL_GPU_SHADERSTAGE_VERTEX ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
  key.samplers=info->num_samplers;
  key.reads=info->num_storage_buffers;
  key.uniforms=info->num_uniform_buffers;
  key.table=info->props && SDL_GetBooleanProperty(info->props,textureTableProperty,false);
  if (key.table && !d->table) {
    vkDestroyShaderModule(d->device,module,nullptr);
    SDL_SetError("This GPU has no texture table");
    return nullptr;
  }
  return new SDL_GPUShader{module,info->entrypoint,key,SDL_GetStringProperty(info->props,SDL_PROP_GPU_SHADER_CREATE_NAME_STRING,"")};
}

// Pipelines copy what they need, so nothing refers to a module afterwards.
void SDLCALL ReleaseShader(SDL_GPUDevice* d,SDL_GPUShader* s)
{
  if (!s) return;
  vkDestroyShaderModule(d->device,s->module,nullptr);
  delete s;
}

LayoutKey UniformsOf(const LayoutKey& k) { return {k.stages,0,0,0,0,k.uniforms}; }
LayoutKey ResourcesOf(const LayoutKey& k) { return {k.stages,k.samplers,k.reads,0,0,0}; }
LayoutKey OutputsOf(const LayoutKey& k) { return {k.stages,0,0,k.writeTextures,k.writeBuffers,0}; }

SDL_GPUGraphicsPipeline* SDLCALL CreateGraphicsPipeline(SDL_GPUDevice* d,const SDL_GPUGraphicsPipelineCreateInfo* info)
{
  const auto& targets=info->target_info;
  const auto& ds=info->depth_stencil_state;
  if (ds.enable_stencil_test || info->multisample_state.sample_count!=SDL_GPU_SAMPLECOUNT_1 || targets.num_color_targets>maxTargets) {
    SDL_SetError("Stencil and multisampling are not supported by the Vulkan backend");
    return nullptr;
  }
  auto p=std::make_unique<SDL_GPUGraphicsPipeline>();
  p->stages={info->vertex_shader->resources,info->fragment_shader->resources};
  for (uint32_t i=0;i<2;++i) {
    p->sets[i*2]=SetLayout(*d,ResourcesOf(p->stages[i]));
    p->sets[i*2+1]=SetLayout(*d,UniformsOf(p->stages[i]));
  }
  if (p->stages[1].table) p->sets[4]=d->tableLayout;
  p->layout=PipelineLayout(*d,p->sets,p->sets[4] ? 5 : 4);

  VkPipelineShaderStageCreateInfo stages[2]{};
  const SDL_GPUShader* shaders[]={info->vertex_shader,info->fragment_shader};
  for (uint32_t i=0;i<2;++i) {
    stages[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[i].stage=i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
    stages[i].module=shaders[i]->module;
    stages[i].pName=shaders[i]->entry.c_str();
  }

  const auto& input=info->vertex_input_state;
  std::vector<VkVertexInputBindingDescription> bindings;
  for (uint32_t i=0;i<input.num_vertex_buffers;++i) {
    const auto& b=input.vertex_buffer_descriptions[i];
    bindings.push_back({b.slot,b.pitch,b.input_rate==SDL_GPU_VERTEXINPUTRATE_INSTANCE ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX});
  }
  std::vector<VkVertexInputAttributeDescription> attributes;
  for (uint32_t i=0;i<input.num_vertex_attributes;++i) {
    const auto& a=input.vertex_attributes[i];
    attributes.push_back({a.location,a.buffer_slot,vertexFormats[a.format],a.offset});
  }
  VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vertex.vertexBindingDescriptionCount=uint32_t(bindings.size());
  vertex.pVertexBindingDescriptions=bindings.data();
  vertex.vertexAttributeDescriptionCount=uint32_t(attributes.size());
  vertex.pVertexAttributeDescriptions=attributes.data();

  VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology=topologies[info->primitive_type];
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount=viewport.scissorCount=1;

  const auto& r=info->rasterizer_state;
  VkPhysicalDeviceFeatures features{};
  vkGetPhysicalDeviceFeatures(d->physical,&features);
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.depthClampEnable=!r.enable_depth_clip && features.depthClamp;
  raster.polygonMode=r.fill_mode==SDL_GPU_FILLMODE_LINE && features.fillModeNonSolid ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
  raster.cullMode=cullModes[r.cull_mode];
  raster.frontFace=r.front_face==SDL_GPU_FRONTFACE_CLOCKWISE ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
  raster.depthBiasEnable=r.enable_depth_bias;
  raster.depthBiasConstantFactor=r.depth_bias_constant_factor;
  raster.depthBiasClamp=r.depth_bias_clamp;
  raster.depthBiasSlopeFactor=r.depth_bias_slope_factor;
  raster.lineWidth=1;

  VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
  samples.alphaToCoverageEnable=info->multisample_state.enable_alpha_to_coverage;
  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthTestEnable=ds.enable_depth_test;
  depth.depthWriteEnable=ds.enable_depth_write;
  depth.depthCompareOp=compareOps[ds.compare_op];

  VkPipelineColorBlendAttachmentState blends[maxTargets]{};
  VkFormat formats[maxTargets]{};
  for (uint32_t i=0;i<targets.num_color_targets;++i) {
    const auto& b=targets.color_target_descriptions[i].blend_state;
    formats[i]=textureFormats[targets.color_target_descriptions[i].format];
    blends[i]={b.enable_blend,blendFactors[b.src_color_blendfactor],blendFactors[b.dst_color_blendfactor],blendOps[b.color_blend_op],
               blendFactors[b.src_alpha_blendfactor],blendFactors[b.dst_alpha_blendfactor],blendOps[b.alpha_blend_op],
               b.enable_color_write_mask ? VkColorComponentFlags(b.color_write_mask) : 0xFu};
  }
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount=targets.num_color_targets;
  blend.pAttachments=blends;
  std::fill_n(blend.blendConstants,4,1.f);
  const VkDynamicState states[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount=uint32_t(std::size(states));
  dynamic.pDynamicStates=states;

  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount=targets.num_color_targets;
  rendering.pColorAttachmentFormats=formats;
  if (targets.has_depth_stencil_target) rendering.depthAttachmentFormat=textureFormats[targets.depth_stencil_format];

  VkGraphicsPipelineCreateInfo create{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,&rendering};
  create.stageCount=2;
  create.pStages=stages;
  create.pVertexInputState=&vertex;
  create.pInputAssemblyState=&assembly;
  create.pViewportState=&viewport;
  create.pRasterizationState=&raster;
  create.pMultisampleState=&samples;
  create.pDepthStencilState=&depth;
  create.pColorBlendState=&blend;
  create.pDynamicState=&dynamic;
  create.layout=p->layout;
  const auto began=std::chrono::steady_clock::now();
  if (SDL_getenv("CARVER_SHADER_LOG")) SDL_Log("begin %s",(info->fragment_shader?info->fragment_shader:info->vertex_shader)->name.c_str());
  if (!p->layout || !Check(vkCreateGraphicsPipelines(d->device,d->cache,1,&create,nullptr,&p->pipeline),"graphics pipeline")) return nullptr;
  KeepFinished(*d,(info->fragment_shader?info->fragment_shader:info->vertex_shader)->name.c_str(),began);
  return p.release();
}

SDL_GPUComputePipeline* SDLCALL CreateComputePipeline(SDL_GPUDevice* d,const SDL_GPUComputePipelineCreateInfo* info)
{
  if (info->num_samplers>maxSamplers || info->num_readonly_storage_buffers>maxStorage || info->num_uniform_buffers>maxUniforms ||
      info->num_readonly_storage_textures || info->num_readwrite_storage_textures>maxStorage || info->num_readwrite_storage_buffers>maxStorage) {
    SDL_SetError("Compute bindings exceed the Vulkan backend's limits");
    return nullptr;
  }
  auto p=std::make_unique<SDL_GPUComputePipeline>();
  p->stages[0]={VK_SHADER_STAGE_COMPUTE_BIT,info->num_samplers,info->num_readonly_storage_buffers,
                info->num_readwrite_storage_textures,info->num_readwrite_storage_buffers,info->num_uniform_buffers};
  p->sets[0]=SetLayout(*d,ResourcesOf(p->stages[0]));
  p->sets[1]=SetLayout(*d,OutputsOf(p->stages[0]));
  p->sets[2]=SetLayout(*d,UniformsOf(p->stages[0]));
  p->layout=PipelineLayout(*d,p->sets,3);
  const auto module=Module(*d,info->code,info->code_size);
  if (!module || !p->layout) return nullptr;
  VkComputePipelineCreateInfo create{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
  create.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  create.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
  create.stage.module=module;
  create.stage.pName=info->entrypoint;
  create.layout=p->layout;
  const auto began=std::chrono::steady_clock::now();
  const bool ok=Check(vkCreateComputePipelines(d->device,d->cache,1,&create,nullptr,&p->pipeline),"compute pipeline");
  if (ok) KeepFinished(*d,SDL_GetStringProperty(info->props,SDL_PROP_GPU_COMPUTEPIPELINE_CREATE_NAME_STRING,"a compute shader"),began);
  vkDestroyShaderModule(d->device,module,nullptr);
  return ok ? p.release() : nullptr;
}

template<class T> void SDLCALL ReleasePipeline(SDL_GPUDevice* d,T* p)
{
  if (p) Bury(*d,[d,p]{vkDestroyPipeline(d->device,p->pipeline,nullptr);delete p;});
}

// ---------------------------------------------------------------------------
// Command buffers

SDL_GPUCommandBuffer* SDLCALL AcquireCommandBuffer(SDL_GPUDevice* d)
{
  Collect(*d);
  if (d->idle.empty()) {
    auto c=std::make_unique<SDL_GPUCommandBuffer>();
    c->device=d;
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags=VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pool.queueFamilyIndex=d->family;
    if (!Check(vkCreateCommandPool(d->device,&pool,nullptr,&c->pool),"command pool")) return nullptr;
    VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    info.commandPool=c->pool;
    info.commandBufferCount=2;
    VkCommandBuffer both[2]{};
    if (!Check(vkAllocateCommandBuffers(d->device,&info,both),"command buffers")) {
      vkDestroyCommandPool(d->device,c->pool,nullptr);
      return nullptr;
    }
    c->cmd=both[0];
    c->prelude=both[1];
    d->idle.push_back(c.get());
    d->commands.push_back(std::move(c));
  }
  auto* c=d->idle.back();
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (!Check(vkBeginCommandBuffer(c->cmd,&begin),"command buffer")) return nullptr;
  d->idle.pop_back();
  c->serial=++d->serial;
  d->active.insert(c->serial);
  c->value=0;
  c->image=-1;
  c->lost=false;
  c->graphics=c->compute=nullptr;
  c->barriers.clear();
  c->open.clear();
  c->stages={};
  ResetBindings(*c,0,2);
  return c;
}

bool SDLCALL CancelCommandBuffer(SDL_GPUCommandBuffer* c)
{
  auto& d=*c->device;
  if (c->image>=0) return SDL_SetError("A command buffer that acquired a swapchain texture must be submitted");
  vkEndCommandBuffer(c->cmd);
  Recycle(d,c);
  return true;
}

// Moves textures created since the last submission from undefined to home.
bool RecordPrelude(SDL_GPUDevice& d,SDL_GPUCommandBuffer& c)
{
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (!Check(vkBeginCommandBuffer(c.prelude,&begin),"command buffer")) return false;
  std::vector<VkImageMemoryBarrier2> barriers;
  for (auto& t:d.newTextures) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.dstStageMask=t.home.stages;
    b.dstAccessMask=t.home.reads|t.home.writes;
    b.newLayout=t.home.layout;
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    b.image=t.image;
    b.subresourceRange={t.aspect,0,VK_REMAINING_MIP_LEVELS,0,VK_REMAINING_ARRAY_LAYERS};
    barriers.push_back(b);
  }
  VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  info.imageMemoryBarrierCount=uint32_t(barriers.size());
  info.pImageMemoryBarriers=barriers.data();
  vkCmdPipelineBarrier2(c.prelude,&info);
  return Check(vkEndCommandBuffer(c.prelude),"command buffer");
}

bool SDLCALL Submit(SDL_GPUCommandBuffer* c)
{
  auto& d=*c->device;
  auto& chain=d.swapchain;
  if (c->image>=0 && chain.images[c->image]->fresh) {
    // Acquired but never drawn. Presentation still needs its layout.
    auto& t=*chain.images[c->image];
    Leave(*c,t,0,0,presentUse);
    Flush(*c);
  }
  bool ok=Check(vkEndCommandBuffer(c->cmd),"command recording");
  if (c->lost) {
    SDL_Log("Vulkan: frame dropped, recording failed: %s",SDL_GetError());
    ok=false;
  }
  VkCommandBufferSubmitInfo buffers[2]{};
  uint32_t count=0;
  const auto add=[&](VkCommandBuffer cmd) {
    buffers[count].sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    buffers[count++].commandBuffer=cmd;
  };
  const bool prelude=ok && !d.newTextures.empty();
  if (prelude) {
    ok=RecordPrelude(d,*c);
    if (ok) add(c->prelude);
  }
  if (ok) add(c->cmd);
  // Without an acquired image a failed buffer can simply be dropped. With one,
  // submit nothing but its semaphores so the swapchain keeps working.
  if (!ok && c->image<0) {
    Recycle(d,c);
    return false;
  }
  const auto value=d.submitted+1;
  VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO},signals[2]{};
  signals[0].sType=signals[1].sType=VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  signals[0].semaphore=d.timeline;
  signals[0].value=value;
  signals[0].stageMask=VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkSubmitInfo2 info{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  info.commandBufferInfoCount=count;
  info.pCommandBufferInfos=buffers;
  info.signalSemaphoreInfoCount=1;
  info.pSignalSemaphoreInfos=signals;
  if (c->image>=0) {
    wait.semaphore=chain.acquired[c->frame];
    wait.stageMask=swapchainStages;
    info.waitSemaphoreInfoCount=1;
    info.pWaitSemaphoreInfos=&wait;
    signals[1].semaphore=chain.rendered[c->image];
    signals[1].stageMask=VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    info.signalSemaphoreInfoCount=2;
  }
  if (!Check(vkQueueSubmit2(d.queue,1,&info,VK_NULL_HANDLE),"submission")) {
    c->image=-1;
    Recycle(d,c);
    return false;
  }
  if (prelude && ok) d.newTextures.clear();
  d.submitted=c->value=value;
  d.pending.push_back(c);
  if (c->image>=0) {
    chain.submitted[c->frame]=value;
    const uint32_t index=uint32_t(c->image);
    c->image=-1;
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount=1;
    present.pWaitSemaphores=&chain.rendered[index];
    present.swapchainCount=1;
    present.pSwapchains=&chain.handle;
    present.pImageIndices=&index;
    const auto result=vkQueuePresentKHR(d.queue,&present);
    if (result==VK_ERROR_OUT_OF_DATE_KHR || result==VK_SUBOPTIMAL_KHR) chain.stale=true;
    else ok&=Check(result,"presentation");
  }
  return ok;
}

SDL_GPUFence* SDLCALL SubmitWithFence(SDL_GPUCommandBuffer* c)
{
  auto& d=*c->device;
  return Submit(c) ? new SDL_GPUFence{d.submitted} : nullptr;
}

bool SDLCALL WaitIdle(SDL_GPUDevice* d)
{
  if (!Check(vkDeviceWaitIdle(d->device),"waiting for the GPU")) return false;
  Collect(*d);
  return true;
}

bool SDLCALL WaitFences(SDL_GPUDevice* d,bool all,SDL_GPUFence* const* fences,Uint32 count)
{
  if (!count) return true;
  uint64_t value=fences[0]->value;
  for (uint32_t i=1;i<count;++i) value=all ? std::max(value,fences[i]->value) : std::min(value,fences[i]->value);
  return WaitFor(*d,value);
}

void SDLCALL ReleaseFence(SDL_GPUDevice*,SDL_GPUFence* fence) { delete fence; }

// ---------------------------------------------------------------------------
// Uniforms, bindings and draws. A pass handle is its command buffer.

template<class Pass> SDL_GPUCommandBuffer& Of(Pass* pass) { return *reinterpret_cast<SDL_GPUCommandBuffer*>(pass); }

template<int stage> void SDLCALL Push(SDL_GPUCommandBuffer* c,Uint32 slot,const void* data,Uint32 bytes)
{
  PushUniform(*c,c->stages[stage],slot,data,bytes);
}

template<int stage,class Pass> void SDLCALL BindSamplers(Pass* pass,Uint32 first,const SDL_GPUTextureSamplerBinding* bindings,Uint32 count)
{
  auto& c=Of(pass);
  auto& s=c.stages[stage];
  if (first+count>maxSamplers) {c.lost=true;SDL_SetError("Too many samplers");return;}
  for (uint32_t i=0;i<count;++i) {
    auto& slot=s.samplers[first+i];
    const auto* t=bindings[i].texture;
    if (!t || !bindings[i].sampler) {slot={};s.resourcesDirty=true;continue;}
    if (slot.imageView==t->sampled && slot.sampler==bindings[i].sampler->sampler) continue;
    slot={bindings[i].sampler->sampler,t->sampled,t->home.layout};
    s.resourcesDirty=true;
  }
}

template<int stage,class Pass> void SDLCALL BindStorage(Pass* pass,Uint32 first,SDL_GPUBuffer* const* buffers,Uint32 count)
{
  auto& c=Of(pass);
  auto& s=c.stages[stage];
  if (first+count>maxStorage) {c.lost=true;SDL_SetError("Too many storage buffers");return;}
  for (uint32_t i=0;i<count;++i) {
    auto& slot=s.buffers[first+i];
    const auto buffer=buffers[i] ? Touch(c,*buffers[i]) : VK_NULL_HANDLE;
    if (slot.buffer==buffer) continue;
    slot={buffer,0,VK_WHOLE_SIZE};
    s.resourcesDirty=true;
  }
}

void SDLCALL SetViewport(SDL_GPURenderPass* pass,const SDL_GPUViewport* v)
{
  // Flipped, so clip space has y up as in SDL's other backends.
  const VkViewport viewport{v->x,v->y+v->h,v->w,-v->h,v->min_depth,v->max_depth};
  vkCmdSetViewport(Of(pass).cmd,0,1,&viewport);
}

void SDLCALL SetScissor(SDL_GPURenderPass* pass,const SDL_Rect* r)
{
  const VkRect2D scissor{{r->x,r->y},{uint32_t(r->w),uint32_t(r->h)}};
  vkCmdSetScissor(Of(pass).cmd,0,1,&scissor);
}

VkAttachmentLoadOp LoadOp(SDL_GPULoadOp op)
{
  return op==SDL_GPU_LOADOP_LOAD ? VK_ATTACHMENT_LOAD_OP_LOAD : op==SDL_GPU_LOADOP_CLEAR ? VK_ATTACHMENT_LOAD_OP_CLEAR :
                                                                                          VK_ATTACHMENT_LOAD_OP_DONT_CARE;
}

VkAttachmentStoreOp StoreOp(SDL_GPUStoreOp op)
{
  return op==SDL_GPU_STOREOP_STORE ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
}

SDL_GPURenderPass* SDLCALL BeginRenderPass(SDL_GPUCommandBuffer* c,const SDL_GPUColorTargetInfo* colors,Uint32 count,
                                           const SDL_GPUDepthStencilTargetInfo* depth)
{
  auto& d=*c->device;
  if (count>maxTargets) {SDL_SetError("Too many colour targets");return nullptr;}
  VkRenderingAttachmentInfo attachments[maxTargets]{},depthAttachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  VkExtent2D extent{UINT32_MAX,UINT32_MAX};
  const auto fit=[&](const SDL_GPUTexture& t,uint32_t level) {
    extent.width=std::min(extent.width,std::max(t.width>>level,1u));
    extent.height=std::min(extent.height,std::max(t.height>>level,1u));
  };
  for (uint32_t i=0;i<count;++i) fit(*colors[i].texture,colors[i].mip_level);
  if (depth) fit(*depth->texture,depth->mip_level);
  // Old contents may be dropped only if the pass replaces the whole subresource.
  const auto covers=[&](const SDL_GPUTexture& t,uint32_t level,SDL_GPULoadOp op) {
    return op!=SDL_GPU_LOADOP_LOAD && !t.volume &&
           extent.width==std::max(t.width>>level,1u) && extent.height==std::max(t.height>>level,1u);
  };
  c->openUse=colorUse;
  for (uint32_t i=0;i<count;++i) {
    const auto& target=colors[i];
    auto& t=*target.texture;
    auto& a=attachments[i];
    a.sType=VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    a.imageView=TargetView(d,t,target.mip_level,target.layer_or_depth_plane);
    a.imageLayout=colorUse.layout;
    a.loadOp=LoadOp(target.load_op);
    a.storeOp=StoreOp(target.store_op);
    a.clearValue.color={{target.clear_color.r,target.clear_color.g,target.clear_color.b,target.clear_color.a}};
    if (!a.imageView) {c->open.clear();c->barriers.clear();c->lost=true;return nullptr;}
    const auto layer=t.volume ? 0 : target.layer_or_depth_plane;
    Leave(*c,t,target.mip_level,layer,colorUse,covers(t,target.mip_level,target.load_op));
    c->open.push_back({&t,target.mip_level,layer});
  }
  c->depth=nullptr;
  if (depth) {
    auto& t=*depth->texture;
    depthAttachment.imageView=TargetView(d,t,depth->mip_level,depth->layer);
    depthAttachment.imageLayout=depthUse.layout;
    depthAttachment.loadOp=LoadOp(depth->load_op);
    depthAttachment.storeOp=StoreOp(depth->store_op);
    depthAttachment.clearValue.depthStencil={depth->clear_depth,0};
    if (!depthAttachment.imageView) {c->open.clear();c->barriers.clear();c->lost=true;return nullptr;}
    c->depth=&t;
    c->depthLevel=depth->mip_level;
    c->depthLayer=depth->layer;
    // Stencil is never used, so losing it with the discard is fine.
    Leave(*c,t,depth->mip_level,depth->layer,depthUse,covers(t,depth->mip_level,depth->load_op));
  }
  Flush(*c);
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea.extent=extent;
  info.layerCount=1;
  info.colorAttachmentCount=count;
  info.pColorAttachments=attachments;
  info.pDepthAttachment=depth ? &depthAttachment : nullptr;
  vkCmdBeginRendering(c->cmd,&info);

  c->graphics=nullptr;
  ResetBindings(*c,0,1);
  auto* pass=reinterpret_cast<SDL_GPURenderPass*>(c);
  const SDL_GPUViewport viewport{0,0,float(extent.width),float(extent.height),0,1};
  const SDL_Rect scissor{0,0,int(extent.width),int(extent.height)};
  SetViewport(pass,&viewport);
  SetScissor(pass,&scissor);
  return pass;
}

void ReturnOpen(SDL_GPUCommandBuffer& c)
{
  for (auto& s:c.open) Return(c,*s.texture,s.level,s.layer,c.openUse);
  c.open.clear();
}

void SDLCALL EndRenderPass(SDL_GPURenderPass* pass)
{
  auto& c=Of(pass);
  vkCmdEndRendering(c.cmd);
  ReturnOpen(c);
  if (c.depth) Return(c,*c.depth,c.depthLevel,c.depthLayer,depthUse);
  c.depth=nullptr;
  Flush(c);
}

void SDLCALL BindGraphicsPipeline(SDL_GPURenderPass* pass,SDL_GPUGraphicsPipeline* p)
{
  auto& c=Of(pass);
  if (c.graphics==p) return;
  c.graphics=p;
  if (p) vkCmdBindPipeline(c.cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p->pipeline);
}

void SDLCALL BindVertexBuffers(SDL_GPURenderPass* pass,Uint32 first,const SDL_GPUBufferBinding* bindings,Uint32 count)
{
  auto& c=Of(pass);
  VkBuffer buffers[16];
  VkDeviceSize offsets[16];
  if (count>16) {c.lost=true;SDL_SetError("Too many vertex buffers");return;}
  for (uint32_t i=0;i<count;++i) {
    buffers[i]=Touch(c,*bindings[i].buffer);
    offsets[i]=bindings[i].offset;
  }
  if (count) vkCmdBindVertexBuffers(c.cmd,first,count,buffers,offsets);
}

void SDLCALL BindIndexBuffer(SDL_GPURenderPass* pass,const SDL_GPUBufferBinding* binding,SDL_GPUIndexElementSize size)
{
  auto& c=Of(pass);
  vkCmdBindIndexBuffer(c.cmd,Touch(c,*binding->buffer),binding->offset,
                       size==SDL_GPU_INDEXELEMENTSIZE_16BIT ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
}

void SDLCALL Draw(SDL_GPURenderPass* pass,Uint32 vertices,Uint32 instances,Uint32 firstVertex,Uint32 firstInstance)
{
  auto& c=Of(pass);
  if (PrepareDraw(c)) vkCmdDraw(c.cmd,vertices,instances,firstVertex,firstInstance);
}

void SDLCALL DrawIndexed(SDL_GPURenderPass* pass,Uint32 indices,Uint32 instances,Uint32 firstIndex,Sint32 vertexOffset,Uint32 firstInstance)
{
  auto& c=Of(pass);
  if (PrepareDraw(c)) vkCmdDrawIndexed(c.cmd,indices,instances,firstIndex,vertexOffset,firstInstance);
}

void SDLCALL DrawIndexedIndirect(SDL_GPURenderPass* pass,SDL_GPUBuffer* buffer,Uint32 offset,Uint32 count)
{
  auto& c=Of(pass);
  if (count && PrepareDraw(c))
    vkCmdDrawIndexedIndirect(c.cmd,Touch(c,*buffer),offset,count,sizeof(SDL_GPUIndexedIndirectDrawCommand));
}

void SDLCALL DrawIndexedIndirectCount(SDL_GPURenderPass* pass,SDL_GPUBuffer* buffer,Uint32 offset,
                                      SDL_GPUBuffer* counts,Uint32 countOffset,Uint32 most)
{
  auto& c=Of(pass);
  if (!c.device->drawCounts) return DrawIndexedIndirect(pass,buffer,offset,most);
  if (most && PrepareDraw(c))
    vkCmdDrawIndexedIndirectCount(c.cmd,Touch(c,*buffer),offset,Touch(c,*counts),countOffset,most,
                                  sizeof(SDL_GPUIndexedIndirectDrawCommand));
}

// ---------------------------------------------------------------------------
// Compute

SDL_GPUComputePass* SDLCALL BeginComputePass(SDL_GPUCommandBuffer* c,const SDL_GPUStorageTextureReadWriteBinding* textures,Uint32 textureCount,
                                             const SDL_GPUStorageBufferReadWriteBinding* buffers,Uint32 bufferCount)
{
  auto& d=*c->device;
  c->writeTextures.clear();
  c->writeBuffers.clear();
  c->openUse=storageUse;
  for (uint32_t i=0;i<textureCount;++i) {
    auto& t=*textures[i].texture;
    const auto view=StorageView(d,t,textures[i].mip_level,textures[i].layer);
    if (!view) {c->open.clear();c->barriers.clear();c->lost=true;return nullptr;}
    const auto layer=t.volume ? 0 : textures[i].layer;
    Leave(*c,t,textures[i].mip_level,layer,storageUse);
    c->open.push_back({&t,textures[i].mip_level,layer});
    c->writeTextures.push_back({VK_NULL_HANDLE,view,storageUse.layout});
  }
  for (uint32_t i=0;i<bufferCount;++i) {
    auto& b=*buffers[i].buffer;
    if (buffers[i].cycle && !Cycle(d,b)) {c->open.clear();c->barriers.clear();c->lost=true;return nullptr;}
    c->writeBuffers.push_back({Touch(*c,b),0,VK_WHOLE_SIZE});
  }
  c->bufferWrites=bufferCount>0;
  const auto memory=BufferBarrier(bufferStages,0,storageUse.stages,storageUse.reads|storageUse.writes);
  Flush(*c,c->bufferWrites ? &memory : nullptr);
  c->compute=nullptr;
  c->writesDirty=true;
  ResetBindings(*c,2,2);
  return reinterpret_cast<SDL_GPUComputePass*>(c);
}

void SDLCALL BindComputePipeline(SDL_GPUComputePass* pass,SDL_GPUComputePipeline* p)
{
  auto& c=Of(pass);
  c.compute=p;
  if (p) vkCmdBindPipeline(c.cmd,VK_PIPELINE_BIND_POINT_COMPUTE,p->pipeline);
}

void SDLCALL Dispatch(SDL_GPUComputePass* pass,Uint32 x,Uint32 y,Uint32 z)
{
  auto& c=Of(pass);
  if (PrepareDispatch(c)) vkCmdDispatch(c.cmd,x,y,z);
}

void SDLCALL EndComputePass(SDL_GPUComputePass* pass)
{
  auto& c=Of(pass);
  ReturnOpen(c);
  const auto memory=BufferBarrier(storageUse.stages,storageUse.writes,bufferStages,anyAccess);
  Flush(c,c.bufferWrites ? &memory : nullptr);
  c.bufferWrites=false;
}

// ---------------------------------------------------------------------------
// Copies

SDL_GPUCopyPass* SDLCALL BeginCopyPass(SDL_GPUCommandBuffer* c)
{
  c->copyPass=++c->device->copyPass;
  c->openUse=copyToUse;
  c->bufferWrites=c->hostReads=false;
  return reinterpret_cast<SDL_GPUCopyPass*>(c);
}

void SDLCALL UploadToBuffer(SDL_GPUCopyPass* pass,const SDL_GPUTransferBufferLocation* source,const SDL_GPUBufferRegion* target,bool cycle)
{
  auto& c=Of(pass);
  auto& b=*target->buffer;
  if (cycle && !Cycle(*c.device,b)) {c.lost=true;return;}
  // Once per pass, and again only if the pass writes one buffer twice.
  if (!c.bufferWrites || b.writtenInPass==c.copyPass) {
    const auto memory=BufferBarrier(bufferStages,c.bufferWrites ? VK_ACCESS_2_TRANSFER_WRITE_BIT : 0,
                                    VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    Flush(c,&memory);
  }
  c.bufferWrites=true;
  b.writtenInPass=c.copyPass;
  const VkBufferCopy region{source->offset,target->offset,target->size};
  vkCmdCopyBuffer(c.cmd,Touch(c,*source->transfer_buffer),Touch(c,b),1,&region);
}

VkBufferImageCopy ImageCopy(const SDL_GPUTextureTransferInfo& buffer,const SDL_GPUTextureRegion& r)
{
  return {buffer.offset,buffer.pixels_per_row,buffer.rows_per_layer,
          {r.texture->aspect,r.mip_level,r.layer,1},{int(r.x),int(r.y),int(r.z)},{r.w,r.h,r.d}};
}

void SDLCALL UploadToTexture(SDL_GPUCopyPass* pass,const SDL_GPUTextureTransferInfo* source,const SDL_GPUTextureRegion* target,bool)
{
  // cycle only saves a wait. The barrier already keeps earlier reads correct.
  auto& c=Of(pass);
  auto& t=*target->texture;
  const bool again=std::any_of(c.open.begin(),c.open.end(),[&](auto& s){
    return s.texture==&t && s.level==target->mip_level && s.layer==target->layer;});
  if (again) c.barriers.push_back(Barrier(t,target->mip_level,target->layer,copyToUse,copyToUse));
  else {
    Leave(c,t,target->mip_level,target->layer,copyToUse);
    c.open.push_back({&t,target->mip_level,target->layer});
  }
  Flush(c);
  const auto region=ImageCopy(*source,*target);
  vkCmdCopyBufferToImage(c.cmd,Touch(c,*source->transfer_buffer),t.image,copyToUse.layout,1,&region);
}

void SDLCALL DownloadFromTexture(SDL_GPUCopyPass* pass,const SDL_GPUTextureRegion* source,const SDL_GPUTextureTransferInfo* target)
{
  auto& c=Of(pass);
  auto& t=*source->texture;
  ReturnOpen(c); // it may have been uploaded in this pass
  Flush(c);
  Leave(c,t,source->mip_level,source->layer,copyFromUse);
  Flush(c);
  const auto region=ImageCopy(*target,*source);
  vkCmdCopyImageToBuffer(c.cmd,t.image,copyFromUse.layout,Touch(c,*target->transfer_buffer),1,&region);
  Return(c,t,source->mip_level,source->layer,copyFromUse);
  Flush(c);
  c.hostReads=true;
}

void SDLCALL DownloadFromBuffer(SDL_GPUCopyPass* pass,const SDL_GPUBufferRegion* source,const SDL_GPUTransferBufferLocation* target)
{
  auto& c=Of(pass);
  auto& b=*source->buffer;
  if (b.writtenInPass==c.copyPass) {
    const auto memory=BufferBarrier(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                    VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
    Flush(c,&memory);
  }
  const VkBufferCopy region{source->offset,target->offset,source->size};
  vkCmdCopyBuffer(c.cmd,Touch(c,b),Touch(c,*target->transfer_buffer),1,&region);
  c.hostReads=true;
}

void SDLCALL EndCopyPass(SDL_GPUCopyPass* pass)
{
  auto& c=Of(pass);
  ReturnOpen(c);
  auto memory=BufferBarrier(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,bufferStages,anyAccess);
  if (c.hostReads) {
    memory.dstStageMask|=VK_PIPELINE_STAGE_2_HOST_BIT;
    memory.dstAccessMask|=VK_ACCESS_2_HOST_READ_BIT;
  }
  Flush(c,c.bufferWrites || c.hostReads ? &memory : nullptr);
  c.bufferWrites=c.hostReads=false;
}

void SDLCALL GenerateMipmaps(SDL_GPUCommandBuffer* c,SDL_GPUTexture* t)
{
  if (t->volume) {c->lost=true;SDL_SetError("Volume mipmaps are not supported by the Vulkan backend");return;}
  const auto all=[&](uint32_t level,const Use& from,const Use& to) {
    auto b=Barrier(*t,level,0,from,to);
    b.subresourceRange.layerCount=t->layers;
    c->barriers.push_back(b);
  };
  for (uint32_t level=1;level<t->levels;++level) {
    all(level-1,t->home,copyFromUse);
    all(level,t->home,copyToUse);
    Flush(*c);
    const auto size=[&](uint32_t mip) {return VkOffset3D{int(std::max(t->width>>mip,1u)),int(std::max(t->height>>mip,1u)),1};};
    VkImageBlit region{};
    region.srcSubresource={t->aspect,level-1,0,t->layers};
    region.dstSubresource={t->aspect,level,0,t->layers};
    region.srcOffsets[1]=size(level-1);
    region.dstOffsets[1]=size(level);
    vkCmdBlitImage(c->cmd,t->image,copyFromUse.layout,t->image,copyToUse.layout,1,&region,VK_FILTER_LINEAR);
    all(level-1,copyFromUse,t->home);
    all(level,copyToUse,t->home);
    Flush(*c);
  }
}

void SDLCALL Blit(SDL_GPUCommandBuffer* c,const SDL_GPUBlitInfo* info)
{
  const auto& from=info->source;
  const auto& to=info->destination;
  if (info->load_op==SDL_GPU_LOADOP_CLEAR || info->flip_mode!=SDL_FLIP_NONE || from.texture->volume || to.texture->volume) {
    c->lost=true;
    SDL_SetError("Clearing, flipped and volume blits are not supported by the Vulkan backend");
    return;
  }
  Leave(*c,*from.texture,from.mip_level,from.layer_or_depth_plane,copyFromUse);
  Leave(*c,*to.texture,to.mip_level,to.layer_or_depth_plane,copyToUse);
  Flush(*c);
  VkImageBlit region{};
  region.srcSubresource={from.texture->aspect,from.mip_level,from.layer_or_depth_plane,1};
  region.srcOffsets[0]={int(from.x),int(from.y),0};
  region.srcOffsets[1]={int(from.x+from.w),int(from.y+from.h),1};
  region.dstSubresource={to.texture->aspect,to.mip_level,to.layer_or_depth_plane,1};
  region.dstOffsets[0]={int(to.x),int(to.y),0};
  region.dstOffsets[1]={int(to.x+to.w),int(to.y+to.h),1};
  vkCmdBlitImage(c->cmd,from.texture->image,copyFromUse.layout,to.texture->image,copyToUse.layout,1,&region,
                 info->filter==SDL_GPU_FILTER_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
  Return(*c,*from.texture,from.mip_level,from.layer_or_depth_plane,copyFromUse);
  Return(*c,*to.texture,to.mip_level,to.layer_or_depth_plane,copyToUse);
  Flush(*c);
}

// ---------------------------------------------------------------------------
// Swapchain. One window, as the engine has.

VkPresentModeKHR PresentMode(SDL_GPUPresentMode mode)
{
  return mode==SDL_GPU_PRESENTMODE_IMMEDIATE ? VK_PRESENT_MODE_IMMEDIATE_KHR :
         mode==SDL_GPU_PRESENTMODE_MAILBOX ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
}

void DestroyImages(SDL_GPUDevice& d)
{
  for (auto& image:d.swapchain.images) DestroyViews(d,*image);
  for (auto semaphore:d.swapchain.rendered) vkDestroySemaphore(d.device,semaphore,nullptr);
  d.swapchain.images.clear();
  d.swapchain.rendered.clear();
}

// True with no swapchain when the window has no area, as while minimised.
bool Recreate(SDL_GPUDevice& d)
{
  auto& s=d.swapchain;
  if (!WaitIdle(&d)) return false;
  VkSurfaceCapabilitiesKHR caps{};
  if (!Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(d.physical,s.surface,&caps),"surface capabilities")) return false;
  VkExtent2D extent=caps.currentExtent;
  if (extent.width==UINT32_MAX) {
    int w=0,h=0;
    SDL_GetWindowSizeInPixels(s.window,&w,&h);
    extent={std::clamp(uint32_t(std::max(w,0)),caps.minImageExtent.width,caps.maxImageExtent.width),
            std::clamp(uint32_t(std::max(h,0)),caps.minImageExtent.height,caps.maxImageExtent.height)};
  }
  s.stale=true;
  if (!extent.width || !extent.height) return true;

  VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  info.surface=s.surface;
  info.minImageCount=std::max(caps.minImageCount+1,s.mode==VK_PRESENT_MODE_MAILBOX_KHR ? 3u : 0u);
  if (caps.maxImageCount) info.minImageCount=std::min(info.minImageCount,caps.maxImageCount);
  info.imageFormat=VK_FORMAT_B8G8R8A8_UNORM;
  info.imageColorSpace=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  info.imageExtent=extent;
  info.imageArrayLayers=1;
  info.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.preTransform=caps.currentTransform;
  info.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  info.presentMode=s.mode;
  info.clipped=VK_TRUE;
  info.oldSwapchain=s.handle;
  VkSwapchainKHR next=VK_NULL_HANDLE;
  const bool ok=Check(vkCreateSwapchainKHR(d.device,&info,nullptr,&next),"swapchain");
  DestroyImages(d);
  if (s.handle) vkDestroySwapchainKHR(d.device,s.handle,nullptr);
  s.handle=next;
  if (!ok) return false;

  uint32_t count=0;
  vkGetSwapchainImagesKHR(d.device,s.handle,&count,nullptr);
  std::vector<VkImage> images(count);
  if (!Check(vkGetSwapchainImagesKHR(d.device,s.handle,&count,images.data()),"swapchain images")) return false;
  const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  for (auto image:images) {
    auto t=std::make_unique<SDL_GPUTexture>();
    t->image=image;
    t->format=info.imageFormat;
    t->width=extent.width;
    t->height=extent.height;
    t->home=presentUse;
    s.images.push_back(std::move(t));
    if (!Check(vkCreateSemaphore(d.device,&semaphore,nullptr,&s.rendered.emplace_back()),"semaphore")) return false;
  }
  s.extent=extent;
  s.stale=false;
  return true;
}

bool SDLCALL SupportsPresentMode(SDL_GPUDevice* d,SDL_Window*,SDL_GPUPresentMode mode)
{
  if (!d->swapchain.surface) return false;
  uint32_t count=0;
  vkGetPhysicalDeviceSurfacePresentModesKHR(d->physical,d->swapchain.surface,&count,nullptr);
  std::vector<VkPresentModeKHR> modes(count);
  vkGetPhysicalDeviceSurfacePresentModesKHR(d->physical,d->swapchain.surface,&count,modes.data());
  return std::find(modes.begin(),modes.end(),PresentMode(mode))!=modes.end();
}

void SDLCALL ReleaseWindow(SDL_GPUDevice* d,SDL_Window*)
{
  auto& s=d->swapchain;
  WaitIdle(d);
  DestroyImages(*d);
  if (s.handle) vkDestroySwapchainKHR(d->device,s.handle,nullptr);
  for (auto semaphore:s.acquired) if (semaphore) vkDestroySemaphore(d->device,semaphore,nullptr);
  if (s.surface) SDL_Vulkan_DestroySurface(d->instance,s.surface,nullptr);
  s=Swapchain{};
}

bool SDLCALL ClaimWindow(SDL_GPUDevice* d,SDL_Window* window)
{
  auto& s=d->swapchain;
  if (s.window) return SDL_SetError("The Vulkan backend drives one window");
  if (!SDL_Vulkan_CreateSurface(window,d->instance,nullptr,&s.surface)) return false;
  s.window=window;
  VkBool32 supported=VK_FALSE;
  vkGetPhysicalDeviceSurfaceSupportKHR(d->physical,d->family,s.surface,&supported);
  uint32_t count=0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(d->physical,s.surface,&count,nullptr);
  std::vector<VkSurfaceFormatKHR> formats(count);
  vkGetPhysicalDeviceSurfaceFormatsKHR(d->physical,s.surface,&count,formats.data());
  const bool format=std::any_of(formats.begin(),formats.end(),[](auto& f){
    return f.format==VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;});
  const VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  bool ok=supported && format;
  if (!ok) SDL_SetError("The GPU cannot present to this window");
  for (auto& semaphore:s.acquired) ok=ok && Check(vkCreateSemaphore(d->device,&info,nullptr,&semaphore),"semaphore");
  ok=ok && Recreate(*d);
  if (!ok) {
    const std::string error=SDL_GetError();
    ReleaseWindow(d,window);
    SDL_SetError("%s",error.c_str());
  }
  return ok;
}

bool SDLCALL SetSwapchainParameters(SDL_GPUDevice* d,SDL_Window* window,SDL_GPUSwapchainComposition composition,SDL_GPUPresentMode mode)
{
  if (composition!=SDL_GPU_SWAPCHAINCOMPOSITION_SDR) return SDL_SetError("Only SDR output is supported by the Vulkan backend");
  if (!SupportsPresentMode(d,window,mode)) return SDL_SetError("Presentation mode not supported");
  auto& s=d->swapchain;
  if (s.mode==PresentMode(mode)) return true;
  s.mode=PresentMode(mode);
  s.stale=true;
  return true;
}

SDL_GPUTextureFormat SDLCALL SwapchainFormat(SDL_GPUDevice*,SDL_Window*) { return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM; }

bool SDLCALL AcquireSwapchain(SDL_GPUCommandBuffer* c,SDL_Window* window,SDL_GPUTexture** texture,Uint32* w,Uint32* h)
{
  auto& d=*c->device;
  auto& s=d.swapchain;
  *texture=nullptr;
  if (w) *w=0;
  if (h) *h=0;
  if (!WaitFor(d,s.submitted[s.frame])) return false;
  int pw=0,ph=0;
  SDL_GetWindowSizeInPixels(window,&pw,&ph);
  if (SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED || pw<=0 || ph<=0) return true;
  // Windows does not always report a resize through the swapchain.
  s.stale|=s.extent.width!=uint32_t(pw) || s.extent.height!=uint32_t(ph);
  for (int attempt=0;attempt<3;++attempt) {
    if (s.stale && !Recreate(d)) return false;
    if (s.stale) return true;
    uint32_t index=0;
    const auto result=vkAcquireNextImageKHR(d.device,s.handle,UINT64_MAX,s.acquired[s.frame],VK_NULL_HANDLE,&index);
    if (result==VK_ERROR_OUT_OF_DATE_KHR) {s.stale=true;continue;}
    // A suboptimal image is still acquired. Show it and recreate next frame.
    if (result==VK_SUBOPTIMAL_KHR) s.stale=true;
    else if (!Check(result,"swapchain image")) return false;
    c->image=int(index);
    c->frame=s.frame;
    s.frame=(s.frame+1)%framesInFlight;
    s.images[index]->fresh=true;
    *texture=s.images[index].get();
    if (w) *w=s.extent.width;
    if (h) *h=s.extent.height;
    return true;
  }
  return true; // still resizing: skip this frame
}

// ---------------------------------------------------------------------------
// Timestamps, for GpuTimers

struct Queries {
  VkDevice device;
  VkQueryPool pool;
};

const CarverGpuTimingApi& TimingApi()
{
  static const CarverGpuTimingApi api{
    [](SDL_GPUDevice* d,Uint32 count,float* period,Uint32* bits)->void* {
      *bits=d->timestampBits;
      *period=d->properties.limits.timestampPeriod;
      if (!*bits || *bits>64 || !(*period>0)) return nullptr;
      VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
      info.queryType=VK_QUERY_TYPE_TIMESTAMP;
      info.queryCount=count;
      VkQueryPool pool=VK_NULL_HANDLE;
      if (!Check(vkCreateQueryPool(d->device,&info,nullptr,&pool),"timestamp queries")) return nullptr;
      return new Queries{d->device,pool};
    },
    [](void* handle) {
      auto* q=static_cast<Queries*>(handle);
      vkDestroyQueryPool(q->device,q->pool,nullptr);
      delete q;
    },
    [](void* handle,SDL_GPUCommandBuffer* c,Uint32 first,Uint32 count) {
      vkCmdResetQueryPool(c->cmd,static_cast<Queries*>(handle)->pool,first,count);
    },
    [](void* handle,SDL_GPUCommandBuffer* c,Uint32 index) {
      vkCmdWriteTimestamp2(c->cmd,VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,static_cast<Queries*>(handle)->pool,index);
    },
    [](void* handle,Uint32 first,Uint32 count,Uint64* ticks) {
      auto* q=static_cast<Queries*>(handle);
      return vkGetQueryPoolResults(q->device,q->pool,first,count,count*sizeof(*ticks),ticks,sizeof(*ticks),
                                   VK_QUERY_RESULT_64_BIT)==VK_SUCCESS;
    }};
  return api;
}

} // namespace

void PretendNoGpu(bool on) {pretendNoGpu=on;}

GpuApi Api()
{
  GpuApi a{};
  a.SDL_CreateGPUDevice_=CreateDevice;
  a.SDL_DestroyGPUDevice_=DestroyDevice;
  a.SDL_GetGPUDeviceDriver_=DeviceDriver;
  a.SDL_GetGPUShaderFormats_=ShaderFormats;
  a.SDL_GetGPUDeviceProperties_=DeviceProperties;
  a.SDL_CreateGPUComputePipeline_=CreateComputePipeline;
  a.SDL_CreateGPUGraphicsPipeline_=CreateGraphicsPipeline;
  a.SDL_CreateGPUSampler_=CreateSampler;
  a.SDL_CreateGPUShader_=CreateShader;
  a.SDL_CreateGPUTexture_=CreateTexture;
  a.SDL_CreateGPUBuffer_=CreateBuffer;
  a.SDL_CreateGPUTransferBuffer_=CreateTransferBuffer;
  a.SDL_ReleaseGPUTexture_=ReleaseTexture;
  a.SDL_ReleaseGPUSampler_=ReleaseSampler;
  a.SDL_ReleaseGPUBuffer_=ReleaseBuffer;
  a.SDL_ReleaseGPUTransferBuffer_=ReleaseTransferBuffer;
  a.SDL_ReleaseGPUComputePipeline_=ReleasePipeline<SDL_GPUComputePipeline>;
  a.SDL_ReleaseGPUShader_=ReleaseShader;
  a.SDL_ReleaseGPUGraphicsPipeline_=ReleasePipeline<SDL_GPUGraphicsPipeline>;
  a.SDL_AcquireGPUCommandBuffer_=AcquireCommandBuffer;
  a.SDL_PushGPUVertexUniformData_=Push<0>;
  a.SDL_PushGPUFragmentUniformData_=Push<1>;
  a.SDL_PushGPUComputeUniformData_=Push<2>;
  a.SDL_BeginGPURenderPass_=BeginRenderPass;
  a.SDL_BindGPUGraphicsPipeline_=BindGraphicsPipeline;
  a.SDL_SetGPUViewport_=SetViewport;
  a.SDL_SetGPUScissor_=SetScissor;
  a.SDL_BindGPUVertexBuffers_=BindVertexBuffers;
  a.SDL_BindGPUIndexBuffer_=BindIndexBuffer;
  a.SDL_BindGPUVertexSamplers_=BindSamplers<0,SDL_GPURenderPass>;
  a.SDL_BindGPUVertexStorageBuffers_=BindStorage<0,SDL_GPURenderPass>;
  a.SDL_BindGPUFragmentSamplers_=BindSamplers<1,SDL_GPURenderPass>;
  a.SDL_BindGPUFragmentStorageBuffers_=BindStorage<1,SDL_GPURenderPass>;
  a.SDL_DrawGPUIndexedPrimitives_=DrawIndexed;
  a.SDL_DrawGPUPrimitives_=Draw;
  a.SDL_DrawGPUIndexedPrimitivesIndirect_=DrawIndexedIndirect;
  a.DrawIndirectCount=DrawIndexedIndirectCount;
  a.HasTextureTable=HasTextureTable;
  a.SetTableTexture=SetTableTexture;
  a.SDL_EndGPURenderPass_=EndRenderPass;
  a.SDL_BeginGPUComputePass_=BeginComputePass;
  a.SDL_BindGPUComputePipeline_=BindComputePipeline;
  a.SDL_BindGPUComputeSamplers_=BindSamplers<2,SDL_GPUComputePass>;
  a.SDL_BindGPUComputeStorageBuffers_=BindStorage<2,SDL_GPUComputePass>;
  a.SDL_DispatchGPUCompute_=Dispatch;
  a.SDL_EndGPUComputePass_=EndComputePass;
  a.SDL_MapGPUTransferBuffer_=MapTransferBuffer;
  a.SDL_UnmapGPUTransferBuffer_=UnmapTransferBuffer;
  a.SDL_BeginGPUCopyPass_=BeginCopyPass;
  a.SDL_UploadToGPUTexture_=UploadToTexture;
  a.SDL_UploadToGPUBuffer_=UploadToBuffer;
  a.SDL_DownloadFromGPUTexture_=DownloadFromTexture;
  a.SDL_DownloadFromGPUBuffer_=DownloadFromBuffer;
  a.SDL_EndGPUCopyPass_=EndCopyPass;
  a.SDL_GenerateMipmapsForGPUTexture_=GenerateMipmaps;
  a.SDL_BlitGPUTexture_=Blit;
  a.SDL_WindowSupportsGPUPresentMode_=SupportsPresentMode;
  a.SDL_ClaimWindowForGPUDevice_=ClaimWindow;
  a.SDL_ReleaseWindowFromGPUDevice_=ReleaseWindow;
  a.SDL_SetGPUSwapchainParameters_=SetSwapchainParameters;
  a.SDL_GetGPUSwapchainTextureFormat_=SwapchainFormat;
  a.SDL_AcquireGPUSwapchainTexture_=AcquireSwapchain;
  a.SDL_WaitAndAcquireGPUSwapchainTexture_=AcquireSwapchain;
  a.SDL_SubmitGPUCommandBuffer_=Submit;
  a.SDL_SubmitGPUCommandBufferAndAcquireFence_=SubmitWithFence;
  a.SDL_CancelGPUCommandBuffer_=CancelCommandBuffer;
  a.SDL_WaitForGPUIdle_=WaitIdle;
  a.SDL_WaitForGPUFences_=WaitFences;
  a.SDL_ReleaseGPUFence_=ReleaseFence;
  a.SDL_GPUTextureSupportsFormat_=TextureSupportsFormat;
  return a;
}

std::string DescribeGpus()
{
  if (!LoadLoader()) return std::string("No Vulkan driver: ")+SDL_GetError()+"\n";
  std::string out;
  const auto instance=NewInstance(false,nullptr);
  if (!instance) out=std::string("Vulkan 1.3 unavailable: ")+SDL_GetError()+"\n";
  else {
    for (auto& a:Adapters(instance)) {
      const auto& p=a.properties;
      const auto version=[](uint32_t v) {
        return std::to_string(VK_API_VERSION_MAJOR(v))+"."+std::to_string(VK_API_VERSION_MINOR(v))+"."+std::to_string(VK_API_VERSION_PATCH(v));
      };
      const auto line=[&](const char* name,bool have) {out+=std::string("  ")+(have ? "yes  " : "no   ")+name+"\n";};
      VkPhysicalDeviceMemoryProperties memory{};
      vkGetPhysicalDeviceMemoryProperties(a.physical,&memory);
      uint64_t local=0;
      for (uint32_t i=0;i<memory.memoryHeapCount;++i)
        if (memory.memoryHeaps[i].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) local=std::max(local,uint64_t(memory.memoryHeaps[i].size));
      const char* kind=a.Rank()==3 ? "discrete" : a.Rank()==2 ? "integrated" : "other";
      out+=std::string(p.deviceName)+" ("+kind+", Vulkan "+version(p.apiVersion)+", "+std::to_string(local>>20)+" MiB local)\n";
      line(a.missing.empty() ? "Carver Vulkan backend" : ("Carver Vulkan backend, lacks "+a.missing).c_str(),a.missing.empty());
      line("GPU-written draw counts (drawIndirectCount)",a.features12.drawIndirectCount);
      line("bindless textures (descriptorIndexing)",a.features12.descriptorIndexing && a.features12.runtimeDescriptorArray &&
           a.features12.descriptorBindingPartiallyBound && a.features12.shaderSampledImageArrayNonUniformIndexing);
      line("buffer device address",a.features12.bufferDeviceAddress);
      line("separate compute queue (async compute)",a.AsyncCompute());
      line("ray queries (ray tracing)",a.rayQuery);
      line("mesh shaders",HasExtension(a.extensions,"VK_EXT_mesh_shader"));
    }
    if (out.empty()) out="No Vulkan GPU found\n";
    vkDestroyInstance(instance,nullptr);
  }
  SDL_Vulkan_UnloadLibrary();
  return out;
}

} // namespace cave::vk
