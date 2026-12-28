// Plants that Carver grows by itself: what the placing shader hands to the drawing shaders, the
// wind they all share, the shape of a blade and the colours of a meadow.
#ifndef PLANT_HLSLI
#define PLANT_HLSLI
#include "plant_colour.hlsli" // needs "cover"

// One plant on the screen. 32 bytes, mirrored by plant::Record in src/engine/gpu/Plants.h.
struct PlantRecord {
  float3 root;
  uint size;    // length and half its width, metres, as half floats
  uint lean;    // how far growth, wind and a push bend it: radians along X and Z, half floats
  uint before;  // the same one frame earlier, for the motion image
  uint look;    // facing 6 bits, blend into the next shape 6, tone 8, kind 3, place of its look 9
  uint light;   // ground normal along X and Z, sun at the root and at the tip. 8 bits each
};
// The three flowers of a look are kinds 4 to 6.
static const uint PlantBlade=0u,PlantDry=1u,PlantStalk=2u,PlantBloom=4u,PlantHerb=7u;
static const uint PlantDaisy=0u,PlantButtercup=1u,PlantCornflower=2u; // PlantLook::Flower::Shape
bool IsBloom(uint kind) {return kind>=PlantBloom && kind<PlantHerb;}
// The lists a plant can be drawn from: one blade of 9 vertices, tufts of three with 15 and 9, whole flowers.
// Far flowers are a head only and share the last list of blades.
static const uint PlantNear=0u,PlantMiddle=1u,PlantFar=2u,PlantFlower=3u;

uint PackHalves(float2 v) {return f32tof16(v.x)|(f32tof16(v.y)<<16);}
float2 UnpackHalves(uint v) {return float2(f16tof32(v),f16tof32(v>>16));}
uint PackBytes(float4 v) {
  const uint4 b=uint4(saturate(v)*255.+.5);
  return b.x|(b.y<<8)|(b.z<<16)|(b.w<<24);
}
uint PackLook(float facing,float blend,float tone,uint kind,uint look) {
  return uint(saturate(facing)*63.+.5)|(uint(saturate(blend)*63.+.5)<<6)|(uint(saturate(tone)*255.+.5)<<12)|(kind<<20)|(look<<23);
}
float3 UnpackLook(uint v) {return float3(v&63u,(v>>6)&63u,(v>>12)&255u)/float3(63,63,255);}
uint KindOf(PlantRecord plant) {return (plant.look>>20)&7u;}
uint LookOf(PlantRecord plant) {return plant.look>>23;}
float4 UnpackBytes(uint v) {return float4(v&255u,(v>>8)&255u,(v>>16)&255u,v>>24)*(1./255.);}

// ---------------------------------------------------------------------------
// Wind. One field for everything that grows: metres per second at a place and a moment. Gusts
// are longer across the wind than along it and travel with it, large ones and small ones.
// "wind" is the mean along X and Z and the gustiness, "travel" the metres the gusts have come so far.
// ---------------------------------------------------------------------------
float2 WindAt(float2 p,float travel,float3 wind)
{
  const uint seed=1u;
  const float speed=length(wind.xy);
  if(speed<1e-3) return 0;
  const float2 along=wind.xy/speed,across=float2(-along.y,along.x);
  const float2 q=float2(dot(p,along),dot(p,across));
  const float broad=PlantNoise((q-float2(travel,0))/float2(15,27),seed+201u);
  const float middle=PlantNoise((q-float2(travel*1.13,0))/float2(4.6,8.3),seed+211u);
  const float small=PlantNoise((q-float2(travel*.84,0))/float2(1.4,1.9),seed+223u);
  const float swell=(broad*2-1)*1.35+(middle*2-1)*.62+(small*2-1)*.28;
  const float turn=(PlantNoise((q-float2(travel*.7,0))/float2(9,9),seed+229u)-.5)*wind.z*1.1;
  return speed*max(1+wind.z*swell,.08)*(along+across*turn);
}

// ---------------------------------------------------------------------------
// Shape. A stem is an arc that bends more towards its tip and keeps its length however far it
// bends, so blades never stretch. t runs from 0 at the root to 1 at the tip.
// ---------------------------------------------------------------------------
struct PlantArc {
  float3 up,along;
  float start,curve,length;
};
PlantArc ArcOf(float3 ground,float2 lean,float metres)
{
  PlantArc a;
  a.up=normalize(float3(0,1,0)+ground*.3);
  const float amount=length(lean);
  a.along=amount>1e-4 ? float3(lean.x,0,lean.y)/amount : float3(1,0,0);
  a.along=normalize(a.along-a.up*dot(a.along,a.up));
  a.start=.36*amount;
  a.curve=1.0*amount;
  a.length=metres;
  return a;
}
float3 ArcPoint(PlantArc a,float t)
{
  const float turn=.5*a.curve*t,angle=a.start+turn;
  const float chord=abs(turn)>1e-3 ? sin(turn)/turn : 1-turn*turn/6;
  return a.length*t*chord*(sin(angle)*a.along+cos(angle)*a.up);
}
float3 ArcTangent(PlantArc a,float t)
{
  const float angle=a.start+a.curve*t;
  return sin(angle)*a.along+cos(angle)*a.up;
}

struct PlantVertex {
  float3 world;
  float3 normal;   // of the leaf, rounded across it. Either side may face the camera
  float height;    // 0 at the root, 1 at the tip
  uint part;       // 0 leaf or stem, 1 petal, 2 heart of a flower
};

// Half the width of a blade at its five rows, as a share of the widest. A seed stalk is thin
// and carries its seeds near the top.
static const float BladeWidths[5]={.70,1.,.93,.66,0.};
static const float StalkWidths[5]={.34,.30,.27,.95,0.};
float RowWidth(uint kind,uint row) {return kind==PlantStalk ? StalkWidths[row] : BladeWidths[row];}

// "turnAt" is the distance from which every blade shows the camera its flat side: farther away
// a blade seen on edge would be thinner than a pixel and flicker. "pixel" is the size of a pixel one
// metre away: anything thinner than one breaks up into dots. "form0" is the shape of a flower.
PlantVertex PlantCorner(PlantRecord plant,uint form0,uint corner,uint list,float2 lean,float3 eye,float turnAt,float pixel)
{
  const float2 size=UnpackHalves(plant.size);
  const float3 look=UnpackLook(plant.look);
  const float4 light=UnpackBytes(plant.light);
  const uint kind=KindOf(plant);
  const float2 tilt=light.xy*2-1;
  const float3 ground=float3(tilt.x,sqrt(saturate(1-dot(tilt,tilt))),tilt.y);
  const PlantArc arc=ArcOf(ground,lean,size.x);
  const float away=distance(eye,plant.root);
  const float turn=look.x*6.2831853;
  const float blend=look.y;

  PlantVertex v;
  v.part=0;
  const bool flower=IsBloom(kind);
  if(kind==PlantHerb) {
    // Broad leaves around one root: every one an arc of five corners that rises, then hangs.
    v.height=0;
    v.world=plant.root;
    v.normal=ground;
    if(corner<5u || corner>=70u) return v;
    const uint leaf=(corner-5u)/5u,at=(corner-5u)%5u;
    const uint count=5u+uint(look.y*7.9);
    if(leaf>=count) return v;
    const float own=frac(float(leaf)*.618+look.x*7.3),inner=float(leaf)/float(count);
    const float angle=2.3999632*float(leaf)+turn+.5*own; // the golden angle, as leaves grow
    const float size0=size.x*lerp(1.05,.62,inner)*(.8+.35*own);
    const float rise=lerp(.35,1.05,inner)+.25*own;     // the young ones in the middle stand
    const float3 u=normalize(cross(arc.up,float3(.31,.17,.93))),w=cross(arc.up,u);
    const float3 out0=cos(angle)*u+sin(angle)*w,side=cross(arc.up,out0);
    const float along=at<2u ? .16 : at<4u ? .58 : 1.;
    const float over=at==4u ? 0. : (at<2u ? .09 : .25)*((at&1u)!=0u ? 1. : -1.);
    const float climb=along*rise-along*along*rise*.62;
    const float3 bent=float3(lean.x,0,lean.y)*along*along*.5;
    v.world=plant.root+size0*(out0*along+side*over+arc.up*(climb+(at>=2u && at<4u ? .05 : 0.))+bent);
    v.normal=normalize(arc.up*1.0-out0*(rise*(1-1.24*along))+side*over*1.6);
    v.height=.25+.75*along;
    return v;
  }
  if(list==PlantFar && flower) {
    // The head alone: a small diamond towards the camera, lower than wide, as seen from the side.
    const float3 tip=ArcPoint(arc,1),view=normalize(eye-plant.root-tip);
    const float3 right=normalize(cross(float3(0,1,0),view)+float3(1e-4,0,0)),up=cross(view,right);
    const float2 at=corner==0u || corner==3u ? float2(-1,0) : corner==1u ? float2(0,-1) : corner==5u ? float2(0,1) : float2(1,0);
    v.world=plant.root+tip+size.y*(right*at.x+up*(at.y*lerp(.55,1,saturate(view.y))));
    v.normal=normalize(float3(0,1,0)+.6*view);
    v.height=1;
    v.part=1;
    return v;
  }
  if(list==PlantFlower && corner>=5u) {
    // The head: up to thirteen petals of five corners around a heart.
    const float3 tip=ArcPoint(arc,1);
    const float3 axis=normalize(ArcTangent(arc,1)+float3(0,.55,0)+float3(cos(turn),0,sin(turn))*.35);
    const float3 u=normalize(cross(axis,float3(.31,.17,.93))),w=cross(axis,u);
    const float r=size.y;
    if(corner<70u) {
      const uint petal=(corner-5u)/5u,at=(corner-5u)%5u; // two corners at the heart, two outside, the tip
      const uint count=form0==PlantButtercup ? 5u : form0==PlantCornflower ? 8u : 13u;
      const float own=frac(float(petal)*.618+look.y);
      const float angle=6.2831853*(float(petal%count)+.35*look.y*own)/float(count)+turn;
      const float3 out0=cos(angle)*u+sin(angle)*w,side=cross(axis,out0);
      // Half the width at the heart and outside, how far out that is, and the tip.
      const float4 form=form0==PlantButtercup ? float4(.16,.47,.68,.98) : form0==PlantCornflower ? float4(.05,.21,.95,.76) : float4(.05,.15,.84,1.);
      const float lift=(form0==PlantButtercup ? .42 : form0==PlantCornflower ? .55 : .02)+.12*(own-.5);
      const float along=(at<2u ? .2 : at<4u ? form.z : form.w)*(.9+.1*own);
      const float over=at==4u ? 0. : (at&1u)!=0u ? (at<2u ? form.x : form.y) : -(at<2u ? form.x : form.y);
      v.world=plant.root+tip+r*(out0*along+side*over+axis*(lift*along*along));
      if(petal>=count) v.world=plant.root+tip;
      v.normal=normalize(axis*1.0-out0*lift*1.1+side*over*.5);
      v.part=1;
    } else {
      const uint k=corner-70u;
      const float angle=6.2831853*float(k)/6.;
      const float3 rim=k<6u ? cos(angle)*u+sin(angle)*w : float3(0,0,0);
      const float size0=form0==PlantDaisy ? .30 : .20;
      v.world=plant.root+tip+r*(rim*size0+axis*(k<6u ? .07 : .20));
      v.normal=normalize(axis+rim*.7);
      v.part=2;
    }
    v.height=1;
    return v;
  }

  // A blade, a tuft of three, or the stem of a flower. Which row, which edge and which of the three?
  const bool tuft=list==PlantMiddle || list==PlantFar;
  uint row,spike=1u;
  float edge;
  if(list==PlantNear) {
    row=corner>=8u ? 4u : corner>>1;
    edge=corner>=8u ? 0. : (corner&1u)!=0u ? 1. : -1.;
  } else {
    const uint each=list==PlantFar ? 3u : 5u,within=tuft ? corner%each : corner;
    if(tuft) spike=corner/each;
    row=within+1u>=each ? 4u : (within>>1)*2u;
    edge=row==4u ? 0. : (within&1u)!=0u ? 1. : -1.;
  }
  const float t=float(row)*.25;
  float width=flower ? .09 : RowWidth(kind,row);
  float3 foot=plant.root;
  PlantArc bent=arc;
  if(tuft) {
    // Nearby the three are one blade. Farther away they step apart, each with its own lean and length.
    const float open=PlantSplit(.7*turnAt,away);
    width/=1+2*open;
    if(kind!=PlantStalk) {
      const float own=frac(look.x*7.31+float(spike)*.618);
      const float2 out0=float2(cos(turn+2.3999632*float(spike)),sin(turn+2.3999632*float(spike)));
      if(spike!=1u) {
        const float2 step0=out0*min(open*size.y*(2.+2.4*own),.4*size.x);
        foot+=float3(step0.x,-dot(ground.xz,step0)/max(ground.y,.4),step0.y);
      }
      bent=ArcOf(ground,lean+out0*(.22*open),size.x*lerp(1,lerp(.7,1.15,own),open));
    }
  }
  float3 middle=ArcPoint(bent,t);
  if(list==PlantNear && (row&1u)!=0u) {
    // Rows between those of the next shape slide onto its edges before it takes over.
    const float other=.5*(RowWidth(kind,row-1u)+RowWidth(kind,row+1u));
    middle=lerp(middle,.5*(ArcPoint(arc,t-.25)+ArcPoint(arc,t+.25)),blend);
    width=lerp(width,other,blend);
  }
  if(tuft && row<4u) {
    // The last shape is a straight spike with the area of the blade.
    const float straight=list==PlantFar ? 1. : blend;
    if(row==0u) width*=lerp(1,1.8,straight);
    else {
      middle=lerp(middle,.5*ArcPoint(bent,1),straight);
      width*=lerp(1,.69,straight);
    }
  }

  const float3 tangent=ArcTangent(bent,t);
  // A blade gives way over its flat side. The farther it bends, the more it faces the bend.
  float3 face=float3(cos(turn),0,sin(turn));
  const float along=dot(face,arc.along);
  face=normalize(lerp(face,arc.along*(along<0 ? -1. : 1.),saturate(length(lean)*.8)));
  float3 side=cross(float3(0,1,0),face);
  side=normalize(side-tangent*dot(side,tangent)+float3(1e-5,0,0));
  float3 normal=cross(side,tangent);
  const float3 at=foot+middle;
  const float3 view=normalize(eye-at);
  // Never thinner than half its width on the screen, and flat towards the camera far away.
  float3 flat0=cross(tangent,view);
  const float flatness=length(flat0);
  if(flatness>.05) {
    flat0/=flatness;
    if(dot(flat0,side)<0) flat0=-flat0;
    const float seen=abs(dot(normal,view));
    side=normalize(lerp(side,flat0,max(saturate(away/turnAt-.15),.75*pow(1-seen,3))));
  }
  const float least=row<4u && (row>0u || list==PlantFar) ? .45*pixel*away : 0.;
  v.world=at+side*(edge*max(width*size.y,least));
  v.normal=normalize(normal+side*(edge*.55));
  v.height=t;
  return v;
}
#endif
