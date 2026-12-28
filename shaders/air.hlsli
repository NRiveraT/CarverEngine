// The air from the ground to the edge of space: what it scatters, what it swallows, and how the tables
// about it are laid out. The CPU fills the tables (src/engine/scene/Atmosphere.cpp) and lights everything
// that is baked with them, air.hlsl draws sky and haze with them. Both use the functions below.
//
// Hillaire 2020, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique", after
// github.com/sebh/UnrealEngineSkyAtmosphere (MIT, THIRD_PARTY_NOTICES.md). Amounts of thin air and ozone
// from Bruneton and Neyret 2008.
//
// Kilometres, heights above the sea. Differences of squares of the Earth's radius would lose every metre
// in 32 bits, so they are written as h*(2R+h). Keep to what HLSL and GLM share.
#ifndef AIR_SHARED
#define AIR_SHARED

static const float AirEarth=6360.f;   // radius
static const float AirHeight=100.f;   // thickness of the atmosphere
static const float AirPi=3.14159265f;

struct AirShape {
  float4 scatter;  // haze: scattered per km at its base, 1 / its scale height
  float4 extinct;  // haze: scattered and swallowed per km at its base, height of the base
  float4 land;     // colour of the land beyond the level, its height
};
struct AirPoint {
  float3 thin,haze,lost;  // scattered by molecules and by haze, and all that leaves the ray, per km
};

inline AirPoint AirAt(float h,AirShape a)
{
  const float molecules=exp(-max(h,-1.f)/8.f);
  // Three scale heights below its base the haze stops getting thicker.
  const float dust=exp(-clamp((h-a.extinct.w)*a.scatter.w,-3.f,60.f));
  const float ozone=max(0.f,1.f-abs(h-25.f)/15.f);
  AirPoint p;
  p.thin=float3(5.802e-3f,13.558e-3f,33.1e-3f)*molecules;
  p.haze=float3(a.scatter.x,a.scatter.y,a.scatter.z)*dust;
  p.lost=p.thin+float3(a.extinct.x,a.extinct.y,a.extinct.z)*dust+float3(.650e-3f,1.881e-3f,.085e-3f)*ozone;
  return p;
}

// Phase functions, over the whole sphere they add up to one.
inline float AirThinPhase(float cosine) {return 3.f/(16.f*AirPi)*(1.f+cosine*cosine);}
// Cornette and Shanks 1992. Haze throws most light forwards, so the air glows around the sun.
inline float AirHazePhase(float cosine)
{
  const float g=.78f;
  const float d=max(1.f+g*g-2.f*g*cosine,1e-4f);
  return 3.f/(8.f*AirPi)*(1.f-g*g)*(1.f+cosine*cosine)/((2.f+g*g)*d*sqrt(d));
}

// A ray leaves the point at height h with the cosine mu to the zenith. Its height after t km.
inline float AirHeightAt(float h,float mu,float t)
{
  const float n=t*(t+2.f*(AirEarth+h)*mu)+h*(2.f*AirEarth+h);
  return n/(sqrt(max(AirEarth*AirEarth+n,0.f))+AirEarth);
}
// Distance to the sphere at height "up" from inside it.
inline float AirWayUp(float h,float mu,float up)
{
  const float b=(AirEarth+h)*mu;
  const float c=(h-up)*(2.f*AirEarth+h+up);
  return max(0.f,-b+sqrt(max(b*b-c,0.f)));
}
// Distance to the land at height "low", or -1 where the ray misses it.
inline float AirWayDown(float h,float mu,float low)
{
  const float b=(AirEarth+h)*mu;
  const float c=(h-low)*(2.f*AirEarth+h+low);
  const float d=b*b-c;
  if(b>=0.f || d<0.f) return -1.f;
  return max(0.f,-b-sqrt(d));
}
// Cosine to the zenith of the line where land and sky meet.
inline float AirHorizon(float h,float low)
{
  const float up=max(h-low,0.f);
  return -sqrt(up*(2.f*(AirEarth+low)+up))/(AirEarth+low+up);
}

// Table 1: what is left of light that comes in from space, by height and by the cosine to the zenith.
// Bruneton and Neyret 2008: even steps in the distance to the edge, so the horizon keeps its detail.
static const int AirThroughWide=256;
static const int AirThroughHigh=64;
inline float2 AirThroughPlace(float h,float mu,float low)
{
  const float base=AirEarth+low;
  const float up=max(h-low,0.f),room=AirHeight-low;
  const float most=sqrt(room*(2.f*base+room)),rho=sqrt(up*(2.f*base+up));
  const float d=AirWayUp(h,mu,AirHeight),nearest=AirHeight-h,farthest=rho+most;
  const float u=clamp((d-nearest)/max(farthest-nearest,1e-6f),0.f,1.f),v=clamp(rho/most,0.f,1.f);
  return float2(.5f+u*float(AirThroughWide-1),.5f+v*float(AirThroughHigh-1));
}
// Table 2: light that was scattered twice and more, for a sun of strength one. By the height of the sun
// and by the height above the land.
static const int AirManySide=32;
inline float2 AirManyPlace(float h,float muSun,float low)
{
  const float u=clamp(.5f+.5f*muSun,0.f,1.f),v=clamp((h-low)/(AirHeight-low),0.f,1.f);
  return float2(.5f+u*float(AirManySide-1),.5f+v*float(AirManySide-1));
}

// The picture of the sky: the angle to the sun's side from left to right, the height from the zenith to
// the ground from top to bottom. Texels crowd at the horizon, where the colours change fastest.
static const int AirSkyWide=192;
static const int AirSkyHigh=108;
inline float2 AirSkyPlace(float mu,float side,float horizon) // side: cosine between the ray and the sun, seen from above
{
  const float down=acos(clamp(horizon,-1.f,1.f)),angle=acos(clamp(mu,-1.f,1.f));
  float v;
  if(angle<down) v=.5f*(1.f-sqrt(max(1.f-angle/down,0.f)));
  else v=.5f+.5f*sqrt(clamp((angle-down)/(AirPi-down),0.f,1.f));
  const float u=sqrt(clamp(.5f-.5f*side,0.f,1.f));
  return float2(.5f+u*float(AirSkyWide-1),.5f+v*float(AirSkyHigh-1));
}
inline float2 AirSkyRay(float2 texel,float horizon) // mu, side of the middle of a texel
{
  const float down=acos(clamp(horizon,-1.f,1.f));
  const float u=clamp((texel.x-.5f)/float(AirSkyWide-1),0.f,1.f),v=clamp((texel.y-.5f)/float(AirSkyHigh-1),0.f,1.f);
  float angle;
  if(v<.5f) angle=down*(1.f-(1.f-2.f*v)*(1.f-2.f*v));
  else angle=down+(AirPi-down)*(2.f*v-1.f)*(2.f*v-1.f);
  return float2(cos(angle),1.f-2.f*u*u);
}

// Light of the sky for every direction of a surface, on an octahedron unfolded to a square.
static const int AirLightSide=16;
inline float2 AirFold(float3 n)
{
  const float s=1.f/max(abs(n.x)+abs(n.y)+abs(n.z),1e-6f);
  float x=n.x*s,z=n.z*s;
  if(n.y<0.f) {
    const float a=(1.f-abs(z))*(x<0.f ? -1.f : 1.f),b=(1.f-abs(x))*(z<0.f ? -1.f : 1.f);
    x=a; z=b;
  }
  return float2(.5f+.5f*x,.5f+.5f*z);
}
inline float3 AirUnfold(float2 at)
{
  float x=2.f*at.x-1.f,z=2.f*at.y-1.f;
  const float y=1.f-abs(x)-abs(z);
  if(y<0.f) {
    const float a=(1.f-abs(z))*(x<0.f ? -1.f : 1.f),b=(1.f-abs(x))*(z<0.f ? -1.f : 1.f);
    x=a; z=b;
  }
  return normalize(float3(x,y,z));
}

// Haze between the camera and everything drawn: AirSlices pictures of AirTile texels a side, each at a
// distance of AirReach*(k/AirSlices)^2.
static const float AirReach=65.f;
static const int AirSlices=32;
static const int AirTile=32;
inline float AirSliceEnd(float slice) {const float u=slice/float(AirSlices); return AirReach*u*u;}

// One texture holds the clouds and the air, because the surface shaders have no slot left. Its layers:
static const int CloudSlices=12;       // 0 to 11, cloud_light.hlsl
static const int AirGlow=12;           // light the haze adds, 8 x 4 tiles
static const int AirClear=13;          // what it lets through, 8 x 4 tiles. Below them the light of the sky
static const int AirPicture=14;        // the sky
static const int AirLayers=15;
static const int AirFieldWide=256;
static const int AirFieldHigh=144;
static const int AirLightTop=128;      // row where the light of the sky begins
#endif
