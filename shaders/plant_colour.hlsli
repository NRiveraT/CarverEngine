// The colours of plants, for their leaves (plant.hlsl) and for the ground they stand on (mesh.hlsl).
// Colours are the share of light that a leaf sends back.
#ifndef PLANT_COLOUR
#define PLANT_COLOUR
#include "plant_cover.hlsli"
float3 PlantGreen(PlantStyle a,float tone)
{
  return tone<.5 ? lerp(a.old,a.usual,tone*2) : lerp(a.usual,a.young,tone*2-1);
}
// Light through a leaf is yellower than light off it, and about two thirds as strong.
float3 PlantThrough(float3 albedo) {return albedo*float3(.95,.88,.30);}

// What a meadow sends back as a whole, seen from too far away for single blades. "p" is a point of the
// land's plan, "tone" and "dry" are those of PlantMeadow there.
float3 MeadowColour(PlantStyle a,float2 p,uint seed)
{
  const float3 place=PlantMeadow(p,seed);
  float3 c=lerp(PlantGreen(a,place.x),a.straw,.62*place.y*a.dry);
  c=lerp(c,a.herb,.75*a.herbs/(a.herbs+3*a.amount+.01));
  if(a.flowers>0) {
    const float2 drift=PlantDrift(p,seed);
    c=lerp(c,a.flower[min(uint(drift.y),2u)].rgb,min(.02*drift.x*a.flowers*a.flowerSize*a.flowerSize,.05));
  }
  return c;
}
// From above one looks into the shade between the stems, at a flat angle one sees lit tips, and against
// the sun the light that comes through the leaves.
float3 MeadowSeen(float3 meadow,float3 n,float3 view,float3 sun)
{
  const float level=1-saturate(dot(n,view)),toward=saturate(dot(-view,sun));
  meadow*=lerp(.60,.98,level*level);
  return meadow+PlantThrough(meadow)*(1.1*toward*toward*toward*level);
}
// How much of the ground the plants hide. Sparse grass still closes it at a flat angle.
float MeadowClosed(PlantStyle a,float share,float level)
{
  return 1-exp(-share*(2.2*a.amount+1.1*a.herbs)*(1+3*level*level));
}
// Fallen leaves, one per cell and layer. x: brightness, or 0 where none lies, y: colour, z: height.
float3 LitterAt(float2 p,uint seed)
{
  float3 best=0;
  [unroll] for(uint k=0u;k<3u;++k) {
    const float2 q=(p+float2(.031,.047)*float(k))/(.062+.013*float(k));
    const float2 cell=floor(q);
    const uint h=PlantHash2(int(cell.x),int(cell.y),seed+811u+k);
    const float turn=PlantUnit(h)*6.2831853,s=sin(turn),c=cos(turn);
    const float2 d=q-cell-.5;
    const float2 e=float2(c*d.x+s*d.y,-s*d.x+c*d.y);
    const float width=.26*(1-1.6*e.x*e.x*1.9);
    if(abs(e.x)>.47 || abs(e.y)>max(width,0)) continue;
    const float rib=1-.35*exp(-abs(e.y)*40);
    best=float3((.55+.75*PlantUnit(PlantHash(h+1u)))*rib*(1-.5*abs(e.y)/max(width,.02)),PlantUnit(PlantHash(h+2u)),float(k+1u)/3.);
  }
  return best;
}
// The ground below plants. Near the camera it is the soil and litter between the stems. Far away it stands
// for all of them, with the lit tips and dark gaps of tufts until one pixel holds several.
// "pixel" is the size of a pixel on the ground, in metres. w: the share of the sky that reaches the ground.
float4 MeadowGround(PlantStyle a,PlantLand land,float share,float3 bare,float3 world,float3 n,float3 eye,float3 sun,float pixel)
{
  const float3 to=eye-world;
  const float away=length(to);
  const float3 view=to/max(away,1e-3);
  const float2 p=PlantPlan(land,world.xz);
  const float level=1-saturate(dot(n,view));
  const float tufts=(PlantNoise(p/.46,land.seed+131u)-.5)*(1-smoothstep(.2,.7,pixel/.46))
                   +(PlantNoise(p/.17,land.seed+137u)-.5)*(1-smoothstep(.2,.7,pixel/.17));
  const float closed=MeadowClosed(a,share,level);
  // Between the stems.
  const float crumbs=.72+.56*PlantNoise(p/.045,land.seed+141u)*(1-smoothstep(.01,.04,pixel))+.3*(tufts+.5);
  float3 soil=lerp(a.soil*crumbs,bare,a.bare);
  [branch] if(a.litter>0) {
    const float fine=1-smoothstep(.012,.05,pixel);
    const float3 average=a.straw*.52;
    const float3 leaf=LitterAt(p,land.seed);
    const float3 one=leaf.x*lerp(a.straw,a.straw*float3(1.2,.72,.5),leaf.y);
    soil=lerp(soil,lerp(average,leaf.x>0 ? one : a.soil*.7,fine),a.litter*saturate(share*2));
  }
  // Below closed grass lie the shaded feet of the blades more than soil.
  soil=lerp(soil,a.old*lerp(.55,.95,crumbs),.8*closed*(1-.8*a.litter)*saturate(a.amount));
  const float dim=lerp(1,.30,closed);
  const float3 meadow=MeadowSeen(MeadowColour(a,p,land.seed),n,view,sun)*(1+tufts*.6*closed);
  // Tall grass hides its ground from nearby already, short turf only from farther away.
  const float whole=smoothstep(2.5,13,away);
  return float4(lerp(soil*dim,lerp(soil*lerp(1,.7,closed),meadow,closed),whole),lerp(lerp(1,.4,closed),1,whole));
}
#endif
