// Only the first transmitting surface along the sun ray is stored.
#include "material_depth.hlsli"
float4 PSMain(VSOut i):SV_Target0
{
  float a=Coverage(i,matLayers.x);
  clip(a-1e-5);
  float3 transmission=matTint.rgb*(1-a);
  if (matVariation.w<0) transmission=lerp(1,transmission,saturate(a*4));
  return float4(transmission,saturate(i.pos.z));
}
