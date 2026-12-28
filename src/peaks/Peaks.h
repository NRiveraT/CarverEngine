#pragma once
// Mountains: land kilometres wide, kept as a height field of its own beside the voxel rock. Whoever makes or reads land
// fills these structures. The renderer draws them, physics and the editor ask the functions below.
#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cave::peaks {

// One square of land. Row 0 = north (-Z), column 0 = west (-X). A value stands in the middle of its cell, so the square
// is points * step metres wide.
struct Field {
  int points = 0;                   // per side, for example 4096
  float step = 0;                   // metres between two points
  float lowest = 0, highest = 0;    // height = lowest + v/65535 * (highest-lowest)
  std::vector<uint16_t> height;
  // An empty mask means "none". A mask may have a half, a quarter ... of the points per side.
  std::vector<uint8_t> snow;        // 0 none, 255 = 4 m deep and more
  std::vector<uint8_t> loose;       // fallen stones and gravel lying on the rock, 255 = 4 m and more
  std::vector<uint8_t> flow;        // logarithm of the area that drains through here: 0 one cell, 255 = 2^24 cells
  std::vector<uint8_t> wear;        // how much erosion took away, 255 = 100 m and more
  std::vector<uint8_t> rock;        // which rock: hard bands, soft bands (0 soft, 255 hard)
  std::vector<uint8_t> plants;      // how much grows here
  std::vector<uint8_t> ice;         // glacier, 255 = 50 m thick and more

  bool Empty() const { return height.empty(); }
  float Width() const { return float(points) * step; }
  float Metres(uint16_t v) const { return lowest + (highest - lowest) * (float(v) / 65535.f); }
  uint16_t Value(float metres) const;
  // Height at this many metres from the middle, east and south. Straight lines between the points, the edge goes on outside.
  float At(glm::vec2 fromMiddle) const;
  // An empty text when everything fits together, else what is wrong.
  std::string Problem() const;
};

struct Mask {
  const char* name;
  std::vector<uint8_t> Field::*map;
};
inline constexpr Mask masks[] = {{"snow", &Field::snow}, {"loose", &Field::loose},   {"flow", &Field::flow}, {"wear", &Field::wear},
                                 {"rock", &Field::rock}, {"plants", &Field::plants}, {"ice", &Field::ice}};

struct Peaks {
  Field main, wide;       // wide: the same land and the ranges around it, coarser. It may be empty
  glm::vec3 centre{0};    // the middle of both squares. Heights count from centre.y
  float turnDeg = 0;      // around the vertical, like Object::rotationDeg.y
  uint64_t id = 0;        // another number for every other content, ContentId gives one. Moving and turning keep it
  std::string credit;     // measured land: who has to be named
};

uint64_t ContentId(const Peaks& peaks);

// From the level into the land, whose middle is 0, and back.
glm::vec3 ToLand(glm::vec3 level, glm::vec3 centre, float turnDeg);
glm::vec3 ToLevel(glm::vec3 land, glm::vec3 centre, float turnDeg);

// The main square runs into the wide one over the outer sixteenth of its width, so there is no step at its edge. The
// shaders do the same (shaders/peaks_land.hlsli). 1 inside, 0 at the edge and beyond.
float MainShare(const Field& main, glm::vec2 fromMiddle);
// Height above the valley floor, at this many metres from the middle. Outside of all land: the height of its edge.
float HeightFromMiddle(const Peaks& peaks, glm::vec2 fromMiddle);
// Height in the level, "centre" and "turnDeg" included.
float Height(const Peaks& peaks, glm::vec2 xz);
// The first place where the ray meets the land from above. `reach` in metres.
bool Raycast(const Peaks& peaks, glm::vec3 from, glm::vec3 way, float& t, float reach = 60000.f);

// The file beside a level, <level>.peaks: heights and masks without loss, 4096 x 4096 points need about 15 to 25 MB.
// Both throw std::runtime_error with a plain sentence.
void Write(const std::string& path, const Peaks& peaks);
std::shared_ptr<Peaks> Read(const std::string& path);

}  // namespace cave::peaks
