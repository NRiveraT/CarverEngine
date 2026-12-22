#pragma once

#include <carver/Shapes.h>
#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace cave::carver {

namespace relax {
// World-space sculpting uses a small regular patch in the tangent plane.
// Keep both the original crossing and its normal displacement, in radii.
// One additional word stores the edge falloff. 4096 dabs use 1.29 MiB.
constexpr int side=9, half=side/2, count=side*side, words=count+1;
constexpr float step=1.f/half, bracket=.40f, maxShift=.15f;
constexpr uint32_t invalid=0x00007fffu;
using Grid=std::array<float,count>;
constexpr int neighbors[]={-1,1,-side,side};

// Discard open edges, back faces and ambiguous crossings. A planar slope
// converges on the first secant step. Restrict all probes to the same slab.
template<class Field>
bool Crossing(const Field& field,glm::vec3 center,glm::vec3 axis,float radius,float& height)
{
  auto eval=[&](float t){return field.Eval(center+axis*(t*radius))/radius;};
  float lo=-bracket, hi=bracket;
  float a=eval(lo), b=eval(hi);
  if (!(a>0 && b<0 && std::isfinite(a) && std::isfinite(b))) return false;
  float t=0;
  for (int i=0;i<8;++i) {
    const float d=eval(t);
    if (!std::isfinite(d) || d>a+.008f || d<b-.008f) return false;
    if (std::abs(d)<.0002f) {height=t;return true;}
    if (d>0) {lo=t;a=d;} else {hi=t;b=d;}
    t=lo+(hi-lo)*a/(a-b);
    if (i%2 && (t<lo+.05f*(hi-lo) || t>hi-.05f*(hi-lo))) t=(lo+hi)*.5f;
  }
  const float residual=eval(t);
  if (!std::isfinite(residual) || (hi-lo>.012f && std::abs(residual)>.002f)) return false;
  height=t;
  return true;
}

// Mask disconnected islands and immobilize their rims. Every free point
// must have both opposing neighbors on both axes. An affine plane is fixed.
inline std::array<bool,count> Interior(const Grid& h,const std::array<bool,count>& valid)
{
  std::array<bool,count> seen{},interior{};
  if (!valid[count/2]) return interior;
  std::array<int,count> queue{};
  int size=1;
  queue[0]=count/2;
  seen[count/2]=true;
  for (int next=0;next<size;++next) {
    int i=queue[next];
    if (i<side || i>=count-side || i%side==0 || i%side==side-1) continue;
    bool complete=true;
    for (int d:neighbors) {
      if (!valid[i+d] || std::abs(h[i+d]-h[i])>1.45f*step) {complete=false;continue;}
      if (!seen[i+d]) {
        queue[size++]=i+d;
        seen[i+d]=true;
      }
    }
    interior[i]=complete;
  }
  return interior;
}

inline float Average(const Grid& grid,int i)
{
  return .25f*(grid[i-1]+grid[i+1]+grid[i-side]+grid[i+side]);
}

// Jacobi Laplacian followed by a smoothed offset correction, as in
// surface-preserving sculpt filters. All reads in a pass use one snapshot.
inline Grid Filter(const Grid& original,const std::array<bool,count>& free,
                   int iterations,float preserve,int mode)
{
  Grid h=original,next=original,deviation{};
  for (int pass=0;pass<iterations;++pass) {
    for (int i=side+1;i<count-side-1;++i) if (free[i]) {
      next[i]=glm::mix(h[i],Average(h,i),.75f);
      deviation[i]=next[i]-original[i];
    }
    for (int i=side+1;i<count-side-1;++i) if (free[i]) {
      // Include the center in the correction so alternating peaks and
      // valleys cannot amplify when preservation is set to its maximum.
      float delta=deviation[i]-preserve*.5f*(deviation[i]+Average(deviation,i));
      if (mode==1) delta=std::min(0.f,delta); // peaks
      if (mode==2) delta=std::max(0.f,delta); // valleys
      h[i]=original[i]+std::clamp(delta,-maxShift,maxShift);
    }
  }
  return h;
}

// Return signed normal shift and coverage separately. Neighboring dabs
// sample the same pre-stroke field so their overlap must not stack.
inline glm::vec2 Sample(std::span<const uint32_t,words> patch,glm::vec3 local)
{
  const glm::vec2 p(local.x,local.z);
  const float radial=glm::dot(p,p);
  if (!(radial<1.f && std::abs(local.y)<1.f)) return {};
  const auto uv=(p+1.f)*float(half);
  const int x=std::min(int(uv.x),side-2),z=std::min(int(uv.y),side-2);
  const float tx=uv.x-x,tz=uv.y-z;
  const int first=z*side+x;
  float height=0,delta=0,support=0;
  auto tap=[&](int i,float w) {
    if (patch[i]==invalid) return;
    const auto sample=glm::unpackSnorm2x16(patch[i]);
    height+=sample.x*w;
    delta+=sample.y*w;
    support+=w;
  };
  tap(first,(1-tx)*(1-tz));
  tap(first+1,tx*(1-tz));
  tap(first+side,(1-tx)*tz);
  tap(first+side+1,tx*tz);
  if (support<.0001f) return {};
  const float edge=1.f-std::clamp(float(patch[count])/65535.f,.10f,1.f);
  const float weight=support*(1.f-glm::smoothstep(edge,1.f,std::sqrt(radial)))*
      (1.f-glm::smoothstep(maxShift,.56f,std::abs(local.y-height/support)));
  return {std::clamp(delta/support,-maxShift,maxShift),weight};
}
} // namespace relax

template<class Field>
bool MakeSmoothPatch(const Field& field,glm::vec3 center,glm::mat3 axes,float radius,
                     float strength,float softness,int iterations,float preserve,int mode,Primitive& stamp)
{
  if (!(radius>=.05f && radius<=500.f && strength>0 && strength<=1 &&
        softness>=0 && softness<=1 && preserve>=0 && preserve<=1)) return false;
  relax::Grid height{};
  std::array<bool,relax::count> valid{};
  for (int z=-relax::half;z<=relax::half;++z) for (int x=-relax::half;x<=relax::half;++x) {
    const auto p=center+(axes[0]*float(x)+axes[2]*float(z))*(radius*relax::step);
    const int i=relax::count/2+z*relax::side+x;
    valid[i]=relax::Crossing(field,p,axes[1],radius,height[i]);
  }
  const auto interior=relax::Interior(height,valid);
  if (!interior[relax::count/2]) return false;
  const auto smoothed=relax::Filter(height,interior,std::clamp(iterations,1,12),preserve,mode);
  std::array<uint32_t,relax::words> data{};
  bool changed=false;
  for (int i=0;i<relax::count;++i) {
    const float shift=strength*(smoothed[i]-height[i]);
    changed|=std::abs(shift)>.00025f;
    data[i]=valid[i]?glm::packSnorm2x16(glm::vec2(height[i],shift)):relax::invalid;
  }
  if (!changed) return false;
  data[relax::count]=uint32_t(std::round(softness*65535.f));
  stamp.kind=PrimitiveKind::Sphere;
  stamp.op=CombineOp::Union;
  stamp.size=glm::vec3(radius);
  stamp.stretch=glm::vec3(1);
  stamp.smooth=0;
  stamp.rotationDeg=EulerDegFromRotation(axes);
  stamp.relax.assign(data.begin(),data.end());
  return true;
}
} // namespace cave::carver
