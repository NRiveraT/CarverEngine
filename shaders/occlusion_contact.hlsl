// Contact shadows: a short march through the depth image toward the sun and up
// to three lamps, one colour channel each. It
// closes the gap that shadow map offsets leave at a caster's foot and adds
// detail too small for the maps. After Bend Studio's screen-space shadows:
// fixed steps of about a pixel and soft limits, so there is no noise to filter.
#include "occlusion.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);
// What the shadow maps say, from occlusion_sun.hlsl and occlusion_lamps.hlsl.
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float2> sunImage : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState sunImageSampler : register(s1,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2DArray<float4> lampImage : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState lampImageSampler : register(s2,space2);
[[vk::binding(1,3)]] cbuffer Contact : register(b1,space3) {
  float4 sun;   // direction to the sun, x right, y down, z forward; metres to march
  float4 depth; // thickness of an occluder (m), width of a pixel at 1 m, metres to march to a lamp
  float4 lamps[3]; // position in the same axes, range or 0 for none
  float4 cones[3]; // direction of a spot and the cosine of its half angle, -1 or less for a point light
  int4 images;     // 0 if the sun has an image, then 4*layer+channel for each lamp. -1 without
};
static const int MaxSteps=24;

#include "occlusion_depth.hlsli"
float2 Pixel(float3 v) {return (v.xy/v.z-ray.zw)/ray.xy;}

// From lies a pixel's width above the surface. Aim holds direction and length.
float March(float3 from,float4 aim) {
  // Stop in front of the eye.
  const float reach=aim.z<0 ? min(aim.w,(from.z-tuning.x)*.9/-aim.z) : aim.w;
  if (reach<=0) return 1;
  const float3 to=from+aim.xyz*reach;
  const float2 a=Pixel(from),b=Pixel(to);
  const int steps=clamp(int(length(b-a)),1,MaxSteps);
  float blocked=0;
  [loop] for (int i=1;i<=steps;++i) {
    const float s=i/float(steps);
    const int2 q=int2(floor(lerp(a,b,s)));
    if (any(q<int2(rect.xy)) || any(q>=int2(rect.zw))) break;
    const float along=1/lerp(1/from.z,1/to.z,s);
    const float behind=along-Distance(q);
    const float margin=.002*along;
    const float hit=smoothstep(margin,margin+2*along*depth.y,behind)*(1-smoothstep(depth.x,2*depth.x,behind));
    blocked=max(blocked,hit*(1-.6*s));
  }
  return 1-blocked;
}

float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 p=int2(pos.xy);
  if (depthIn.Load(int3(p,0))<=0) return 1;
  const float3 P=At(p);
  const float3 N=Normal(p,P);
  const float width=P.z*depth.y;
  const float3 from=P+N*width;
  float4 result=1;
  // Only march where some light is left to block.
  [branch] if (sun.w>0 && (images.x<0 || any(sunImage.Load(int3(p,0))>0))) result.x=March(from,sun);
  [loop] for (int i=0;i<3;++i) {
    const float3 way=lamps[i].xyz-from;
    const float far=length(way);
    if (lamps[i].w<=far) continue;
    if (cones[i].w>-1 && dot(-way,cones[i].xyz)<=cones[i].w*far) continue;
    const int image=images[i+1];
    if (image>=0 && lampImage.Load(int4(p,image>>2,0))[image&3]<=0) continue;
    result[i+1]=March(from,float4(way/far,min(depth.z,.9*far)));
  }
  return result;
}
