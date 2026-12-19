#include "common.hlsli"
[[vk::binding(0,2)]] cbuffer Frame : register(b0,space2) { FrameUniforms frame; };
[[vk::binding(1,2)]] cbuffer Resolve : register(b1,space2) {
  float4x4 previousVP;
  float4 previousEye,params;
};
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture3D<float4> raw : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState pointSampler : register(s0,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] Texture3D<float4> previous : register(t1,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] SamplerState linearSampler : register(s1,space0);
[[vk::image_format("rgba16f")]][[vk::binding(0,1)]] RWTexture3D<float4> result : register(u0,space1);

float4 ResolveCell(int2 at,int2 size,float4 current,float4 meta)
{
  if(params.x==0) return current;
  float2 uv=(float2(at)*2+meta.yz+.5)*frame.fogViewport.zw;
  float4 world=mul(frame.invViewProj,float4(uv*float2(2,-2)+float2(-1,1),.5,1));
  float3 dir=normalize(world.xyz/world.w-frame.cameraPos.xyz);
  float3 p=frame.cameraPos.xyz+dir*meta.x;
  if(meta.w>0) p=previousEye.xyz+dir*meta.x;
  float4 clip=mul(previousVP,float4(p,1));
  if(clip.w<=0 || any(abs(clip.xy)>clip.w)) return current;
  float2 oldUV=clip.xy/clip.w*float2(.5,-.5)+.5;
  float2 oldPixel=clamp(oldUV*.5/frame.fogViewport.zw,.5,float2(size)-.5);
  float4 oldMeta=previous.Load(int4(int2(oldPixel),1,0));
  if(oldMeta.w!=meta.w || !FogSameSurface(oldMeta.x,length(p-previousEye.xyz))) return current;
  float4 lo=current,hi=current;
  float mean=0,squares=0,count=0;
  [unroll] for(int y=-1;y<=1;++y) [unroll] for(int x=-1;x<=1;++x) {
    int2 q=clamp(at+int2(x,y),0,size-1);
    float4 other=raw.Load(int4(q,1,0));
    if(other.w!=meta.w || !FogSameSurface(other.x,meta.x)) continue;
    float4 v=raw.Load(int4(q,0,0));
    lo=min(lo,v); hi=max(hi,v);
    float l=log2(1+dot(v.rgb,float3(.2126,.7152,.0722)));
    mean+=l; squares+=l*l; count++;
  }
  float4 old=previous.SampleLevel(linearSampler,float3(oldPixel/float2(960,540),.25),0);
  old=clamp(old,lo,hi);
  // Reject isolated HDR history spikes without limiting the actual light.
  mean/=count;
  float limit=exp2(mean+2*sqrt(max(0,squares/count-mean*mean))+.1)-1;
  float luma=dot(old.rgb,float3(.2126,.7152,.0722));
  old.rgb*=min(1,limit/max(.0001,luma));
  return lerp(old,current,max(1-frame.fogTuning.w,params.y>0 ? .4 : 0));
}

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  int2 size=(int2(round(1/frame.fogViewport.zw))+1)/2;
  if(any(int2(id.xy)>=size)) return;
  float4 meta=raw.Load(int4(id.xy,1,0));
  result[id]=ResolveCell(id.xy,size,raw.Load(int4(id.xy,0,0)),meta);
  result[uint3(id.xy,1)]=meta;
}
