// Rings, wakes and splashes around the camera: what people and things do to the
// water. The surface is a map of heights that follows the wave equation. A body
// takes the room of water, which rises where the body comes and sinks where it
// was, and everything else follows from that.
//   Mueller-Fischer 2008, "Fast water simulation for games using height fields"
// x: height, y: how fast it rises, z: fresh foam, w: what is left of it later.
#include "water_block.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2DArray<float4> last : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState lastState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float2> groundMap : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState groundState : register(s1,space2);
[[vk::binding(0,3)]] cbuffer Step : register(b0,space3) {
  float4 window;     // corner x z, metres across, 1/texels
  float4 moment;     // texels that the map has moved x z, seconds, 1 = keep what was there
  WaterBlock water;
  float4 stirs[128]; // two each: from x z, to x z; radius (0 ends the list), metres that push water aside before and now, foam
};
static const int Side=int(round(1/window.w));
static const float Cell=window.z*window.w;
static const float Shallow=.02; // metres. Less water than this is a shore or a wall and throws waves back.

float Deep(int2 p) {
  const float2 uv=GroundUV(water,window.xy+(p+.5)*Cell);
  if(water.ground.w<=0 || any(uv<=0) || any(uv>=1)) return 10;
  const float2 ground=groundMap.SampleLevel(groundState,uv,0);
  return ground.y>.5 ? 0 : -ground.x;
}
float4 State(int2 p) {
  const int2 q=p+int2(moment.xy);
  return moment.w<=0 || any(q<0) || any(q>=Side) ? 0 : last.Load(int4(q,0,0));
}
float Beside(int2 p,float own) {return Deep(p)<Shallow ? own : State(p).x;}
float Body(float2 at,float2 middle,float radius) {
  const float2 d=(at-middle)/radius;
  return exp(-2*dot(d,d));
}

float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const int2 p=int2(pos.xy);
  const float2 at=window.xy+pos.xy*Cell;
  const float deep=Deep(p);
  if(deep<Shallow) return 0;
  float4 o=State(p);
  // Waves 40 cm long run 0.8 metres per second, and slower where it is shallow.
  const float square=min(.64,9.81*deep);
  const float bend=Beside(p+int2(1,0),o.x)+Beside(p-int2(1,0),o.x)+Beside(p+int2(0,1),o.x)+Beside(p-int2(0,1),o.x)-4*o.x;
  o.y=(o.y+moment.z*square/(Cell*Cell)*bend)*exp(-.5*moment.z);
  o.x=(o.x+moment.z*o.y)*exp(-.15*moment.z);
  o.zw*=exp(-moment.z/float2(1.1,4));
  // The edge of the map swallows what arrives there.
  const float2 edge=min(pos.xy,Side-pos.xy);
  o.xy*=lerp(exp(-10*moment.z),1,saturate(min(edge.x,edge.y)/32));
  [loop] for(int i=0;i<64 && stirs[2*i+1].x>0;++i) {
    const float4 way=stirs[2*i],body=stirs[2*i+1];
    const float here=Body(at,way.zw,body.x);
    o.x+=body.z*here-body.y*Body(at,way.xy,body.x);
    o.z=max(o.z,body.w*here);
  }
  o.w=max(o.w,o.z);
  return o;
}
