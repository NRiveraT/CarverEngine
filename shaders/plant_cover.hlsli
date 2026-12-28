// What grows where, for the shaders that place plants, draw them and colour the ground below. One buffer
// of rows, written by src/engine/gpu/PlantCover.inl:
//   0  lands, first row of the looks, of the page table, of the pages
//   1  first page along x and z, pages along x and z
//   2  two rows per land: its plan in the world, then its look and seed
//      the looks, PlantLookRows each: struct PlantStyle below in the same order
//      the page table, two pages a row: number of the page + 1 and its height 0
//      the pages: 32 x 32 texels of half a metre, two storeys each
// Declare "cover" before including this file.
#ifndef PLANT_COVER
#define PLANT_COVER
#include "plant_lod.hlsli"
static const uint PlantLookRows=12u;
static const int PlantPageSide=32;
static const float PlantTexel=.5;

struct PlantLand {
  float2 origin,axis; // of its plan in the world
  uint look,seed;
};
PlantLand ReadPlantLand(uint land)
{
  PlantLand l;
  const float4 a=asfloat(cover[2u+2u*land]);
  const uint4 b=cover[3u+2u*land];
  l.origin=a.xy;
  l.axis=a.zw;
  l.look=b.x;
  l.seed=b.y;
  return l;
}
float2 PlantPlan(PlantLand l,float2 world) {const float2 p=world-l.origin; return float2(dot(p,l.axis),dot(p,float2(-l.axis.y,l.axis.x)));}
float2 PlantTurn(PlantLand l,float2 plan) {return plan.x*l.axis+plan.y*float2(-l.axis.y,l.axis.x);}

// The numbers of PlantLook in src/engine/scene/Plants.h.
struct PlantStyle {
  float3 old;    float height;  // grass late in the year. Metres
  float3 usual;  float dry;
  float3 young;  float flowers;
  float3 straw;  float amount;
  float3 soil;   float bare;
  float3 herb;   float herbs;
  float width,droop,sway,wild;
  float stalks,herbSize,flowerSize,litter;
  float4 flower[3];             // colour and shape
};
PlantStyle ReadPlantStyle(uint look)
{
  const uint at=cover[0].y+look*PlantLookRows;
  PlantStyle s;
  float4 r;
  r=asfloat(cover[at]);     s.old=r.rgb;   s.height=r.w;
  r=asfloat(cover[at+1u]);  s.usual=r.rgb; s.dry=r.w;
  r=asfloat(cover[at+2u]);  s.young=r.rgb; s.flowers=r.w;
  r=asfloat(cover[at+3u]);  s.straw=r.rgb; s.amount=r.w;
  r=asfloat(cover[at+4u]);  s.soil=r.rgb;  s.bare=r.w;
  r=asfloat(cover[at+5u]);  s.herb=r.rgb;  s.herbs=r.w;
  r=asfloat(cover[at+6u]);  s.width=r.x; s.droop=r.y; s.sway=r.z; s.wild=r.w;
  r=asfloat(cover[at+7u]);  s.stalks=r.x; s.herbSize=r.y; s.flowerSize=r.z; s.litter=r.w;
  s.flower[0]=asfloat(cover[at+8u]);
  s.flower[1]=asfloat(cover[at+9u]);
  s.flower[2]=asfloat(cover[at+10u]);
  return s;
}

// The plants at a point of the ground: x their share, y the land they belong to.
float2 PlantCoverAt(float3 p)
{
  const uint4 head=cover[0],pages=cover[1];
  if(head.x==0u) return 0;
  const float2 at=p.xz/PlantTexel-.5;
  const float2 corner=floor(at),f=at-corner;
  float share=0,most=0,land=0;
  // Where two lands meet, noise decides whose colours a spot has.
  const float ragged=PlantNoise(p.xz/.35,977u);
  [unroll] for(uint k=0u;k<4u;++k) {
    const int2 texel=int2(corner)+int2(k&1u,k>>1);
    const int2 page=(texel>>5)-asint(pages.xy);
    if(any(page<0) || any(page>=int2(pages.zw))) continue;
    const uint cell=uint(page.y)*pages.z+uint(page.x);
    const uint4 row=cover[head.z+(cell>>1)];
    const uint2 entry=(cell&1u)!=0u ? row.zw : row.xy;
    if(entry.x==0u) continue;
    const uint2 in0=uint2(texel&(PlantPageSide-1));
    const uint slot=in0.y*uint(PlantPageSide)+in0.x;
    const uint4 pair=cover[head.w+(entry.x-1u)*512u+(slot>>1)];
    const uint2 storeys=(slot&1u)!=0u ? pair.zw : pair.xy;
    const float2 w2=lerp(1-f,f,float2(k&1u,k>>1));
    const float w=w2.x*w2.y;
    float nearest=1.3;
    uint found=0u;
    [unroll] for(uint s=0u;s<2u;++s) {
      const uint v=s==0u ? storeys.x : storeys.y;
      const float away=abs(asfloat(entry.y)+float((v>>11)&0x3fffu)/32.-p.y);
      if((v>>25)!=0u && away<nearest) {nearest=away; found=v;}
    }
    if(found==0u) continue;
    const float here=float(found>>25)/127.;
    share+=w*here;
    const float claim=w*here*(k==0u || k==3u ? .5+ragged : 1.5-ragged);
    if(claim>most) {most=claim; land=float(found&2047u);}
  }
  return float2(share,land);
}
#endif
