#pragma once
// Which tiles of the land a view needs, and how fine each is (shaders/peaks_lod.hlsli).
#include "Peaks.h"

#include <array>
#include <span>

namespace cave::peaks {

// The lowest and highest height in every square of a field, and in squares twice as wide, and so on.
class Bounds {
public:
  Bounds() = default;
  Bounds(const Field& field, int cells);  // cells per side of the smallest squares
  // Over the points lo to hi, both included. Points outside count as the edge.
  glm::vec2 Between(glm::ivec2 lo, glm::ivec2 hi) const;
  bool Empty() const { return levels_.empty(); }

private:
  int cells_ = 0, points_ = 0;
  float lowest_ = 0, scale_ = 0;
  struct Level {
    int side = 0;
    std::vector<std::array<uint16_t, 2>> squares;
  };
  std::vector<Level> levels_;
};

// What stays in main memory to choose tiles.
struct Outline {
  Outline() = default;
  explicit Outline(const Peaks& peaks);
  Bounds main, wide;
  float step = 0, width = 0;           // of the main field, metres
  float wideStep = 0, wideWidth = 0;   // 0: there is none
  int points = 0, widePoints = 0;
  // Height of the ground in a square given in points of the main field from the middle.
  glm::vec2 Between(glm::vec2 lo, glm::vec2 hi) const;
};

struct Tile {
  int32_t x = 0, z = 0;  // corner, in eighths of a point distance from the middle
  int32_t level = 0;     // 0: quads as wide as the points are apart, 1: twice that, -1: half
  int32_t part = 4;      // one quarter of the tile, or 4: all of it
};

struct TileView {
  glm::vec3 eye{0};                    // metres from the middle of the land. It decides about sizes
  std::span<const glm::vec4> planes;   // what lies on the positive side of all of them is needed
  float reach = 600;                   // metres that level 0 reaches
  int finest = -3;
  float above = 0;                     // metres that something may stick out of the ground
  int finestReach = 0;                 // tiles up to this level get "above"
};

// Near ones first. One list for each quarter and one for whole tiles.
using TileLists = std::array<std::vector<Tile>, 5>;
void ListTiles(const Outline& land, const TileView& view, TileLists& lists);

}  // namespace cave::peaks
