// What the CPU and the graphics card must agree on about plants: the squares of ground they
// stand on, how many of them a place shows from a distance and how wide they are, and the noise
// that sorts a meadow into patches.
//
// The CPU sizes its work with this file (src/engine/scene/PlantLod.h), plant_place.hlsl decides
// plant by plant and mesh.hlsl colours the ground below. Keep to what HLSL and GLM share.
#ifndef PLANT_LOD
#define PLANT_LOD

static const float PlantTile=2.f;       // metres a side
static const uint PlantCells=8u;        // ground samples a side, less one
static const uint PlantSamples=81u;     // per tile
static const uint PlantGroup=64u;       // plants that one group places, and one instance draws
static const float PlantFlowerMost=11.f; // flowers a square metre can hold
static const float PlantHerbMost=13.f;   // broad-leaved plants

inline uint PlantHash(uint x)
{
  x=(x^(x>>16u))*0x7feb352du;
  x=(x^(x>>15u))*0x846ca68bu;
  return x^(x>>16u);
}
inline uint PlantHash2(int x,int y,uint seed)
{
  return PlantHash(uint(x)*0x9e3779b1u+PlantHash(uint(y)*0x85ebca77u+seed));
}
inline float PlantUnit(uint h) {return float(h>>8u)*(1.f/16777216.f);}

// Smooth noise from 0 to 1, one hill or dip per unit.
inline float PlantNoise(float2 p,uint seed)
{
  const float2 corner=floor(p);
  const float2 f=p-corner;
  const float sx=f.x*f.x*(3.f-2.f*f.x),sy=f.y*f.y*(3.f-2.f*f.y);
  const int x=int(corner.x),y=int(corner.y);
  const float a=PlantUnit(PlantHash2(x,y,seed)),b=PlantUnit(PlantHash2(x+1,y,seed));
  const float c=PlantUnit(PlantHash2(x,y+1,seed)),d=PlantUnit(PlantHash2(x+1,y+1,seed));
  return (a+(b-a)*sx)*(1.f-sy)+(c+(d-c)*sx)*sy;
}
inline float PlantRamp(float x) {
  const float t=clamp(x,0.f,1.f);
  return t*t*(3.f-2.f*t);
}

// The character of a place: how fresh its green is (0 old, 1 young), the share of dry stems and
// how tall everything grows.
inline float3 PlantMeadow(float2 p,uint seed)
{
  const float wide=PlantNoise(p/21.f,seed+11u),middle=PlantNoise(p/5.7f,seed+23u),fine=PlantNoise(p/1.3f,seed+37u);
  const float dry=PlantNoise(p/9.f,seed+53u);
  return float3(clamp(.5f+1.05f*(wide-.5f)+.62f*(middle-.5f)+.34f*(fine-.5f),0.f,1.f),
                PlantRamp((dry*.7f+fine*.3f-.42f)/.4f),
                .62f+.42f*wide+.34f*middle+.24f*fine);
}
// Flowers stand in drifts. The share of PlantFlowerMost at a place, and which kind.
inline float2 PlantDrift(float2 p,uint seed)
{
  const float wide=PlantNoise(p/7.3f,seed+71u),fine=PlantNoise(p/1.9f,seed+83u);
  return float2(PlantRamp((wide*.68f+fine*.32f-.47f)/.22f)+.045f,
                PlantNoise(p/11.f,seed+97u)*2.2f+PlantNoise(p/2.7f,seed+101u)*.8f);
}

// One frame's limits. There is no fixed number of plants: a view that has less time gets fewer
// but wider blades, and they end sooner.
struct PlantBudget {
  float pixel;   // metres a pixel covers one metre away
  float thin;    // metres, a blade near the camera
  float wide;    // pixels, the least width of a blade far away
  float cover;   // 1 just hides the ground
  float reach;   // metres, where the last blade stands
  float height;  // metres, of the usual blade
  float split;   // metres to where every plant is a tuft of three blades
};
// Short turf ends sooner, nobody sees it from far away.
inline float PlantReach(float reach,float height) {return reach*clamp(.45f+.55f*height/.34f,.6f,1.25f);}
// One look's share of the frame's limits.
inline PlantBudget PlantBudgetOf(float pixel,float wide,float cover,float reach,float split,float width,float height,float amount)
{
  PlantBudget b;
  b.pixel=pixel;
  b.thin=width;
  b.wide=wide;
  b.cover=cover*amount;
  b.reach=PlantReach(reach,height);
  b.height=height;
  b.split=split;
  return b;
}
// Farther away one plant opens into a tuft of three thin blades. Three times fewer plants hide the ground
// that way, and none of their blades gets as wide as a leaf.
inline float PlantSplit(float split,float away) {return PlantRamp((away/split-.55f)/.45f);}
inline float PlantWidth(PlantBudget b,float away) {return max(b.thin,b.wide*b.pixel*away)*(1.f+2.f*PlantSplit(b.split,away));}
// The ground below shows the colour of the whole meadow. Far blades take that colour more and more, need
// fewer of them, and sink into the ground where they end. So nobody sees a border.
inline float PlantMelt(float reach,float away) {return PlantRamp((away-.2f*reach)/(.38f*reach));}
inline float PlantSink(float reach,float away) {return PlantRamp((reach-away)/(.38f*reach));}
// Plants per square metre. "rise" is the tangent of the angle between the view and the ground:
// seen from the side, few blades hide the ground behind them.
inline float PlantAmount(PlantBudget b,float away,float rise)
{
  const float layers=min(6.2f,7.3f*max(rise,.06f)/b.height)*b.cover*(1.f-.45f*PlantMelt(b.reach,away));
  return layers/PlantWidth(b,away)*PlantSink(b.reach,away);
}
#endif
