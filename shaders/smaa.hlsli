// Shared by the SMAA passes. SMAA 1x is the authors' own shader, unchanged, in
// third_party/smaa. Every coordinate is a pixel of the scene-size targets, and
// the active view may be a rectangle inside them when it is docked.
#pragma once
[[vk::binding(0,3)]] cbuffer Smaa : register(b0,space3) {
  float4 metrics;     // 1/width, 1/height, width, height of the targets
  float4 rect;        // first pixel, end pixel of the view
  float4 options;     // near, far, subsample index (0 without jitter), history
  float4 tuning;      // current frame's share at rest and in motion, pixels of motion between them, movers
  float4x4 reproject; // this frame's clip space -> last frame's, both without jitter
};
// Marks a pixel that no moving object covers.
static const float NoMotion=30000;

struct SmaaTexture {Texture2D<float4> image; SamplerState state;};
SmaaTexture Bound(Texture2D<float4> image,SamplerState state) {
  SmaaTexture t;
  t.image=image;
  t.state=state;
  return t;
}
#define SMAA_CUSTOM_SL
#define SMAATexture2D(tex) SmaaTexture tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex,coord) tex.image.SampleLevel(tex.state,coord,0)
#define SMAASampleLevelZeroPoint(tex,coord) tex.image.SampleLevel(tex.state,coord,0)
#define SMAASampleLevelZeroOffset(tex,coord,offset) tex.image.SampleLevel(tex.state,coord,0,offset)
#define SMAASample(tex,coord) tex.image.SampleLevel(tex.state,coord,0)
#define SMAASamplePoint(tex,coord) tex.image.SampleLevel(tex.state,coord,0)
#define SMAASampleOffset(tex,coord,offset) tex.image.SampleLevel(tex.state,coord,0,offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#define SMAA_RT_METRICS metrics
#ifndef SMAA_THRESHOLD
#define SMAA_THRESHOLD 0.05
#endif
// The Ultra preset.
#define SMAA_MAX_SEARCH_STEPS 32
#define SMAA_MAX_SEARCH_STEPS_DIAG 16
#define SMAA_CORNER_ROUNDING 25
#include "../third_party/smaa/SMAA.hlsl"
