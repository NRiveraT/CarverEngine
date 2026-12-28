// What the vertex stage of water hands to the pixel stage.
#ifndef WATER_POINT
#define WATER_POINT
struct WaterPoint {
  float4 pos : SV_Position;
  float3 world : TEXCOORD0; // on the surface with waves
  float2 at : TEXCOORD1;    // the same point at rest, x z, where waves are read
};
#endif
