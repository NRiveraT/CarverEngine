// A local light and one face of its shadow map, as the CPU writes them.
struct GpuLight {
  float4 positionRange;   // xyz, w range
  float4 colorIntensity;  // rgb, w intensity
  float4 direction;       // xyz spot direction, w cos(outer); w <= -1 for point lights
  float4 extra;           // x cos(inner), y first face + 1 (zero if disabled), z depth precision, w emitter radius (m)
};
struct LocalFace {
  float4x4 projection;
  float4 tile;
};

uint PointFace(float3 v)
{
  float3 a = abs(v);
  if (a.x >= a.y && a.x >= a.z) return v.x >= 0 ? 0 : 1;
  if (a.y >= a.z) return v.y >= 0 ? 2 : 3;
  return v.z >= 0 ? 4 : 5;
}

// Rotate the final PCSS disc in small world cells. No frame seed, extra
// shadow lookups or post filter. Keep the blocker estimate deterministic.
uint ShadowCellHash(float3 p)
{
  uint3 c=asuint(int3(floor(p*256.0)));
  uint h=c.x*1597334677u ^ c.y*3812015801u ^ c.z*2798796415u;
  h=(h^(h>>16))*2246822519u;
  return h ^ (h>>16);
}
float2 RotateShadowTap(float2 v,float2 r)
{
  return v.x*r+v.y*float2(-r.y,r.x);
}
