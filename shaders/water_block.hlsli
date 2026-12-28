// Mirrors WaterBlock in src/engine/gpu/WaterPass.inl. Both stages of the
// surface and the foam read it.
#ifndef WATER_BLOCK
#define WATER_BLOCK
struct WaterBlock {
  float4 bands;    // metres covered by each band of waves, w sideways motion
  float4 gains;    // share of each band's height in this water, w foam
  float4 place;    // centre x z, cosine and sine of its turn
  float4 extent;   // half size x z, height at rest, 1 = no end
  float4 deep;     // rgb colour of deep water, w wave height (metres)
  float4 taken;    // rgb light lost per metre, w mean square slope of the smallest ripples
  float4 inward;   // towards the sun as seen from inside the water, w share of sunlight let in
  float4 view;     // near, far, seconds, frame of the temporal filter
  float4 ground;   // ground map: corner x z, 1/metres across, 1 = present
  float4 drift;    // direction x z and speed of the wind's push, w base alpha of the reflection
  float4 options;  // reflection steps, 1 = caustics, 1 = foam map, pixels per metre at one metre
  float4 shore;    // metres per texel of the maps, depth at which the shore's own waves end, 1 = they run, highest crest
  float4 ripples;  // map of rings and wakes: corner x z, 1/metres across, 1/texels, 0 = there is none
  float4 lost[6];  // mean square slope missing from each mip, two per band
};
static const float WaterField=256; // texels per side of the wave images

// Waves lose height over shallow ground. The long ones feel it first.
float3 WaterGain(WaterBlock w,float depth) {
  const float h=w.deep.w;
  const float open=smoothstep(-.1*h-.02,1.9*h+.1,depth);
  return w.gains.xyz*float3(lerp(.22,1,open),lerp(.3,1,open),lerp(.55,1,smoothstep(-.05,.5*h+.05,depth)));
}
// Where the shallow water of water_flow.hlsl is the surface.
float ShoreShare(WaterBlock w,float depth) {return w.shore.z*(1-smoothstep(w.shore.y,1.7*w.shore.y,depth));}
float2 GroundUV(WaterBlock w,float2 at) {return (at-w.ground.xy)*w.ground.z;}
// 1 inside the ground map, 0 at its edge.
float GroundShare(WaterBlock w,float2 uv) {
  const float2 border=min(uv,1-uv);
  return w.ground.w*smoothstep(.004,.05,min(border.x,border.y));
}
float2 ToWater(WaterBlock water,float2 at) {
  const float2 d=at-water.place.xy;
  return float2(water.place.z*d.x-water.place.w*d.y,water.place.w*d.x+water.place.z*d.y);
}
float2 FromWater(WaterBlock water,float2 p) {
  return water.place.xy+float2(water.place.z*p.x+water.place.w*p.y,-water.place.w*p.x+water.place.z*p.y);
}
// Inside the borders of this water.
bool Within(WaterBlock water,float2 at) {
  return water.extent.w>0 || all(abs(ToWater(water,at))<water.extent.xy);
}
#endif
