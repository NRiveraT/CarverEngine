#pragma once
#include "Surfels.h"

namespace cave::carver {
// Display-only data. One index per physical texel, including gutters.
// Raw and filtered sums use 16-bit log encoding before final RGBA8 packing.
struct TileViews {
  struct Sample {
    uint16_t raw[3],filtered[3];
    float variance;
  };
  std::vector<Sample> values;
  std::vector<uint32_t> index;
  uint32_t conflicts=0, resumed=0, paths=0;
  bool restored=false;
  uint32_t mappedVertices=0, tracedVertices=0, repairedVertices=0;
  uint32_t testedFaces=0, weakFaces=0, lodChunks=0;
  // Eligible Carver chunks that had to fall back to projection alone.
  uint32_t projectedChunks=0;
  float smoothing=1.f;
  double seconds=0;
};
enum class TileView : int { Raw=6, Filtered, Packed, Displayed, Density, Variance, Loss=15 };
std::shared_ptr<const SkyVolume> TileDiagnostic(const SurfelSet& set, int mode);
} // namespace cave::carver
