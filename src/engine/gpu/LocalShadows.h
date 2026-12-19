#pragma once

#include <engine/scene/Light.h>
#include <array>

namespace cave {

// The first row contains four 512px spot maps. Below it are 48 smaller
// views. A point light always gets six contiguous views or none at all.
struct LocalShadows {
  static constexpr int Size = 2048;
  static constexpr int Large = 4;
  static constexpr int Capacity = Large + 48;

  struct Face {
    bool operator==(const Face&) const = default;
    glm::mat4 projection{1};
    glm::vec4 tile{0};  // pixel x, y, width, and world texel size at unit distance
  };
  static_assert(sizeof(Face) == 80);
  std::array<Face, Capacity> faces{};
  int spots = 0, small = 0, skipped = 0;

  // One-based index for the shader. Zero means an unshadowed light.
  int Add(const Light& light);
  int Count() const { return spots + small; }
};

}  // namespace cave
