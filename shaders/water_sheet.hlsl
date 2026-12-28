// The surface that shallow water has now, ready for the grid and for shading.
// x: height over the water at rest, y: depth of the water, zw: slope along x and
// z. Beside the water the surface goes on into the ground, so the shore is where
// the two cross and not a stair of cells.
#include "water_flow.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> state : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState stateSampler : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float2> groundMap : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState groundState : register(s1,space2);
[[vk::binding(0,3)]] cbuffer Step : register(b0,space3) {WaterStep flow;};
static const int Side=int(round(1/flow.window.w));

float Bed(int2 p) {return groundMap.Load(int3(clamp(p,0,Side-1),0)).x;}
float2 Column(int2 p) { // height of the surface, depth
  p=clamp(p,0,Side-1);
  float h=state.Load(int3(p,0)).x;
  const float2 g=groundMap.Load(int3(p,0));
  // On steep ground a cell holds a lot of slope, and a film on it is no surface.
  if(h<.2 && h>0 && h<Film+.05*(abs(Bed(p+int2(1,0))-Bed(p-int2(1,0)))+abs(Bed(p+int2(0,1))-Bed(p-int2(0,1))))) h=0;
  return float2((g.y>.5 ? 12 : max(g.x,-flow.bed.x))+h,h);
}
float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const int2 p=int2(pos.xy);
  const float2 m=Column(p);
  // Around the shore: the mean height of the water, and how thick it is, where dry
  // ground counts as less than nothing by its height over the water. The line of thickness 0 through
  // these means is smooth.
  float sum=0,total=0,thick=0,whole=0;
  bool edge=false;
  float2 near[25];
  [unroll] for(int y=-2;y<=2;++y) [unroll] for(int x=-2;x<=2;++x) {
    const float2 c=Column(p+int2(x,y));
    const float w=exp(-.45*(x*x+y*y));
    near[5*(y+2)+x+2]=c;
    if(c.y>Film) {
      sum+=w*c.x;
      total+=w;
    } else edge=true;
  }
  const float2 g=groundMap.Load(int3(p,0));
  const float level=total>0 ? sum/total : min(g.x-.3,0);
  [unroll] for(int k=0;k<25;++k) {
    const int2 q=int2(k%5,k/5)-2;
    const float w=exp(-.45*(q.x*q.x+q.y*q.y));
    thick+=w*(near[k].y>Film ? min(near[k].y,.07) : clamp(level-near[k].x,-.07,-.006));
    whole+=w;
  }
  thick/=whole;
  if(m.y>Film) {
    const float2 l=Column(p-int2(1,0)),r=Column(p+int2(1,0)),u=Column(p-int2(0,1)),d=Column(p+int2(0,1));
    const float4 e=float4(l.y>Film ? l.x : m.x,r.y>Film ? r.x : m.x,u.y>Film ? u.x : m.x,d.y>Film ? d.x : m.x);
    const float cell=flow.window.z*flow.window.w;
    // One cell is too rough for the light.
    const float2 slope=float2(e.y-e.x,e.w-e.z)/(2*cell);
    const float height=lerp(m.x,.25*(e.x+e.y+e.z+e.w),.35);
    if(!edge || g.y>.5) return float4(height,m.y,slope);
    const float thin=1-smoothstep(.04,.09,m.y);
    return float4(lerp(height,g.x+thick,thin),lerp(m.y,max(thick,0),thin),slope);
  }
  if(g.y>.5) return float4(total>0 ? level : 0,0,0,0);
  return float4(total>0 ? min(level,g.x+thick) : level,max(thick,0),0,0);
}
