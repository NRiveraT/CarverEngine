// Unrolled, a filter's reads overlap. The surface shaders keep the loops, or
// the driver needs several times the memory to compile them.
#ifdef FAST_SHADOWS
#define SHADOW_LOOP [unroll]
#else
#define SHADOW_LOOP [loop]
#endif
// First two Poisson tiers from GameEngine/shaders/localshadow.glsl.
#include "shadow_math.hlsli"
static const float3 disc[32] = {
  float3(+0.70294, +0.71125, 0.01021),
  float3(-0.97886, +0.20454, 0.01150),
  float3(+0.41227, -0.91106, 0.01153),
  float3(-0.56050, -0.82816, 0.03153),
  float3(-0.13665, +0.99062, 0.03933),
  float3(+0.65085, +0.75921, 0.06062),
  float3(+0.19185, -0.98143, 0.06273),
  float3(+0.99865, -0.05195, 0.06544),
  float3(+0.74666, -0.66520, 0.07051),
  float3(-0.93359, +0.35834, 0.07194),
  float3(-0.95707, -0.28987, 0.07202),
  float3(-0.28394, -0.95884, 0.10416),
  float3(-0.48423, +0.87494, 0.10579),
  float3(+0.89158, +0.45285, 0.11455),
  float3(+0.08976, +0.99596, 0.13864),
  float3(-0.66004, -0.75123, 0.14072),
  float3(+0.36536, -0.93087, 0.14298),
  float3(+0.55913, +0.82908, 0.15444),
  float3(+0.99986, +0.01698, 0.15846),
  float3(-0.99993, +0.01198, 0.16118),
  float3(-0.71312, +0.70105, 0.16686),
  float3(+0.68473, -0.72880, 0.17702),
  float3(+0.01715, -0.99985, 0.18208),
  float3(-0.91638, +0.40030, 0.19626),
  float3(-0.91208, -0.41001, 0.20483),
  float3(+0.95798, -0.28682, 0.21596),
  float3(-0.29215, +0.95637, 0.25476),
  float3(+0.87312, +0.48750, 0.26321),
  float3(+0.40702, +0.91342, 0.27286),
  float3(-0.46901, -0.88319, 0.27296),
  float3(+0.45384, -0.89108, 0.27503),
  float3(-0.22538, -0.97427, 0.28537)
};

float3 ReceiverNormal(float3 position, float3 n)
{
  float3 triangleNormal = cross(ddx(position), ddy(position));
  if (dot(triangleNormal, triangleNormal) < 1e-18) return n;
  triangleNormal = normalize(triangleNormal);
  if (dot(triangleNormal, n) < 0) triangleNormal = -triangleNormal;
  return dot(triangleNormal, n) >= 0.866 ? n : triangleNormal;
}

struct Receiver {
  float3 direction;
  float3 normal;
  float distanceToLight;
  float facing;
  float nearZ;
  float farZ;
  float precisionUnit;
  LocalFace centerFace;
  uint first;
  bool crossesFace;
};

// Zero is clear, negative is unusable. The exact test of one texel.
static uint shadowSamples=0;
float BlockerAt(Receiver r, float3 direction)
{
  LocalFace face = r.centerFace;
  [branch] if (r.crossesFace) face = ReadFace(r.first + PointFace(direction));
  float4 clip = mul(face.projection, float4(direction, 0));
  if (clip.w <= 0 || any(abs(clip.xy) > clip.w)) return -1;
  float2 projected = clip.xy / clip.w;
  float4 tile = face.tile;
  float2 uv = projected * float2(0.5, -0.5) + 0.5;
  float2 pixel = clamp(floor(uv * tile.z), 0.0, tile.z - 1.0);
  ++shadowSamples;
  float stored = localAtlas.Load(int3(int2(tile.xy + pixel), 0));
  float2 center = pixel + 0.5;
  // Reconstruct the actual texel ray, not the continuous disc direction.
  // Projection rows 0/1 are right/up divided by tan(halfFov), row 3 is forward.
  float2 ndc = (center / tile.z - 0.5) * float2(2, -2);
  float slope = tile.w * tile.z * 0.5;
  float3 ray = normalize(face.projection[3].xyz + slope * slope *
                         (face.projection[0].xyz * ndc.x + face.projection[1].xyz * ndc.y));
  float axis = dot(ray, face.projection[3].xyz);
  float angle = length(ray - r.direction);
  float t = ReceiverDistance(r.facing, dot(ray, r.normal), r.distanceToLight, angle);
  float axial = t * axis;
  float reference = ShadowDepth(axial * (1.0 - 0.5 * tile.w), r.nearZ, r.farZ);
  return t < 0 ? -1 : (stored + r.precisionUnit >= reference ? 0 : 1);
}

// One face around a direction. One over the axial distance to a plane is linear
// in map position, and so is the stored depth, so a texel needs no division.
// "sphere" is the same for the receiver's distance, to first order around the
// direction, which is off by about the square of the angle.
struct FaceMap {
  float2 center,tile;   // pixels
  float2 stepX,stepY;   // the disc's axes, to first order
  float3 plane,sphere;  // constant, then per pixel
  float axis;
};
FaceMap MapFace(Receiver r, LocalFace f, float3 right, float3 vertical, float slope)
{
  FaceMap o;
  float4 clip = mul(f.projection, float4(r.direction, 0));
  clip.w = max(clip.w, .01);
  float2 ndc = clip.xy / clip.w;
  o.center = (ndc * float2(.5, -.5) + .5) * f.tile.z;
  float2 step = float2(2, -2) / f.tile.z;
  float2 first = (.5 / f.tile.z - .5) * float2(2, -2); // centre of pixel 0
  float s2 = slope * slope;
  float2 gradient = s2 * clip.w / r.distanceToLight * ndc;
  float3 sphere = float3(1 / (r.distanceToLight * clip.w) - dot(gradient, ndc), gradient);
  float3 plane = sphere;
  if (r.facing < 0)
    plane = float3(dot(r.normal, f.projection[3].xyz), s2 * dot(r.normal, f.projection[0].xyz),
                   s2 * dot(r.normal, f.projection[1].xyz)) / r.facing;
  o.plane = float3(plane.x + dot(plane.yz, first), plane.yz * step);
  o.sphere = float3(sphere.x + dot(sphere.yz, first), sphere.yz * step);
  const float4 across = mul(f.projection, float4(right, 0)), down = mul(f.projection, float4(vertical, 0));
  const float2 pixels = float2(.5, -.5) * f.tile.z / clip.w;
  o.stepX = (across.xy - ndc * across.w) * pixels;
  o.stepY = (down.xy - ndc * down.w) * pixels;
  o.tile = f.tile.xy;
  o.axis = clip.w;
  return o;
}

float CenterVisibility(Receiver r)
{
  // At a silhouette the receiver plane may be unreliable for the entire
  // disc. Fall back to a single comparison at the receiver distance.
  r.facing = 0;
  r.crossesFace = false;
  return BlockerAt(r, r.direction) > 0 ? 0 : 1;
}

// Same world cell across frames. Rotate through all quadrants and shift
// the disc, leaving the blocker search and contact-depth correction intact.
// 1/1024 m cells for close-up local shadows. Sun keeps its original grid.
float4 DiscNoise(float3 p, float texelAngle)
{
  uint seed=ShadowCellHash(p*4.0);
  float2 noise=float2(seed & 1023u,(seed>>10)&1023u)*(2.0/1023.0)-1;
  float sine=(float(seed>>22)*(2.0/1023.0)-1)*.70710678;
  float2 turn=float2(sqrt(1-sine*sine),sine);
  if(seed & (1u<<20)) turn=float2(-turn.y,turn.x);
  if(seed & (1u<<21)) turn=-turn;
  return float4(noise*(.70710678*LocalJitterLimit*texelAngle),turn);
}

// The disc around one receiver, on its own face and on the one over the nearest
// cube edge. The third face at a corner is left out: its reads stop at the edge.
struct Disc {
  FaceMap here,over;
  bool crosses;
  float2 reference;      // inverse axial distance to depth, with half a texel of bias
  float2 inverse;        // and back
  float size;
};
struct Tally { float usable,blocked,inverse; };

// Four texels around a corner of the pixel grid.
struct Texels { float4 usable,blocked,inverse; };
Texels TestTexels(Receiver r, Disc d, FaceMap m, float2 corner, float angle, float4 depth)
{
  Texels t;
  // Gather order is lower left, lower right, upper right, upper left.
  const float4 x = corner.x + float4(-1, 0, 0, -1), y = corner.y + float4(0, 0, -1, -1);
  const float4 sphere = m.sphere.x + m.sphere.y * x + m.sphere.z * y;
  const float4 plane = m.plane.x + m.plane.y * x + m.plane.z * y;
  const float4 inverse = float4(PlaneInverse(plane.x, sphere.x, angle), PlaneInverse(plane.y, sphere.y, angle),
                                PlaneInverse(plane.z, sphere.z, angle), PlaneInverse(plane.w, sphere.w, angle));
  t.usable = float4(inverse >= 0);
  t.blocked = t.usable * float4(depth < d.reference.x + d.reference.y * inverse);
  // One over the radial blocker distance. The penumbra follows its mean.
  t.inverse = max((d.inverse.x + d.inverse.y * depth) * m.axis * (2 - sphere * m.axis * r.distanceToLight),
                  1 / r.distanceToLight);
  return t;
}

// Four reads issued together, so their latency overlaps.
Tally ReadFour(Receiver r, Disc d, float2 delta[4], float reach[4], float4 weight)
{
  FaceMap map[4];
  float2 corner[4];
  float4 depth[4];
  SHADOW_LOOP for (int i = 0; i < 4; ++i) {
    map[i] = d.here;
    corner[i] = d.here.center + d.here.stepX * delta[i].x + d.here.stepY * delta[i].y;
    // The face ends at its two guard texels.
    if (d.crosses && any(abs(corner[i] - .5 * d.size) > .5 * d.size - 2)) {
      map[i] = d.over;
      corner[i] = d.over.center + d.over.stepX * delta[i].x + d.over.stepY * delta[i].y;
    }
    corner[i] = clamp(round(corner[i]), 1, d.size - 1);
  }
  shadowSamples += 4;
  SHADOW_LOOP for (int j = 0; j < 4; ++j)
    depth[j] = localAtlas.GatherRed(localSampler, (map[j].tile + corner[j]) / 2048.0);
  Tally sum = (Tally)0;
  SHADOW_LOOP for (int k = 0; k < 4; ++k) {
    const Texels t = TestTexels(r, d, map[k], corner[k], reach[k], depth[k]);
    sum.usable += weight[k] * dot(t.usable, 1);
    sum.blocked += weight[k] * dot(t.blocked, 1);
    sum.inverse += dot(t.blocked, t.inverse);
  }
  return sum;
}

// The filter. Negative means that no texel was usable.
float DiscVisibility(Receiver r, float3 p, float3 right, float3 vertical, float emitter,
                     float slope, float texelAngle, float cap)
{
  Disc d;
  d.here = d.over = MapFace(r, r.centerFace, right, vertical, slope);
  d.size = r.centerFace.tile.z;
  d.crosses = r.crossesFace;
  [branch] if (d.crosses) {
    // Without its largest part the direction points at the next face.
    const float3 a = abs(r.direction);
    const float3 other = r.direction * float3(a < max(a.x, max(a.y, a.z)));
    d.over = MapFace(r, ReadFace(r.first + PointFace(other)), right, vertical, slope);
  }
  const float far = r.farZ / (r.farZ - r.nearZ);
  d.reference = float2(far - r.precisionUnit, -far * r.nearZ / (1 - .5 * texelAngle));
  d.inverse = float2(1 / r.nearZ, 1 / r.farZ - 1 / r.nearZ);

  // The 4x4 texels around the centre hold the smallest filter. The guard
  // texels keep them on the centre's own face.
  const float2 middle = clamp(round(d.here.center), 2, d.size - 2);
  float4 depth[4];
  SHADOW_LOOP for (int i = 0; i < 4; ++i)
    depth[i] = localAtlas.GatherRed(localSampler, (d.here.tile + middle + float2(i & 1 ? 1 : -1, i & 2 ? 1 : -1)) / 2048.0);
  shadowSamples += 4;
  Tally sum = (Tally)0;
  float2 contact = 0;
  SHADOW_LOOP for (int k = 0; k < 4; ++k) {
    const float2 corner = middle + float2(k & 1 ? 1 : -1, k & 2 ? 1 : -1);
    const Texels t = TestTexels(r, d, d.here, corner, 1.5 * texelAngle, depth[k]);
    sum.usable += dot(t.usable, 1);
    sum.blocked += dot(t.blocked, 1);
    sum.inverse += dot(t.blocked, t.inverse);
    // Falls to zero two pixels out, where the texels can end.
    const float4 dx = corner.x + float4(-.5, .5, .5, -.5) - d.here.center.x;
    const float4 dy = corner.y + float4(.5, .5, -.5, -.5) - d.here.center.y;
    const float4 near = saturate(1 - .25 * (dx * dx + dy * dy));
    contact += float2(dot(near, t.usable), dot(near, t.blocked));
  }

  // Eight wide reads look for distant blockers.
  float radius = 0;
  [branch] if (emitter > 0) {
    [loop] for (int pass = 0; pass < 2; ++pass) {
      float2 delta[4];
      float reach[4];
      SHADOW_LOOP for (int i = 0; i < 4; ++i) {
        const float3 tap = disc[4 * pass + i];
        reach[i] = sqrt(tap.z) * (cap * LocalDiscReach / .25582);
        delta[i] = tap.xy * reach[i];
      }
      const Tally t = ReadFour(r, d, delta, reach, 1);
      sum.usable += t.usable;
      sum.blocked += t.blocked;
      sum.inverse += t.inverse;
    }
    if (sum.blocked > 0)
      radius = PenumbraAngle(emitter, sum.blocked / sum.inverse, r.distanceToLight, texelAngle, cap);
  }
  if (sum.usable <= 0) return -1;
  if (sum.blocked <= 0) return 1;
  if (sum.blocked >= sum.usable) return 0;
  if (radius <= 1.6 * texelAngle && contact.x > 0) return 1 - contact.y / contact.x;

  // Filter the measured penumbra.
  const bool narrow = radius <= 3.0 * texelAngle || CompactShadows();
  const float prefix = narrow ? .25582 : .37513;
  const float4 noise = DiscNoise(p, texelAngle);
  sum = (Tally)0;
  [loop] for (int pass = 0; pass < (narrow ? 2 : 4); ++pass) {
    float2 delta[4];
    float reach[4];
    float4 weight;
    SHADOW_LOOP for (int i = 0; i < 4; ++i) {
      const float3 tap = disc[4 * pass + i];
      const float u = saturate(tap.z / (prefix * prefix));
      weight[i] = 1 - u;
      reach[i] = sqrt(u) * radius * LocalDiscReach;
      delta[i] = noise.xy + RotateShadowTap(tap.xy, noise.zw) * reach[i];
    }
    const Tally t = ReadFour(r, d, delta, reach, weight);
    sum.usable += t.usable;
    sum.blocked += t.blocked;
  }
  return sum.usable > 0 ? 1 - sum.blocked / sum.usable : -1;
}

float LocalVisibility(GpuLight light, float3 p, float3 normal, float3 offsetNormal, float ndotl)
{
  if (light.extra.y < 1) return 1;
  Receiver r;
  r.first = (uint)light.extra.y - 1;
  bool cube = light.direction.w < -1;
  r.precisionUnit = light.extra.z;
  r.farZ = light.positionRange.w;
  r.nearZ = LocalNear(r.farZ);
  float3 relative = p - light.positionRange.xyz;
  LocalFace face = ReadFace(r.first + (cube ? PointFace(relative) : 0));
  float axial = dot(face.projection[3].xyz, relative);
  if (axial <= r.nearZ) return 1;
  float texelAngle = face.tile.w;
  float grazing = sqrt(saturate(1 - ndotl * ndotl));
  float offset = min(0.05, texelAngle * axial * grazing);
  // Offset along the stable receiver normal. Tap corrections use the
  // actual displaced triangle plane, even when the material normal bends.
  relative += offsetNormal * offset;
  r.distanceToLight = max(length(relative), 1e-5);
  r.direction = relative / r.distanceToLight;
  r.normal = normal;
  r.facing = dot(relative, normal);
  // Same angular limit as GameEngine, capped at ten texels on narrow spots.
  float cap = max(1.5 * texelAngle, min(28.0 * 2.0 / 1024.0, 10.0 * texelAngle));
  float emitter = light.extra.w;
  float radius = 1.5 * texelAngle;
  // The normal offset can change the dominant axis. A positive clip w
  // is the major component, and slope undoes the atlas guard scale.
  r.centerFace = ReadFace(r.first + (cube ? PointFace(r.direction) : 0));
  float4 centerClip = mul(r.centerFace.projection, float4(r.direction, 0));
  float slope = r.centerFace.tile.w * r.centerFace.tile.z * 0.5;
  float e = LocalDiscExtent(emitter > 0 ? cap : radius, texelAngle);
  float gap = centerClip.w - max(abs(centerClip.x), abs(centerClip.y)) * slope;
  r.crossesFace = cube && LocalDiscCrossesFace(gap, e);
  float3 up = abs(r.direction.y) < 0.999 ? float3(0,1,0) : float3(1,0,0);
  float3 right = normalize(cross(up, r.direction));
  float3 vertical = cross(r.direction, right);
#ifdef HARD_SHADOWS
  float result = -1;
#else
  float result = DiscVisibility(r, p, right, vertical, emitter, slope, texelAngle, cap);
#endif
  [branch] if (result < 0) result = CenterVisibility(r);
  return result;
}
