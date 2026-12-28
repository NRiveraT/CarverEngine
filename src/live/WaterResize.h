#pragma once
#include <engine/scene/Water.h>

namespace cave {
// A zero size means open sea. These are the existing finite-body edit bounds.
inline constexpr float minWaterSpan = .5f;
inline constexpr float maxWaterSpan = WaterBody::maxSpan;

// signedSide is -1 or +1 on each edge affected, zero on the untouched axis.
// Travel is measured in the water's local XZ plane from the original grip.
// Use the actual constrained change to keep the opposite edge or corner fixed.
inline void ResizeWater(WaterBody& body, glm::vec3 center, glm::vec2 size,
                        glm::vec2 signedSide, glm::vec2 travel, bool fromCenter)
{
  if (size.x<=0 || size.y<=0 || !std::isfinite(travel.x) || !std::isfinite(travel.y)) return;
  body.position=center;
  body.size=size;
  for (int i=0;i<2;++i) {
    if (!signedSide[i] || !travel[i]) continue;
    const float span=size[i]+signedSide[i]*travel[i]*(fromCenter ? 2.f : 1.f);
    body.size[i]=std::clamp(span,minWaterSpan,maxWaterSpan);
    if (!fromCenter) body.position+=body.Axis(i)*(.5f*signedSide[i]*(body.size[i]-size[i]));
  }
}
}  // namespace cave
