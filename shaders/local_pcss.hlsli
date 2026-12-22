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

// Zero is clear, negative is unusable. Only the search needs the radial
// blocker distance. Filtering still uses the exact same receiver test.
static uint shadowSamples=0, boundsHits=0;
// faceSpace is a compile-time choice at each call site. Only a point
// light whose entire disc stays on one face can skip face selection.
float BlockerAt(Receiver r, float3 direction, bool measure, bool faceSpace = false, float scale = 0)
{
  LocalFace face = r.centerFace;
  float2 projected;
  [branch] if (faceSpace) {
    projected = direction.xy * scale / direction.z;
  } else {
    [branch] if (r.crossesFace) face = ReadFace(r.first + PointFace(direction));
    float4 clip = mul(face.projection, float4(direction, 0));
    if (clip.w <= 0 || any(abs(clip.xy) > clip.w)) return -1;
    projected = clip.xy / clip.w;
  }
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
  float3 ray;
  float axis;
  [branch] if (faceSpace) {
    ray = normalize(float3(slope * slope * (scale * ndc), 1.0));
    axis = ray.z;
  } else {
    ray = normalize(face.projection[3].xyz + slope * slope *
                    (face.projection[0].xyz * ndc.x + face.projection[1].xyz * ndc.y));
    axis = dot(ray, face.projection[3].xyz);
  }
  float angle = length(ray - r.direction);
  float t = ReceiverDistance(r.facing, dot(ray, r.normal), r.distanceToLight, angle);
  float axial = t * axis;
  float reference = ShadowDepth(axial * (1.0 - 0.5 * tile.w), r.nearZ, r.farZ);
  float blocker = measure ? ShadowDistance(stored, r.nearZ, r.farZ) / max(axis, 1e-5) : 1;
  return t < 0 ? -1 : (stored + r.precisionUnit >= reference ? 0 : blocker);
}

float CenterVisibility(Receiver r)
{
  // At a silhouette the receiver plane may be unreliable for the entire
  // disc. Fall back to a single comparison at the receiver distance.
  r.facing = 0;
  r.crossesFace = false;
  return BlockerAt(r, r.direction, false) > 0 ? 0 : 1;
}

// Return -1 for uncertainty. No sparse tap voting. Bound every possible
// search/filter ray and its snapped texel, including receiver-plane bias.
float UniformVisibility(Receiver r, float4 p, float e, float slope)
{
  LocalFace f=r.centerFace;
  if(r.crossesFace || p.w<=e+f.tile.w || slope<=0) return -1;
  float2 ndc=p.xy/p.w;
  float2 extent=e*(1.001/slope+abs(ndc))/(p.w-e)+.0001;
  if(any(abs(ndc)+extent>=1)) return -1;
  float2 center=(.5+ndc*float2(.5,-.5))*f.tile.z;
  float2 delta=extent*(.5*f.tile.z);
  uint2 lo=uint2(f.tile.xy)+uint2(floor(center-delta));
  uint2 hi=uint2(f.tile.xy)+uint2(floor(center+delta));
  uint size=max(hi.x-lo.x,hi.y-lo.y);
  uint level=size<=4?0:size<=8?1:size<=16?2:3;
  uint width=512u>>level;
  uint base=level==0?0:level==1?262144:level==2?327680:344064;
  lo>>=(level+2);
  hi>>=(level+2);
  if(any(hi>=width)||any(hi-lo>2)) return -1;
  float2 span=float2(1,0);
  [loop] for(uint y=lo.y;y<=hi.y;++y) [loop] for(uint x=lo.x;x<=hi.x;++x) {
    float2 depths=localRanges[base+y*width+x];
    span=float2(min(span.x,depths.x),max(span.y,depths.y));
  }
  float error=e+f.tile.w+.00002;
  float upper=ReferenceBound(r.distanceToLight,p.w,error,1,f.tile.w,r.nearZ,r.farZ);
  float lower=ReferenceBound(r.distanceToLight,p.w,error,-1,f.tile.w,r.nearZ,r.farZ);
  if(span.x+r.precisionUnit>upper+.000002) return 1;
  if(span.y+r.precisionUnit<lower-.000002) return 0;
  return -1;
}

float DiscVisibility(Receiver r, float3 p, float3 right, float3 vertical, float emitter,
                     float texelAngle, float cap, float radius, bool faceSpace)
{
  // All six point faces are signed permutations of the world axes.
  // Rotate once, including the plane normal, and use the real projection
  // scale so the atlas guard texels and snapped-texel bias are unchanged.
  // Keep r in world space for the silhouette fallback.
  Receiver tapReceiver = r;
  float scale = 0;
  [branch] if (faceSpace) {
    float3 row = r.centerFace.projection[0].xyz;
    scale = dot(abs(row), float3(1,1,1));
    float3x3 basis = float3x3(sign(row), sign(r.centerFace.projection[1].xyz),
                              r.centerFace.projection[3].xyz);
    tapReceiver.direction = mul(basis, r.direction);
    tapReceiver.normal = mul(basis, r.normal);
    right = mul(basis, right);
    vertical = mul(basis, vertical);
  }
  bool compact=frame.localDebug.w>0;
  int search=compact?8:16;
  float spread=compact?.25582:.37513;
  if (emitter > 0) {
    float sum = 0, count = 0;
    bool usable = false;
    // Stratified disc with a centre and four close taps to retain contact edges.
    [loop] for (int i = 0; i < search+5; ++i) {
      float2 delta = 0;
      if (i < search) {
        float3 tap = disc[i];
        delta = tap.xy * (sqrt(tap.z) / spread * cap * LocalDiscReach);
      } else if (i < search+4) {
        delta = disc[i - search].xy * texelAngle;
      }
      float3 ray = normalize(tapReceiver.direction + right * delta.x + vertical * delta.y);
      float blocker = BlockerAt(tapReceiver, ray, true, faceSpace, scale);
      usable = usable || blocker >= 0;
      if (blocker > 0) {
        sum += min(blocker, r.distanceToLight);
        count += 1;
      }
    }
    if (!usable) return CenterVisibility(r);
    // A sparse blocker search can miss a shoe or a narrow contact even
    // when the filter covers it. Only the depth bounds can prove full
    // visibility. With no measured blocker keep the contact radius.
    if (count > 0)
      radius = PenumbraAngle(emitter, sum / count, r.distanceToLight, texelAngle, cap);
  }

  // Expand the progressive Poisson prefix to the measured penumbra.
  int taps = radius <= 3.0 * texelAngle ? 16 : 32;
  if(compact) taps/=2;
  // Same world cell across frames. Rotate through all quadrants and shift
  // the disc, leaving the blocker search and contact-depth correction intact.
  // 1/1024 m cells for close-up local shadows. Sun keeps its original grid.
  uint seed=ShadowCellHash(p*4.0);
  float2 noise=float2(seed & 1023u,(seed>>10)&1023u)*(2.0/1023.0)-1;
  float2 jitter=noise*(.70710678*LocalJitterLimit*texelAngle);
  float sine=(float(seed>>22)*(2.0/1023.0)-1)*.70710678;
  float2 rotationPCSS=float2(sqrt(1-sine*sine),sine);
  if(seed & (1u<<20)) rotationPCSS=float2(-rotationPCSS.y,rotationPCSS.x);
  if(seed & (1u<<21)) rotationPCSS=-rotationPCSS;
  float prefix = taps==8 ? .25582 : taps==16 ? .37513 : .53420;
  float weight = 0, visible = 0;
  [loop] for (int j = 0; j < taps; ++j) {
    float3 tap = disc[j];
    float u = saturate(tap.z / (prefix * prefix));
    float2 delta = jitter + RotateShadowTap(tap.xy,rotationPCSS) * (sqrt(u) * radius * LocalDiscReach);
    float3 ray = normalize(tapReceiver.direction + right * delta.x + vertical * delta.y);
    float blocker = BlockerAt(tapReceiver, ray, false, faceSpace, scale);
    if (blocker < 0) continue;
    weight += 1 - u;
    if (blocker == 0) visible += 1 - u;
  }
  if (weight <= 0) return CenterVisibility(r);
  return visible / weight;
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
  [branch] if (frame.lightAudit.y > 0) {
    float result = UniformVisibility(r, centerClip, e, slope);
    if (result >= 0) { ++boundsHits; return result; }
  }
  float3 up = abs(r.direction.y) < 0.999 ? float3(0,1,0) : float3(1,0,0);
  float3 right = normalize(cross(up, r.direction));
  float3 vertical = cross(r.direction, right);
  // Keep the general projection for spots and discs crossing a cube edge.
  [branch] if (cube && !r.crossesFace)
    return DiscVisibility(r, p, right, vertical, emitter, texelAngle, cap, radius, true);
  return DiscVisibility(r, p, right, vertical, emitter, texelAngle, cap, radius, false);
}
