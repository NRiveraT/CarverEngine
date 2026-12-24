
#pragma once

#include <engine/scene/Light.h>
#include <array>
#include <vector>

namespace cave {

// The lamps' shadow maps: square tiles of one depth texture. A spot has one face,
// a point light six of equal size. A frame adds its lamps, which numbers their
// faces for the shaders, and then places all of them at once.
struct LocalShadows {
  static constexpr int Cell = 256;     // width of the smallest tile. Every other size is twice the one before
  static constexpr int Capacity = 52;  // faces the shaders can address, see common.hlsli
  static constexpr int Least = 64;     // cells of the smallest atlas, which has room for all of them

  struct Face {
    bool operator==(const Face&) const = default;
    glm::mat4 projection{1};
    glm::vec4 tile{0};  // pixel x, y, width, and world texel size at unit distance
  };
  static_assert(sizeof(Face) == 80);
  struct Lamp {
    int source = 0;    // names the lamp from one frame to the next
    int first = 0, count = 0;
    float wanted = 0;  // texels across a face
    int level = 0;     // its tiles are Cell << level wide
    float slope = 1;   // tangent of half the angle a face has to cover
    float range = 1;
    glm::vec3 position{0};
    glm::mat3 rotation{1};
    int Cells() const { return 1 << 2 * level; }  // under one tile
  };

  std::array<Face, Capacity> faces{};
  std::array<bool, Capacity> needed{};  // something in view can receive this face's shadow
  std::array<int, Capacity> cell{};     // see Corner()
  std::array<int, Capacity> before{};   // the number the face had in the frame handed to Place(), or -1
  std::vector<Lamp> lamps;
  int cells = Least;                    // of the atlas, a power of two
  int skipped = 0;

  // One-based number of the first face. Zero means an unshadowed light. A light
  // keeps its size and place in the atlas while it comes with the same source.
  int Add(const Light& light, float wanted = Cell, int source = -1);
  // Texels across a face for one per pixel, where a surface at half the light's
  // range has pixels this many metres wide.
  static float Texels(const Light& light, float pixel);
  // Cells that would give every lamp the texels it wants, at most "most".
  int Wanted(const LocalShadows& last, int most) const;
  // Sizes and positions. "last" is what the atlas holds now.
  void Place(const LocalShadows& last = {});
  int Count() const;                    // needed faces

  // Cells follow a Z-order curve. Any 4^n of them from a multiple of 4^n on form
  // a square, and this is its corner in texels.
  static glm::ivec2 Corner(int cell);
  // The first cells of the curve fill a square or, twice as many, one twice as wide as high.
  static glm::ivec2 Size(int cells);
};

}  // namespace cave
