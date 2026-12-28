// One step of the shallow water around a body of water, see water_flow.hlsli.
#include "water_flow.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> last : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState lastState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float2> groundMap : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState groundState : register(s1,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float4> coast : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState coastState : register(s2,space2);
[[vk::binding(0,3)]] cbuffer Step : register(b0,space3) {WaterStep flow;};

static const float Gravity=9.81;
static const int Side=int(round(1/flow.window.w));
static const float Cell=flow.window.z*flow.window.w,Rate=flow.step.x/Cell;

// Height of the ground over the water at rest. Solid rock is a wall.
float Bed(int2 p) {
  const float2 g=groundMap.Load(int3(clamp(p,0,Side-1),0));
  return g.y>.5 ? 12 : max(g.x,-flow.bed.x);
}
float4 State(int2 p) {
  p=clamp(p,0,Side-1);
  const int2 q=p+int2(flow.step.zw);
  if(flow.wave.w>0 || any(q<0) || any(q>=Side)) return float4(max(-Bed(p),0),0,0,0);
  return last.Load(int3(q,0));
}
// Water that passes a side per metre. It comes from where the water runs from.
float Passes(float speed,float behind,float ahead) {
  const float most=2*Cell/(Gravity*max(flow.step.x,1e-4));
  return speed*min(speed>0 ? behind : ahead,most);
}
float Hash(int2 p,int seed) {
  uint2 q=uint2(p)*uint2(1597334677u,3812015801u);
  uint h=(q.x^q.y^uint(seed)*2654435769u)*1597334677u;
  h^=h>>15;
  h*=2246822519u;
  h^=h>>13;
  return (h&0xffffffu)/16777215.;
}
float Noise(float2 p,int seed) {
  const int2 i=int2(floor(p));
  float2 f=p-i;
  f=f*f*(3-2*f);
  return lerp(lerp(Hash(i,seed),Hash(i+int2(1,0),seed),f.x),lerp(Hash(i+int2(0,1),seed),Hash(i+1,seed),f.x),f.y);
}
// The waves that arrive from deeper water: crests along the shore, of uneven
// height and never one straight line. Height, speed x and z.
float3 Arriving(float2 uv,float depth) {
  const float4 c=coast.SampleLevel(coastState,uv,0);
  if(c.w<=0) return 0;
  const float2 at=flow.window.xy+uv*flow.window.z;
  const float tau=6.2831853,wide=tau/flow.wave.z;
  float rise=0;
  [unroll] for(int k=0;k<2;++k) {
    const float faster=k ? 1.618 : 1,part=k ? .3 : 1;
    const float bend=(k ? 5 : 2.6)*(Noise(at/(1.9*wide)+17*k,3+k)-.5);
    const float turn=(flow.step.y*flow.wave.y*faster+c.x*flow.wave.z*faster+bend)/tau;
    const float number=floor(turn),along=turn-number;
    const float size=.3+1.15*Noise(at/(1.3*wide)+.37*number,31+int(number)*7+k);
    // A short crest between long flat troughs, the front steeper than the back.
    const float d=along-.5,crest=exp(-d*d/(d<0 ? .014 : .030));
    rise+=part*(size*crest-.23);
  }
  // Shores that the wind blows away from still get some of it.
  const float facing=lerp(.45,1,smoothstep(-.6,.5,dot(c.yz,flow.wind.xy)));
  rise*=flow.wave.x*facing*c.w;
  return float3(rise,c.yz*rise*sqrt(Gravity/max(depth,.2)));
}

// Water in a cell after this step.
float Filled(int2 p) {
  const float4 m=State(p),l=State(p-int2(1,0)),u=State(p-int2(0,1)),r=State(p+int2(1,0)),d=State(p+int2(0,1));
  const float out_=Passes(m.y,m.x,r.x)-Passes(l.y,l.x,m.x)+Passes(m.z,m.x,d.x)-Passes(u.z,u.x,m.x);
  return max(m.x-Rate*out_,0);
}
float Speed(int2 p,int2 next,float filled,float beyond,float moved,float across,float ground,float over) {
  // Nothing climbs out of a dry cell, and a wall is no slope.
  const float here=ground+filled,there=over+beyond;
  if((filled<Film && there<=ground) || (beyond<Film && here<=over) || (filled<Film && beyond<Film)) return 0;
  float speed=moved-Gravity*Rate*(there-here);
  // Friction on the ground (Manning), which holds thin water back.
  const float deep=max(speed>0 ? filled : beyond,.008);
  speed/=1+flow.step.x*Gravity*flow.bed.z*flow.bed.z*length(float2(speed,across))*pow(deep,-4./3);
  const float most=.45/Rate;
  return clamp(speed,-most,most);
}

float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const int2 p=int2(pos.xy),x=int2(1,0),y=int2(0,1);
  const float2 uv=pos.xy*flow.window.w;
  const float bed=Bed(p),right=Bed(p+x),below=Bed(p+y);
  const float4 was=State(p);
  float filled=Filled(p);
  const float beyondX=Filled(p+x),beyondY=Filled(p+y);

  // Speeds move with the water.
  const float4 l=State(p-x),u=State(p-y),r=State(p+x),d=State(p+y),lu=State(p-x+y),ur=State(p+x-y);
  const float2 atX=float2(was.y,.25*(was.z+r.z+u.z+ur.z)),atY=float2(.25*(was.y+l.y+d.y+lu.y),was.z);
  float2 speed=float2(was.y,was.z);
  if(flow.wave.w<=0) {
    const float2 texel=flow.window.w*flow.step.zw;
    const float2 fromX=uv-atX*Rate*flow.window.w+texel,fromY=uv-atY*Rate*flow.window.w+texel;
    if(all(fromX>0) && all(fromX<1)) speed.x=last.SampleLevel(lastState,fromX,0).y;
    if(all(fromY>0) && all(fromY<1)) speed.y=last.SampleLevel(lastState,fromY,0).z;
    // The front of a wave that runs over dry ground keeps its speed.
    if(was.x<Film || r.x<Film) speed.x=was.y;
    if(was.x<Film || d.x<Film) speed.y=was.z;
  }
  speed=float2(Speed(p,p+x,filled,beyondX,speed.x,atX.y,bed,right),Speed(p,p+y,filled,beyondY,speed.y,atY.x,bed,below));

  // Out in deeper water this map does not run on its own: there it follows the
  // arriving waves, which also swallows what the shore sends back.
  const float rest=-groundMap.SampleLevel(groundState,uv,1).x;
  const float2 border=min(uv,1-uv);
  const float outer=1-smoothstep(.02,.05,min(border.x,border.y));
  const float open=max(smoothstep(flow.bed.y,1.7*flow.bed.y,rest),rest>0 ? outer : 0);
  if(open>0) {
    const float3 comes=Arriving(uv,min(rest,flow.bed.x))*(1-outer);
    const float hold=1-exp(-flow.step.x*7*open);
    filled=max(lerp(filled,comes.x-bed,hold),0);
    speed=lerp(speed,comes.yz,hold);
    // No wave pushes water into a rock.
    if(max(bed,right)>11) speed.x=0;
    if(max(bed,below)>11) speed.y=0;
  }
  if(bed>11) filled=0;
  // Ground above the water at rest soaks thin water up.
  if(bed>-.02) filled=max(filled-flow.step.x*flow.bed.w*(filled<.02 ? 3 : 1),0);
  if(filled<.0004) filled=0;
  const float wet=filled>Film ? 1 : was.w*exp(-flow.step.x/flow.wind.z);
  return float4(filled,speed,wet);
}
