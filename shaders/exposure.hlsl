// Counts scene brightness for auto exposure. AutoExposure.h turns the counts into
// a gain on the CPU a few frames later, which adaptation hides.
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2D<float4> scene : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState sceneState : register(s0,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<uint> bins : register(u0,space1);
[[vk::binding(0,2)]] cbuffer Params : register(b0,space2) {
  int4 rect;    // first pixel, end pixel of the view
  float4 range; // lowest log2 luminance, bins per stop, pixels between samples, 1 clears
};
groupshared uint counts[256];

// One bin per thread, so a group merges each bin once.
[numthreads(16,16,1)]
void CSMain(uint3 id:SV_DispatchThreadID,uint index:SV_GroupIndex) {
  if (range.w>0) {
    if (id.z==0) bins[index]=0;
    return;
  }
  counts[index]=0;
  GroupMemoryBarrierWithGroupSync();
  const int2 p=rect.xy+int2(id.xy)*int(range.z);
  if (all(p<rect.zw)) {
    const float light=dot(scene.Load(int3(p,0)).rgb,float3(.2126,.7152,.0722));
    // Bin zero is black or invalid, which says nothing about the scene.
    const uint bin=light>1e-5 ? uint(clamp((log2(min(light,60000))-range.x)*range.y,0,254))+1 : 0;
    InterlockedAdd(counts[bin],1);
  }
  GroupMemoryBarrierWithGroupSync();
  if (counts[index]) InterlockedAdd(bins[index],counts[index]);
}
