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
float3 Read(float2 uv) {
  return source.SampleLevel(linearClamp,uv,0).rgb;
}
float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  float2 uv=pos.xy*extent.zw;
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
  if(settings.z==1) {
    float3 bright=0;
    [unroll] for(int j=0;j<4;++j) {
      float2 q=uv/extent.xy+float2(j&1,j>>1)*2-1;
      if(any(q<rect.xy-.5)||any(q>rect.zw+.5)) continue;
      float3 c=Read(clamp(q,rect.xy,rect.zw)*extent.xy)*settings.w;
      float l=max(c.r,max(c.g,c.b));
      float knee=max(.001,.5*settings.x);
      float soft=clamp(l-settings.x+knee,0,2*knee);
      bright+=c*(max(l-settings.x,soft*soft/(4*knee))/max(l,.0001));
    }
    return float4(min(bright*.25,60000),1);
  }
  if(settings.z>1) {
    float2 d=(settings.z==2?float2(extent.z,0):float2(0,extent.w))*settings.y;
    float3 c=Read(uv)*.227027;
    c+=(Read(uv+d*1.384615)+Read(uv-d*1.384615))*.316216;
    c+=(Read(uv+d*3.230769)+Read(uv-d*3.230769))*.070270;
    return float4(c,1);
  }
  float3 color=source.Load(int3(int2(pos.xy),0)).rgb;
  if(settings.w<0) return float4(color,1);
  color*=settings.w;
  if(grade.w>0) color+=grade.w*glow.SampleLevel(glowSampler,pos.xy*extent.xy,0).rgb;
  color*=float3(1+.2*grade.z,1,1-.2*grade.z);
  float luma=dot(color,float3(.2126,.7152,.0722));
  color=max(0,lerp(luma.xxx,color,grade.y));
  if(grade.x!=1) color*=pow(max(luma/.18,.00001),grade.x-1);
  return float4(DisplayPixel(min(color,60000),1,pos.xy,settings.x),1);
}
