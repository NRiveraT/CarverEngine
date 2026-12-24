// Shared by all shaders. Resource bindings follow SDL GPU's SPIR-V rules:
//   vertex:   storage buffers -> set 0, uniform buffers -> set 1
//   fragment: storage buffers -> set 2, uniform buffers -> set 3
// Matrices come from glm (column-major) and are applied as mul(M, v).
#pragma once
#include "atmosphere.hlsli"

// Mirrors cave::FrameUniforms (src/engine/gpu/Renderer.h).
struct FrameUniforms {
  float4x4 viewProj;
  float4x4 invViewProj;
  float4 cameraPos;   // xyz, w = time
  float4 sunDir;      // xyz towards the sun, w = intensity
  float4 sunColor;
  float4 skyTop;
  float4 skyHorizon;
  float4 ground;
  float4 fog;         // rgb colour, a = density per metre
  float4 params;      // x exposure, y ambient, z light count, w show grid
  float4x4 sunView;   // world -> metres right and up of the camera across the light, and sun map depth 0..1
  float4 sunFilter;   // texels per side of a sun map, number of maps, metres of depth, tan(angular radius)
  float4 shadow;      // x on, y widest penumbra (metres), z normal offset (texels), w debug view
  float4 skyVolumeMin;    // xyz the sky volume's min corner, w layer count (0 off)
  float4 skyVolumeScale;  // xyz 1 / its size, w bounce strength
  float4 surfaceMin;     // xyz origin, w enabled
  float4 surfaceScale;   // xyz inverse extent, w indirect intensity
  float4 transport;      // first and second gains, scene light begin/end
  float4 skyParams;       // x ambient floor, y sun guard on, z debug view, w world-space bias
  float4 fogHeight; // base Y, inverse height, clear distance, optional sky distance
  float4 fogVolume, fogViewport;
  float4 coverGrid;
  float4 coverOpenings[32];
  float4 localTiles[52];
  float4 upperFloors[128];
  float4 sunLayers[6]; // centre from the camera (metres), metres per texel, depth bias (metres)
  float4 shadowMaps;   // sun: blend into the next map from x to y of the half width. Lamps: zw = 1 / texels of the atlas
  float4 fogGrid,fogTuning;
  float4 transmit;     // sun_tint.hlsli: texels per side of a half (0 off), depth bias (metres), map on the right
  float4 localDebug; // skip direct, skip bounce, bypass PCSS, compact PCSS
  float4 lightAudit; // heatmap, bounds enabled, reserved, reserved
};

// A local light keeps its integer atlas address throughout the fade.
// A half-unit fractional offset means its shadow has completely faded.
float LocalShadowStrength(float address) {
  return saturate(1.-2.*frac(address));
}

float3 ApplyFog(float3 color,float distanceM,float eyeY,float endY,float4 fog,float4 height)
{
  if (fog.a<=0 || distanceM<=height.z) return color;
  return lerp(fog.rgb,color,FogThrough(distanceM,eyeY,endY,fog.a,height.x,height.y,height.z));
}

// ACES filmic fit (Narkowicz 2015), then gamma for the UNORM swapchain.
float3 ToDisplay(float3 hdr, float exposure, float gamma=2.2)
{
  float3 x = hdr * exposure;
  x = saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
  return pow(x, 1.0 / gamma);
}

// Stable sub-code-value dither in SDR display space. A shared offset
// preserves neutral greys and avoids temporal shimmer in still views.
float3 DitherDisplay(float3 color,float2 pixel)
{
  float noise=frac(52.9829189*frac(dot(floor(pixel),float2(.06711056,.00583715))));
  return saturate(color+(noise-.5)/255.0);
}

float3 DisplayPixel(float3 hdr,float exposure,float2 pixel,float gamma=2.2)
{
  return DitherDisplay(ToDisplay(hdr,exposure,gamma),pixel);
}

float3 SkyColor(float3 dir, FrameUniforms f)
{
  float3 c;
  if (dir.y >= 0) c = lerp(f.skyHorizon.rgb, f.skyTop.rgb, sqrt(dir.y));
  else            c = lerp(f.skyHorizon.rgb, f.ground.rgb, saturate(-dir.y * 6.0));
  float d = dot(dir, f.sunDir.xyz);
  c += f.sunColor.rgb * f.sunDir.w * (smoothstep(0.9994, 0.9997, d) * 20.0 + pow(saturate(d), 200.0) * 0.6);
  return c;
}
