#pragma once
#include <glm/glm.hpp>
#include <array>
#include "ForwardGrid.h"
#include <cstdint>
#include <cmath>

namespace cave {
// A packed list per cell. The first word is the count. The other three
// contain twelve 8-bit indices into the frame's list of up to 256 lights.
struct FogGrid {
  static constexpr int Side=16, Capacity=12;
  std::array<glm::uvec4,Side*Side*Side> cells{};
  void Insert(glm::vec3 centre,float radius,uint32_t index,glm::vec4 cone=glm::vec4(0)) {
    if (index>=256 || !(radius>0) || !std::isfinite(radius) ||
        !std::isfinite(centre.x) || !std::isfinite(centre.y) || !std::isfinite(centre.z)) return;
    const glm::ivec3 lo(glm::clamp(glm::floor(centre-radius),0.f,float(Side)));
    const glm::ivec3 hi(glm::clamp(glm::floor(centre+radius),-1.f,float(Side-1)));
    for (int z=lo.z;z<=hi.z;++z) for (int y=lo.y;y<=hi.y;++y)
      for (int x=lo.x;x<=hi.x;++x) {
        auto& c=cells[x+Side*(y+Side*z)];
        if (c.x>=Capacity) continue;
        const glm::vec3 corner(x,y,z);
        const auto delta=centre-glm::clamp(centre,corner,corner+1.f);
        if (glm::dot(delta,delta)>radius*radius || !LightCells<16,1>::ConeIntersects(corner+.5f-centre,cone)) continue;
        const auto slot=c.x++;
        c[1+slot/4]|=index<<(8*(slot%4));
      }
  }
};
static_assert(sizeof(FogGrid)==65536);
}
