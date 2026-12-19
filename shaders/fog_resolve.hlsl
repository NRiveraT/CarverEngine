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
  // Spatial resolve also runs on the first frame and after camera cuts.
  float centre=log2(1+dot(current.rgb,float3(.2126,.7152,.0722)));
  float3 sum=0;
  float weight=0;
  uint winner=uint(meta.y);
  uint stride=uint(frame.fogVolume.w);
  float2 offset=float2(winner%stride,winner/stride);
  float2 uv=(float2(at)*stride+offset+.5)*frame.fogViewport.zw;
  float4 world=mul(frame.invViewProj,float4(uv*float2(2,-2)+float2(-1,1),.5,1));
  float3 dir=normalize(world.xyz/world.w-frame.cameraPos.xyz);
  bool shaft=meta.z>0;
  float3 p=frame.cameraPos.xyz+dir*(shaft ? meta.z : meta.x);
  if(!shaft && meta.w>0) p=previousEye.xyz+dir*meta.x;
  float4 clip=mul(previousVP,float4(p,1));
  bool valid=params.x>0 && clip.w>0 && all(abs(clip.xy)<=clip.w);
  float2 oldUV=clip.xy/max(.00001,clip.w)*float2(.5,-.5)+.5;
  float2 oldPixel=clamp(float2(at)+.5+(oldUV-uv)/stride/frame.fogViewport.zw,.5,float2(size)-.5);

  float4 lo=current,hi=current;
  float mean=0,squares=0,count=0;
  [unroll] for(int y=-1;y<=1;++y) [unroll] for(int x=-1;x<=1;++x) {
    int2 q=clamp(at+int2(x,y),0,size-1);
    float4 other=raw.Load(int4(q,1,0));
    if(other.w!=meta.w || !FogSameSurface(other.x,meta.x)) continue;
    float4 v=raw.Load(int4(q,0,0));
    lo=min(lo,v); hi=max(hi,v);
    float l=log2(1+dot(v.rgb,float3(.2126,.7152,.0722)));
    float w=FogSpatialWeight(centre,l,float(x*x+y*y));
    sum+=v.rgb*w;
    weight+=w;
    mean+=l; squares+=l*l; count++;
  }
  current.rgb=lerp(current.rgb,sum/max(weight,.0001),.65);
  if(!valid) return current;
  // Reject foreground/background mismatches per bilinear tap. A single
  // nearest-depth test can leak sky history through the rim of a hole.
  float4 old=0;
  float mass=0;
  float2 base=floor(oldPixel-.5), f=frac(oldPixel-.5);
  [unroll] for(int i=0;i<4;++i) {
    int2 corner=int2(i&1,i>>1);
    int2 q=clamp(int2(base)+corner,0,size-1);
    float4 prior=previous.Load(int4(q,1,0));
    float expected=length(p-previousEye.xyz);
    if(shaft) {
      // The background may change behind the shaft. Never reuse light
      // hidden by a nearer surface or from a different depth lobe.
      if(!ShaftVisible(prior.x,expected) || abs(prior.z-expected)>max(.6,.15*expected)) continue;
    } else if(prior.w!=meta.w || !FogSameSurface(prior.x,expected)) continue;
    float2 w=lerp(1-f,f,float2(corner));
    old+=previous.Load(int4(q,0,0))*w.x*w.y;
    mass+=w.x*w.y;
  }
  if(mass<.25) return current;
  old/=mass;
  old=clamp(old,lo,hi);
  // Reject isolated HDR history spikes without limiting the actual light.
  mean/=count;
  float limit=exp2(mean+2*sqrt(max(0,squares/count-mean*mean))+.1)-1;
  float luma=dot(old.rgb,float3(.2126,.7152,.0722));
  old.rgb*=min(1,limit/max(.0001,luma));
  if(shaft) old.a=current.a; // extinction still ends at the current wall
  return lerp(current,old,min(frame.fogTuning.w,params.y>0 && !shaft ? .6 : 1)*mass);
}

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  int stride=int(frame.fogVolume.w);
  int2 size=(int2(round(1/frame.fogViewport.zw))+stride-1)/stride;
  if(any(int2(id.xy)>=size)) return;
  float4 meta=raw.Load(int4(id.xy,1,0));
  result[id]=ResolveCell(id.xy,size,raw.Load(int4(id.xy,0,0)),meta);
  result[uint3(id.xy,1)]=meta;
}
