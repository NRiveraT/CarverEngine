// Scalar shadow and bounce math shared by the shaders and the CPU tests.
// Distances in the map are along the face axis, not radial distances.
float LocalNear(float range)
{
  return min(0.025f, range * 0.01f);
}

float ShadowDepth(float axial, float nearZ, float farZ)
{
  return (1.0f - nearZ / max(axial, nearZ)) * (farZ / (farZ - nearZ));
}

float ShadowDistance(float depth, float nearZ, float farZ)
{
  return nearZ * farZ / max(nearZ, farZ * (1.0f - depth) + nearZ * depth);
}

// "gap" is the lead of a unit direction's largest axis over the next one. Can a point
// "extent" away from it lie on the other cube face?
bool LocalDiscCrossesFace(float gap, float extent)
{
  // The difference of two signed axes has length sqrt(2). A smaller
  // offset cannot swap their order, and normalization preserves it.
  return gap <= 1.415f * extent + 0.0001f;
}

// How far the sun's filter may follow a triangle instead of the smooth surface. The
// triangle can turn away while the surface still faces the sun, and the depth slope of
// its plane grows without limit, so it gives way from four metres a metre on.
float SunFacetWeight(float facing)
{
  // cos(atan(4)) = 1/sqrt(17).
  float u = clamp(facing * 4.123105626f, 0.f, 1.f);
  return u*u*(3.f-2.f*u);
}

// Smooth cone for reflected light, including hard-edged flashlights.
float BounceCone(float angleCos, float outer, float inner)
{
  if (outer <= -1.f) return 1.f;
  if (inner <= outer) return angleCos >= outer ? 1.f : 0.f;
  float u = clamp((angleCos - outer) / (inner - outer), 0.f, 1.f);
  return u * u * (3.f - 2.f * u);
}

float BounceAttenuation(float d, float range, float separation)
{
  if (d >= range || d < 0.001f) return 0.f;
  float x = d / range;
  float window = 1.f - x*x*x*x;
  return window * window / ((1.f + d*d) * (1.f + separation*separation));
}

// Scene lights are included in the static solve. Runtime emitters retain
// their full dynamic response even when a surface has complete coverage.
float DynamicBounceWeight(float coverage, float index, float beginScene, float endScene)
{
  return index >= beginScene && index < endScene ? 1.f - coverage : 1.f;
}

float SurfaceWeight(float validity)
{
  float x = clamp((validity - 0.01f) / 0.24f, 0.f, 1.f);
  return x*x*(3.f-2.f*x);
}
