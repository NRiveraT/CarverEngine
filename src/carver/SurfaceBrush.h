#pragma once

#include <carver/SculptField.h>
#include <FastNoiseLite.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace cave::carver {

// All vectors and the target plane are expressed in the edited layer's
// rigid frame. Positive field values mean rock, negative values mean air.
struct SurfaceBrush {
  int tool=0, seed=12, iterations=6, mode=0;
  glm::vec3 center{0.f}, normal{0,1,0}, axis{0,1,0};
  float radius=1.f, strength=.35f, soft=.15f, preserve=.2f, plane=0.f;
};

// Raise and Lower move the ground up and down. Along a wall that would do nothing, so a stroke that begins on one
// pulls it out or pushes it in.
inline glm::vec3 RaiseAxis(glm::vec3 begun,glm::vec3 here) { return std::abs(begun.y)<.35f ? here : glm::vec3(0,1,0); }

namespace surface_detail {
// Level-set mean curvature flow: |grad f| div(grad f / |grad f|).
// Contract the Hessian with the tangent projector I - nn^T. Including
// mixed derivatives avoids treating diagonal slopes like axis-aligned
// planes. The step size absorbs h^2, so the stencil uses lattice units.
inline float CurvatureStep(const float* f,const std::array<int,3>& stride,glm::vec3 n)
{
  float sum=0;
  for (int a=0;a<3;++a) {
    const int i=stride[a];
    sum+=(1.f-n[a]*n[a])*(f[i]-2.f*f[0]+f[-i]);
    for (int b=0;b<a;++b) {
      const int j=stride[b];
      sum-=.5f*n[a]*n[b]*(f[i+j]-f[i-j]-f[-i+j]+f[-i-j]);
    }
  }
  return sum;
}
} // namespace surface_detail

// eval includes the current draft. A dab reads one immutable neighborhood,
// then publishes the complete delta in one operation. Revisiting the same
// point within the stroke therefore works on the updated surface.
template<class Eval>
SculptField::Result SculptDab(SculptField& field,const SurfaceBrush& b,size_t maxBlocks,Eval eval)
{
  constexpr auto skip=SculptField::Result::NoChange;
  const auto validAxis=[](glm::vec3 v){return glm::length(v)>.001f && std::isfinite(glm::length(v));};
  if (b.tool<0 || b.tool>10 || b.tool==4 || b.tool==5 || !(b.radius>0.f && b.radius<=500.f) ||
      !(b.strength>0.f && b.strength<=1.f && b.soft>=0.f && b.soft<=1.f &&
        b.preserve>=0.f && b.preserve<=1.f && std::isfinite(b.plane)) ||
      !validAxis(b.normal) || !validAxis(b.axis)) return skip;

  const int level=field.Level(b.radius);
  const float h=field.Pitch(level);
  if (!(h>0 && b.radius>=h && b.radius<=6.f*h)) return skip;
  const float radius=std::min(6.f,b.radius/h);
  const glm::vec3 center=b.center/h;
  if (!glm::all(glm::lessThan(glm::abs(center),glm::vec3(1.e7f)))) return skip;
  const auto normal=glm::normalize(b.normal), axis=glm::normalize(b.axis);
  const bool smooth=b.tool==10;

  // At most 13^3 lattice points plus a one-cell halo. Never allocate a
  // world-sized grid, even for a large brush on highly refined ground.
  const int half=int(std::ceil(radius)), side=2*half+3, count=side*side*side;
  const glm::ivec3 origin=glm::ivec3(glm::round(center))-glm::ivec3(half+1);
  const std::array<int,3> step{1,side,side*side};
  const auto point=[&](int i){return origin+glm::ivec3(i%side,(i/side)%side,i/(side*side));};
  std::vector<float> base(count),mask(count);
  for (int i=0;i<count;++i) {
    const auto p=glm::vec3(point(i));
    if (glm::distance(p,center)>radius+(smooth?1.42f:1.01f)) continue;
    base[i]=eval(p*h);
  }

  const auto difference=[&](const float* f) {
    return .5f*glm::vec3(f[1]-f[-1],f[side]-f[-side],f[step[2]]-f[-step[2]]);
  };
  // Culled source geometry can return a sentinel distance. A single
  // outlier on a diagonal would otherwise dominate a mixed derivative.
  const auto reliable=[&](const float* f) {
    const auto valid=[&](int d){return std::abs(f[d])<512.f*h;};
    for (int a=0;a<3;++a) {
      const int u=step[a];
      if (!valid(u) || !valid(-u)) return false;
      if (smooth) for (int j=0;j<a;++j) {
        const int v=step[j];
        if (!valid(u+v) || !valid(u-v) || !valid(-u+v) || !valid(-u-v)) return false;
      }
    }
    return true;
  };
  int seed=-1;
  float nearest=1.f;
  for (int i=0;i<count;++i) {
    const float distance=glm::distance(glm::vec3(point(i)),center);
    if (distance>=radius) continue;
    const auto* f=base.data()+i;
    const auto g=difference(f);
    const float scale=glm::length(g);
    if (!(scale>h*.001f && scale<128.f*h && std::abs(*f)<2.5f*scale)) continue;
    const auto n=g/scale;
    const float facing=glm::dot(-n,normal);
    if (facing<=.05f || !reliable(f)) continue;

    // Require a monotone crossing on the picked side. A central difference
    // alone can face the brush even across the middle of a thin shell.
    float into=0, out=0;
    for (int a=0;a<3;++a) {
      const int d=n[a]>0?step[a]:-step[a];
      into+=std::abs(n[a])*(f[d]-*f);
      out+=std::abs(n[a])*(*f-f[-d]);
    }
    if (!(std::min(into,out)>.08f*scale)) continue;
    mask[i]=(1.f-glm::smoothstep(.65f*(1.f-b.soft),1.f,distance/radius))*
        glm::smoothstep(.05f,.4f,facing)*(1.f-glm::smoothstep(1.f,2.5f,std::abs(*f)/scale));
    if (distance<nearest) {nearest=distance;seed=i;}
  }
  if (seed<0) return skip;

  // Walk only the connected front-facing band around the pick. A positive
  // mask is unvisited, a negative mask is already queued.
  std::vector<int> active{seed};
  mask[seed]=-mask[seed];
  for (size_t j=0;j<active.size();++j) {
    const int i=active[j];
    for (int d:step) for (int k:{i-d,i+d}) if (mask[k]>0) {
      mask[k]=-mask[k];
      active.push_back(k);
    }
  }

  FastNoiseLite noise(b.seed);
  noise.SetFrequency(.7f/b.radius);
  auto current=base, next=base;
  const int passes=smooth?std::clamp(b.iterations,1,12):1;
  for (int pass=0;pass<passes;++pass) {
    for (int i:active) {
      const auto* f=current.data()+i;
      next[i]=*f;
      const auto g=difference(f);
      const float scale=glm::length(g);
      if (!(scale>h*.001f && scale<128.f*h)) continue;
      const auto n=g/scale;
      if (glm::dot(-n,normal)<=.05f) continue;
      float delta=0;
      if (smooth) {
        // Explicit Jacobi step. A weak restoring term resists shrinking
        // the original form. Peak/valley restrictions apply on every pass.
        delta=.2f*(surface_detail::CurvatureStep(f,step,n)-b.preserve*(*f-base[i]));
        if (b.mode==1) delta=std::min(0.f,delta);
        if (b.mode==2) delta=std::max(0.f,delta);
      } else if (b.tool<=3) {
        // Advection along world up (Raise/Lower) or the local outward
        // normal (Inflate/Deflate), including non-unit field gradients.
        const float speed=b.tool<=1 ? -glm::dot(g,axis) : scale;
        delta=(b.tool%2?-.45f:.45f)*radius*speed;
      } else if (b.tool==9) {
        const auto p=(glm::vec3(point(i))-n*(*f/scale))*h;
        delta=.45f*radius*scale*noise.GetNoise(p.x,p.y,p.z);
      } else {
        // Flatten, Plane and Terrace converge to an oriented zero set.
        // Keep perpendicular walls and flip the sign on ceilings.
        const float facing=glm::dot(-n,axis);
        const float dist=b.plane-glm::dot(axis,glm::vec3(point(i))*h);
        const float target=std::copysign(scale,facing)*(dist/h);
        delta=std::clamp(target-*f,-radius*scale,radius*scale)*glm::smoothstep(.05f,.4f,std::abs(facing));
      }
      // Enforce the local maximum principle. A single update cannot
      // change the sign of a cell surrounded entirely by the same sign.
      float low=*f, high=*f;
      for (int d:step) {
        low=std::min({low,f[d],f[-d]});
        high=std::max({high,f[d],f[-d]});
      }
      if (std::isfinite(delta)) {
        const float goal=std::clamp(*f+delta*b.strength,low,high);
        next[i]=*f+(goal-*f)*(-mask[i]);
      }
    }
    current.swap(next);
  }
  std::vector<SculptField::Change> changes;
  changes.reserve(active.size());
  for (int i:active) if (current[i]!=base[i]) changes.push_back({point(i),current[i]-base[i]});
  return field.Apply(level,changes,maxBlocks);
}

} // namespace cave::carver
