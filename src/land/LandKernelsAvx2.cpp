// The path for processors with AVX2. Compiled with /arch:AVX2: include nothing here that other files could share.
#include "LandKernels.h"

#include <immintrin.h>

namespace cave::land {
namespace {

typedef __m256 F;
F K(float v) { return _mm256_set1_ps(v); }
F Load(const float* p) { return _mm256_loadu_ps(p); }
void Store(float* p, F v) { _mm256_storeu_ps(p, v); }
F Add(F x, F y) { return _mm256_add_ps(x, y); }
F Sub(F x, F y) { return _mm256_sub_ps(x, y); }
F Mul(F x, F y) { return _mm256_mul_ps(x, y); }
F Div(F x, F y) { return _mm256_div_ps(x, y); }
F Min(F x, F y) { return _mm256_min_ps(x, y); }
F Max(F x, F y) { return _mm256_max_ps(x, y); }
F And(F x, F y) { return _mm256_and_ps(x, y); }
F Above(F x, F y) { return _mm256_cmp_ps(x, y, _CMP_GT_OQ); }
F Pick(F no, F yes, F m) { return _mm256_blendv_ps(no, yes, m); }
F Floor(F v) { return _mm256_floor_ps(v); }
void Split(F x, F& e, F& m)
{
  const __m256i b = _mm256_castps_si256(x);
  e = _mm256_cvtepi32_ps(_mm256_sub_epi32(_mm256_srli_epi32(b, 23), _mm256_set1_epi32(127)));
  m = _mm256_or_ps(_mm256_castsi256_ps(_mm256_and_si256(b, _mm256_set1_epi32(0x7fffff))), K(1));
}
F Scale(F q, F f) { return _mm256_castsi256_ps(_mm256_add_epi32(_mm256_castps_si256(q), _mm256_slli_epi32(_mm256_cvtps_epi32(f), 23))); }

#include "LandKernels.inl"

}  // namespace

const Kernels& Avx2Kernels()
{
  static const Kernels kernels{Share, Cut};
  return kernels;
}

}  // namespace cave::land
