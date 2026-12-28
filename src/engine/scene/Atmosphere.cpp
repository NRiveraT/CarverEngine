#include <engine/scene/Atmosphere.h>
#include <engine/scene/RenderSettings.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <mutex>
#include <thread>

namespace cave {
glm::vec3 SunDirection(const SunSky& sun);

namespace air {
using Table=std::vector<float4>;

static float3 Tap(const Table& table,int wide,int high,float2 texel)
{
  const float2 at=clamp(texel-.5f,float2(0),float2(wide-1,high-1));
  const int x=int(at.x),y=int(at.y),x1=std::min(x+1,wide-1),y1=std::min(y+1,high-1);
  const auto read=[&](int i,int j) {return float3(table[size_t(j)*wide+i]);};
  const float u=at.x-float(x),v=at.y-float(y);
  return glm::mix(glm::mix(read(x,y),read(x1,y),u),glm::mix(read(x,y1),read(x1,y1),u),v);
}

// shaders/air_march.hlsli over the tables of one kind of air.
struct March {
  const Table &through,&many;
  float3 AirThroughAt(float2 texel) const {return Tap(through,AirThroughWide,AirThroughHigh,texel);}
  float3 AirManyAt(float2 texel) const {return many.empty() ? float3(0) : Tap(many,AirManySide,AirManySide,texel);}
#include "../../../shaders/air_march.hlsli"
};
}

namespace {
using glm::vec2;
using glm::vec3;
using glm::vec4;

template<class Row> void ForRows(int rows,const Row& row)
{
  std::atomic<int> next{0};
  const auto work=[&] {for (int y;(y=next++)<rows;) row(y);};
  std::vector<std::jthread> pool;
  const unsigned threads=std::clamp(std::thread::hardware_concurrency()/2,1u,8u);
  for (unsigned i=1;i<threads;++i) pool.emplace_back(work);
  work();
}

// What is left of light that leaves a height towards space.
void FillThrough(AirTables& t)
{
  constexpr int steps=40;
  t.through.assign(size_t(air::AirThroughWide)*air::AirThroughHigh,vec4(1));
  const float low=t.shape.land.w,base=air::AirEarth+low,room=air::AirHeight-low;
  const float most=std::sqrt(room*(2*base+room));
  ForRows(air::AirThroughHigh,[&](int y) {
    const float rho=most*float(y)/float(air::AirThroughHigh-1);
    const float up=rho*rho/(std::sqrt(base*base+rho*rho)+base),h=low+up;
    for (int x=0;x<air::AirThroughWide;++x) {
      const float nearest=air::AirHeight-h,farthest=rho+most;
      const float d=nearest+(farthest-nearest)*float(x)/float(air::AirThroughWide-1);
      // The cosine to the zenith of the ray that has this far to go (Bruneton and Neyret 2008).
      const float r=air::AirEarth+h;
      const float mu=d>0 ? std::clamp((most*most-rho*rho-d*d)/(2*r*d),-1.f,1.f) : 1.f;
      vec3 depth(0);
      float from=0;
      for (int i=0;i<steps;++i) {
        const float u=float(i+1)/steps,to=d*u*u;
        depth+=air::AirAt(air::AirHeightAt(h,mu,from+.5f*(to-from)),t.shape).lost*(to-from);
        from=to;
      }
      t.through[size_t(y)*air::AirThroughWide+x]=vec4(glm::exp(-depth),1);
    }
  });
}

// Every order of scattering after the first, for a sun of strength one (Hillaire 2020, equations 5 to 10).
void FillMany(AirTables& t)
{
  constexpr int around=8,down=8,steps=20;
  const air::Table none;
  std::vector<vec4> many(size_t(air::AirManySide)*air::AirManySide);
  const float low=t.shape.land.w;
  ForRows(air::AirManySide,[&](int y) {
    air::March march{t.through,none};
    const float h=low+(air::AirHeight-low)*std::max(float(y)/float(air::AirManySide-1),1e-5f);
    for (int x=0;x<air::AirManySide;++x) {
      const float muSun=2*float(x)/float(air::AirManySide-1)-1;
      const float sideways=std::sqrt(std::max(0.f,1-muSun*muSun));
      vec3 second(0),again(0);
      for (int i=0;i<around;++i) for (int j=0;j<down;++j) {
        const float turn=2*air::AirPi*(i+.5f)/around,mu=1-2*(j+.5f)/down;
        const float nu=mu*muSun+std::sqrt(1-mu*mu)*std::cos(turn)*sideways;
        const float hit=air::AirWayDown(h,mu,low),end=hit>=0 ? hit : air::AirWayUp(h,mu,air::AirHeight);
        vec3 through(1);
        float from=0;
        for (int s=0;s<steps;++s) {
          const float u=float(s+1)/steps,to=end*u*u,at=from+.5f*(to-from);
          const float high=air::AirHeightAt(h,mu,at);
          const auto p=air::AirAt(high,t.shape);
          const vec3 kept=glm::exp(-p.lost*(to-from)),scattered=p.thin+p.haze;
          const vec3 part=through*(1.f-kept)/glm::max(p.lost,vec3(1e-7f));
          const float cosine=std::clamp(((air::AirEarth+h)*muSun+at*nu)/(air::AirEarth+high),-1.f,1.f);
          second+=part*scattered*march.AirSunAt(high,cosine,.02f,t.shape)/(4*air::AirPi);
          again+=part*scattered;
          through*=kept;
          from=to;
        }
        if (hit>=0) {
          const float cosine=std::clamp(((air::AirEarth+h)*muSun+hit*nu)/(air::AirEarth+low),-1.f,1.f);
          second+=through*vec3(t.shape.land)*march.AirSunAt(low+.001f,cosine,.01f,t.shape)*std::max(cosine,0.f)/air::AirPi;
        }
      }
      const float share=1.f/(around*down);
      many[size_t(y)*air::AirManySide+x]=vec4(second*share/glm::max(1.f-again*share,vec3(.02f)),1);
    }
  });
  t.many=std::move(many);
}

bool SameAir(const air::AirShape& a,const air::AirShape& b)
{
  return a.scatter==b.scatter && a.extinct==b.extinct && a.land==b.land;
}

// Values of the nine smooth functions on the sphere that carry the light on a surface.
std::array<float,9> Harmonics(const vec3& n)
{
  return {.282095f,.488603f*n.y,.488603f*n.z,.488603f*n.x,1.092548f*n.x*n.y,1.092548f*n.y*n.z,
          .315392f*(3*n.z*n.z-1),1.092548f*n.x*n.z,.546274f*(n.x*n.x-n.y*n.y)};
}

std::shared_ptr<const SkyDome> MakeDome(const AirTables& tables,float height,vec3 toSun,vec3 space)
{
  auto dome=std::make_shared<SkyDome>();
  ForRows(SkyDome::side,[&](int y) {
    for (int x=0;x<SkyDome::side;++x) {
      const vec3 d=air::AirUnfold((vec2(x,y)+.5f)/float(SkyDome::side));
      dome->light[size_t(y)*SkyDome::side+x]=space*tables.Sky(height,d,toSun,16);
    }
  });
  // The octahedron spreads its texels unevenly, so each counts by the part of the sphere it covers.
  double total=0;
  std::array<glm::dvec3,9> sums{};
  uint64_t key=14695981039346656037ull;
  for (int y=0;y<SkyDome::side;++y) for (int x=0;x<SkyDome::side;++x) {
    const vec2 at=(vec2(x,y)+.5f)/float(SkyDome::side);
    const vec3 flat(2*at.x-1,1-std::abs(2*at.x-1)-std::abs(2*at.y-1),2*at.y-1);
    const float reach=glm::length(vec3(flat.y<0 ? 1-std::abs(flat.z) : std::abs(flat.x),std::abs(flat.y),
                                       flat.y<0 ? 1-std::abs(flat.x) : std::abs(flat.z)));
    const float weight=1/(reach*reach*reach);
    const auto& light=dome->light[size_t(y)*SkyDome::side+x];
    const auto basis=Harmonics(air::AirUnfold(at));
    for (int k=0;k<9;++k) sums[k]+=glm::dvec3(light)*double(basis[k]*weight);
    total+=weight;
    for (int c=0;c<3;++c) key=(key^std::bit_cast<uint32_t>(light[c]))*1099511628211ull;
  }
  // Lambert's cosine keeps pi, 2 pi / 3 and pi / 4 of the three bands. Divided by pi: a white surface
  // under a sky of radiance 1 shines with 1.
  constexpr double keep[9]={1,2./3,2./3,2./3,.25,.25,.25,.25,.25};
  for (int k=0;k<9;++k) dome->harmonics[k]=vec3(sums[k]*(4*double(air::AirPi)/total*keep[k]));
  dome->key=key;
  return dome;
}
}

glm::vec3 AirTables::Sun(float height,float muSun) const
{
  air::March march{through,many};
  return march.AirSunAt(std::max(height,shape.land.w+.001f),muSun,.00465f,shape);
}

glm::vec3 AirTables::Sky(float height,glm::vec3 d,glm::vec3 toSun,int steps) const
{
  air::March march{through,many};
  const float h=std::max(height,shape.land.w+.002f);
  return march.AirToEdge(h,d.y,toSun.y,std::clamp(glm::dot(d,toSun),-1.f,1.f),steps,shape).light;
}

std::shared_ptr<const AirTables> MakeAir(const air::AirShape& shape)
{
  auto t=std::make_shared<AirTables>();
  t->shape=shape;
  FillThrough(*t);
  FillMany(*t);
  return t;
}

glm::vec3 SkyDome::At(const glm::vec3& d) const
{
  // Texels past the edge of the unfolded square lie mirrored on the same edge.
  const vec2 at=air::AirFold(d)*float(side)-.5f;
  const glm::ivec2 base(glm::floor(at));
  const vec2 f=at-vec2(base);
  const auto read=[&](glm::ivec2 p) {
    if (p.x<0 || p.x>=side) p={std::clamp(p.x,0,side-1),side-1-p.y};
    if (p.y<0 || p.y>=side) p={side-1-p.x,std::clamp(p.y,0,side-1)};
    return light[size_t(std::clamp(p.y,0,side-1))*side+std::clamp(p.x,0,side-1)];
  };
  return glm::mix(glm::mix(read(base),read(base+glm::ivec2(1,0)),f.x),
                  glm::mix(read(base+glm::ivec2(0,1)),read(base+glm::ivec2(1)),f.x),f.y);
}

glm::vec3 SkyDome::On(const glm::vec3& n) const
{
  const auto basis=Harmonics(n);
  vec3 sum(0);
  for (int k=0;k<9;++k) sum+=harmonics[k]*basis[k];
  return glm::max(sum,vec3(0));
}

glm::vec3 Daylight::Sky(const glm::vec3& d) const
{
  if (dome) return dome->At(d);
  return d.y>=0 ? glm::mix(horizon,top,std::sqrt(d.y)) : glm::mix(horizon,ground,std::min(1.f,-6*d.y));
}

// The slider is even for the eye: each step takes away the same share of the sight.
float HazeDensity(float haze)
{
  constexpr float clear=3.996e-3f; // Bruneton and Neyret 2008, a day of clear air
  const float x=std::clamp(haze,0.f,1.f);
  return clear*(std::exp(7.92f*x)-1)/6.25f;
}

float SightKm(float haze)
{
  return 3.912f/(HazeDensity(haze)*1.11f+13.558e-3f);
}

Daylight LevelDaylight(const RenderSettings& rs)
{
  Daylight d;
  d.toSun=SunDirection(rs.sun);
  if (rs.sun.model==SkyModel::Gradient) {
    d.sun=rs.sun.sunColor.rgb*rs.sun.sunIntensity;
    d.top=rs.sun.skyTop.rgb*rs.ambient;
    d.horizon=rs.sun.skyHorizon.rgb*rs.ambient;
    d.ground=rs.sun.ground.rgb*rs.ambient;
    d.ambient=rs.ambient;
    return d;
  }
  const auto& a=rs.sun.air;
  const float base=std::clamp(a.altitude,-400.f,9000.f)*.001f,density=HazeDensity(a.haze);
  // Fine dust scatters blue more than red, the drops of thick haze do not (Angstrom 1929).
  const vec3 tint=glm::mix(vec3(.78f,1,1.26f),vec3(1),std::clamp(a.haze*1.4f,0.f,1.f));
  air::AirShape shape;
  shape.scatter=vec4(density*tint,1000.f/std::clamp(a.hazeHeight,20.f,8000.f));
  shape.extinct=vec4(density*1.11f*tint,base);
  shape.land=vec4(glm::clamp(a.land.rgb,0.f,1.f),base);

  // One level is open at a time. Bakes ask from their own threads, so the last answers are kept under a lock.
  static std::mutex lock;
  static std::shared_ptr<const AirTables> tables;
  static struct {std::shared_ptr<const AirTables> air; vec3 toSun{0}; float strength=-1,sky=-1; Daylight light;} last;
  std::lock_guard hold(lock);
  if (!tables || !SameAir(tables->shape,shape)) tables=MakeAir(shape);
  if (last.air==tables && last.toSun==d.toSun && last.strength==rs.sun.sunIntensity && last.sky==a.skyLight) return last.light;
  d.air=tables;
  // White balance and strength: a sun half way up in clean air at this height is white and as strong as the setting says.
  vec3 depth(0);
  constexpr float half=.70710678f;
  const float way=(air::AirHeight-base)/half;
  for (int i=0;i<64;++i) {
    auto clean=shape;
    const vec3 dust=HazeDensity(.25f)*vec3(.86f,1,1.17f);
    clean.scatter=vec4(dust,1/1.2f);
    clean.extinct=vec4(dust*1.11f,base);
    const float u=(i+1)/64.f,v=i/64.f;
    depth+=air::AirAt(air::AirHeightAt(base,half,way*.5f*(u*u+v*v)),clean).lost*(way*(u*u-v*v));
  }
  const float strength=std::max(rs.sun.sunIntensity,0.f);
  const vec3 above=strength*glm::exp(depth);
  d.space=above*air::AirPi;
  d.sun=above*tables->Sun(base,d.toSun.y);
  const float light=std::clamp(a.skyLight,0.f,4.f);
  auto dome=MakeDome(*tables,base+.002f,d.toSun,d.space);
  if (light!=1) {
    auto scaled=std::make_shared<SkyDome>(*dome);
    for (auto& v:scaled->light) v*=light;
    for (auto& v:scaled->harmonics) v*=light;
    scaled->key=(scaled->key^std::bit_cast<uint32_t>(light))*1099511628211ull;
    dome=scaled;
  }
  d.dome=dome;
  d.top=d.dome->On({0,1,0});
  d.ground=d.dome->On({0,-1,0});
  vec3 low(0);
  for (int i=0;i<16;++i) {
    const float turn=air::AirPi*(i+.5f)/8;
    low+=d.dome->At(glm::normalize(vec3(std::cos(turn),.08f,std::sin(turn))))/16.f;
  }
  d.horizon=low;
  // A light meter that is held into the light: lit faces and the open sky. The eye forgives about a quarter
  // of every stop, so evenings stay darker than noon.
  const auto bright=[](const vec3& c) {return glm::dot(c,vec3(.2126f,.7152f,.0722f));};
  const float noon=std::max(strength,1e-4f)*1.06f,now=.86f*bright(d.sun)+bright(d.top);
  d.exposure=std::exp2(std::clamp(.76f*std::log2(noon/std::max(now,1e-9f)),-1.f,7.f));
  // The colour of a fog is what it looks like on a clear day. It dims and reddens with the light.
  d.veil=(.86f*d.sun+d.top)/noon;
  last={tables,d.toSun,rs.sun.sunIntensity,a.skyLight,d};
  return d;
}

void NaturalSky(RenderSettings& r)
{
  r.sun.model=SkyModel::Atmosphere;
  r.sun.sunIntensity=1.6f;
  r.sun.air={};
  r.fogDensity=0;
  r.grade=ColorGrade{};
  r.grade.curve=ToneCurve::Photo;
  r.exposure=.6f;  // a white wall in the sun comes to about 1
  r.autoExposure=true;
}
}
