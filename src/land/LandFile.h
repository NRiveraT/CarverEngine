#pragma once
// The solved land as it is stored beside a level (levels/<name>.land): heights with 16 bits, the five maps with 8. About 7 MB for
// 1024 x 1024 points. key names the values and lines it was made from, so Carver can tell whether it still fits its text file.
#include "LandSolver.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cave::land {

struct LandFile {
  int points = 0;
  float step = 1, feature = 512;
  float low = 0, unit = 1;                 // height = low + unit * value, the unit is a power of two
  uint64_t key = 0;
  std::vector<uint16_t> height;
  std::vector<uint8_t> flow, loose, wear, stream, road;  // road: 255 on a road, 0 beside it

  LandFile() = default;
  LandFile(const Land& land, uint64_t key);

  float Height(size_t i) const { return low + unit * height[i]; }
  static float Area(uint8_t v);            // m2 that drain through the point
  static float Metres(uint8_t v) { return v * v / 1024.f; }  // of loose, wear and stream: 0 to 63 m, millimetres near 0

  // Both throw std::runtime_error with a plain sentence.
  void Write(const std::string& path) const;
  static LandFile Read(const std::string& path);
};

// The same for every spelling, comment and order of values that gives the same land.
uint64_t Key(const LandPlan& plan);

}  // namespace cave::land
