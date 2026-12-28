#pragma once
// The inner loops of the erosion, one row of points at a time. LandKernels.inl is compiled twice: for every x64 processor
// (SSE2) and for processors with AVX2. Both run the same operations in the same order without fused steps, so both give
// the same bits. Only plain types here: code compiled for AVX2 must not leak into functions that older processors run.
#include <cstddef>

namespace cave::land {

// Fields with one empty ring around the points. off: the eight neighbours, inv: one over their distance.
struct KernelGrid {
  int n = 0;
  ptrdiff_t off[8]{};
  float inv[8]{};
  float cell = 0;
};

struct Kernels {
  // Every point hands its water to its lower neighbours, weighted with slope^1.3
  void (*share)(const KernelGrid&, const float* height, const float* water, float* const flux[8], ptrdiff_t row);
  // Rivers cut: water^0.8 x slope^2 x strength x softness, never below the lowest neighbour
  void (*cut)(const KernelGrid&, const float* height, float* next, float* water, const float* const flux[8], const float* soft,
              const float* open, float strength, ptrdiff_t row);
};

const Kernels& PlainKernels();
const Kernels& Avx2Kernels();
bool HasAvx2();

}  // namespace cave::land
