// One soft shadow filter for every shadow map: sun layers and lamp faces.
//
// Percentage-closer soft shadows. Look for blockers around the receiver, turn
// their mean distance into the width of the penumbra, then average comparisons
// over that width. Three rules keep the texels of the map out of the picture:
//   - every read takes four texels with bilinear weights, so nothing steps as
//     the receiver slides from one texel to the next;
//   - every texel compares with the receiver's plane at its own centre, so a
//     slope does not shadow itself and needs almost no bias;
//   - the reads lie on a spiral turned by a full circle of noise, so whatever
//     is left is fine grain instead of a repeated shape.
//
// Also compiled by tests/test_shadow_filter.cpp. Keep to what HLSL and GLM
// share: no swizzles past .x to .w, no vector comparisons, float literals.
//
// A map is a struct with:
//   float2 Centre()                the receiver, in texels
//   ShadowTexels At(float2)        four texels around a corner of its grid
//   ShadowTap Tap(float2)          four texels around the receiver plus an offset in texels
//   float Penumbra(float)          radius in texels for a mean of ShadowTexels::gap
#ifndef SHADOW_FILTER
#define SHADOW_FILTER

#ifdef __cplusplus
#define SHADOW_LOOP
#define SHADOW_BRANCH
#else
#define SHADOW_BRANCH [branch]
// Unrolled, the reads of a filter overlap. The surface shaders keep the loops,
// or the driver needs several times the memory to compile them.
#ifdef FAST_SHADOWS
#define SHADOW_LOOP [unroll]
#else
#define SHADOW_LOOP [loop]
#endif
#endif

// Gather order: (-,+) (+,+) (+,-) (-,-), with y down the map.
struct ShadowTexels {
  float4 usable;   // 1 where the texel says something about the receiver
  float4 blocked;  // 1 where it is nearer to the light, never more than usable
  float4 empty;    // 1 where nothing is drawn and that says nothing, see ShadowEdge
  float4 gap;      // how far away the blocker is, in any unit Penumbra() reads
};
struct ShadowTap {
  ShadowTexels texels;
  float4 share;    // bilinear
};

// A tap is a corner of the grid and the weights of the texels around it.
struct ShadowCorner {
  float2 at;
  float4 share;
};
ShadowCorner BilinearCorner(float2 texel)
{
  ShadowCorner c;
  const float2 low = floor(texel - .5f);
  const float2 f = texel - .5f - low;
  c.at = low + 1.f;
  c.share = float4((1.f - f.x) * f.y, f.x * f.y, f.x * (1.f - f.y), (1.f - f.x) * (1.f - f.y));
  return c;
}

// Offsets of the four texels around a corner from a point, along x and y.
float4 AcrossTexels(float d) { return d + float4(-.5f, .5f, .5f, -.5f); }
float4 DownTexels(float d) { return d + float4(.5f, .5f, -.5f, -.5f); }

// Weights that fall as 1-u over a disc of this many radii have the same spread
// as an even disc of one radius.
static const float ShadowReach = 1.2247f;
// The even disc with the same spread as the contact kernel below, in texels.
static const float ShadowContact = 1.4142f;

// Interleaved gradient noise (Jimenez 2014). Neighbours differ a lot, and any
// 3x3 cells hold nearly every level once, so a small blur removes it.
float InterleavedNoise(float2 cell)
{
  const float d = .06711056f * cell.x + .00583715f * cell.y;
  const float s = 52.9829189f * (d - floor(d));
  return s - floor(s);
}

// Noise that stays on the surface instead of crawling over the screen: cells of
// a world grid on the plane the surface faces most, about one pixel wide.
float2 ShadowNoise(float3 p, float3 n, float pixel)
{
  const float3 a = abs(n);
  float2 q = float2(p.x, p.y);
  if (a.y >= a.x && a.y >= a.z) q = float2(p.x, p.z);
  else if (a.x >= a.z) q = float2(p.z, p.y);
  const float cell = exp2(floor(log2(max(pixel, .0001f)) + .5f));
  q = floor(q / cell);
  q = q - 4096.f * floor(q / 4096.f);
  return float2(InterleavedNoise(q), InterleavedNoise(float2(q.y + 37.f, q.x + 17.f)));
}

struct ShadowSum { float usable, blocked, empty, gap; };

// Taps on a golden-angle spiral. "falloff" 1 gives the edge no weight.
template<typename Map>
ShadowSum SpiralSum(Map map, float2 noise, float radius, int taps, float falloff)
{
  ShadowSum sum;
  sum.usable = 0.f;
  sum.blocked = 0.f;
  sum.empty = 0.f;
  sum.gap = 0.f;
  const float turn = 6.2831853f * noise.x;
  float2 direction = float2(cos(turn), sin(turn));
  SHADOW_LOOP for (int i = 0; i < taps; ++i) {
    const float u = (float(i) + noise.y) / float(taps);
    const ShadowTap tap = map.Tap(direction * (radius * sqrt(u)));
    const float4 weight = tap.share * (1.f - falloff * u);
    const float4 blocked = weight * tap.texels.blocked;
    sum.usable += dot(weight, tap.texels.usable);
    sum.blocked += dot(blocked, float4(1.f, 1.f, 1.f, 1.f));
    sum.empty += dot(weight, tap.texels.empty);
    sum.gap += dot(blocked, tap.texels.gap);
    direction = float2(-.7373689f * direction.x - .6754903f * direction.y,
                       .6754903f * direction.x - .7373689f * direction.y);
  }
  return sum;
}

// The sharpest shadow a map can hold: 4x4 texels under a weight that reaches
// zero two texels out, where the set of texels changes. One of their four corners.
ShadowCorner ContactCorner(float2 centre, int i)
{
  ShadowCorner c;
  c.at = floor(centre + .5f) + float2(i == 1 || i == 3 ? 1.f : -1.f, i >= 2 ? 1.f : -1.f);
  const float4 dx = AcrossTexels(c.at.x - centre.x), dy = DownTexels(c.at.y - centre.y);
  c.share = max(1.f - .25f * (dx * dx + dy * dy), float4(0.f, 0.f, 0.f, 0.f));
  return c;
}
template<typename Map>
ShadowSum ContactSum(Map map)
{
  ShadowSum sum;
  sum.usable = 0.f;
  sum.blocked = 0.f;
  sum.empty = 0.f;
  sum.gap = 0.f;
  SHADOW_LOOP for (int i = 0; i < 4; ++i) {
    const ShadowCorner c = ContactCorner(map.Centre(), i);
    const ShadowTexels t = map.At(c.at);
    const float4 blocked = c.share * t.blocked;
    sum.usable += dot(c.share, t.usable);
    sum.blocked += dot(blocked, float4(1.f, 1.f, 1.f, 1.f));
    sum.empty += dot(c.share, t.empty);
    sum.gap += dot(blocked, t.gap);
  }
  return sum;
}
// A receiver that casts a shadow is in the map itself. An empty texel beside it lies
// past the edge of everything there is, or in solid rock, and says nothing about the
// light. For a receiver that casts nothing it is light like any other.
struct ShadowEdge {
  float lit;    // the part of the light that arrives, or negative if no texel could tell
  float open;   // the same on a receiver that casts nothing
  float width;  // from full light to full shade
};
float LitPart(float blocked, float seen) { return seen > 0.f ? max(1.f - blocked / seen, 0.f) : -1.f; }
ShadowEdge EdgeOf(ShadowSum sum, float radius)
{
  ShadowEdge e;
  e.lit = LitPart(sum.blocked, sum.usable);
  e.open = LitPart(sum.blocked, sum.usable + sum.empty);
  e.width = 2.f * ShadowReach * radius;
  return e;
}
ShadowEdge EdgeOf(float lit, float radius)
{
  ShadowEdge e;
  e.lit = lit;
  e.open = lit;
  e.width = 2.f * ShadowReach * radius;
  return e;
}
float Soften(float sharp, float wide, float soft)
{
  if (wide < 0.f) return sharp;
  return sharp < 0.f ? wide : lerp(sharp, wide, soft);
}

// "widest" bounds the penumbra. Up to ShadowContact there is no search. All in texels.
template<typename Map>
ShadowEdge SoftShadow(Map map, float2 noise, float widest, int taps)
{
  const ShadowSum contact = ContactSum(map);
  // Blockers farther out only matter where the penumbra can reach that far.
  ShadowSum all = contact;
  SHADOW_BRANCH if (widest > ShadowContact) {
    const ShadowSum search = SpiralSum(map, noise, ShadowReach * widest, 8, 0.f);
    all.usable += search.usable;
    all.blocked += search.blocked;
    all.empty += search.empty;
    all.gap += search.gap;
  }
  const float seen = all.usable + all.empty;
  if (seen <= 0.f) return EdgeOf(-1.f, ShadowContact);
  if (all.blocked <= 0.f) return EdgeOf(1.f, ShadowContact);
  if (seen - all.blocked <= .0001f * seen) return EdgeOf(0.f, ShadowContact);

  const float radius = max(min(map.Penumbra(all.gap / all.blocked), widest), ShadowContact);
  const float soft = min(radius / ShadowContact - 1.f, 1.f);
  const ShadowEdge sharp = EdgeOf(contact, radius);
  if (soft <= 0.f && sharp.lit >= 0.f) return sharp;
  ShadowEdge e = EdgeOf(SpiralSum(map, noise, ShadowReach * radius, taps, 1.f), radius);
  if (e.open < 0.f) e.width = 2.f * ShadowReach * ShadowContact;
  e.lit = Soften(sharp.lit, e.lit, soft);
  e.open = Soften(sharp.open, e.open, soft);
  return e;
}
#endif
