#ifndef ROCK_DETAIL_HLSLI
#define ROCK_DETAIL_HLSLI
// The camera shell and the shaded relief use the same position field.
// Offset in metres before projection, so changing the projection axis,
// streaming a mip or crossing a chunk does not change the material phase.
struct RockDetail {
  float3 offset;
  float3 slope;
};

// This orthogonal reflection is its own transpose. Its axes cross all
// three projections, so the repeats do not line up on floors or walls.
inline float3 RockDetailFrame(float3 v)
{
  return v+float3(1.f,-1.f,1.f)*((v.y-v.x-v.z)*(2.f/3.f));
}

inline RockDetail EvaluateRockDetail(float3 p)
{
  const float3 rate=float3(.043f,.069f,.057f);
  const float3 range=float3(1.10f,.695f,.83f);
  // Smooth periodic waves have zero slope at the fold and the wrap.
  // The added Jacobian norm is bounded by max(6*range*rate) < 0.288.
  float3 q=2.f*frac(RockDetailFrame(p)*rate+float3(.19f,.37f,.71f))-1.f;
  float3 x=abs(q);
  RockDetail r;
  r.offset=range*(1.f-2.f*x*x*(3.f-2.f*x));
  r.slope=(-24.f*range*rate)*q*(1.f-x);
  return r;
}

inline float3 RockDetailOffset(float3 p)
{
  return EvaluateRockDetail(p).offset;
}

// Apply the local Jacobian to a ray or screen derivative. Apply its
// transpose to height gradients when returning to world space.
float3 RockDetailVector(RockDetail warp,float3 v)
{
  return v+warp.slope*RockDetailFrame(v);
}
float3 RockDetailGradient(RockDetail warp,float3 g)
{
  return g+RockDetailFrame(warp.slope*g);
}
#endif
