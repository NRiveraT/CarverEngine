// Shadow of one lamp on a surface, for the surface shaders and for
// occlusion_lamps.hlsl. The includer provides localAtlas and localSampler,
// ReadFace(uint), CompactShadows() and AtlasTexel(), one over the atlas's size in
// texels. The filter itself is in lamp_filter.hlsli.
static uint shadowSamples=0;
float4 ReadLampMap(float2 corner)
{
  ++shadowSamples;
  return localAtlas.GatherRed(localSampler,corner*AtlasTexel());
}
#include "lamp_filter.hlsli"

float3 ReceiverNormal(float3 position, float3 n)
{
  float3 triangleNormal = cross(ddx(position), ddy(position));
  if (dot(triangleNormal, triangleNormal) < 1e-18) return n;
  triangleNormal = normalize(triangleNormal);
  if (dot(triangleNormal, n) < 0) triangleNormal = -triangleNormal;
  return dot(triangleNormal, n) >= 0.866 ? n : triangleNormal;
}

// Does the lamp see a point "away" metres along a unit direction? One texel, for
// light that goes on to bounce: a point has no plane and needs no soft edge.
bool LampReaches(GpuLight light, float3 direction, float away)
{
  const LocalFace face = ReadFace((uint)light.extra.y - 1 + (light.direction.w < -1 ? PointFace(direction) : 0));
  const float4 clip = mul(face.projection, float4(direction, 0));
  if (clip.w <= 0 || any(abs(clip.xy) > clip.w)) return false;
  const float2 texel = (clip.xy / clip.w * float2(.5, -.5) + .5) * face.tile.z;
  const float stored = localAtlas.Load(int3(face.tile.xy + clamp(floor(texel), 0, face.tile.z - 1), 0));
  const float farZ = light.positionRange.w;
  return stored + light.extra.z >= ShadowDepth(away * clip.w * (1 - .5 * face.tile.w), LocalNear(farZ), farZ);
}

// "normal" is the plane the reads follow, "offsetNormal" the smooth one the
// receiver is moved along. The two differ where a material bends the light.
// "slack" is how far the surface drawn here may lie off the real one, see CopyError, and
// how many texels that in the maps may.
// Widths in metres.
ShadowEdge LocalShadow(GpuLight light, float3 p, float3 normal, float3 offsetNormal, float ndotl, float2 noise, float2 slack)
{
  if (light.extra.y < 1) return EdgeOf(1, 0);
  const uint first = (uint)light.extra.y - 1;
  const bool cube = light.direction.w < -1;
  const float farZ = light.positionRange.w, nearZ = LocalNear(farZ);
  float3 relative = p - light.positionRange.xyz;
  LocalFace face = ReadFace(first + (cube ? PointFace(relative) : 0));
  const float axial = dot(face.projection[3].xyz, relative);
  if (axial <= nearZ) return EdgeOf(1, 0);
  const float texelAngle = face.tile.w;
  relative += offsetNormal * (slack.x + slack.y * texelAngle * axial + min(0.05, texelAngle * axial * sqrt(saturate(1 - ndotl * ndotl))));
  LampReceiver r;
  r.away = max(length(relative), 1e-5);
  r.direction = relative / r.away;
  r.normal = normal;
  r.facing = dot(relative, normal);

  // The offset can carry the receiver over a cube edge.
  if (cube) face = ReadFace(first + PointFace(r.direction));
  // Undoes the guard texels around the face.
  const float slope = face.tile.w * face.tile.z * 0.5;
  const float3 up = abs(r.direction.y) < 0.999 ? float3(0,1,0) : float3(1,0,0);
  const float3 right = normalize(cross(up, r.direction));
  const float3 vertical = cross(r.direction, right);
  const LampFace here = MapLampFace(r, face.projection, face.tile, slope, right, vertical);
  LampFace over = here;
  bool crosses = false;
  [branch] if (cube) {
    // The largest axis picks the face, the second largest the one next to it.
    const float3 a = abs(r.direction);
    const float most = max(a.x, max(a.y, a.z));
    const float3 other = r.direction * float3(a < most);
    const float reach = ShadowReach * (light.extra.w > 0 ? LampWidest : 0) + 3 * texelAngle;
    crosses = LocalDiscCrossesFace(most - max(abs(other.x), max(abs(other.y), abs(other.z))), reach);
    [branch] if (crosses) {
      const LocalFace next = ReadFace(first + PointFace(other));
      over = MapLampFace(r, next.projection, next.tile, slope, right, vertical);
    }
  }
  const LampMap map = MakeLampMap(here, over, crosses, face.tile.z, texelAngle, r.away, light.extra.w,
                                  nearZ, farZ, light.extra.z);
#ifdef HARD_SHADOWS
  ShadowEdge e = EdgeOf(LampContact(map), ShadowContact);
#else
  ShadowEdge e = LampShadow(map, noise, CompactShadows() ? 8 : 16);
#endif
  e.width *= texelAngle * r.away;
  return e;
}
