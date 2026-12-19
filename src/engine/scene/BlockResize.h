#pragma once
#include "Object.h"

namespace cave {
inline void ResizeBlock(Object& object, int axis, float sign, bool mirror,
                        glm::vec3 startCenter, glm::vec3 startSize, float travel)
{
  auto& transform = object.transform;
  const float extent = glm::max(0.01f, startSize[axis] + travel * (mirror ? 2 : 1));
  const float shift = mirror ? 0 : sign * (extent - startSize[axis]) * 0.5f;
  transform.position = startCenter + RotationMatrix(transform.rotationDeg)[axis] * shift;
  transform.scale[axis] = extent;
}
}  // namespace cave
