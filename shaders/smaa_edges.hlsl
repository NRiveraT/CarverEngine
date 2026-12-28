// SMAA 1 of 3: find edges by colour. A silhouette, where view depth jumps by
// 2 percent, keeps the low threshold. Texture detail needs twice the contrast
// of the reference's plain threshold, so it stays sharp.
static float edgeThreshold=.05;
#define SMAA_THRESHOLD edgeThreshold
#include "smaa.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> colorIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState colorState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float> depthIn : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState depthState : register(s1,space2);

// Reverse Z: near is one.
float ViewDepth(int2 p) {
  p=clamp(p,int2(rect.xy),int2(rect.zw)-1);
  return options.x*options.y/lerp(options.x,options.y,depthIn.Load(int3(p,0)));
}
float2 PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 p=int2(pos.xy);
  const float2 uv=pos.xy*metrics.xy;
  float4 offset[3];
  SMAAEdgeDetectionVS(uv,offset);
  const float here=ViewDepth(p);
  const float2 jump=step(.02,abs(float2(ViewDepth(p-int2(1,0)),ViewDepth(p-int2(0,1)))-here)/max(here,1e-4));
  edgeThreshold=.1*(1-.4*max(jump.x,jump.y));
  float2 edges=SMAAColorEdgeDetectionPS(uv,offset,Bound(colorIn,colorState));
  // The left and top borders of the view have no neighbour.
  return edges*float2(p>int2(rect.xy));
}
