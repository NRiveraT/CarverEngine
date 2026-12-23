// Scalar PCSS math shared by the mesh shader and CPU regression tests.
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

// GameEngine PlaneDistance and PlaneTapUsable. Negative means omit this
// tap from both sums rather than mistaking a steep receiver for a blocker.
float ReceiverDistance(float facing, float denom, float distanceToLight, float angle)
{
  if (facing >= 0.0f) return distanceToLight;
  float low = distanceToLight * max(1.0f - 4.0f * angle, 0.5f);
  float high = distanceToLight * (1.0f + 4.0f * angle);
  if (denom > -0.0001f) return high;
  float t = facing / denom;
  if (t < low * 0.999f) return -1.0f;
  return clamp(t, low, high);
}

// One over the axial receiver distance, for taps that work in map pixels.
// "plane" and "sphere" are the inverse axial distances of the receiver plane
// and of a point as far from the light as the receiver, along the same ray.
// Same limits as ReceiverDistance without a division. Negative means omit.
float PlaneInverse(float plane, float sphere, float angle)
{
  float a = 4.0f * angle;
  if (sphere < plane * max(1.0f - a, 0.5f) * 0.999f) return -1.0f;
  return max(plane, sphere * (1.0f - a + a * a));
}

static const float LocalDiscReach = 1.2247f;
static const float LocalJitterLimit = 0.42f;

// Bound the tangent-plane displacement *before* normalizing the ray.
// Allow for the rounded Poisson directions and prefix radii. The jitter
// is added after expansion and its diagonal is at most LocalJitterLimit.
float LocalDiscExtent(float radius, float texelAngle)
{
  return (LocalDiscReach + 0.0003f) * radius + LocalJitterLimit * texelAngle + 0.00002f;
}

bool LocalDiscCrossesFace(float gap, float extent)
{
  // The difference of two signed axes has length sqrt(2). A smaller
  // offset cannot swap their order, and normalization preserves it.
  return gap <= 1.415f * extent + 0.0001f;
}

float PenumbraAngle(float radius, float blocker, float receiver, float texelAngle, float cap)
{
  float spread = radius * (1.0f / max(blocker, 0.0001f) - 1.0f / receiver);
  return clamp(spread, 1.5f * texelAngle, cap);
}

// SunGap bounds extrapolation at four metres of depth per metre
// across the map. At steeper slopes the facet can even turn away
// while the smooth surface still faces the sun. Transition to its
// tangent plane before the signed depth slope becomes singular.
float SunFacetWeight(float facing)
{
  // cos(atan(4)) = 1/sqrt(17).
  float u = clamp(facing * 4.123105626f, 0.f, 1.f);
  return u*u*(3.f-2.f*u);
}

// Map Y points down. Solve N dot (offset - L * depthChange) = 0 in metres.
float SunPlaneOffset(float dx, float dy, float nx, float ny, float nl)
{
  return (dx * nx - dy * ny) / max(nl, 0.001f);
}

float SunRadius(float gap, float tangent, float metresPerTexel)
{
  return clamp(gap * tangent / metresPerTexel, 1.5f, 10.0f);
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

// Metres along the light ray. Negative = unusable, zero = visible.
// Every opaque receiver also casts, so clear depth provides no evidence
// of a visible surface. A steep extrapolation must never vote for light.
float SunTapGap(float depth, float stored, float span, float dz, float limit, float bias)
{
  if (stored >= 1.f || dz < -limit) return -1.f;
  float gap = (depth-stored)*span + min(dz,limit);
  return gap > bias*span ? gap : 0.f;
}

float FilteredSun(float lit, float weight)
{
  return weight > 0.f ? lit/weight : 0.f;
}


float SurfaceWeight(float validity)
{
  float x = clamp((validity - 0.01f) / 0.24f, 0.f, 1.f);
  return x*x*(3.f-2.f*x);
}
