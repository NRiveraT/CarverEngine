#include "common.hlsli"
[[vk::binding(0,2)]] cbuffer Grid : register(b0,space2) { float4 volume; };
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture3D<float4> lighting : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState pointFilter : register(s0,space0);
[[vk::image_format("rgba16f")]][[vk::binding(0,1)]] RWTexture3D<float4> integrated : register(u0,space1);

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  uint w,h,d;
  integrated.GetDimensions(w,h,d);
  if(id.x>=w || id.y>=h) return;
  float3 sum=0;
  float through=1,begin=0;
  for(uint k=0;k<d;++k) {
    float end=FogSlice(k+1,volume.x);
    float4 cell=lighting.SampleLevel(pointFilter,(float3(id.xy,k)+.5)/float3(w,h,d),0);
    float opacity=1-exp(-cell.a*(end-begin));
    sum+=through*opacity*cell.rgb;
    through*=1-opacity;
    integrated[uint3(id.xy,k)]=float4(min(sum,60000.),through);
    begin=end;
  }
}
