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
