// Puts plants on the squares of ground the camera sees. One group takes up to 64 plants of one tile.
//
// Where a plant stands and what it is like follow from its tile and its number alone, so nothing moves
// when the camera does. The number is also its rank: with distance the higher ones shrink away and those
// that stay get wider, plant by plant and never a tile at once.
#include "common.hlsli"
#include "depth_pyramid.hlsli"
[[vk::binding(6,0)]] StructuredBuffer<uint4> cover : register(t6,space0);
#include "plant.hlsli"
#include "plant_push.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2DArray<float> sunMap : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState sunSampler : register(s0,space0);
[[vk::binding(1,0)]] StructuredBuffer<uint4> jobs : register(t1,space0);    // tile, first plant, count, list | 256 flowers | 512 herbs
[[vk::binding(2,0)]] StructuredBuffer<uint4> tiles : register(t2,space0);   // place in the plan of its land x 16, z 16, land, lowest ground, range
[[vk::binding(3,0)]] StructuredBuffer<uint2> ground : register(t3,space0);  // height 16, share 8, growth 8 | normal x 8, z 8, wet 8
[[vk::binding(4,0)]] StructuredBuffer<float> pyramid : register(t4,space0);
[[vk::binding(5,0)]] StructuredBuffer<uint4> pushed : register(t5,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<PlantRecord> plants : register(u0,space1);
[[vk::binding(1,1)]] RWStructuredBuffer<uint> counts : register(u1,space1);
// Mirrors plant::Place in src/engine/gpu/Plants.h.
[[vk::binding(0,2)]] cbuffer Place : register(b0,space2) {
  float4x4 viewProj;
  float4 eye;      // xyz, w seconds
  float4 wind;     // metres per second along X and Z, gustiness, seconds one frame earlier
  float4 budget;   // PlantBudgetOf: pixel, wide, cover, reach
  float4 travel;   // metres the gusts have come, one frame earlier, metres to the last herb
  float4 shapes;   // metres to the second shape, to the third, wind reach, sun taps
  float4 push;     // window corner in cells, metres a cell, on
  uint4 regions;   // first record of each list
  uint4 view;      // pixels, depth pyramid on
};
[[vk::binding(1,2)]] cbuffer Frame : register(b1,space2) { FrameUniforms frame; };
#include "sun_maps.hlsli"

groupshared uint live[2];
groupshared uint first;
groupshared uint open;

struct Square {int2 at; uint land; float low,range;};
Square ReadSquare(uint tile)
{
  const uint4 v=tiles[tile];
  Square s;
  s.at=int2(int(v.x<<16)>>16,int(v.x)>>16);
  s.land=v.y;
  s.low=asfloat(v.z);
  s.range=asfloat(v.w);
  return s;
}

struct Spot {float height,share,growth,wet; float3 normal;};
Spot GroundAt(uint tile,Square square,float2 at) // in samples, 0 to 8
{
  const uint2 c=min(uint2(at),PlantCells-1u);
  const float2 f=saturate(at-float2(c));
  const uint start=tile*PlantSamples+c.y*(PlantCells+1u)+c.x;
  const uint2 s0=ground[start],s1=ground[start+1u],s2=ground[start+PlantCells+1u],s3=ground[start+PlantCells+2u];
  const float4 w=float4((1-f.x)*(1-f.y),f.x*(1-f.y),(1-f.x)*f.y,f.x*f.y);
  const uint4 a=uint4(s0.x,s1.x,s2.x,s3.x),b=uint4(s0.y,s1.y,s2.y,s3.y);
  Spot s;
  s.height=square.low+square.range*dot(w,float4(a&0xffffu))/65535.;
  s.share=dot(w,float4((a>>16)&255u))/255.;
  s.growth=dot(w,float4(a>>24))*(1.5/255.);
  s.wet=dot(w,float4((b>>16)&255u))/255.;
  const float x=dot(w,float4(b&255u))/127.5-1,z=dot(w,float4((b>>8)&255u))/127.5-1;
  s.normal=normalize(float3(x,sqrt(saturate(1-x*x-z*z)),z));
  return s;
}

// How far whatever walks here bends a plant, radians along X and Z, now and one frame earlier.
float4 PushAt(float3 p)
{
  [branch] if(push.w<=0) return 0;
  const float2 at=p.xz/push.z-.5;
  const int2 c=int2(floor(at)),corner=int2(push.xy);
  if(any(c<corner+1) || any(c>=corner+int(PushSide)-2)) return 0;
  const float2 f=at-c;
  float4 sum=0;
  [unroll] for(uint k=0;k<4;++k) {
    const int2 o=int2(k&1,k>>1);
    const PushCell cell=ReadPush(pushed[PushSlot(c+o)]);
    // Someone on a bridge does not bend the grass below.
    if(abs(cell.height-p.y)>1) continue;
    const float2 w=lerp(1-f,f,float2(o));
    sum+=w.x*w.y*float4(cell.bend,cell.bend-cell.speed*(eye.w-wind.w));
  }
  return sum;
}

bool Grow(uint4 job,uint lane,out PlantRecord plant)
{
  plant=(PlantRecord)0;
  const uint tile=job.x,number=job.y+lane;
  const uint list=job.w&255u;
  const bool flower=(job.w&256u)!=0u,herb=(job.w&512u)!=0u;
  const Square square=ReadSquare(tile);
  const PlantLand land=ReadPlantLand(square.land);
  const PlantStyle style=ReadPlantStyle(land.look);
  const uint seed=land.seed;
  const float2 corner=float2(square.at)*PlantTile; // in the plan of the land, like every place below but the root
  const uint own=PlantHash2(square.at.x,square.at.y,seed+(flower ? 977u : herb ? 1481u : 0u));
  uint h=PlantHash(own+number*0x9e3779b1u);
  const float4 r=float4(PlantUnit(h),PlantUnit(PlantHash(h+1u)),PlantUnit(PlantHash(h+2u)),PlantUnit(PlantHash(h+3u)));

  // Any first few of this sequence (Roberts' R2) cover the tile evenly.
  float2 u=frac(float2(own&0xffffu,own>>16)/65536.+float(number)*float2(.7548776662,.5698402910));
  u=saturate(u+(r.xy-.5)*.03);
  const float2 plain=u*PlantTile;
  float2 at=plain;

  // Grass grows in tufts: a blade leans away from the nearest one's centre, and near it.
  const float tuft=.38;
  const float2 q=(corner+plain)/tuft;
  float nearest=1e9;
  float2 centre=0;
  uint clump=0;
  [unroll] for(int y=-1;y<=1;++y) [unroll] for(int x=-1;x<=1;++x) {
    const int2 c=int2(floor(q))+int2(x,y);
    const uint k=PlantHash2(c.x,c.y,seed+5u);
    const float2 to=float2(c)+.12+.76*float2(k&0xffffu,k>>16)/65535.;
    const float d=dot(to-q,to-q);
    if(d<nearest) {nearest=d; centre=to*tuft-corner; clump=k;}
  }
  if(!flower && !herb) {
    const float2 pulled=lerp(plain,centre,.42*r.z*saturate(style.wild*2));
    if(all(pulled>=0) && all(pulled<=PlantTile)) at=pulled;
  }
  const float2 outward=PlantTurn(land,(plain-centre)/tuft);

  const Spot spot=GroundAt(tile,square,at*(float(PlantCells)/PlantTile));
  const float2 plan=corner+at,flat0=land.origin+PlantTurn(land,plan);
  const float3 root=float3(flat0.x,spot.height,flat0.y);
  const float3 to=eye.xyz-root;
  const float away=length(to);
  const PlantBudget b=PlantBudgetOf(budget.x,budget.y,budget.z,budget.w,.7*shapes.y,style.width,style.height,style.amount);
  if(away>=b.reach) return false;
  const float slope=dot(spot.normal,to)/away;

  // Where only some of the ground is theirs they stand in bunches, not one by one.
  const float share=saturate((spot.share*1.6-PlantNoise(plan/.42,seed+91u))/.35);
  if(share<=0) return false;
  const float3 meadow=PlantMeadow(plan,seed);
  const float tuftSize=PlantUnit(PlantHash(clump+3u));
  // From a lawn, where every blade is alike, to bunches of very different height.
  const float even=1-saturate(style.wild*2),rough=saturate(style.wild*2-1);
  const float tall=style.height*lerp(meadow.z,1,even)*spot.growth;

  uint kind;
  float metres,half0,tone;
  if(herb) {
    const float patches=PlantRamp((PlantNoise(plan/2.6,seed+67u)*.7+PlantNoise(plan/.7,seed+69u)*.3-.62+.55*min(style.herbs,1.1))/.22);
    if(r.x>=patches*share*style.herbs) return false;
    // Every one shrinks at its own distance.
    const float ends=travel.z*lerp(.5,1,r.y);
    const float size0=PlantRamp((ends-away)/(.3*ends));
    if(size0<=.01) return false;
    kind=PlantHerb;
    metres=style.herbSize*lerp(.65,1.35,r.w)*size0*min(spot.growth,1.2);
    half0=metres;
    tone=saturate(.5+.7*(meadow.x-.5)+.5*(r.z-.5));
  } else if(flower) {
    const float2 drift=PlantDrift(plan,seed);
    // A head never gets smaller than about a pixel and a half. Fewer of them keep the same colour.
    const float real=lerp(.015,.025,r.w)*style.flowerSize;
    half0=max(real,.75*max(b.wide,1.)*b.pixel*away);
    const float chance=drift.x*style.flowers*share*(real*real)/(half0*half0);
    if(r.x>=chance) return false;
    const float edge=saturate((chance-r.x)/(.35*chance+1e-4))*PlantSink(b.reach,away);
    if(edge<.003) return false;
    half0*=sqrt(edge);
    kind=PlantBloom+min(uint(drift.y+(r.z-.5)*.35),2u);
    metres=max(tall*(.98+.42*r.y),.045+1.2*real);
    tone=r.w;
  } else {
    const float rise=slope/sqrt(max(1-slope*slope,1e-4));
    // Thin here, thick there: an even lawn looks like a carpet.
    const float thick=lerp(.5+.5*PlantRamp((PlantNoise(plan/1.7,seed+61u)-.18)/.42),1,even);
    // Bunches with bare ground between them.
    const float bunch=lerp(1,PlantRamp((tuftSize*1.25+.35-length(plain-centre)/tuft*1.5)/.4),rough*saturate(1.5-style.amount));
    const float wanted=PlantAmount(b,away,rise)*PlantTile*PlantTile*share*thick*(1+.12*spot.wet);
    const float stay=PlantRamp((wanted-float(number))/(.25*wanted+.75))*bunch;
    if(stay<.02) return false;
    const float dry=style.dry*(1-.7*spot.wet);
    kind=r.y<style.stalks ? PlantStalk : r.y<style.stalks+.44*dry*(.25+1.4*meadow.y) ? PlantDry : PlantBlade;
    metres=tall*lerp(lerp(.55,1.32,tuftSize),1,even)*lerp(1,.6+.8*tuftSize,rough)*lerp(.58+.62*r.x,.88+.2*r.x,even);
    if(kind==PlantStalk) metres*=1.42;
    if(kind==PlantDry) metres*=.86;
    metres*=lerp(.35,1,stay)*saturate(stay*5)*lerp(.3,1,PlantSink(b.reach,away));
    half0=.5*PlantWidth(b,away)*(.72+.56*r.w)*lerp(.4,1,stay)*saturate(stay*8);
    half0*=saturate(.35+1.3*metres/style.height); // a short blade is a thin one
    if(kind==PlantStalk) half0*=lerp(.62,1,saturate(away/12.));
    // Far blades melt into the ground, which knows no single stems.
    const float single=list==PlantFar ? 1-.8*PlantMelt(b.reach,away) : 1;
    tone=saturate(meadow.x+.12*spot.wet+(.55*(tuftSize-.5)+.34*(r.w-.5))*single*lerp(1,.45,even));
  }

  // In the view?
  const float4 clip=mul(viewProj,float4(root+float3(0,metres*.5,0),1));
  const float2 room=metres*.75*float2(length(viewProj[0].xyz),length(viewProj[1].xyz));
  if(clip.w<-metres || any(abs(clip.xy)>clip.w+room)) return false;

  // Its own lean, the wind and whatever walks through.
  const float around=6.2831853*r.z;
  float2 lean=(outward*.62+float2(cos(around),sin(around))*(.10+.24*r.y))*style.droop+spot.normal.xz*.22;
  if(flower || kind==PlantStalk) lean*=.45;
  if(herb) lean=0;
  const float4 push2=PushAt(root);
  const float soft=(flower ? .10 : herb ? .06 : .135)*style.sway*sqrt(style.height/.34)*(.72+.56*r.x)*sqrt(saturate(metres/(style.height*.8))*.7+.3);
  const float late=.35*r.w;
  const float quick=6.5+3.5*r.y,phase=around*7;
  const float2 across=normalize(float2(-wind.y,wind.x)+1e-5);
  const float late1=late*(1.6*length(wind.xy)+.6);
  const float2 wind0=WindAt(root.xz,travel.x-late1,wind.xyz),wind1=WindAt(root.xz,travel.y-late1,wind.xyz);
  const float2 sway0=wind0*soft+(across*sin(eye.w*quick+phase)+wind0*.2*sin(eye.w*quick*.73+phase*1.7))*length(wind0)*soft*.16;
  const float2 sway1=wind1*soft+(across*sin(wind.w*quick+phase)+wind1*.2*sin(wind.w*quick*.73+phase*1.7))*length(wind1)*soft*.16;
  // Bent blades show their paler side, so a gust runs over the meadow as a band of light.
  if(!flower && !herb) tone=saturate(tone+clamp(length(wind0)/max(length(wind.xy),.01)-1,-1,1)*lerp(.10,.26,PlantMelt(b.reach,away)));
  float2 now=lean*(1-.6*saturate(length(push2.xy)))+sway0*(1-.7*saturate(length(push2.xy)))+push2.xy;
  float2 before=lean*(1-.6*saturate(length(push2.zw)))+sway1*(1-.7*saturate(length(push2.zw)))+push2.zw;
  now*=min(1,1.42/max(length(now),1e-4));
  before*=min(1,1.42/max(length(before),1e-4));

  // The sun, at the root and near the tip. The stems of the meadow itself are not in the sun's
  // maps, the drawing shader darkens them by their depth below the tips.
  float2 sun=1;
  [branch] if(frame.shadow.x>.5 && frame.sunDir.w>0) {
    const float2 noise=float2(r.y,r.z);
    const int taps=int(shapes.w);
    sun.y=SunShadow(FrameSun(),SunSurface(root+float3(0,metres*.85,0),spot.normal,spot.normal),noise,taps).lit;
    sun.x=sun.y;
    [branch] if(away<b.reach*.35 && !herb) sun.x=SunShadow(FrameSun(),SunSurface(root+float3(0,.04,0),spot.normal,spot.normal),noise,taps).lit;
  }

  float blend=0;
  if(herb) blend=r.x;
  else if(list==PlantNear) blend=saturate((away-.62*shapes.x)/(.36*shapes.x));
  else if(list==PlantMiddle) blend=saturate((away-.62*shapes.y)/(.36*shapes.y));
  else if(flower) blend=r.x;
  else blend=meadow.y; // a far blade has no next shape and carries the share of dry stems instead
  plant.root=root-spot.normal*.015;
  plant.size=PackHalves(float2(metres+.015,half0));
  plant.lean=PackHalves(now);
  plant.before=PackHalves(before);
  plant.look=PackLook(r.w*.5+.5*r.x,blend,tone,kind,land.look);
  plant.light=PackBytes(float4(spot.normal.xz*.5+.5,sun));
  return true;
}

[numthreads(64,1,1)]
void CSMain(uint3 group:SV_GroupID,uint lane:SV_GroupIndex)
{
  const uint4 job=jobs[group.x];
  if(lane==0) {
    live[0]=0;
    live[1]=0;
    first=0;
    // One question to the depth of rock and buildings answers for the whole tile.
    bool hidden=false;
    if(view.z!=0u) {
      const Square t=ReadSquare(job.x);
      const PlantLand land=ReadPlantLand(t.land);
      const float over=ReadPlantStyle(land.look).height*2.6+.1;
      const float2 middle=land.origin+PlantTurn(land,(float2(t.at)+.5)*PlantTile);
      const float half0=.5*PlantTile*(abs(land.axis.x)+abs(land.axis.y))+.05;
      const BoxView box=SeeBox(viewProj,float3(middle.x-half0,t.low-.05,middle.y-half0),float3(middle.x+half0,t.low+t.range+over,middle.y+half0));
      hidden=box.outside || (box.whole && BehindDepth(pyramid,view.xy,box));
    }
    open=hidden ? 0u : 1u;
  }
  GroupMemoryBarrierWithGroupSync();
  PlantRecord plant=(PlantRecord)0;
  bool alive=false;
  if(open!=0u && lane<job.z) alive=Grow(job,lane,plant);
  if(alive) InterlockedOr(live[lane>>5],1u<<(lane&31u));
  GroupMemoryBarrierWithGroupSync();
  const uint list=job.w&255u;
  if(lane==0) {
    const uint count=countbits(live[0])+countbits(live[1]);
    uint unused;
    if(open!=0u) InterlockedAdd(counts[4],job.z,unused); // asked about on tiles that show
    if(count!=0u) {
      InterlockedAdd(counts[list],count,first);
      if((job.w&256u)!=0u) InterlockedAdd(counts[5],count,unused);
    }
  }
  GroupMemoryBarrierWithGroupSync();
  if(alive) {
    const uint before=lane<32u ? countbits(live[0]&((1u<<lane)-1u)) : countbits(live[0])+countbits(live[1]&((1u<<(lane-32u))-1u));
    plants[regions[list]+first+before]=plant;
  }
}
