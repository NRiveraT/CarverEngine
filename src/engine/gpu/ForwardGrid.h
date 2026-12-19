#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

namespace cave {
// World-space clusters, eight metres per cell. Each bit represents one
// original light index. Unlike fog, direct lighting must never drop a lamp.
struct ForwardGrid {
  static constexpr unsigned side=8, threshold=8;
  std::array<std::array<unsigned,8>,512> cells{};
  static bool ConeIntersects(glm::vec3 offset,glm::vec4 cone) {
    if(cone.w<=0) return true;
    const float axis=glm::dot(offset,glm::vec3(cone));
    const float lateral=std::sqrt(std::max(0.f,glm::dot(offset,offset)-axis*axis));
    const float sine=std::sqrt(std::max(0.f,1.f-cone.w*cone.w));
    return axis>=-.868f && lateral*cone.w-axis*sine<=.868f;
  }
  void Insert(glm::vec3 relative,float range,unsigned index,glm::vec4 cone=glm::vec4(0)) {
    if (index>=256 || !(range>0)) return;
    glm::vec3 c=relative*.125f+4.f;
    float radius=range*.125f+.001f;
    if (!std::isfinite(c.x+c.y+c.z+radius)) return;
    auto lo=glm::ivec3(glm::clamp(glm::floor(c-radius),0.f,8.f));
    auto hi=glm::ivec3(glm::clamp(glm::floor(c+radius),-1.f,7.f));
    for(int z=lo.z;z<=hi.z;++z) for(int y=lo.y;y<=hi.y;++y) for(int x=lo.x;x<=hi.x;++x) {
      glm::vec3 corner(x,y,z);
      auto delta=c-glm::clamp(c,corner,corner+1.f);
      if(glm::dot(delta,delta)<=radius*radius && ConeIntersects(corner+.5f-c,cone))
        cells[x+8*y+64*z][index/32]|=1u<<(index%32);
    }
  }
};
static_assert(sizeof(ForwardGrid)==16384);
}
