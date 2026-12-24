// A lamp's shadow map: one perspective face for a spot, six for a point light.
// The same soft filter as the sun (shadow_filter.hlsli), in the angles a lamp
// sees. src/engine/gpu/LocalShadows.cpp places the faces.
//
// One over the distance along a face's axis is linear across the face, both for
// a plane and for the stored depth. All maths here uses it, so a texel needs no
// division of its own.
//
// Also compiled by the CPU tests. The includer provides:
//   float4 ReadLampMap(float2)      four depths around a corner of the atlas, in gather order
#ifndef LAMP_FILTER
#define LAMP_FILTER
#include "shadow_filter.hlsli"
#include "shadow_math.hlsli"

#ifdef __cplusplus
#define LampRow(m, i) glm::row(m, i)
#else
#define LampRow(m, i) (m)[i]
#endif

struct LampReceiver {
  float3 direction;  // from the lamp, unit length
  float3 normal;     // of the triangle, turned toward the lamp
  float away;        // distance to the lamp
  float facing;      // the plane's distance from the lamp along the normal, negative in front
};

struct LampFace {
  float2 centre;       // the receiver, in texels of the face
  float2 stepX, stepY; // texels per radian along the filter's two axes
  float3 plane;        // one over the axial distance to the receiver's plane: here, and per texel right and down
  float3 sphere;       // the same for points as far from the lamp as the receiver
  float2 tile;         // corner in the atlas
  float axis;          // cosine between the receiver's ray and the face's axis
};

// "slope" is the tangent of half the face's angle, "right" and "up" span the filter.
LampFace MapLampFace(LampReceiver r, float4x4 projection, float4 tile, float slope, float3 right, float3 up)
{
  LampFace f;
  // Rows 0 and 1 are the face's right and up over "slope", row 3 is its axis.
  const float3 x = (float3)LampRow(projection, 0), y = (float3)LampRow(projection, 1);
  const float3 axis = (float3)LampRow(projection, 3);
  f.axis = max(dot(axis, r.direction), .01f);
  const float2 ndc = float2(dot(x, r.direction), dot(y, r.direction)) / f.axis;
  f.centre = float2(.5f + .5f * ndc.x, .5f - .5f * ndc.y) * tile.z;
  f.tile = float2(tile.x, tile.y);
  const float texel = 2.f / tile.z, s2 = slope * slope;
  const float here = 1.f / (r.away * f.axis);
  const float bend = s2 * f.axis / r.away * texel;
  f.sphere = float3(here, bend * ndc.x, -bend * ndc.y);
  f.plane = f.sphere;
  if (r.facing < 0.f) {
    const float tilt = s2 / r.facing * texel;
    f.plane = float3(here, tilt * dot(r.normal, x), -tilt * dot(r.normal, y));
  }
  const float pixels = .5f * tile.z / f.axis;
  const float alongRight = dot(axis, right), alongUp = dot(axis, up);
  f.stepX = float2(dot(x, right) - ndc.x * alongRight, ndc.y * alongRight - dot(y, right)) * pixels;
  f.stepY = float2(dot(x, up) - ndc.x * alongUp, ndc.y * alongUp - dot(y, up)) * pixels;
  return f;
}

struct LampMap {
  // The receiver's face and the one over the nearest cube edge. The third at a
  // corner is left out: its reads stop at the edge.
  LampFace here, over;
  float crosses;       // 1 if a read can leave the receiver's own face
  float2 reference;    // one over a distance to depth, with half a texel of bias
  float2 inverse;      // and back
  float size;          // texels per side
  float texelAngle;    // of one texel, in radians
  float away;
  float emitter;       // the lamp's radius

  float2 Centre() { return here.centre; }
  ShadowTexels Compare(LampFace f, float2 corner)
  {
    corner = clamp(corner, float2(1.f, 1.f), float2(size - 1.f, size - 1.f));
    const float4 dx = AcrossTexels(corner.x - f.centre.x), dy = DownTexels(corner.y - f.centre.y);
    const float4 sphere = f.sphere.x + f.sphere.y * dx + f.sphere.z * dy;
    const float4 plane = f.plane.x + f.plane.y * dx + f.plane.z * dy;
    // Follow the receiver's plane up to four times the angle in either direction.
    // Closer to the lamp than that the plane must not vote at all.
    const float4 a = 4.f * texelAngle * sqrt(dx * dx + dy * dy);
    const float4 receiver = max(plane, sphere * (1.f - a + a * a));
    const float4 stored = ReadLampMap(f.tile + corner);
    ShadowTexels t;
    t.usable = step(plane * (.999f * max(1.f - a, float4(.5f, .5f, .5f, .5f))), sphere);
    t.blocked = t.usable * (1.f - step(reference.x + reference.y * receiver, stored));
    t.empty = float4(0.f, 0.f, 0.f, 0.f); // past the lamp's range there is no light to lose
    // One over the straight distance to the blocker. The penumbra follows its mean.
    t.gap = max((inverse.x + inverse.y * stored) * (f.axis * (2.f - sphere * (f.axis * away))),
                float4(1.f, 1.f, 1.f, 1.f) / away);
    return t;
  }
  ShadowTexels At(float2 corner) { return Compare(here, corner); }
  ShadowTap Tap(float2 offset)
  {
    const float2 turn = offset * texelAngle;
    LampFace f = here;
    float2 at = f.centre + f.stepX * turn.x + f.stepY * turn.y;
    // The face ends at its two guard texels.
    if (crosses > 0.f && max(abs(at.x - .5f * size), abs(at.y - .5f * size)) > .5f * size - 2.f) {
      f = over;
      at = f.centre + f.stepX * turn.x + f.stepY * turn.y;
    }
    const ShadowCorner c = BilinearCorner(at);
    ShadowTap tap;
    tap.texels = Compare(f, c.at);
    tap.share = c.share;
    return tap;
  }
  float Penumbra(float gap) { return emitter * max(gap - 1.f / away, 0.f) / texelAngle; }
};

// "nearZ" and "farZ" are those of the lamp's projections, "unit" one step of depth.
LampMap MakeLampMap(LampFace here, LampFace over, bool crosses, float size, float texelAngle,
                    float away, float emitter, float nearZ, float farZ, float unit)
{
  LampMap m;
  m.here = here;
  m.over = over;
  m.crosses = crosses ? 1.f : 0.f;
  m.size = size;
  m.texelAngle = texelAngle;
  m.away = away;
  m.emitter = emitter;
  const float end = farZ / (farZ - nearZ);
  m.reference = float2(end - unit, -end * nearZ / (1.f - .5f * texelAngle));
  m.inverse = float2(1.f / nearZ, 1.f / farZ - 1.f / nearZ);
  return m;
}

// The widest penumbra a lamp may cast, in radians. Closer blockers would need
// more reads than the filter has.
static const float LampWidest = .0547f;

// The sharpest shadow of the map, for a lamp of no size and for shaders that
// have no room for the search.
float LampContact(LampMap m)
{
  float seen = EdgeOf(ContactSum(m), 0.f).lit;
  SHADOW_BRANCH if (seen < 0.f) {
    // At a silhouette the plane can be edge-on to every texel. Compare with the
    // receiver's own distance instead.
    m.here.plane = m.here.sphere;
    seen = EdgeOf(ContactSum(m), 0.f).lit;
  }
  return seen < 0.f ? 1.f : seen;
}
// Widths in texels.
ShadowEdge LampShadow(LampMap m, float2 noise, int taps)
{
  ShadowEdge e = EdgeOf(-1.f, ShadowContact);
  SHADOW_BRANCH if (m.emitter > 0.f) e = SoftShadow(m, noise, LampWidest / m.texelAngle, taps);
  if (e.lit < 0.f) e.lit = LampContact(m);
  return e;
}
#endif
