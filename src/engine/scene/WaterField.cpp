#include "WaterField.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace cave {
namespace {
constexpr int N=WaterField::side;
constexpr float tau=WaterSpectrum::tau;

// One picture of complex numbers, real and imaginary parts apart so that the compiler can work on a whole row at once.
struct Plane {
  alignas(32) float re[N*N],im[N*N];
};

// Inverse transform along y for all x together: the steps of Stockham as in shaders/water_waves.hlsl.
void Columns(Plane& data,Plane& spare)
{
  Plane *from=&data,*to=&spare;
  for (int span=1;span<N;span*=2) {
    for (int lane=0;lane<N/2;++lane) {
      const int k=lane&(span-1),out=2*lane-k;
      const float c=std::cos(.5f*tau*float(k)/float(span)),s=std::sin(.5f*tau*float(k)/float(span));
      const float *lr=from->re+lane*N,*li=from->im+lane*N,*hr=from->re+(lane+N/2)*N,*hi=from->im+(lane+N/2)*N;
      float *ar=to->re+out*N,*ai=to->im+out*N,*br=to->re+(out+span)*N,*bi=to->im+(out+span)*N;
      for (int x=0;x<N;++x) {
        const float r=hr[x]*c-hi[x]*s,i=hr[x]*s+hi[x]*c;
        ar[x]=lr[x]+r; ai[x]=li[x]+i;
        br[x]=lr[x]-r; bi[x]=li[x]-i;
      }
    }
    std::swap(from,to);
  }
  if (from!=&data) data=*from;
}
void Transpose(Plane& p)
{
  for (int y=0;y<N;++y) for (int x=y+1;x<N;++x) {
    std::swap(p.re[y*N+x],p.re[x*N+y]);
    std::swap(p.im[y*N+x],p.im[x*N+y]);
  }
}
void Combine(Plane& p,Plane& spare)
{
  Columns(p,spare);
  Transpose(p);
  Columns(p,spare);
  Transpose(p);
}

float Smooth(float a,float b,float x)
{
  const float t=std::clamp((x-a)/(b-a),0.f,1.f);
  return t*t*(3-2*t);
}

// What is left of the waves over ground this deep, as WaterGain and OpenWaves in the shaders say it.
glm::vec3 Shoaling(const WaterBody& b,float depth)
{
  const float h=b.waveHeight,open=Smooth(-.1f*h-.02f,1.9f*h+.1f,depth);
  glm::vec3 gain(glm::mix(.22f,1.f,open),glm::mix(.3f,1.f,open),glm::mix(.55f,1.f,Smooth(-.05f,.5f*h+.05f,depth)));
  if (b.ShoreRuns()) {
    const float own=1-Smooth(b.ShoreDepth(),1.7f*b.ShoreDepth(),depth);
    gain*=glm::mix(glm::vec3(1),glm::vec3(.3f,.6f,1)*glm::clamp(depth/glm::vec3(.40f,.25f,.09f),0.f,1.f),own);
  }
  return gain;
}

bool Same(const LevelWater& a,const LevelWater& b)
{
  return a.windDeg==b.windDeg && a.bodies.size()==b.bodies.size() &&
    std::equal(a.bodies.begin(),a.bodies.end(),b.bodies.begin(),[](const WaterBody& p,const WaterBody& q) {
      return p.id==q.id && p.enabled==q.enabled && p.position==q.position && p.turnDeg==q.turnDeg && p.size==q.size &&
             p.waveHeight==q.waveHeight && p.waveLength==q.waveLength && p.choppiness==q.choppiness;
    });
}
}  // namespace

WaveShape SharedWaves(const LevelWater& water)
{
  WaveShape shape;
  shape.height=0;
  for (auto body:water.bodies) if (body.enabled) {
    body.Clamp();
    if (body.waveHeight>=shape.height) shape={body.waveHeight,body.waveLength,body.Reach(),water.windDeg};
  }
  return shape;
}

std::shared_ptr<const WaterSpectrum> SpectrumOf(const WaveShape& shape)
{
  static std::mutex mutex;
  static WaveShape last;
  static std::shared_ptr<const WaterSpectrum> kept;
  std::scoped_lock lock(mutex);
  if (!kept || !(last==shape)) {
    kept=std::make_shared<const WaterSpectrum>(WaterSpectrum::Make(shape));
    last=shape;
  }
  return kept;
}

void WaterField::Set(const LevelWater& water,float seconds)
{
  seconds_=seconds;
  if (Same(water,water_)) return;
  water_=water;
  for (auto& body:water_.bodies) body.Clamp();
  shape_=SharedWaves(water_);
  gains_.clear();
  drift_.clear();
  const auto field=WaterSpectrum::Variance(shape_);
  for (const auto& body:water_.bodies) {
    const WaveShape own{body.waveHeight,body.waveLength,body.Reach(),water_.windDeg};
    gains_.push_back(WaterSpectrum::Gains(own==shape_ ? field : WaterSpectrum::Variance(own),field));
    // Waves carry what floats slowly along (Stokes drift at the surface, Kenyon 1969).
    const float turns=WaterSpectrum::Peak(own)/WaterSpectrum::tau,wind=glm::radians(water_.windDeg);
    const float way=2*31.006f*body.waveHeight*body.waveHeight*turns*turns*turns/WaterSpectrum::gravity;
    drift_.push_back(std::min(way,.5f)*glm::vec3(std::sin(wind),0,std::cos(wind)));
  }
}

void WaterField::Move() const
{
  if (!made_ || !(wavesOf_==shape_)) {
    // The waves in the middle of the picture the graphics card makes: all of the two larger bands, and the third down to
    // a hand's length. Smooth curves are laid through the points later, and here goes what these curves would take away.
    const auto spectrum=SpectrumOf(shape_);
    constexpr int whole=WaterSpectrum::side;
    for (int band=0;band<WaterSpectrum::bands;++band) {
      auto& list=waves_[size_t(band)];
      list.clear();
      for (int y=0;y<N/2;++y) for (int x=-N/2+1;x<N/2;++x) {
        if (!y && x<=0) continue;  // the other half is the mirror of this one
        const auto& start=spectrum->start[size_t((band*whole+y+whole/2)*whole+x+whole/2)];
        if (glm::dot(start,start)<=0) continue;
        const glm::vec2 k=tau/WaterSpectrum::patch[size_t(band)]*glm::vec2(x,y);
        const auto curve=[](int n) {return 3/(2+std::cos(tau*float(n)/N));};
        list.push_back({(y&(N-1))*N+(x&(N-1)),k,curve(x)*curve(y)*start,std::sqrt(WaterSpectrum::gravity*glm::length(k))});
      }
    }
    wavesOf_=shape_;
    made_=true;
    now_=before_={};
  }
  if (now_.seconds==seconds_) return;
  std::swap(now_,before_);
  now_.seconds=seconds_;
  Fill(now_);
}

void WaterField::Fill(Moment& moment) const
{
  static thread_local Plane sideways,heights,spare;
  const auto put=[](Plane& p,int cell,glm::vec2 v) {p.re[cell]+=v.x; p.im[cell]+=v.y;};
  for (int band=0;band<WaterSpectrum::bands;++band) {
    auto& p=sideways;
    p=heights={};
    for (const auto& w:waves_[size_t(band)]) {
      const float turn=w.omega*moment.seconds,c=std::cos(turn),s=std::sin(turn);
      const auto& a=w.start;
      const glm::vec2 h(a.x*c+a.y*s+a.z*c-a.w*s,a.y*c-a.x*s+a.w*c+a.z*s),unit=w.k/glm::length(w.k);
      const int mirror=((N-w.cell/N)&(N-1))*N+((N-w.cell%N)&(N-1));
      put(heights,w.cell,h);
      put(heights,mirror,{h.x,-h.y});
      // Two real pictures in one complex one: x in the real part, z in the imaginary one.
      const glm::vec2 x=unit.x*glm::vec2(-h.y,h.x),z=unit.y*glm::vec2(-h.y,h.x);
      put(p,w.cell,{x.x-z.y,x.y+z.x});
      put(p,mirror,{x.x+z.y,-x.y+z.x});
    }
    Combine(p,spare);
    Combine(heights,spare);
    auto& out=moment.shift[size_t(band)];
    out.resize(N*N);
    for (int i=0;i<N*N;++i) out[size_t(i)]={p.re[i],heights.re[i],p.im[i],0};
  }
}

// A smooth curve through the points (cubic B-spline).
glm::vec3 WaterField::Sample(const Moment& moment,int band,glm::vec2 at)
{
  const auto& points=moment.shift[size_t(band)];
  if (points.empty()) return glm::vec3(0);
  const float patch=WaterSpectrum::patch[size_t(band)];
  // The picture's first texel has its middle half a texel from the corner.
  const glm::vec2 p=(at-.5f*patch/WaterSpectrum::side)*(N/patch),cell=glm::floor(p),t=p-cell;
  const auto weights=[](float t) {
    const float u=1-t;
    return glm::vec4(u*u*u,3*t*t*t-6*t*t+4,3*u*u*u-6*u*u+4,t*t*t)/6.f;
  };
  const glm::vec4 wx=weights(t.x),wy=weights(t.y);
  const int x=int(cell.x)-1,y=int(cell.y)-1;
  glm::vec4 sum(0);
  for (int j=0;j<4;++j) {
    const auto* row=points.data()+size_t(((y+j)&(N-1))*N);
    sum+=wy[j]*(wx[0]*row[x&(N-1)]+wx[1]*row[(x+1)&(N-1)]+wx[2]*row[(x+2)&(N-1)]+wx[3]*row[(x+3)&(N-1)]);
  }
  return glm::vec3(sum);
}

WaterHere WaterField::At(glm::vec3 place,const Ground& ground,float above) const
{
  WaterHere best;
  for (size_t i=0;i<water_.bodies.size();++i) {
    const auto& b=water_.bodies[i];
    const glm::vec2 here(place.x,place.z);
    if (!b.enabled || place.y>b.position.y+b.Crest()+above || !b.Covers(here)) continue;
    Move();
    // How deep it is there, seen from just above the water as the renderer looks at it.
    constexpr float deepest=45;
    const float level=b.position.y,top=level+.35f+.8f*b.waveHeight;
    float bed=deepest;
    if (ground) if (const auto floor=ground({here.x,top,here.y},top-level+deepest)) bed=level-*floor;
    const auto gain=gains_[i]*Shoaling(b,ground ? bed : 100.f);
    const auto shift=[&](const Moment& moment,glm::vec2 at) {
      glm::vec3 sum(0);
      for (int band=0;band<WaterSpectrum::bands;++band) sum+=gain[band]*Sample(moment,band,at);
      return sum*glm::vec3(b.choppiness,1,b.choppiness);
    };
    // Waves also move water sideways: look for the point that ended up here.
    glm::vec2 at=here;
    glm::vec3 moved(0);
    for (int k=0;k<4;++k) {
      moved=shift(now_,at);
      at=here-glm::vec2(moved.x,moved.z);
    }
    WaterHere water;
    water.body=int(i);
    water.id=b.id;
    water.surface=level+moved.y;
    water.rest=at;
    water.depth=water.surface-place.y;
    water.bed=std::max(0.f,bed+moved.y);
    if (water.depth<-above) continue;
    const float passed=now_.seconds-before_.seconds;
    if (passed>1e-4f && passed<.5f) water.flow=glm::clamp((moved-shift(before_,at))/passed,-6.f,6.f);
    water.flow+=drift_[i];
    // In several at once: the one whose surface is next above the place. Above all of them: the highest.
    const bool in=water.depth>=0,had=best && best.depth>=0;
    if (!best || (in && !had) || (in==had && (in ? water.surface<best.surface : water.surface>best.surface))) best=water;
  }
  return best;
}

}  // namespace cave
