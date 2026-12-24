// Sunlight through coloured glass. One image holds the nearest pane along every
// ray, what it leaves of the light and its depth, for two of the sun's maps: on
// the left the whole level, on the right the map around the camera. It has far
// fewer texels than they do but surfaces read it like them, so its edges do not
// step and a pane does not colour its own lit side.
//
// Also compiled by the CPU tests. On top of sun_filter.hlsli the includer provides:
//   float4 ReadPane(float2)             colour and depth of the texel around a point
#ifndef SUN_TINT
#define SUN_TINT
#include "sun_filter.hlsli"

struct SunPanes {
  float size;  // texels per side of one half
  float bias;  // rounding of the stored depth, metres
  int close;   // the map on the right
};

// How far the right half has given way to the left one, 0 to 1.
float PaneFade(SunMaps maps, SunPanes panes, float2 across)
{
  if (panes.close >= maps.count - 1) return 1.f;
  const float u = max(abs(across.x), abs(across.y)) / (.5f * maps.size * SunLayer(panes.close).z);
  return clamp((u - maps.fadeStart) / (maps.fadeEnd - maps.fadeStart), 0.f, 1.f);
}

// The same square as a map, with the image's own texels.
SunMap PaneMap(SunMaps maps, SunPanes panes, SunReceiver r, int index)
{
  float4 layer = SunLayer(index);
  layer.z = layer.z * maps.size / panes.size;
  layer.w = max(layer.w, panes.bias);
  maps.size = panes.size;
  return SunMapFor(maps, r, layer, index);
}

float3 PaneLight(SunMaps maps, SunPanes panes, SunReceiver r, int index, float left)
{
  SunMap m = PaneMap(maps, panes, r, index);
  float3 taken = float3(0.f, 0.f, 0.f);
  if (!InSunMap(m.maps, m.centre)) return float3(1.f, 1.f, 1.f);
  float all = 0.f;
  SHADOW_LOOP for (int i = 0; i < 4; ++i) {
    const ShadowCorner c = ContactCorner(m.centre, i);
    const float4 x = clamp(AcrossTexels(c.at.x), .5f, panes.size - .5f);
    const float4 y = clamp(DownTexels(c.at.y), .5f, panes.size - .5f);
    const float4 a = ReadPane(float2(left + x.x, y.x)), b = ReadPane(float2(left + x.y, y.y));
    const float4 d = ReadPane(float2(left + x.z, y.z)), e = ReadPane(float2(left + x.w, y.w));
    const float4 behind = c.share * m.Against(c.at, float4(a.w, b.w, d.w, e.w)).blocked;
    taken = taken + behind.x * (1.f - float3(a.x, a.y, a.z)) + behind.y * (1.f - float3(b.x, b.y, b.z))
                  + behind.z * (1.f - float3(d.x, d.y, d.z)) + behind.w * (1.f - float3(e.x, e.y, e.z));
    all += dot(c.share, float4(1.f, 1.f, 1.f, 1.f));
  }
  return 1.f - taken / all;
}

float3 LightThroughPanes(SunMaps maps, SunPanes panes, SunReceiver r)
{
  const float fade = PaneFade(maps, panes, float2(r.at.x, r.at.y));
  float3 light = float3(1.f, 1.f, 1.f);
  SHADOW_BRANCH if (fade < 1.f) light = PaneLight(maps, panes, r, panes.close, panes.size);
  SHADOW_BRANCH if (fade > 0.f) light = lerp(light, PaneLight(maps, panes, r, maps.count - 1, 0.f), fade);
  return light;
}

// Air has no plane to follow and nothing to step off, so one texel decides.
float3 AirThroughPanes(SunMaps maps, SunPanes panes, float3 at)
{
  const bool wide = PaneFade(maps, panes, float2(at.x, at.y)) >= .5f;
  SunReceiver r;
  r.at = at;
  r.plane = float3(0.f, 0.f, 1.f);
  r.lift = r.plane;
  const SunMap m = PaneMap(maps, panes, r, wide ? maps.count - 1 : panes.close);
  if (!InSunMap(m.maps, m.centre)) return float3(1.f, 1.f, 1.f);
  const float4 pane = ReadPane(float2(m.centre.x + (wide ? 0.f : panes.size), m.centre.y));
  return (at.z - pane.w) * maps.span > m.bias ? float3(pane.x, pane.y, pane.z) : float3(1.f, 1.f, 1.f);
}
#endif
