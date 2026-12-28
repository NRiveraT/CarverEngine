// Wet ground is darker, because light gets lost in its film of water, and it
// shines. This darkens the finished scene below the surface, on rock and walls
// as high as the waves reach, and on sand where a wave has just been.
// The result is multiplied into the picture: colour + alpha * picture.
#include "common.hlsli"
#include "water_block.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthMap : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float2> groundMap : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState groundState : register(s1,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float4> flowMap : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState flowState : register(s2,space2);
[[vk::combinedImageSampler]][[vk::binding(3,2)]] Texture3D<float4> skyVolume : register(t3,space2);
[[vk::combinedImageSampler]][[vk::binding(3,2)]] SamplerState skySampler : register(s3,space2);
[[vk::binding(0,3)]] cbuffer Frame : register(b0,space3) {FrameUniforms frame;};
[[vk::binding(1,3)]] cbuffer Look : register(b1,space3) {WaterBlock water;};

float Hash(float2 p) {return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453);}
float Noise(float2 p) {
  const float2 i=floor(p),f=p-i,u=f*f*(3-2*f);
  return lerp(lerp(Hash(i),Hash(i+float2(1,0)),u.x),lerp(Hash(i+float2(0,1)),Hash(i+1),u.x),u.y);
}
// Sky over a place, from the probes of the level.
float SkySeen(float3 p) {
  const float layers=frame.skyVolumeMin.w;
  if(layers<.5) return 1;
  float3 uvw=(p-frame.skyVolumeMin.xyz)*frame.skyVolumeScale.xyz;
  if(any(uvw<0) || any(uvw>1)) return 1;
  uint width,height,depth;
  skyVolume.GetDimensions(width,height,depth);
  const float inset=.5*layers/depth;
  uvw.z=clamp(uvw.z,inset,1-inset)/layers;
  const float4 v=skyVolume.SampleLevel(skySampler,uvw,0);
  return v.a<.001 ? 0 : max(v.r/v.a,frame.skyParams.x);
}

float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const float z=depthMap.Load(int3(pos.xy,0));
  const float2 screen=(pos.xy-frame.fogViewport.xy)*frame.fogViewport.zw;
  const float4 q=mul(frame.invViewProj,float4(screen*float2(2,-2)+float2(-1,1),max(z,1e-7),1));
  const float3 at=q.xyz/q.w,dx=ddx(at),dy=ddy(at);
  const float up=at.y-water.extent.z,reach=water.shore.w;
  if(z<=0 || up>2*reach+.4 || !Within(water,at.xz)) discard;
  const float3 to=frame.cameraPos.xyz-at;
  const float metres=length(to);
  const float3 eye=to/max(metres,1e-4);
  float3 n=normalize(cross(dy,dx));
  if(dot(n,eye)<0) n=-n;

  float wet=0,film=0;
  if(up<=0) wet=1;
  if(water.ground.w>0) {
    const float2 uv=GroundUV(water,at.xz);
    const float share=GroundShare(water,uv);
    if(share>0) {
      const float texel=water.shore.x;
      // A cave under the ground that the water stands on is dry.
      const float top=groundMap.SampleLevel(groundState,uv,0).x;
      if(up<=0) wet=lerp(1,1-smoothstep(.5,1.5,top-up),share);
      else {
        // Rock stays wet as high as waves splash, if there is water next to it.
        const float beside=groundMap.SampleLevel(groundState,uv+.8*n.xz*water.ground.z,log2(1.6/texel)).x;
        const float2 along=at.xz+float2(.23,.31)*at.y;
        const float height=reach*(.25+.75*Noise(along*1.1)+.45*Noise(along*4.3+9)+.25*Noise(along*13+5));
        const float splashed=(1-smoothstep(.35*height,1.15*height+.03,up))*(1-smoothstep(-.35,.05,beside))*(1-smoothstep(.6,.9,n.y));
        // Sand stays wet for a while after a wave.
        // The edge follows the grain of the sand and not the cells of the map.
        const float2 stray=float2(Noise(at.xz*3.1)+.5*Noise(at.xz*7.3),Noise(at.xz*3.1+31)+.5*Noise(at.xz*7.3+31))-.75;
        const float2 lies=uv+(.3*n.xz+1.1*texel*stray)*water.ground.z,sandy=groundMap.SampleLevel(groundState,lies,0);
        const float kept=water.shore.z*flowMap.SampleLevel(flowState,lies,0).w*(1-smoothstep(.25,.6,abs(up-sandy.x)))*(1-smoothstep(.1,.4,sandy.y));
        const float2 grain=at.xz*2.3;
        const float sand=smoothstep(.12,.55,kept+.10*(Noise(grain)-.5)+.06*(Noise(grain*4)-.5));
        film=smoothstep(.72,1.08,kept+.25*(Noise(grain*1.7+3)-.5))*smoothstep(.6,.95,n.y)*share;
        wet=share*max(splashed,sand);
      }
    }
  }
  if(wet<=.003) discard;
  const float keeps=lerp(1,.62,wet);
  float4 o=float4(0,0,0,keeps);
  // The haze in front of the ground stays as bright as it was.
  o.rgb=(1-keeps)*ApplyFog(0,metres,frame.cameraPos.y,at.y,frame.fog,frame.fogHeight);
  if(film>0) {
    // A film of water over sand evens it out and mirrors the sky.
    const float3 flat=normalize(lerp(n,float3(0,1,0),.75));
    const float nv=saturate(dot(flat,eye));
    const float mirror=(.02+.98*pow(1-nv,5))*film*.45;
    float3 r=reflect(-eye,flat);
    r.y=max(r.y,.02);
    const float3 sky=lerp(frame.skyHorizon.rgb,frame.skyTop.rgb,sqrt(r.y))*SkySeen(at+float3(0,.3,0));
    o.rgb+=mirror*sky;
    o.a*=1-mirror;
  }
  return o;
}
