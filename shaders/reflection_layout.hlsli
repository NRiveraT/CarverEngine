// Shared by ReflectionField and the two-band lighting shader. Sizes are
// float4 rows in a single storage buffer. Each cell selects a 128-bit mask.
#define REFLECTION_GRID_SIDE 16u
#define REFLECTION_GRID_CELLS (REFLECTION_GRID_SIDE*REFLECTION_GRID_SIDE*REFLECTION_GRID_SIDE)
#define REFLECTION_GRID_ROWS (2u+REFLECTION_GRID_CELLS)
#define REFLECTION_DIRECT_COUNT 8u
#define REFLECTION_FACE_SIZE 1365u
#define REFLECTION_STRIDE (6u*REFLECTION_FACE_SIZE)
#define REFLECTION_BUDGET (16u*1024u*1024u)
#define REFLECTION_CAPACITY ((REFLECTION_BUDGET/16u-REFLECTION_GRID_ROWS)/(4u+REFLECTION_STRIDE))
#define REFLECTION_HEADER (4u*REFLECTION_CAPACITY)

// Only the mirror mip stores visibility samples. The 1x1 texel of
// face +X stores the capture mean in W. RGB remains GGX filtered.
#define REFLECTION_MEAN_INDEX (REFLECTION_FACE_SIZE-1u)
#ifdef __cplusplus
namespace cave::probe_weight {
#endif
inline float ProbeRamp(float x) {
  x=x<0 ? 0.f : (x>1 ? 1.f : x);
  return x*x*(3.f-2.f*x);
}
// A probe behind an opaque shell cannot see its front surface. Reduce
// confidence continuously as the footprint stretches along the wall.
inline float ProbeFacing(float cosine) {
  return ProbeRamp(cosine/.65f);
}
// A sliver of visible footprint at an opening is poor evidence of
// visibility. A majority of the footprint should agree before full use.
inline float ProbeSupport(float visible) {
  return ProbeRamp((visible-.4f)/.6f);
}
// Preserve the directional GGX lobe. On rough surfaces its broad energy
// is limited by local indirect lighting. Never boost an underlit capture.
inline float ProbeEnergy(float mean,float local,float roughness,float coverage) {
  if(mean<=local || mean<=0) return 1.f;
  float blend=coverage*ProbeRamp((roughness-.38f)/.32f);
  return 1.f-blend*(1.f-local/mean);
}
#ifdef __cplusplus
}
#endif
