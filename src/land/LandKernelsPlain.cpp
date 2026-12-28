// The path for every x64 processor: two halves of four floats, SSE2 only.
#include "LandKernels.h"

#include <emmintrin.h>
#ifdef _MSC_VER
#include <immintrin.h>
#include <intrin.h>
#endif

namespace cave::land {
namespace {

struct F { __m128 a, b; };
F K(float v) { return {_mm_set1_ps(v), _mm_set1_ps(v)}; }
F Load(const float* p) { return {_mm_loadu_ps(p), _mm_loadu_ps(p + 4)}; }
void Store(float* p, F v) { _mm_storeu_ps(p, v.a); _mm_storeu_ps(p + 4, v.b); }
F Add(F x, F y) { return {_mm_add_ps(x.a, y.a), _mm_add_ps(x.b, y.b)}; }
F Sub(F x, F y) { return {_mm_sub_ps(x.a, y.a), _mm_sub_ps(x.b, y.b)}; }
F Mul(F x, F y) { return {_mm_mul_ps(x.a, y.a), _mm_mul_ps(x.b, y.b)}; }
F Div(F x, F y) { return {_mm_div_ps(x.a, y.a), _mm_div_ps(x.b, y.b)}; }
F Min(F x, F y) { return {_mm_min_ps(x.a, y.a), _mm_min_ps(x.b, y.b)}; }
F Max(F x, F y) { return {_mm_max_ps(x.a, y.a), _mm_max_ps(x.b, y.b)}; }
F And(F x, F y) { return {_mm_and_ps(x.a, y.a), _mm_and_ps(x.b, y.b)}; }
F Above(F x, F y) { return {_mm_cmpgt_ps(x.a, y.a), _mm_cmpgt_ps(x.b, y.b)}; }
__m128 Pick4(__m128 no, __m128 yes, __m128 m) { return _mm_or_ps(_mm_and_ps(m, yes), _mm_andnot_ps(m, no)); }
F Pick(F no, F yes, F m) { return {Pick4(no.a, yes.a, m.a), Pick4(no.b, yes.b, m.b)}; }
__m128 Floor4(__m128 v)
{
  const __m128 t = _mm_cvtepi32_ps(_mm_cvttps_epi32(v));
  return _mm_sub_ps(t, _mm_and_ps(_mm_cmpgt_ps(t, v), _mm_set1_ps(1)));
}
F Floor(F v) { return {Floor4(v.a), Floor4(v.b)}; }
void Split4(__m128 x, __m128& e, __m128& m)
{
  const __m128i b = _mm_castps_si128(x);
  e = _mm_cvtepi32_ps(_mm_sub_epi32(_mm_srli_epi32(b, 23), _mm_set1_epi32(127)));
  m = _mm_or_ps(_mm_castsi128_ps(_mm_and_si128(b, _mm_set1_epi32(0x7fffff))), _mm_set1_ps(1));
}
void Split(F x, F& e, F& m) { Split4(x.a, e.a, m.a); Split4(x.b, e.b, m.b); }
__m128 Scale4(__m128 q, __m128 f) { return _mm_castsi128_ps(_mm_add_epi32(_mm_castps_si128(q), _mm_slli_epi32(_mm_cvtps_epi32(f), 23))); }
F Scale(F q, F f) { return {Scale4(q.a, f.a), Scale4(q.b, f.b)}; }

#include "LandKernels.inl"

}  // namespace

const Kernels& PlainKernels()
{
  static const Kernels kernels{Share, Cut};
  return kernels;
}

bool HasAvx2()
{
  int r[4];
  __cpuid(r, 0);
  if (r[0] < 7) return false;
  __cpuid(r, 1);
  const bool saved = (r[2] & (1 << 27)) && (r[2] & (1 << 28));  // the system keeps the wide registers
  __cpuidex(r, 7, 0);
  return saved && (r[1] & (1 << 5)) && (_xgetbv(0) & 6) == 6;
}

}  // namespace cave::land
