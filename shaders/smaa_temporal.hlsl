// The temporal half of Filmic SMAA (Jimenez, SIGGRAPH 2016). The camera moves
// a quarter pixel each way on alternate frames. T2x blends the last two frames.
// Filmic keeps accumulating. Both keep history from smearing:
//   - it follows the nearest surface in 3x3, so an edge moves with its object
//   - Catmull-Rom resampling does not pile up blur
//   - it is clipped to this frame's 3x3 colours, so stale colour cannot stay
//   - its share falls as the pixel moves
#include "smaa.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> colorIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState colorState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float4> historyIn : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState historyState : register(s1,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float> depthIn : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState depthState : register(s2,space2);
[[vk::combinedImageSampler]][[vk::binding(3,2)]] Texture2D<float2> motionIn : register(t3,space2);
[[vk::combinedImageSampler]][[vk::binding(3,2)]] SamplerState motionState : register(s3,space2);

float3 ToYCoCg(float3 c) {return float3(.25*c.r+.5*c.g+.25*c.b,.5*c.r-.5*c.b,-.25*c.r+.5*c.g-.25*c.b);}
float3 FromYCoCg(float3 c) {return float3(c.x+c.y-c.z,c.x+c.z,c.x-c.y-c.z);}

// Catmull-Rom over 4x4 texels in five bilinear taps, corners dropped.
float3 History(float2 position) {
  const float2 centre=floor(position-.5)+.5,f=position-centre;
  const float2 w0=f*(-.5+f*(1-.5*f)),w1=1+f*f*(-2.5+1.5*f);
  const float2 w2=f*(.5+f*(2-1.5*f)),w3=f*f*(-.5+.5*f),w12=w1+w2;
  const float2 lo=(rect.xy+.5)*metrics.xy,hi=(rect.zw-.5)*metrics.xy;
  const float2 at0=clamp((centre-1)*metrics.xy,lo,hi),at3=clamp((centre+2)*metrics.xy,lo,hi);
  const float2 at12=clamp((centre+w2/w12)*metrics.xy,lo,hi);
  const float a=w12.x*w0.y,b=w0.x*w12.y,c=w12.x*w12.y,d=w3.x*w12.y,e=w12.x*w3.y;
  const float3 sum=historyIn.SampleLevel(historyState,float2(at12.x,at0.y),0).rgb*a+
                   historyIn.SampleLevel(historyState,float2(at0.x,at12.y),0).rgb*b+
                   historyIn.SampleLevel(historyState,at12,0).rgb*c+
                   historyIn.SampleLevel(historyState,float2(at3.x,at12.y),0).rgb*d+
                   historyIn.SampleLevel(historyState,float2(at12.x,at3.y),0).rgb*e;
  return max(sum/(a+b+c+d+e),0);
}
float2 Motion(int2 p,float depth) {
  [branch] if(tuning.w>0) {
    const float2 object=motionIn.Load(int3(p,0));
    if(object.x<.5*NoMotion) return object;
  }
  const float2 size=rect.zw-rect.xy;
  const float2 ndc=((p+.5-rect.xy)/size*2-1)*float2(1,-1);
  const float4 last=mul(reproject,float4(ndc,depth,1));
  return (ndc-last.xy/last.w)*float2(.5,-.5)*size;
}

float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 p=int2(pos.xy),lo=int2(rect.xy),hi=int2(rect.zw)-1;
  const float3 current=ToYCoCg(colorIn.Load(int3(p,0)).rgb);
  if(options.w<=0) return float4(FromYCoCg(current),1);

  float3 mean=0,square=0;
  int2 nearest=p;
  float closest=-1; // reverse Z
  [unroll] for(int y=-1;y<=1;++y) [unroll] for(int x=-1;x<=1;++x) {
    const int2 at=clamp(p+int2(x,y),lo,hi);
    const float3 c=ToYCoCg(colorIn.Load(int3(at,0)).rgb);
    mean+=c;
    square+=c*c;
    const float depth=depthIn.Load(int3(at,0));
    if(depth>closest) {closest=depth; nearest=at;}
  }
  const float2 motion=Motion(nearest,closest);
  const float2 from=pos.xy-motion;
  if(any(from<rect.xy) || any(from>rect.zw)) return float4(FromYCoCg(current),1);

  mean/=9;
  const float3 extent=max(sqrt(max(square/9-mean*mean,0)),1e-4);
  float3 history=ToYCoCg(History(from));
  const float3 units=abs(history-mean)/extent;
  const float furthest=max(units.x,max(units.y,units.z));
  if(furthest>1) history=mean+(history-mean)/furthest;
  const float share=lerp(tuning.x,tuning.y,saturate(length(motion)/tuning.z));
  return float4(FromYCoCg(lerp(history,current,share)),1);
}
