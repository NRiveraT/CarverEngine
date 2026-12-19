#pragma once
#include "Frustum.h"

namespace cave {
// One conservative world-space union, independent of the number of lights.
// Both the vacated and occupied regions can change a cached tile.
struct ShadowChanges {
  glm::vec3 lo{},hi{};
  bool changed=false,unknown=false;
  void Include(glm::vec3 a,glm::vec3 b,const glm::mat4& previous,const glm::mat4& current) {
    for (const auto& matrix:{previous,current}) {
      glm::vec3 l,h;
      TransformAabb(matrix,a,b,l,h);
      if (!glm::all(glm::lessThanEqual(l,h)) ||
          !glm::all(glm::lessThan(glm::abs(l),glm::vec3(1e20f))) ||
          !glm::all(glm::lessThan(glm::abs(h),glm::vec3(1e20f)))) {
        unknown=true;
        return;
      }
      lo=changed ? glm::min(lo,l) : l;
      hi=changed ? glm::max(hi,h) : h;
      changed=true;
    }
  }
  bool Touches(const glm::mat4& projection) const {
    return unknown || (changed && Frustum::FromViewProjection(projection).Intersects(lo-.001f,hi+.001f));
  }
};
} // namespace cave
