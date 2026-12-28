#include "common.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> source : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState linearClamp : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float4> glow : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState glowSampler : register(s1,space2);
[[vk::binding(0,3)]] cbuffer Params : register(b0,space3) {
  float4 extent,rect,grade,settings;
};
float4 VSMain(uint id:SV_VertexID):SV_Position {
  return float4(float2((id<<1)&2,id&2)*2-1,0,1);
}
// Bloom samples stay in the active view even if other docks share the
// backing texture. Coordinates are source texels with centers at n+0.5.
float3 SampleBloom(float2 p) {
  return source.SampleLevel(linearClamp,clamp(p,rect.xy,rect.zw)*extent.xy,0).rgb;
}

// Soft threshold in exposed HDR. Karis-style inverse brightness weights
// bound an isolated hot sample. Normalization retains broad emitters.
float4 Highlight(float3 sampleColor) {
  float3 rgb=max(0,sampleColor)*settings.w;
  float peak=max(rgb.r,max(rgb.g,rgb.b));
  float threshold=settings.x;
  float knee=max(.001,threshold*.5);
  float soft=clamp(peak-threshold+knee,0,2*knee);
  float amount=max(peak-threshold,soft*soft/(4*knee));
  float weight=rcp(1+peak/(4+threshold));
  return float4(rgb*(weight*amount/max(peak,1e-5)),weight);
}

// Overlapping box filters (Jimenez, Advances in Real-Time Rendering 2014).
// The central four taps cover every input pixel of a 4x4 first-stage block.
// The outer 3x3 tent overlaps neighboring blocks for subpixel stability.
float4 DownTap(float2 p,bool first) {
  float3 tap=SampleBloom(p);
  if(first) return Highlight(tap);
  return float4(tap,1);
}
float3 Downsample(float2 p,bool first) {
  float4 sum=0;
  [unroll] for(int j=-1;j<=1;++j) {
    [unroll] for(int i=-1;i<=1;++i) {
      float w=(2-abs(i))*(2-abs(j));
      sum+=w*DownTap(p+float2(i,j)*2,first);
    }
  }
  [unroll] for(int t=0;t<4;++t)
    sum+=4*DownTap(p+float2(t&1,t>>1)*2-1,first);
  return min(sum.rgb/max(1e-8,sum.a),60000);
}
float3 Upsample(float2 p) {
  float3 sum=0;
  [unroll] for(int j=-1;j<=1;++j) {
    [unroll] for(int i=-1;i<=1;++i) {
      float w=(2-abs(i))*(2-abs(j));
      sum+=w*SampleBloom(p+float2(i,j));
    }
  }
  return sum*(1.0/16.0);
}

float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  if(settings.z==4) {
    // Keep the nearest opaque pixel and its matching scene-linear color.
    int2 base=int2(rect.xy)+max(int2(0,0),int2(floor(pos.xy*extent.xy-.5)));
    float z=0;
    int2 pixel=base;
    [unroll] for(int i=0;i<4;++i) {
      int2 p=min(base+int2(i&1,i>>1),int2(rect.zw));
      float depth=glow.Load(int3(p,0)).r;
      if(depth>z) {z=depth;pixel=p;}
    }
    float distanceZ=settings.x*settings.y/lerp(settings.x,settings.y,z);
    return float4(source.Load(int3(pixel,0)).rgb,z>0?min(distanceZ,60000):0);
  }
  if(settings.z>0) {
    float2 p=rect.xy-.5+pos.xy*extent.zw*(rect.zw-rect.xy+1);
    if(settings.z==3) return float4(Upsample(p),settings.y);
    if(settings.z==1) return float4(Downsample(p,true),1);
    return float4(Downsample(p,false),1);
  }
  float3 color=source.Load(int3(int2(pos.xy),0)).rgb;
  if(settings.w<0) return float4(color,1);
  color*=settings.w;
  if(grade.w>0) {
    float2 uv=clamp((pos.xy-rect.xy)*extent.xy,extent.zw,rect.zw);
    color+=grade.w*glow.SampleLevel(glowSampler,uv,0).rgb;
  }
  color*=float3(1+.2*grade.z,1,1-.2*grade.z);
  float luma=dot(color,float3(.2126,.7152,.0722));
  color=max(0,lerp(luma.xxx,color,grade.y));
  if(grade.x!=1) color*=pow(max(luma/.18,.00001),grade.x-1);
  // A negative pass code feeds AMD FSR 1. Dither only the final display.
  color=min(color,60000);
  float3 mapped=settings.y>0 ? ToPhoto(color,settings.x) : ToDisplay(color,1,settings.x);
  return float4(settings.z<0 ? mapped : DitherDisplay(mapped,pos.xy),1);
}
