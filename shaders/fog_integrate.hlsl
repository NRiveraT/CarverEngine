#include "common.hlsli"
[[vk::binding(0,2)]] cbuffer Grid : register(b0,space2) { float4 volume,region; };
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture3D<float4> lighting : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState pointFilter : register(s0,space0);
[[vk::image_format("rgba16f")]][[vk::binding(0,1)]] RWTexture3D<float4> integrated : register(u0,space1);

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  uint w,h,d;
  integrated.GetDimensions(w,h,d);
  id.xy+=uint2(region.xy);
  if(any(id.xy>=uint2(region.zw)) || id.x>=w || id.y>=h) return;
  float3 sum=0;
  float through=1,begin=0;
  for(uint k=0;k<d;++k) {
    float end=FogSlice(k+1,volume.x);
    float4 cell=lighting.SampleLevel(pointFilter,(float3(id.xy,k)+.5)/float3(w,h,d),0);
    // Small density-aware cross filter. Never move extinction between
    // cells or smear contributions across a sharp shaft boundary.
    if(volume.y==0 && cell.a>1e-6) {
      float3 sumLight=cell.rgb;
      float mass=1;
      float l=log2(1+dot(cell.rgb,float3(.2126,.7152,.0722)));
      [unroll] for(int i=0;i<4;++i) {
        int signStep=(i&1) ? 1 : -1;
        int2 delta=i<2 ? int2(signStep,0) : int2(0,signStep);
        int2 xy=clamp(int2(id.xy)+delta,int2(region.xy),int2(region.zw)-1);
        float4 other=lighting.Load(int4(xy,k,0));
        if(abs(other.a-cell.a)>.15*cell.a) continue;
        float neighbour=log2(1+dot(other.rgb,float3(.2126,.7152,.0722)));
        float weight=.5*FogSpatialWeight(l,neighbour,1);
        sumLight+=weight*other.rgb;
        mass+=weight;
      }
      cell.rgb=sumLight/mass;
    }
    float opacity=1-exp(-cell.a*(end-begin));
    sum+=through*opacity*cell.rgb;
    through*=1-opacity;
    integrated[uint3(id.xy,k)]=float4(min(sum,60000.),through);
    begin=end;
  }
}
