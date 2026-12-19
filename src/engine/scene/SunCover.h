#pragma once
#include <glm/glm.hpp>

namespace cave {
// Mirrors the tail of FrameUniforms. One bounded table per compiled layout.
// XZ tiles hold a lower bound for the outside ground, never light values.
struct SunCover {
  static constexpr int side=32, capacity=16;
  glm::vec4 grid{}; // origin X,Z, inverse tile size, opening count (zero disables)
  glm::vec4 ground[side*side/4]{};
  glm::vec4 openings[2*capacity]{};
};
static_assert(sizeof(SunCover)==4624);
}
