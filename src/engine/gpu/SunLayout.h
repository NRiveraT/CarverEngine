#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Where the sun's shadow maps lie: squares across the light, all with the same
// number of texels. The first is small and follows the camera. Each next one is
// larger by the same factor, and the last holds the whole level, so a texel stays
// about as large on screen near and far. shaders/sun_filter.hlsli reads them.
//
// A map only moves in blocks of whole texels, and only once the camera has left
// the middle of it. In between it keeps its depth, and a caster that moves
// redraws only the maps that read it.
namespace cave::sun {

inline constexpr int Most=6;            // SunLayersMost in sun_filter.hlsli
inline constexpr uint32_t tintSize=512;
inline constexpr uint64_t tintBytes=2ull*(8+4)*tintSize*tintSize;

inline constexpr float Finest=8.f,Coarsest=24.f;    // half width of the first map, metres
inline constexpr float Penumbra=3.f/128;            // widest penumbra, as part of that
inline constexpr float Gap=40.f;                    // blockers farther away blur no further, metres
inline constexpr float FadeStart=.85f,FadeEnd=.91f; // of a map's half width, from the camera
inline constexpr float Blocks=16;                   // per half width
inline constexpr float Slack=.75f/Blocks;           // camera drift a map puts up with

// How far a filter reads past its receiver, in metres: its disc, then half a
// texel of normal offset, the bilinear square and the rounding of its corner.
inline float Reach(float half,float widest,uint32_t size) {return 1.2247f*widest+3*2*half/float(size);}
static_assert(FadeEnd+Slack+1.2247f*Penumbra+6.f/1024<=1);

// World to the light's axes: right, up, toward the sun. A rotation and nothing
// else, so texels stay where they are in the world whatever the level holds.
inline glm::mat3 Axes(glm::vec3 toSun)
{
  const glm::vec3 pole=std::abs(toSun.y)>.99f ? glm::vec3(0,0,1) : glm::vec3(0,1,0);
  const auto right=glm::normalize(glm::cross(pole,toSun));
  return glm::transpose(glm::mat3(right,glm::cross(toSun,right),toSun));
}

// Bounds along the light's axes.
struct Box {
  glm::vec3 lo{1e30f},hi{-1e30f};
  bool Empty() const {return lo.x>hi.x;}
  void Add(const Box& b) {lo=glm::min(lo,b.lo);hi=glm::max(hi,b.hi);}
  bool Holds(const Box& b) const {
    return glm::all(glm::lessThanEqual(lo,b.lo)) && glm::all(glm::greaterThanEqual(hi,b.hi));
  }
  bool operator==(const Box&) const=default;
};

// The part of the light's space the maps have to hold. Keep the last answer while
// it still holds every caster and wastes little, or a moving body would move the maps.
inline Box Fit(const Box& kept,const Box& casters)
{
  const auto size=casters.hi-casters.lo;
  const auto pad=glm::max(.05f*size,glm::vec3(1));
  if (!kept.Empty() && kept.Holds(casters) &&
      glm::all(glm::lessThanEqual(kept.hi-kept.lo,1.6f*(size+2.f*pad)))) return kept;
  return {casters.lo-pad,casters.hi+pad};
}

struct Layer {
  glm::vec2 centre{0};
  float half=0;
  // The map before this one serves everything closer to the camera. Nothing
  // within "hole" of the anchor is ever read here, wherever the camera drifts.
  glm::vec2 anchor{0};
  float hole=0;

  bool Touches(const Box& b) const {
    return b.lo.x<=centre.x+half && b.hi.x>=centre.x-half && b.lo.y<=centre.y+half && b.hi.y>=centre.y-half;
  }
  // Can a change to this caster be seen through this map?
  bool Needs(const Box& b) const {
    if (b.Empty() || !Touches(b)) return false;
    const auto reach=glm::max(glm::abs(glm::vec2(b.lo)-anchor),glm::abs(glm::vec2(b.hi)-anchor));
    return std::max(reach.x,reach.y)>hole;
  }
  bool operator==(const Layer&) const=default;
};

struct Layout {
  std::array<Layer,Most> layers{};
  int count=0;
  float widest=0;  // penumbra bound in metres, the same in every map

  // Rock near the camera is drawn displaced. A map takes part if it is read there.
  bool Near(int i,float radius) const {return i==0 || FadeStart*layers[i-1].half<radius;}
};

inline Layout Place(const Layout& kept,const Box& level,glm::vec2 eye,float tangent,uint32_t size)
{
  Layout o;
  // A softer sun needs a wider filter, not finer texels.
  const float finest=std::clamp(std::min(level.hi.z-level.lo.z,Gap)*tangent/Penumbra,Finest,Coarsest);
  const float whole=std::max({.5f*(level.hi.x-level.lo.x),.5f*(level.hi.y-level.lo.y),finest});
  const int steps=std::clamp(int(std::lround(std::log2(whole/finest))),0,Most-1);
  o.count=1+steps;
  o.widest=finest*Penumbra;
  const auto follow=[&](float half,const glm::vec2* last) {
    const float block=half/Blocks;
    glm::vec2 at;
    for (int k=0;k<2;++k)
      at[k]=last && std::abs(eye[k]-(*last)[k])<=.75f*block ? (*last)[k] : std::round(eye[k]/block)*block;
    return at;
  };
  for (int i=0;i<o.count;++i) {
    auto& l=o.layers[i];
    const bool last=i==steps;
    l.half=last ? whole : finest*std::pow(whole/finest,float(i)/steps);
    const auto& was=kept.layers[i];
    const bool same=i<kept.count && was.half==l.half;
    if (last) {
      l.centre=.5f*glm::vec2(level.lo+level.hi);
      l.anchor=i ? follow(l.half,same ? &was.anchor : nullptr) : l.centre;
    } else l.anchor=l.centre=follow(l.half,same ? &was.centre : nullptr);
    if (i) l.hole=std::max(0.f,FadeStart*o.layers[i-1].half-Slack*l.half-Reach(l.half,o.widest,size));
  }
  return o;
}
} // namespace cave::sun
