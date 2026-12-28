// The sun's shadow maps: nested squares around the camera, each coarser than
// the one inside it. The last one holds the whole level. src/engine/gpu/SunLayout.h
// places them and promises that no read below leaves the drawn part of a map.
//
// Works across the light only: x right, y up, z toward the sun, from the eye.
// One soft filter (shadow_filter.hlsli) runs in every map with the same bound in
// metres, so a shadow keeps its softness when the camera moves.
//
// Also compiled by the CPU tests. The includer provides:
//   float4 SunLayer(int)                centre from the eye (m), metres per texel, depth bias (m)
//   float4 ReadSunMap(float2, int)      four depths around a corner, in gather order
#ifndef SUN_FILTER
#define SUN_FILTER
#include "shadow_filter.hlsli"

static const int SunLayersMost = 6;

struct SunMaps {
  float size;     // texels per side
  int count;
  float span;     // metres from depth 0 to depth 1
  float tangent;  // of the sun's angular radius
  float widest;   // penumbra bound, metres
  float lift;     // normal offset, texels
  float fadeStart, fadeEnd;  // of a map's half width, measured from the eye
  float rough;    // how far a caster may lie off its surface, texels
};

struct SunReceiver {
  float3 at;     // metres right and up of the eye, and depth in the map
  float3 plane;  // the triangle's normal, turned toward the sun
  float3 lift;   // the normal the receiver is moved along to clear its own texels
  float slack;   // metres between the surface drawn here and the real one, at most
};

// The finest map that covers a point, and how much of the next one to blend in.
struct SunPick {
  int layer;
  float next;
};
SunPick PickSunLayer(SunMaps maps, float2 across)
{
  const float away = max(abs(across.x), abs(across.y));
  SunPick pick;
  pick.layer = 0;
  pick.next = 0.f;
  float u = 0.f;
  SHADOW_LOOP for (int i = 0; i < SunLayersMost - 1; ++i) {
    if (i >= maps.count - 1) break;
    u = away / (.5f * maps.size * SunLayer(i).z);
    if (u < maps.fadeEnd) break;
    pick.layer = i + 1;
  }
  if (pick.layer < maps.count - 1)
    pick.next = clamp((u - maps.fadeStart) / (maps.fadeEnd - maps.fadeStart), 0.f, 1.f);
  return pick;
}

// A point across the light as texels of one map.
float2 SunTexel(SunMaps maps, float4 layer, float2 across)
{
  return float2(across.x - layer.x, layer.y - across.y) / layer.z + .5f * maps.size;
}
bool InSunMap(SunMaps maps, float2 texel)
{
  return min(texel.x, texel.y) > 0.f && max(texel.x, texel.y) < maps.size;
}

struct SunMap {
  float2 centre;
  float2 slope;   // metres away from the sun per texel along the receiver's plane
  float depth, texel, bias;
  int layer;
  SunMaps maps;

  float2 Centre() { return centre; }
  // Four depths around a corner, in gather order, against the receiver.
  ShadowTexels Against(float2 corner, float4 stored)
  {
    const float4 dx = AcrossTexels(corner.x - centre.x), dy = DownTexels(corner.y - centre.y);
    const float4 away = slope.x * dx + slope.y * dy;
    // Trust a nearly edge-on plane only up to four metres per metre. Beyond
    // that it must not vote for shade, and toward the sun it must not vote at all.
    const float4 limit = 4.f * texel * sqrt(dx * dx + dy * dy);
    const float4 told = step(-limit, away);
    const float4 drawn = 1.f - step(float4(1.f, 1.f, 1.f, 1.f), stored);
    ShadowTexels t;
    t.gap = (depth - stored) * maps.span + min(away, limit);
    t.usable = told * drawn;
    t.empty = told - t.usable;
    t.blocked = t.usable * (1.f - step(t.gap, float4(bias, bias, bias, bias)));
    return t;
  }
  ShadowTexels At(float2 corner) { return Against(corner, ReadSunMap(corner, layer)); }
  ShadowTap Tap(float2 offset)
  {
    const ShadowCorner c = BilinearCorner(centre + offset);
    ShadowTap tap;
    tap.texels = At(c.at);
    tap.share = c.share;
    return tap;
  }
  // Parallel rays: the penumbra widens in proportion to the gap.
  float Penumbra(float gap) { return gap * maps.tangent / texel; }
};

// "layer" is SunLayer(index), or the same square with other texels.
SunMap SunMapFor(SunMaps maps, SunReceiver r, float4 layer, int index)
{
  // First over the whole error of the simplified copies here and in the map, as a ray that starts from a rounded point must
  // (Pharr, Jakob, Humphreys: Physically Based Rendering, "Robust Spawned Ray Origins"). Then off the
  // surface's own texels, and no less than a triangle may lie below the surface it stands for.
  const float lift = r.slack + maps.rough * layer.z + max(maps.lift * layer.z, .03f) * (1.f - clamp(r.lift.z, 0.f, 1.f));
  SunMap m;
  m.centre = SunTexel(maps, layer, float2(r.at.x + r.lift.x * lift, r.at.y + r.lift.y * lift));
  m.depth = r.at.z - r.lift.z * lift / maps.span;
  const float steep = layer.z / max(r.plane.z, .001f);
  m.slope = float2(r.plane.x * steep, -r.plane.y * steep);
  m.texel = layer.z;
  m.bias = layer.w;
  m.layer = index;
  m.maps = maps;
  return m;
}

// Widths in metres.
ShadowEdge SunLayerShadow(SunMaps maps, SunReceiver r, int index, float2 noise, int taps)
{
  const SunMap m = SunMapFor(maps, r, SunLayer(index), index);
  // The last map holds everything that casts.
  if (!InSunMap(maps, m.centre)) return EdgeOf(1.f, ShadowContact * m.texel);
  // No blocker can be farther away than the top of the level.
  const float widest = min(maps.widest, max(m.depth, 0.f) * maps.span * maps.tangent);
  ShadowEdge e = SoftShadow(m, noise, widest / m.texel, taps);
  if (e.lit < 0.f) e.lit = 1.f;
  if (e.open < 0.f) e.open = 1.f;
  e.width = e.width * m.texel;
  return e;
}

ShadowEdge SunShadow(SunMaps maps, SunReceiver r, float2 noise, int taps)
{
  const SunPick pick = PickSunLayer(maps, float2(r.at.x, r.at.y));
  ShadowEdge e = SunLayerShadow(maps, r, pick.layer, noise, taps);
  SHADOW_BRANCH if (pick.next > 0.f) {
    const ShadowEdge next = SunLayerShadow(maps, r, pick.layer + 1, noise, taps);
    e.lit = lerp(e.lit, next.lit, pick.next);
    e.open = lerp(e.open, next.open, pick.next);
    e.width = min(e.width, next.width);
  }
  return e;
}
#endif
