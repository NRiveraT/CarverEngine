#pragma once
#include <glm/glm.hpp>
#include <array>
#include <engine/scene/RenderSettings.h>
#include "ForwardGrid.h"
#include <cstdint>
#include <cmath>

namespace cave {
// Keep the original indices for floor lookups. Both the light grid and the
// shader must ignore disabled zones and those beyond the fixed floor slots.
struct ActiveFogZones {
  std::array<size_t,FogZone::limit> indices{};
  int count=0;
  explicit ActiveFogZones(const RenderSettings& rs) {
    for (size_t i=0;i<std::min(rs.fogZones.size(),FogZone::limit);++i) {
      const auto& zone=rs.fogZones[i];
      if (zone.enabled && zone.density>0) indices[count++]=i;
    }
  }
  // The screen march starts at the eye for mist and at clear distance otherwise.
  float GridReach(float reach,float clearDistance,bool screen) const {
    return reach+(screen && count==0 ? clearDistance : 0.f);
  }
};

// A packed list per cell. The first word is the count. The other three
// contain twelve 8-bit indices into the frame's list of up to 256 lights.
struct FogGrid {
  static constexpr int Side=16, Capacity=12;
  std::array<glm::uvec4,Side*Side*Side> cells{};
  // Return the number of light-cell pairs that did not fit, without changing the upload layout.
  uint32_t Insert(glm::vec3 centre,float radius,uint32_t index,glm::vec4 cone=glm::vec4(0)) {
    if (index>=256 || !(radius>0) || !std::isfinite(radius) ||
        !std::isfinite(centre.x) || !std::isfinite(centre.y) || !std::isfinite(centre.z)) return 0;
    uint32_t dropped=0;
    const glm::ivec3 lo(glm::clamp(glm::floor(centre-radius),0.f,float(Side)));
    const glm::ivec3 hi(glm::clamp(glm::floor(centre+radius),-1.f,float(Side-1)));
    for (int z=lo.z;z<=hi.z;++z) for (int y=lo.y;y<=hi.y;++y)
      for (int x=lo.x;x<=hi.x;++x) {
        const glm::vec3 corner(x,y,z);
        const auto delta=centre-glm::clamp(centre,corner,corner+1.f);
        if (glm::dot(delta,delta)>radius*radius || !LightCells<16,1>::ConeIntersects(corner+.5f-centre,cone)) continue;
        auto& c=cells[x+Side*(y+Side*z)];
        if (c.x>=Capacity) { ++dropped; continue; }
        const auto slot=c.x++;
        c[1+slot/4]|=index<<(8*(slot%4));
      }
    return dropped;
  }
};
static_assert(sizeof(FogGrid)==65536);
}
