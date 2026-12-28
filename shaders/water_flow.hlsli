// The shallow water of a shore. A map of columns of water around the camera
// solves the shallow water equations on a staggered grid: x is the depth of the
// water, y and z its speed through the right and the lower side of the cell, w
// how wet the ground still is. Waves steepen, break, run up a beach and run back
// without any further rule.
//   Stelling and Duinmeijer 2003, "A staggered conservative scheme for every
//     Froude number in rapidly varied shallow water flows"
//   Chentanez and Mueller 2010, "Real-time simulation of large bodies of water
//     with small scale details", for the limits that keep it stable
#ifndef WATER_FLOW
#define WATER_FLOW
struct WaterStep {
  float4 window; // corner x z, metres across, 1/texels
  float4 step;   // seconds, clock, texels that the map has moved, x z
  float4 wave;   // height of the arriving waves, radians per second, radians per metre, 1 = start with calm water
  float4 bed;    // deepest ground, depth at which waves arrive, roughness (Manning), metres per second that dry ground soaks up
  float4 wind;   // direction x z, seconds until the ground is dry, height of the surface at rest
};
static const float Film=.004; // metres. Less water than this does not count as covered.
#endif
