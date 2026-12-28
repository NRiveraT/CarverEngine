// Foam on the water around the camera. Crests that fold over, waves that break
// on a shore and waves that hit a rock leave foam behind. The water carries it
// away and it thins out over seconds. x: fresh foam, y: what is left of it
// later, zw: speed of the water under it, so its pattern goes along.
#include "water_block.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2DArray<float4> fields : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState fieldState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float2> groundMap : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState groundState : register(s1,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float4> last : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState lastState : register(s2,space2);
[[vk::combinedImageSampler]][[vk::binding(3,2)]] Texture2D<float4> flowMap : register(t3,space2);
[[vk::combinedImageSampler]][[vk::binding(3,2)]] SamplerState flowState : register(s3,space2);
[[vk::binding(0,3)]] cbuffer Step : register(b0,space3) {
  float4 window; // corner x z, metres across, 1/texels
  float4 past;   // corner x z of the last window, seconds since then, 1 = keep what was there
  WaterBlock water;
};
float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const float2 uv=pos.xy*window.w,at=window.xy+uv*window.z;
  const float texel=window.z*window.w,h=max(water.deep.w,.01);
  const float wide=log2(1.9/texel); // the mip that shows a shore and not each stone
  const float depth=-groundMap.SampleLevel(groundState,uv,1).x,shoal=-groundMap.SampleLevel(groundState,uv,wide).x;
  const float own=ShoreShare(water,shoal);
  const float3 gain=WaterGain(water,shoal);
  float rise=0,shear=0;
  float2 stretch=0;
  [unroll] for(int band=0;band<2;++band) {
    const float size=water.bands[band],level=max(0,log2(1.5*texel*WaterField/size));
    const float4 shape=gain[band]*fields.SampleLevel(fieldState,float3(at/size,band),level);
    const float4 slope=gain[band]*fields.SampleLevel(fieldState,float3(at/size,band+3),level);
    rise+=shape.z;
    shear+=shape.w;
    stretch+=slope.zw;
  }
  const float2 a=1+water.bands.w*stretch;
  const float b=water.bands.w*shear,fold=a.x*a.y-b*b;
  float made=saturate((.70-fold)*4.5)*(1-own);
  const float crest=smoothstep(.05,.9,rise/(.5*h)); // half a wave height above rest is an ordinary crest
  const float strong=smoothstep(.05,.40,h);
  // Rock that stands in the way.
  const float wall=saturate(1.9*groundMap.SampleLevel(groundState,uv,wide-.5).y+.9*groundMap.SampleLevel(groundState,uv,wide+.7).y);
  made=max(made,strong*wall*lerp(.05,.9,crest)*(1-own));

  float2 speed=water.drift.xy*water.drift.z*.03;
  float thick=1;
  if(own>0) {
    const int side=int(round(1/window.w));
    const int2 p=int2(pos.xy);
    const float4 m=flowMap.Load(int3(p,0)),l=flowMap.Load(int3(max(p-int2(1,0),0),0)),u=flowMap.Load(int3(max(p-int2(0,1),0),0));
    const float4 r=flowMap.Load(int3(min(p+int2(1,0),side-1),0)),d=flowMap.Load(int3(min(p+int2(0,1),side-1),0));
    thick=m.x;
    speed=lerp(speed,.5*float2(l.y+m.y,u.z+m.z),own);
    // A breaking wave runs into slower water ahead of it, where the water piles
    // up. That is where air gets in.
    const float piles=max(-(m.y-l.y+m.z-u.z)/texel,0);
    const float2 climb=float2(r.x-l.x,d.x-u.x)/(2*texel);
    const float front=saturate((piles-.55)*.9)*smoothstep(.01,.07,m.x)*smoothstep(.05,.22,length(climb)+.12*piles);
    made=max(made,own*front*smoothstep(.03,.30,h));
  }
  float4 o=0;
  if(past.w>0) {
    const float2 from=(at-speed*past.z-past.xy)/window.z;
    if(all(from>0) && all(from<1)) {
      const float e=window.w;
      const float4 sharp=last.SampleLevel(lastState,from,0);
      const float4 soft=.25*(last.SampleLevel(lastState,from+float2(e,0),0)+last.SampleLevel(lastState,from-float2(e,0),0)
                            +last.SampleLevel(lastState,from+float2(0,e),0)+last.SampleLevel(lastState,from-float2(0,e),0));
      o=lerp(sharp,soft,saturate(.5*past.z)); // it spreads a little
      // Bubbles on thin water over sand burst soon.
      const float2 life=lerp(float2(1.1,1.6),float2(1.3,5.5),saturate(thick/.12));
      o.xy*=exp(-past.z/life);
    }
  }
  o.x=max(o.x,made);
  o.y=max(o.y,o.x);
  // A sudden jolt of the water does not tear the pattern away.
  o.zw=lerp(speed,o.zw,past.w>0 ? exp(-past.z/.15) : 0);
  return o;
}
