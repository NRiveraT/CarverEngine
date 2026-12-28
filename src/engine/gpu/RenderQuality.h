#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <glm/glm.hpp>

namespace cave {
// Device preferences only. These limits never raise the authored quality.
struct RenderQuality {
  int divisor=2;
  int maxSteps=64;
  bool croppedGlass=true;
  static constexpr int sunSizes[]={1024,1536,2048,3072,4096};
  int sunTexels=2048; // per side of each sun shadow map, one of the sizes above
  static constexpr int lampSizes[]={2048,4096,8192};
  int lampTexels=4096; // per side of the map all lamps share, at most
  bool coloredSun=true;
  bool detail=true;
  int detailPages=22;
  bool occlusion=true;
  bool displacement=true,tessellation=true;
  bool bloom=true,screenReflections=true,volumetricFog=true,specularAA=true;
  // Filmic keeps a history of the image, T2x blends two frames, 1x has no history.
  enum Antialias { NoAntialias, Smaa1x, SmaaT2x, Filmic };
  int antialias=Filmic;
  int anisotropy=8; // texture samples along a surface seen at an angle, 1 is off
  // Ambient occlusion traces one ray set per 2x2 pixels, or per pixel.
  enum Occlusion { NoOcclusion, HalfOcclusion, FullOcclusion };
  int ambientOcclusion=HalfOcclusion;
  bool contactShadows=true;
  int contactLamps=3; // lamps that also cast them, 0 to 3
  int textureMemory=256; // MiB of detailed maps, where the backend has a texture table
  // How richly plants cover the ground, and how far. There is no count to set: 1 just hides
  // the ground of a flat meadow, less makes far blades wider and ends them sooner.
  float plants=1.f;
  // Water: texels of the maps around a shore, how many bodies have them, steps of a reflection.
  enum Water { LowWater, MediumWater, HighWater };
  int water=HighWater;
  // How far the clusters of rock and models may lie off the real surface, in pixels of the
  // screen and in texels of a shadow map. ClusterTree.h explains them.
  float clusterError=1.f;
  bool ReliefActive() const {return detail && displacement;}
  bool SubdivisionActive() const {return ReliefActive() && tessellation;}
  bool operator==(const RenderQuality&) const = default;

  static RenderQuality Balanced() {
    RenderQuality q{3,12,true,2048,4096,true,true,12};
    q.water=MediumWater;
    return q;
  }
  static RenderQuality Laptop() {
    RenderQuality q{4,8,true,1024,2048,false,true,6};
    q.tessellation=false;
    q.antialias=Smaa1x;
    q.anisotropy=4;
    q.ambientOcclusion=NoOcclusion;
    q.contactShadows=false;
    q.contactLamps=1;
    q.textureMemory=96;
    q.plants=.45f;
    q.water=LowWater;
    q.clusterError=2.f;
    return q;
  }
  void Sanitize() {
    detailPages=std::clamp(detailPages,1,22);
    const auto round=[](int& texels,std::span<const int> sizes) {
      int size=sizes[0];
      for (int s:sizes) if (s<=texels) size=s;
      texels=size;
    };
    round(sunTexels,sunSizes);
    round(lampTexels,lampSizes);
    divisor=std::clamp(divisor,2,4);
    maxSteps=std::clamp(maxSteps,4,64);
    antialias=std::clamp(antialias,int(NoAntialias),int(Filmic));
    anisotropy=std::clamp(anisotropy,1,16);
    contactLamps=std::clamp(contactLamps,0,3);
    textureMemory=std::clamp(textureMemory,16,1024);
    water=std::clamp(water,int(LowWater),int(HighWater));
    clusterError=std::isfinite(clusterError) ? std::clamp(clusterError,.25f,4.f) : 1.f;
    plants=std::isfinite(plants) ? std::clamp(plants,.1f,4.f) : 1.f;
    ambientOcclusion=std::clamp(ambientOcclusion,int(NoOcclusion),int(FullOcclusion));
  }
  // Fixed ratio to the chosen render resolution in both Edit and Play.
  // Account for padding per 3D texture, including the two history images.
  glm::ivec2 ScreenSize(int w,int h) const {
    const int step=std::clamp(divisor,2,4);
    return {1+(std::max(w,1)-1)/step,1+(std::max(h,1)-1)/step};
  }
  static constexpr uint64_t ScreenBytes(uint32_t x,uint32_t y) {
    return 3*((16ull*x*y+65535)/65536)*65536;
  }

  // Capacity is storage only. A nonzero result must contain every requested
  // ray. If the optional padding for future dock resizes cannot fit, try
  // precisely the required footprint before falling back to the froxel path.
  static glm::ivec2 ScreenCapacity(glm::ivec2 rays,glm::ivec2 window,glm::ivec2 current,
                                    bool telemetry,bool glassAllocated,const auto& fits) {
    if (rays.x<1 || rays.y<1 || glm::any(glm::greaterThan(rays,window))) return {};
    constexpr uint64_t MiB=1024*1024;
    const auto bytes=[](glm::ivec2 size) {return ScreenBytes(size.x,size.y);};
    const auto allowed=[&](glm::ivec2 size) {
      if (!telemetry) return bytes(size)<=ScreenBytes(960,540);
      return fits(bytes(size)+(glassAllocated ? 0 : 12*MiB)+8*MiB);
    };
    // Grow the storage in small blocks. Do not reserve an entire ultrawide
    // window for a narrow viewport. Retain small amounts of spare capacity.
    const glm::ivec2 block(64,32);
    const auto aligned=((rays+block-1)/block)*block;
    const auto target=glm::min(window,glm::max(glm::ivec2(960,540),aligned));
    const bool reuse=glm::all(glm::lessThanEqual(rays,current));
    if (reuse && bytes(current)<=2*bytes(target)) return current;
    if (allowed(target)) return target;
    if (target!=rays && allowed(rays)) return rays;
    return reuse ? current : glm::ivec2(0);
  }
};

struct RenderScale {
  // Ratios are display pixels per input pixel. Native is always explicit.
  enum Mode { Native, UltraQuality, Quality, Balanced, Performance, Custom };
  int mode=Native;
  int percent=75;
  float sharpness=.35f;
  bool operator==(const RenderScale&) const = default;
  void Sanitize() {
    if (mode<Native || mode>Custom) mode=Native;
    percent=std::clamp(percent,50,99);
    sharpness=std::isfinite(sharpness) ? std::clamp(sharpness,0.f,1.f) : .35f;
  }
  glm::ivec2 Input(int w,int h) const {
    constexpr int ratios[]={10,13,15,17,20};
    const int divisor=mode==Custom ? 100 : ratios[mode>=Native && mode<=Performance ? mode : Native];
    const int numerator=mode==Custom ? std::clamp(percent,50,99) : 10;
    auto scale=[&](int n) {return std::max(1,int((int64_t(n)*numerator+divisor/2)/divisor));};
    return {scale(w),scale(h)};
  }
  static constexpr uint64_t TargetBytes(uint32_t w,uint32_t h) {
    return (4ull*w*h+65535)/65536*65536;
  }
};

// Only persistent submission settings belong here. Debug and capture
// switches live on DrivenSettings and never enter a device profile.
struct RenderPathQuality {
  bool camera=true,hiz=true,lod=true,shadows=true,lights=true;
  bool fastPCSS=false,importedClusters=true;
  bool operator==(const RenderPathQuality&) const = default;
};

// Half-open XY bounds in the existing 120 x 68 translucent fog grid.
// Every visible pane contributes. Clip-plane crossings use the full grid.
struct PaneRegion {
  static constexpr int width=120,height=68;
  glm::ivec2 lo{width,height},hi{0};
  static PaneRegion Full() {return {{0,0},{width,height}};}
  glm::ivec4 Rect() const {
    if (hi.x<=lo.x || hi.y<=lo.y) return {0,0,width,height};
    return {lo,hi};
  }
  void Include(const glm::mat4& vp,glm::vec3 a,glm::vec3 b) {
    glm::vec2 lower(1),upper(0);
    for(int i=0;i<8;++i) {
      auto q=vp*glm::vec4(i&1 ? b.x:a.x,i&2 ? b.y:a.y,i&4 ? b.z:a.z,1);
      if (!(q.w>.0001f) || !std::isfinite(q.x+q.y+q.w)) { *this=Full(); return; }
      auto uv=glm::clamp(glm::vec2(q)/q.w*glm::vec2(.5f,-.5f)+.5f,0.f,1.f);
      lower=glm::min(lower,uv);
      upper=glm::max(upper,uv);
    }
    // Pad for trilinear reconstruction and the integration cross filter.
    glm::vec2 size(width,height);
    lo=glm::min(lo,glm::max(glm::ivec2(0),glm::ivec2(glm::floor(lower*size))-2));
    hi=glm::max(hi,glm::min(glm::ivec2(width,height),glm::ivec2(glm::ceil(upper*size))+2));
  }
};
}
