#pragma once
#include <array>
#include <cmath>
#include <glm/glm.hpp>

namespace cave {
// World-space clusters, eight metres per cell. Each bit represents one
// original light index. Unlike fog, direct lighting must never drop a lamp.
struct ForwardGrid {
  static constexpr unsigned side=8, threshold=8;
  std::array<std::array<unsigned,8>,512> cells{};
  void Insert(glm::vec3 relative,float range,unsigned index) {
    if (index>=256 || !(range>0)) return;
    glm::vec3 c=relative*.125f+4.f;
    float radius=range*.125f+.001f;
    if (!std::isfinite(c.x+c.y+c.z+radius)) return;
    auto lo=glm::ivec3(glm::clamp(glm::floor(c-radius),0.f,8.f));
    auto hi=glm::ivec3(glm::clamp(glm::floor(c+radius),-1.f,7.f));
    for(int z=lo.z;z<=hi.z;++z) for(int y=lo.y;y<=hi.y;++y) for(int x=lo.x;x<=hi.x;++x) {
      glm::vec3 corner(x,y,z);
      auto delta=c-glm::clamp(c,corner,corner+1.f);
      if(glm::dot(delta,delta)<=radius*radius)
        cells[x+8*y+64*z][index/32]|=1u<<(index%32);
    }
  }
};
static_assert(sizeof(ForwardGrid)==16384);
}
