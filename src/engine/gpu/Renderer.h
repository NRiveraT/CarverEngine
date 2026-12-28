#pragma once
#include "SunLayout.h"
#include "Reflections.h"
#include "ShadowChanges.h"
#include "RockShell.h"
#include "RenderPreferences.h"
#include "AutoExposure.h"
#include "DrivenScene.h"
#include "LightBudget.h"
#include "Plants.h"
#include "TextureSet.h"
#include "GpuTimers.h"
#include "WaterSpectrum.h"
#include <array>
#include <map>
#include <span>
#include <unordered_map>
// Forward renderer: sun shadow maps, then sky and lit opaque meshes, then an
// overlay pass for im3d (gizmos, debug lines) and ImGui. One function records
// a whole frame.
//
// Sun shadows: nested orthographic depth maps around the camera, the last one
// over the whole level (SunLayout.h, SunPass.inl). Both faces are drawn, since
// the cave is a single-sided shell. Conventional depth (0 near) -- reverse-Z
// buys nothing for a linear orthographic depth. One soft filter with receiver
// planes serves the sun and the lamps (shaders/shadow_filter.hlsli).
// Local lights keep their own depth atlas.
#include <engine/gpu/Gpu.h>
#include <engine/gpu/SkyVolume.h>
#include <engine/gpu/LocalShadows.h>
#include <engine/scene/Scene.h>
#include <engine/scene/Atmosphere.h>
#include <engine/scene/SunCover.h>
#include <engine/scene/FogFloor.h>
#include <engine/scene/TextureDetail.h>

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

struct ImDrawData;

namespace cave {

// Mirrors FrameUniforms in shaders/common.hlsli.
struct FrameUniforms {
  glm::mat4 viewProj;
  glm::mat4 invViewProj;
  glm::vec4 cameraPos;
  glm::vec4 sunDir;
  glm::vec4 sunColor;
  glm::vec4 skyTop;
  glm::vec4 skyHorizon;
  glm::vec4 ground;
  glm::vec4 fog;
  glm::vec4 params;
  glm::mat4 sunView;    // world -> metres right and up of the camera across the light, and map depth
  glm::vec4 sunFilter;  // texels per side of a sun map, maps, depth span (m), tan(angular radius)
  glm::vec4 shadow;  // x on, y widest penumbra (m), z normal offset (texels), w debug view
  glm::vec4 skyVolumeMin;    // xyz the sky volume's min corner, w layer count (0 off)
  glm::vec4 skyVolumeScale;  // xyz 1 / its size (world -> 0..1), w bounce strength
  glm::vec4 surfaceMin;     // xyz origin, w enabled
  glm::vec4 surfaceScale;   // xyz inverse extent, w indirect intensity
  glm::vec4 transport;      // first and second gains, scene light begin/end
  glm::vec4 skyParams;       // x ambient floor, y sun guard on, z debug view
  glm::vec4 fogHeight;
  glm::vec4 fogVolume{0},fogViewport{0};
  glm::vec4 coverGrid{};
  glm::vec4 coverOpenings[2*SunCover::capacity]{};
  glm::vec4 localTiles[LocalShadows::Capacity]{};
  FogFloor upperFloors[2]{};
  glm::vec4 sunLayers[sun::Most]{};  // centre from the camera (m), metres per texel, depth bias (m)
  glm::vec4 shadowMaps{};            // sun: blend into the next map between x and y of the half width. zw: 1 / size of the lamp atlas
  glm::vec4 fogGrid{},fogTuning{},transmit{},localDebug{},lightAudit{};

  // Match the constants in mesh.hlsl. PCSS, materials, the editor grid,
  // reflections and fog quality remain dynamic in both pipelines.
  bool ProbeLitView() const {return surfaceMin.w==7 && LitView();}
  // Any lighting source, with every inspection view off.
  bool LitView() const {
    return lightAudit.x==0 && skyParams.z==0 && shadow.w==0 && fogVolume.y==0;
  }
};
// SDL Vulkan binds a fixed 4 KiB descriptor range for each uniform slot.
// Ground occupies a full slot. Face matrices and tile rectangles travel separately.
inline constexpr size_t uniformSlotBytes=4096;
using LocalProjections=std::array<glm::mat4,LocalShadows::Capacity>;
static_assert(offsetof(FrameUniforms,fogVolume)==464 && offsetof(FrameUniforms,localTiles)==1024);
static_assert(offsetof(FrameUniforms,upperFloors)==1856 && sizeof(FrameUniforms)==4096);
static_assert(sizeof(FrameUniforms)<=uniformSlotBytes && sizeof(LocalProjections)<=uniformSlotBytes);
static_assert(sizeof(SunCover::ground)==uniformSlotBytes);

// Mirrors GpuLight in shaders/mesh.hlsl.
struct GpuLight {
  glm::vec4 positionRange;
  glm::vec4 colorIntensity;
  glm::vec4 direction;
  glm::vec4 extra;
};

enum class CameraView { Perspective, Top, Front, Side };

struct Camera {
  glm::vec3 position{0.0f, 1.65f, 5.0f};
  float yawDeg = 0.0f;    // 0 looks down -Z
  float pitchDeg = 0.0f;
  float fovDeg = 75.0f;
  float nearZ = 0.05f;
  float farZ = 3000.0f;

  // Draft views keep their own pivot. The perspective eye remains a valid
  // play location even when the editor looks down from far above the world.
  CameraView projectionMode=CameraView::Perspective;
  glm::vec3 orthoCenter{0};
  float orthoHeight=24.f;
  bool sectionEnabled=false;
  float sectionOffset=0.f;
  bool Orthographic() const { return projectionMode!=CameraView::Perspective; }
  glm::vec3 Eye() const;
  glm::vec3 Forward() const;
  glm::vec3 Right() const;
  glm::vec3 Up() const;
  glm::mat4 View() const;
  // Reverse-Z (near = 1, far = 0), depth range [0, 1].
  glm::mat4 Projection(float aspect) const;
};

struct TerrainDetail;
struct DrawItem {
  const GpuMesh* mesh = nullptr;
  glm::mat4 model{1.0f};
  glm::vec3 albedo{0.6f};
  bool grid = true;
  bool wireframe = false;  // drawn as lines over the shaded surfaces (debug)
  bool unlit = false;      // albedo is output as is (debug colours)
  uint32_t surfaceOwner = 0; // zero reserved for Carver
  std::string materialName;
  SurfaceLook look;
  Projection projection = Projection::Primitive;
  int primitive = 0;
  uint32_t firstIndex = 0, rangeCount = 0;
  uint32_t IndexCount() const {
    if (!mesh || firstIndex>=mesh->indexCount) return 0;
    const auto remaining=mesh->indexCount-firstIndex;
    if (rangeCount>remaining) return 0;
    return rangeCount ? rangeCount : remaining;
  }
  bool hasSlotBounds=false;
  glm::vec3 slotMin{},slotMax{};
  // Older model revisions may only have whole-mesh bounds.
  bool HasRangeBounds() const {
    return hasSlotBounds && slotMin!=slotMax && glm::all(glm::lessThanEqual(slotMin,slotMax)) &&
           glm::all(glm::greaterThanEqual(slotMin,mesh->boundsMin)) &&
           glm::all(glm::lessThanEqual(slotMax,mesh->boundsMax));
  }
  glm::vec3 BoundsMin() const { return HasRangeBounds() ? slotMin : mesh->boundsMin; }
  glm::vec3 BoundsMax() const { return HasRangeBounds() ? slotMax : mesh->boundsMax; }
  bool staticSurface = false;
  bool castShadows = true;
  bool sealedRock = false;
  bool sealedView = false;
  std::shared_ptr<const SunCover> cover;
  bool staticImport = false; // independent of shadow casting and bake eligibility
  bool solidBehind = false;  // a shell with solid on its back side (the cave): see shaders/shadow.hlsl
  const SkyVolume* terrainVolume=nullptr;
  uint32_t terrainFirst=0,terrainCount=0;
  bool terrainLod=false;
  bool mappedBrush=false;
  bool terrainBase=false; // automatic rock, cliff and snow stack
  const std::array<std::string,2>* terrainCoats=nullptr; // owned by the chunk for this frame
  const MeshData* terrainSource=nullptr; // borrowed only for this frame, before cluster suffixes
  int clusterPart=-1; // simplified copies of many items: a part of the clusters of "mesh", which has no indices of its own
};

}
#include "SceneMemory.h"
#include "SurfaceSet.h"
namespace cave {
struct BatchStats {
  unsigned visible=0,merged=0,instances=0,groups=0,shadowSaved=0;
  unsigned masks=0,geometry=0,state=0,full=0,bucket=0;
};

struct ActiveFogZones;

struct RenderStats {
  float acquireMs=0; // CPU time acquiring a frame, including fence and swapchain waits.
  struct LampTile { glm::vec3 rect{0}; int state=0; }; // corner and width in texels. 1 reused, 2 drawn, 0 not needed
  std::array<LampTile,LocalShadows::Capacity> lampTiles{};
  glm::ivec2 lampAtlas{0}; // texels
  std::array<unsigned char,4096> fogCounts{};
  uint32_t droppedFogLights=0;  // rejected light-cell pairs, not unique lights
  unsigned probeLitBatches=0;
  unsigned filteredDraws=0; // solid draws that repeat the lamp shadow filter in their own shader
  BatchStats batches;
  uint32_t drawCalls = 0;
  uint32_t triangles = 0;
  uint32_t culled = 0;  // draw items outside the view frustum
  uint32_t shadowDrawCalls = 0;
  int sunMaps=0,sunMapsDrawn=0; // in use, and those this frame had to draw again
  int sunTexels=0;              // per side, fewer than asked for if memory is short
  unsigned displacedShadowDraws=0,refinedShadowDraws=0;
  unsigned texturePreviews=0,textureDetails=0,detailCapacity=0,detailAllocated=0;
  bool textureTable=false;
  size_t textureBytes=0;
  unsigned detailSide=0,refinedChunks=0,extraTriangles=0;
  const char* refinementHint=nullptr;
  unsigned occluded=0,blockers=0,detailWanted=0;
  glm::ivec2 screenRays{},paneCells{};
  glm::ivec2 renderSize{},displaySize{};
  bool fsr=false;
  int antialias=0; // the mode in use, RenderQuality::Antialias
  unsigned movers=0,deforming=0;
    float exposureStops=0; // auto exposure's gain
    int occlusionScale=0; // scene pixels per ambient occlusion texel, 0 is off
  const char* antialiasWarning=nullptr;
  const char* upscaleWarning=nullptr;
  const char* screenFogWarning=nullptr;
  int reusedViews=0;
  int localViews = 0, skippedShadows = 0, unusedFaces=0, staticHits=0, staticFills=0;
};

glm::vec3 SunDirection(const SunSky& sun);

struct PostParams;
struct SurfaceBuilds;
struct WaterBlock;
class Renderer {
public:
  GpuTimers gpuTimers;
  bool measureGPU=false;
  RenderQuality quality;
  RenderScale scale;
  DrivenScene driven;
  Plants plants;
  SceneMemory sceneMemory_;
  float stageMs[6]{};
  // Set for frames that must be equal: water and clouds show this moment, in milliseconds,
  // and no streamed texture arrives or leaves.
  std::optional<uint64_t> stillAt;
  std::optional<float> waterClock; // seconds that water shows, instead of the frame's time
  std::vector<WaterStir> waterStirs; // what moved in the water since the last frame. The next one with water takes them
  bool showWater=true;
  std::string waterStatus; // why the level is drawn without its water. Empty when all is well
  LocalLightDistances lightDistances;
  FogFloorCache fogFloors;
  bool screenFogActive=false;
  bool fogDispatched=false, fogSunActive=false;
  int fogView=0;
  float fogCheckDistance=12.f;
  bool SurfaceReady() const { return surfaceUploaded_ && surfaceUploaded_==surfaceVolume_; }
  int fogLampCount=0, fogZoneCount=0;
  const char* cloudStatus="Off";
  bool FogUnsupported() const { return fogUnsupported_; }
  // Inspector settings never change the camera cut or the saved material.
  float displayGamma=2.2f;
  bool adaptiveView=false,adaptiveEdges=true,adaptiveHeat=true;
  float adaptiveRangeMm=5.f;
  bool TerrainWireAvailable() const {return wirePipeline_!=nullptr;}
  int reflectionView=0;
  const char* ssrStatus="Waiting for first frame";
  bool ProbesResident() const {return reflections_ && uploadedReflections_==reflections_;}
  const char* SceneFormat() const {return hdrFormat_==SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT?"R11G11B10F":"RGBA16F";}
  bool useTextureTable=true; // set before Init
  bool Init(Gpu& gpu);
  void Shutdown();
  float cpuPassMs[3]{};
  // False while the first launch on this PC compiles the surface shader. The
  // window draws the sky and interface until then.
  bool SurfacesReady() const;
  bool SurfacesPending() const {return builds_!=nullptr;}
  void WaitForShaders();
  glm::ivec2 ShaderProgress() const; // finished, total. Zero once all are in use
  bool SubmissionFailed() const { return submissionFailed_; }

  // Records and submits one frame. Pass drawIm3d after Im3d::EndFrame().
  void RenderFrame(const Camera& camera, const RenderSettings& settings, const RenderDebug& debug,
                   const std::vector<Light>& lights, const std::vector<DrawItem>& items, bool drawIm3d, ImDrawData* imgui);

  const RenderStats& Stats() const { return stats_; }

  // The next frame is rendered offscreen, shown, and also saved to a .bmp.
  // Used for automated checks (no screen capture, works without focus).
  void RequestCapture(const std::string& bmpPath) { capturePath_ = bmpPath; }
  std::function<void(SDL_Surface*)> captureTo;  // takes the pictures instead, except the last frame's (--film)
  std::string captureFilm;                      // the path that means the film
  // Textures are still being read or uploaded, so a picture would show previews.
  bool TexturesArriving() const { return texturesArriving_; }
  // Render without a swapchain (hidden window, automated runs).
  void SetOffscreen(bool offscreen, bool tileClusters=false, bool deviceCheck=false) {
    offscreen_=offscreen;
    tileClusters_=offscreen && tileClusters;
    deviceCheck_=offscreen && deviceCheck;
    if(tileClusters_) {
      driven.options.camera=driven.options.hiz=driven.options.lod=true;
      driven.options.shadows=driven.options.lights=false;
    }
  }
  // Where the 3D view goes in the window, pixels (x, y, w, h); zero size = the whole window.
  // The overlays (ImGui) still cover the whole window.
  void SetViewRect(const glm::vec4& rect) { viewRect_ = rect; }
  // The sky visibility volume to light with (null: none); uploaded when it changes.
  void SetMaterials(const MaterialLibrary& materials) { materials_ = &materials; }
  void SetReflections(std::shared_ptr<const ReflectionField> field) {
    // A scene switch or geometry invalidation is a hard boundary, even
    // when the next field arrives before another frame is drawn.
    if(!field || !field->Valid()) uploadedReflections_.reset();
    reflections_=std::move(field);
  }
  const ReflectionField* Captures() const {return reflections_.get();}
  void SetSurfaceVolume(std::shared_ptr<const SkyVolume> v) { surfaceVolume_ = std::move(v); }
  void SetSkyVolume(std::shared_ptr<const SkyVolume> volume) { skyVolume_ = std::move(volume); }

private:
  std::shared_ptr<SurfaceBuilds> builds_;
  void SaveCapture(SDL_GPUTransferBuffer* download, uint32_t w, uint32_t h);
  std::shared_ptr<const ReflectionField> reflections_,uploadedReflections_;
  SDL_GPUBuffer* probeBuffer_=nullptr;
  bool UploadReflections(SDL_GPUCommandBuffer*);
  SDL_GPUTexture* ssrHistory_=nullptr;
  SDL_GPUGraphicsPipeline* ssrCopy_=nullptr;
  glm::mat4 lastVP_{1};
  glm::vec3 lastEye_{},lastForward_{};
  glm::vec4 lastViewport_{};
  bool ssrValid_=false;
  bool PrepareHistory();
  SDL_GPUTextureFormat hdrFormat_{};
  SDL_GPUTexture* sceneColor_=nullptr;
  static constexpr int kBloomLevels=5;
  SDL_GPUTexture* bloom_[kBloomLevels]{};
  SDL_GPUGraphicsPipeline* bloomUp_=nullptr;
  bool RenderBloom(SDL_GPUCommandBuffer* cmd,PostParams& params);
  SDL_GPUGraphicsPipeline* post_=nullptr;
  SDL_GPUGraphicsPipeline* blur_=nullptr;
  bool InitPost(Gpu& gpu);
  bool ResizePost(uint32_t w,uint32_t h);
  // Two transient display-referred targets. Their capacities follow the
  // window, so dragging an editor dock never reallocates either target.
  struct Fsr {
    SDL_GPUTextureFormat format{};
    SDL_GPUGraphicsPipeline *tone=nullptr,*easu=nullptr,*rcas=nullptr;
    SDL_GPUTexture *input=nullptr,*output=nullptr;
    glm::ivec2 inputSize{},outputSize{};
    bool attempted=false;
  } fsr_;
  bool PrepareFsr(glm::ivec2 input,glm::ivec2 output);
  void ReleaseFsr(bool pipelines);
  // The antialiased image replaces the display transform when there is one.
  bool Upscale(SDL_GPUCommandBuffer*,PostParams,const SDL_GPUViewport&,SDL_GPUTexture* antialiased);
  void PresentUpscale(SDL_GPUCommandBuffer*,SDL_GPURenderPass*,const SDL_GPUViewport&,bool);
  struct Smaa {
    struct Past {const GpuMesh* mesh; uint32_t first; glm::mat4 model;};
    struct Mover {const DrawItem* item; glm::mat4 model; SDL_GPUBuffer* last; uint32_t count;};
    SDL_GPUTextureFormat format{};
    SDL_GPUGraphicsPipeline *tone=nullptr,*edgePipe=nullptr,*weightPipe=nullptr,*blendPipe=nullptr,
        *resolve=nullptr,*accumulate=nullptr,*motionPipe=nullptr,*present=nullptr;
    SDL_GPUTexture *area=nullptr,*search=nullptr;
    SDL_GPUTexture *color=nullptr,*edges=nullptr,*weights=nullptr,*blended[2]{},*history[2]{},*motion=nullptr;
    SDL_GPUTexture* result=nullptr; // this frame's image
    glm::ivec2 size{};
    int allocated=0; // the mode the targets are for
    bool attempted=false,valid=false;
    unsigned frame=0;
    glm::dmat4 vp{1},lastVP{1}; // without jitter
    glm::vec4 rect{};
    glm::vec3 eye{},forward{};
    std::vector<Past> past,current;
    std::vector<Mover> movers;
  } smaa_;
  bool InitSmaa();
  struct Occlusion {
    SDL_GPUGraphicsPipeline *trace=nullptr,*blur=nullptr,*march=nullptr;
    SDL_GPUGraphicsPipeline *filter[2]{},*sunFilter[2]{};  // every pixel, one in four
    struct Image {
      SDL_GPUTexture* texture=nullptr;
      glm::ivec2 size{0};
      int layers=0;
    } targets[2],contact,lamps,lampsHalf,sun,sunHalf;
    bool attempted=false,told=false; // that one is missing
  } occlusion_;
  void ReleaseOcclusion();
  struct Exposure {
    SDL_GPUComputePipeline* pipeline=nullptr;
    SDL_GPUBuffer* bins=nullptr;
    std::array<SDL_GPUTransferBuffer*,2> readback{}; // one per frame in flight
    std::array<bool,2> pending{};
    AutoExposure adapted;
    float target=0;
    uint64_t last=0;
    bool attempted=false,measured=false;
  } exposure_;
  void ReleaseExposure();
  bool InitExposure();
  void ReadExposure(int slot);
  float ExposureGain(const RenderSettings&,const Daylight&,bool live);
  bool MeasureExposure(SDL_GPUCommandBuffer*,const SDL_GPUViewport&,int slot);
  void PrepareOcclusion(int& scale,bool& contact,int& lamps,bool& sun,glm::ivec2 scene);
  // A shadow filter for every opaque pixel: one in four first, if there is a target
  // for them, then blended or run again for the rest (shaders/shadow_image.hlsli).
  struct ShadowImage {
    SDL_GPUGraphicsPipeline* const* pipes;
    SDL_GPUTexture *target,*half,*maps;
    Uint32 layer=0;
  };
  bool DrawShadowImage(SDL_GPUCommandBuffer*,const ShadowImage&,const SDL_GPUViewport&);
  bool RunSunMask(SDL_GPUCommandBuffer*,const FrameUniforms&,const SunCover&,const Camera&,const glm::mat4& raster,const SDL_GPUViewport&);
  bool RunLampMask(SDL_GPUCommandBuffer*,const LightBudget::Masked&,std::span<const GpuLight>,const LocalShadows&,const Camera&,
                   const glm::mat4& raster,const SDL_GPUViewport&);
  bool RunOcclusion(SDL_GPUCommandBuffer*,int scale,bool contact,bool sunContact,const LightBudget::Contacts&,bool sunImage,
                    const LightBudget::Masked&,std::span<const GpuLight>,const RenderSettings&,const Camera&,const glm::mat4& raster,
                    const SDL_GPUViewport&);
  // Material textures in the camera view: anisotropic, and a finer mip level
  // when averaging jittered frames would soften them.
  SDL_GPUSampler* SurfaceSampler();
  SDL_GPUSampler* surfaceSampler_=nullptr;
  float surfaceBias_=0;
  int surfaceAnisotropy_=1;
  bool UploadSmaaTables(SDL_GPUCommandBuffer*);
  int PrepareSmaa(SDL_GPUCommandBuffer*,int wanted,glm::ivec2 size);
  void ReleaseSmaa(bool all);
  void FindMovers(const std::vector<DrawItem>& items,bool usable);
  bool RunSmaa(SDL_GPUCommandBuffer*,PostParams,const SDL_GPUViewport&,const Camera&,
               const std::vector<DrawItem>& items,const glm::mat4& raster);
  void ReleasePostTargets();
  void EnsureDepth(uint32_t w, uint32_t h);
  SDL_GPUTexture* EnsureTarget(uint32_t w, uint32_t h);

  void EnsureIm3dCapacity(uint32_t bytes);
  // Uploads skyVolume_ into skyTexture_ when it changed (a 1x1x1 open-sky texel when there is none).
  const MaterialLibrary* materials_ = nullptr;
  std::shared_ptr<const TexturePages> uploadedPages_;
  DetailPool detailPool_;
  int allocatedPages_=0;
  std::shared_ptr<TerrainDetail> terrainDetail_;
  std::future<TextureDetail> detailRead_;
  int pendingDetail_=-1;
  bool detailUnsupported_=false;
  // Data maps, then colour maps in sRGB: the resident previews, and the streamed detail
  // where the backend has no texture table.
  SDL_GPUTexture *previews_[2]{},*details_[2]{};
  std::array<int,TexturePages::limit> previewLayers_{}; // by page, in the array of its kind
  int PreviewLayer(int page) const {return page<0 ? page : previewLayers_[size_t(page)];}
  bool StreamDetail(SDL_GPUCommandBuffer*,const TextureDemand&);
  void ReleaseDetail();
  TextureSet textures_;
  bool StreamTextures(SDL_GPUCommandBuffer*,const TextureDemand&);
  SDL_GPUSampler* materialSampler_ = nullptr;
  bool UploadMaterials(SDL_GPUCommandBuffer* cmd);
  void UploadVolume(SDL_GPUCommandBuffer* cmd, std::shared_ptr<const SkyVolume> held,
                    std::shared_ptr<const SkyVolume>& uploaded, SDL_GPUTexture*& texture, bool surface);
  void LocalShadowPass(SDL_GPUCommandBuffer* cmd, const struct LocalShadows& shadows, const std::vector<DrawItem>& items);
  // The sun's shadow maps. "centre" is where detail matters most, usually the camera.
  void ShadowPass(SDL_GPUCommandBuffer* cmd, const RenderSettings& settings, bool debugView, const std::vector<DrawItem>& items,
                  glm::vec3 centre, FrameUniforms& fu);

  bool FogPass(SDL_GPUCommandBuffer*,FrameUniforms&,const RenderSettings&,const ActiveFogZones&,
               const LocalProjections&,const SunCover&,const std::vector<GpuLight>&);
  SDL_GPUGraphicsPipeline* fogDepthPipeline_=nullptr;
  bool sampleDepth_=false;
  SDL_GPUComputePipeline* screenMarch_=nullptr;
  SDL_GPUComputePipeline* screenResolve_=nullptr;
  bool PrepareScreenFog(glm::ivec2 rays);
  void ReleaseScreenFog();
  glm::ivec2 screenCapacity_{};
  SDL_GPUTexture* screenRaw_=nullptr;
  SDL_GPUTexture* screenHistory_[2]{};
  SDL_GPUTexture* fogResult_=nullptr; // borrowed for this frame
  // This small block follows the local shadow matrices in the mesh pass.
  // The 4 KiB frame block remains unchanged.
  struct CloudView { glm::vec4 layer{},grid{},footprint{}; };
  CloudView CloudPass(SDL_GPUCommandBuffer*,const FrameUniforms&,const CloudLayer&,bool litView);
  void ReleaseClouds();
  // The atmosphere, in the layers behind the clouds.
  struct {
    SDL_GPUComputePipeline* pipeline=nullptr;
    SDL_GPUTexture* tables=nullptr;
    std::shared_ptr<const AirTables> uploaded;
    bool failed=false;
  } air_;
  bool PrepareAirField();
  bool UploadAir(SDL_GPUCommandBuffer*,const std::shared_ptr<const AirTables>&);
  bool AirPass(SDL_GPUCommandBuffer*,const FrameUniforms&,const Daylight&);
  void ReleaseAir();
  SDL_GPUComputePipeline *cloudNoisePipeline_=nullptr, *cloudLightPipeline_=nullptr;
  SDL_GPUTexture *cloudNoise_=nullptr, *cloudField_=nullptr;
  SDL_GPUBuffer* cloudSun_=nullptr;
  bool cloudNoiseReady_=false, cloudUnsupported_=false;
  SDL_GPUComputePipeline* fogPipeline_=nullptr;
  SDL_GPUTexture* fogTexture_=nullptr;
  SDL_GPUComputePipeline* fogIntegrate_=nullptr;
  SDL_GPUTexture* fogHistory_[2]{};
  glm::mat4 fogPreviousVP_{1};
  uint32_t glassFrame_=0;
  uint64_t glassSignature_=0,glassLampSignature_=0;
  bool glassValid_=false;
  glm::vec4 fogPreviousEye_{};
  glm::vec3 fogPreviousForward_{};
  uint32_t fogFrame_=0;
  uint64_t fogSignature_=0, fogLampSignature_=0;
  bool fogValid_=false;
  bool fogUnsupported_=false;
  Gpu* gpu_ = nullptr;
  static constexpr int kFramesInFlight = 2;
  static_assert(kFramesInFlight==GpuTimers::slots && kFramesInFlight==2);
  SDL_GPUFence* inFlight_[kFramesInFlight]{};
  bool submissionFailed_ = false;
  SDL_GPUGraphicsPipeline* skyPipeline_ = nullptr;
  std::unordered_map<const DrawItem*,glm::vec4> glassItems_;
  SDL_GPUGraphicsPipeline* cutoutDepth_=nullptr;
  std::unordered_map<const DrawItem*,MaterialInstance> masks_;
  void BindDepth(SDL_GPUCommandBuffer*,SDL_GPURenderPass*,const DrawItem&,const glm::mat4&,float push,
                 SDL_GPUGraphicsPipeline* solid,SDL_GPUGraphicsPipeline* cutout,bool& bound);
  enum class Casters { All, Static, Dynamic };
  RockShadowState rockFrame_{};
  ShadowChanges rockBounds_{};
  uint64_t cachedRockFaces_=0;
  bool RockCaster(const DrawItem&) const;
  void DrawCasters(SDL_GPUCommandBuffer*,SDL_GPURenderPass*,const std::vector<DrawItem>&,
                   const glm::mat4&,float,bool local,bool& maskBound,int indirectView,bool useRock,Casters=Casters::All);
  void ClassifyGlass(const std::vector<DrawItem>&);
  glm::vec4 GlassTint(const DrawItem&) const;
  void TransmissionPass(SDL_GPUCommandBuffer*,const std::vector<DrawItem>&,FrameUniforms&);
  SDL_GPUTexture *transmission_=nullptr,*transmissionDepth_=nullptr;
  SDL_GPUGraphicsPipeline* transmissionPipeline_=nullptr;
  SurfaceSet surfaces_;
  SDL_GPUGraphicsPipeline* wirePipeline_ = nullptr;
  SDL_GPUGraphicsPipeline* im3dStripPipeline_ = nullptr;
  SDL_GPUGraphicsPipeline* im3dListPipeline_ = nullptr;
  StaticTiles staticTiles_;
  SDL_GPUTexture* staticDepth_=nullptr;
  SDL_GPUGraphicsPipeline* restoreDepth_=nullptr;
  SDL_GPUGraphicsPipeline* tileClear_=nullptr;
  PaneRegion panesThisFrame_;
  bool sealedView_=false;
  std::unordered_map<const DrawItem*,MaterialInstance> frameMaterials_;
  MaterialInstance FrameMaterial(const DrawItem&);
  // The shadow maps of one kind of light, and what draws casters into them.
  struct CasterMaps {
    SDL_GPUTextureFormat format{};
    float unit=0; // one step of its depth
    SDL_GPUGraphicsPipeline *solid=nullptr,*runs=nullptr,*rock=nullptr,*cutout=nullptr;
    uint32_t Bytes() const {return format==SDL_GPU_TEXTUREFORMAT_D16_UNORM ? 2 : 4;} // per texel
  } sunMaps_,lampMaps_;
  struct ShadowKey {
    uint64_t revision;
    uint32_t first,count;
    glm::mat4 model;
    float push;
    uint64_t coverage=0;
    bool fixed=false;
    bool operator==(const ShadowKey&) const = default;
  };
  struct ShadowCache {
    std::vector<ShadowKey> keys;
    glm::mat4 projection{0};
    glm::vec4 middle{};
    bool valid=false;
    RockShadowState rock{};
  } localCache_;
  bool Casts(const DrawItem&) const;
  ShadowKey CasterKey(const DrawItem&,float push) const;
  // Water (WaterPass.inl).
  // The maps around one body of water: its ground, its shore and its foam.
  struct WaterPlace {
    uint32_t body=0;               // whose, counted from 1. 0 is nobody's
    int side=0;                    // texels
    float metres=0;                // across
    SDL_GPUTexture *ground=nullptr,*tops=nullptr; // seen from just above the water, and from high above
    SDL_GPUTexture *coast=nullptr;                // distance and direction to the shore
    SDL_GPUTexture *flow[2]{},*sheet=nullptr;     // the shallow water, and the surface it has
    SDL_GPUTexture *foam[2]{};
    std::vector<ShadowKey> keys;   // what the ground was drawn from
    glm::vec2 corner{0},level{0},moved{0};
    float time=0,clock=0;          // of the last frame, and of the shore's own waves
    float behind=0;                // seconds that a new shore still has to run before it looks alive
    float foamDue=0;               // seconds of this frame, and where the map was before it
    glm::vec2 foamFrom{0};
    int foamNow=0,flowNow=0;
    bool mapped=false,running=false,foamed=false;
    uint64_t used=0;               // frame
  };
  struct WaterView {
    WaterBody body;
    uint32_t number=0;             // its id, or its place in the level's list from 1 where it has none
    glm::vec4 eye{0},reach{0};     // the grid's place, water_vertex.hlsl
    std::vector<glm::vec4> blocks; // squares of the grid in view
    bool wet=false;                // the eye is in this water or close above it
    WaterPlace* place=nullptr;
    std::shared_ptr<WaterBlock> block;
  };
  struct Water {
    static constexpr uint32_t gridSide=32,raySide=512,rayLayers=4,laceSide=1024,coastSide=128;
    static constexpr int levels=7;           // sizes of grid squares
    static constexpr float finest=.2f;       // metres between vertices at the camera
    std::vector<WaterView> views;            // of this frame, the one nearest to the eye's height last
    std::array<WaterPlace,3> places;
    SDL_GPUComputePipeline* waves=nullptr;
    SDL_GPUGraphicsPipeline *surface=nullptr,*copy=nullptr,*rays=nullptr,*under=nullptr,*trail=nullptr;
    SDL_GPUGraphicsPipeline *flow=nullptr,*coast=nullptr,*sheet=nullptr,*moisten=nullptr,*ripple=nullptr;
    SDL_GPUTexture* ripples[2]{};            // rings, wakes and splashes around the camera
    int rippleSide=0,rippleNow=0;            // texels, and which of the two is the newer one
    glm::ivec2 rippleCorner{0};              // in texels
    float rippleTime=0,stirred=-1e9f;        // seconds of their last step, and when something moved in the water
    bool rippling=false;
    SDL_GPUGraphicsPipeline *dive=nullptr,*line=nullptr;     // for an eye in the water
    SDL_GPUGraphicsPipeline *sunken=nullptr,*raised=nullptr; // glass in the picture behind the water, glass over it
    std::shared_ptr<SurfaceBuilds> builds,dives,panes[2];    // surface, dive, glass behind and over the water, until they are ready
    SDL_GPUSampler* clamped=nullptr;
    SDL_GPUBuffer *spectrum=nullptr,*work=nullptr,*indices=nullptr;
    SDL_GPUTexture *fields=nullptr;          // the waves, repeating
    SDL_GPUTexture *caustics=nullptr,*lace=nullptr,*blank=nullptr;
    SDL_GPUTexture *jumps[2]{};              // while a coast is measured
    std::map<int,SDL_GPUTexture*> depths;    // for drawing a ground, by size
    SDL_GPUTexture *scene=nullptr;           // behind the water, w metres
    glm::ivec2 size{};                       // of that picture
    WaveShape shape;
    std::array<std::array<float,WaterSpectrum::mips>,WaterSpectrum::bands> lost{};
    uint64_t retryAt=0;
    bool missing=false,shaped=false,ready=false;
  } water_;
  void ReleaseWater();
  void TellWater(uint64_t missing);
  void ReleasePlace(WaterPlace&);
  bool InitWater(SDL_GPUCommandBuffer*);
  void InitDive();
  void InitPanes(bool over);
  SDL_GPUTexture* WaterImage(SDL_GPUTextureFormat,uint32_t size,uint32_t layers,bool mips,SDL_GPUTextureUsageFlags);
  bool UploadWater(SDL_GPUCommandBuffer*,SDL_GPUBuffer* to,const void* data,uint32_t bytes);
  bool ResizeWater(glm::ivec2 size);
  bool FillWater(SDL_GPUCommandBuffer*,SDL_GPUTexture* to,SDL_GPUGraphicsPipeline*,std::span<const SDL_GPUTextureSamplerBinding>,
                 const void* uniforms,size_t bytes);
  bool RunWaves(SDL_GPUCommandBuffer*,float seconds);
  bool RunFoam(SDL_GPUCommandBuffer*,WaterPlace&,const WaterBlock&,glm::vec2 last,float elapsed,bool keep);
  bool RunRipples(SDL_GPUCommandBuffer*,glm::vec3 eye,float now);
  bool RunShore(SDL_GPUCommandBuffer*,WaterPlace&,const WaterBody&,float windDeg,float seconds,bool fresh);
  void PlaceWater(const WaterBody&,glm::vec3 eye,const Frustum&,WaterView&) const;
  void FindWater(const RenderSettings&,const Camera&,const glm::mat4& vp);
  void GivePlaces(glm::vec3 eye);
  bool DrawWaterGround(SDL_GPUCommandBuffer*,const std::vector<DrawItem>&,const WaterView&,glm::vec3 eye);
  bool FindCoast(SDL_GPUCommandBuffer*,WaterPlace&);
  bool PrepareWater(SDL_GPUCommandBuffer*,const RenderSettings&,const std::vector<DrawItem>&,const Camera&,const FrameUniforms&,
                    glm::ivec2 size,float pixelsPerMetre);
  bool WetGround(SDL_GPUCommandBuffer*,const SDL_GPUViewport&,const FrameUniforms&);
  bool CopyWaterScene(SDL_GPUCommandBuffer*,const SDL_GPUViewport&,const Camera&);
  void DrawWater(SDL_GPUCommandBuffer*,SDL_GPURenderPass*,const WaterView&,const glm::mat4& vp);
  void DrawWaterLine(SDL_GPUCommandBuffer*,SDL_GPURenderPass*,const WaterView&,const FrameUniforms&);
  struct SunShadows {
    SDL_GPUTexture* map=nullptr;  // one layer per map
    int size=0,wanted=0;          // texels per side, and those asked for
    int told=0;                   // the size last reported as too small
    int room=0;                   // layers
    glm::mat3 axes{0};
    float push=-1;
    sun::Box fit;
    sun::Layout layout;
    std::array<glm::mat4,sun::Most> vp{};
    struct Drawn {
      sun::Layer at;
      glm::vec2 depth{0};
      RockShadowState rock{};
      bool valid=false;
      bool missed=false;          // a caster changed where this map is not read
    };
    std::array<Drawn,sun::Most> drawn{};
    struct Caster { ShadowKey key; sun::Box box; };
    std::vector<Caster> casters,next;
    std::vector<const DrawItem*> items;
    std::vector<sun::Box> changes;
    void Forget() {drawn={};}
  } sun_;
  bool PrepareSunMaps(int layers);
  SDL_GPUTexture* DepthMaps(const CasterMaps&,glm::ivec2 size,int layers,bool needed);
  bool PrepareLampMaps(LocalShadows& local);
  LocalShadows cachedLocalViews_{};
  DynamicShadowBounds cachedDynamicBounds_{};
  bool CollectCasters(const std::vector<DrawItem>&,float,std::vector<ShadowKey>&,
                      DynamicShadowBounds* dynamicBounds=nullptr) const;
  SDL_GPUBuffer* fogLightsBuffer_=nullptr;
  SDL_GPUTexture* localAtlas_ = nullptr;
  int lampCells_=0,lampsShort_=0; // its size, and the last one there was no memory for
  SDL_GPUSampler* depthSampler_ = nullptr;
  std::shared_ptr<const SkyVolume> skyVolume_;
  std::shared_ptr<const SkyVolume> skyUploaded_;  // held, so a new volume never reuses its address
  std::shared_ptr<const SkyVolume> surfaceVolume_, surfaceUploaded_;
  SDL_GPUTexture* surfaceTexture_ = nullptr;
  SDL_GPUTexture* skyTexture_ = nullptr;
  SDL_GPUSampler* skySampler_ = nullptr;
  SDL_GPUTexture* depth_ = nullptr;
  uint32_t depthW_ = 0, depthH_ = 0;
  SDL_GPUTexture* target_ = nullptr;
  uint32_t targetW_ = 0, targetH_ = 0;
  SDL_GPUBuffer* lightBuffer_ = nullptr;
  SDL_GPUBuffer* im3dBuffer_ = nullptr;
  uint32_t im3dCapacity_ = 0;
  SDL_GPUTransferBuffer* upload_ = nullptr;
  uint32_t uploadCapacity_ = 0;
  RenderStats stats_;
  std::string capturePath_;
  bool texturesArriving_ = false;
  bool offscreen_ = false;
  bool tileClusters_ = false;
  bool deviceCheck_ = false;
  glm::vec4 viewRect_{0.0f};

  int inFlightNext_ = 0;
};

}  // namespace cave
