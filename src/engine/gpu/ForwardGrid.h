#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

namespace cave {
// World-space clusters in camera-relative coordinates. Each bit represents one
// original light index. Unlike fog, direct lighting must never drop a lamp.
template<int Side,int Metres>
struct LightCells {
  std::array<std::array<unsigned,8>,Side*Side*Side> cells{};
  static bool ConeIntersects(glm::vec3 offset,glm::vec4 cone) {
    if(cone.w<=0) return true;
    const float axis=glm::dot(offset,glm::vec3(cone));
    const float lateral=std::sqrt(std::max(0.f,glm::dot(offset,offset)-axis*axis));
    const float sine=std::sqrt(std::max(0.f,1.f-cone.w*cone.w));
    return axis>=-.868f && lateral*cone.w-axis*sine<=.868f;
  }
  void Insert(glm::vec3 relative,float range,unsigned index,glm::vec4 cone=glm::vec4(0)) {
    if (index>=256 || !(range>0)) return;
    glm::vec3 c=relative/float(Metres)+float(Side/2);
    float radius=range/float(Metres)+.001f;
    if (!std::isfinite(c.x+c.y+c.z+radius)) return;
    auto lo=glm::ivec3(glm::clamp(glm::floor(c-radius),0.f,float(Side)));
    auto hi=glm::ivec3(glm::clamp(glm::floor(c+radius),-1.f,float(Side-1)));
    for(int z=lo.z;z<=hi.z;++z) for(int y=lo.y;y<=hi.y;++y) for(int x=lo.x;x<=hi.x;++x) {
      glm::vec3 corner(x,y,z);
      auto delta=c-glm::clamp(c,corner,corner+1.f);
      if(glm::dot(delta,delta)<=radius*radius && ConeIntersects(corner+.5f-c,cone))
        cells[x+Side*(y+Side*z)][index/32]|=1u<<(index%32);
    }
  }
};
// Outside the camera grids, intersect three 1D bit masks. Their domain
// spans the live lamps, so coverage has no camera distance or level-size
// cutoff. A box may overestimate a sphere or cone but cannot clip it.
struct DistantLightDomain {
  static constexpr unsigned bins=64;
  glm::vec4 origin{0},scale{0};
  static DistantLightDomain Fit(glm::vec3 lo,glm::vec3 hi) {
    if (glm::any(glm::greaterThan(lo,hi))) return {};
    return {{lo,0},{float(bins)/glm::max(hi-lo,glm::vec3(.01f)),0}};
  }
  glm::vec3 Project(glm::vec3 p) const {
    return (p-glm::vec3(origin))*glm::vec3(scale);
  }
};
static_assert(sizeof(DistantLightDomain)==32);

struct ForwardGrid {
  static constexpr unsigned threshold=2;
  LightCells<16,2> fine;
  LightCells<16,8> coarse;
  static constexpr unsigned bins=DistantLightDomain::bins;
  static constexpr unsigned cells=8192+3*bins;
  std::array<std::array<unsigned,8>,3*bins> distant{};
  void InsertDistant(const DistantLightDomain& domain,glm::vec4 sphere,unsigned index) {
    if(index>=256 || !(sphere.w>0)) return;
    const auto c=domain.Project(glm::vec3(sphere));
    const auto r=sphere.w*glm::vec3(domain.scale)+.001f;
    for (unsigned axis=0;axis<3;++axis) {
      if (!std::isfinite(c[axis]+r[axis])) continue;
      const int lo=int(std::clamp(std::floor(c[axis]-r[axis]),0.f,float(bins-1)));
      const int hi=int(std::clamp(std::floor(c[axis]+r[axis]),0.f,float(bins-1)));
      for (int i=lo;i<=hi;++i) distant[axis*bins+i][index/32]|=1u<<(index%32);
    }
  }
  void Insert(glm::vec3 p,float radius,unsigned index,glm::vec4 cone) {
    fine.Insert(p,radius,index,cone);
    coarse.Insert(p,radius,index,cone);
  }
};
static_assert(sizeof(ForwardGrid)==ForwardGrid::cells*32 && sizeof(ForwardGrid)==262144+6144);
static_assert(ForwardGrid::cells%64==0);

// Slices of the camera's view for direct light, after the world grids in the
// same buffer. They fit distant surfaces much closer. The world grids still
// serve bounce lookups and surfaces outside the view. Mirrors scene_grid.hlsl.
struct ViewSlices {
  static constexpr unsigned x=16,y=9,z=24,cells=x*y*z;
  static constexpr float first=.25f; // metres, the end of the nearest slice starts here
  glm::vec4 right{0},up{0},forward{0}; // world to view, forward is distance
  glm::vec4 lens{0};                   // projection scale xy, offset xy
  glm::vec4 slices{0};                 // on, first, slices per doubling of distance
  // Raster is the projection with this frame's jitter. Reach is the farthest
  // distance any lamp touches.
  static ViewSlices Fit(const glm::mat4& view,const glm::mat4& raster,float reach) {
    ViewSlices v;
    const auto row=[&](int i,float sign) {return sign*glm::vec4(view[0][i],view[1][i],view[2][i],view[3][i]);};
    v.right=row(0,1);
    v.up=row(1,1);
    v.forward=row(2,-1);
    v.lens={raster[0][0],raster[1][1],raster[2][0],raster[2][1]};
    v.slices={1,first,float(z)/std::log2(std::max(reach,16.f)/first),0};
    return v;
  }
};
static_assert(sizeof(ViewSlices)==80 && ViewSlices::cells%64==0);
}
