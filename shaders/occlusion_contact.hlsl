// Contact shadows: a short march through the depth image toward the sun. It
// closes the gap that shadow map offsets leave at a caster's foot and adds
// detail too small for the maps. After Bend Studio's screen-space shadows:
// fixed steps of about a pixel and soft limits, so there is no noise to filter.
#include "occlusion.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);
[[vk::binding(1,3)]] cbuffer Contact : register(b1,space3) {
  float4 sun;   // direction to the sun, x right, y down, z forward; metres to march
  float4 depth; // thickness of an occluder (m), width of a pixel at 1 m
};
static const int MaxSteps=24;

float Distance(int2 p) {
  const float z=depthIn.Load(int3(p,0));
  return tuning.x*tuning.y/lerp(tuning.x,tuning.y,z);
}
float3 At(int2 p) {
  p=clamp(p,int2(rect.xy),int2(rect.zw)-1);
  return float3((p+.5)*ray.xy+ray.zw,1)*Distance(p);
}
float3 Slope(int2 p,int2 step,float3 centre) {
  const float3 a=At(p+step)-centre,b=centre-At(p-step);
  if (any(p+step>=int2(rect.zw))) return b;
  if (any(p-step<int2(rect.xy))) return a;
  return abs(a.z)<abs(b.z) ? a : b;
}
float2 Pixel(float3 v) {return (v.xy/v.z-ray.zw)/ray.xy;}

float PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 p=int2(pos.xy);
  if (depthIn.Load(int3(p,0))<=0) return 1;
  const float3 P=At(p);
  float3 N=normalize(cross(Slope(p,int2(1,0),P),Slope(p,int2(0,1),P)));
  if (dot(N,P)>0) N=-N;
  const float width=P.z*depth.y;
  const float3 from=P+N*width;
  // Stop in front of the eye.
  const float reach=sun.z<0 ? min(sun.w,(from.z-tuning.x)*.9/-sun.z) : sun.w;
  if (reach<=0) return 1;
  const float3 to=from+sun.xyz*reach;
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
