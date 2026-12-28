#pragma once
#include "Layout.h"
#include "LandStore.h"
#include <FastNoiseLite.h>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace cave::carver {

// Authoring height data, independent of voxel and display LOD. Construct it
// once per changed terrain field. All surface, collision and path queries use
// the same sample function. Undercuts remain part of the 3D Boolean field.
struct MountainField {
  static constexpr size_t sampleBudget=1024u*1024u; // 4 MiB across all forms
  glm::vec2 origin{}, inverseStep{};
  int width=0, height=0;
  std::vector<float> heights;
  std::shared_ptr<const LandMap> land;

  bool Empty() const { return heights.empty() && !land; }

  void Build(const MountainRelief& r,glm::vec2 lo,glm::vec2 hi,size_t& used) {
    if (!r.enabled) return;
    if (!r.land.empty()) { land=LandStore::For(r); origin=lo; return; }
    if (!(r.height>=.1f && r.height<=256 && r.scale>=1 && r.scale<=512 &&
          std::abs(r.azimuth)<=360 && r.fracture>=0 && r.fracture<=1 && r.erosion>=0 && r.erosion<=1 &&
          r.strata>=0 && r.strata<=16 && r.ridge>=.1f && r.ridge<=1 &&
          r.seed>=0 && r.seed<=1000000))
      throw std::invalid_argument("Mountain settings are outside their limits.");
    // Check the footprint before converting grid dimensions to integers.
    const auto extent=hi-lo;
    if (!glm::all(glm::greaterThanEqual(extent,glm::vec2(0.f))) ||
        !glm::all(glm::lessThanEqual(extent,glm::vec2(1024.f))))
      throw std::invalid_argument("Invalid mountain bounds.");
    const auto span=glm::max(extent,glm::vec2(.01f));
    width=1+std::clamp(int(std::ceil(span.x*2)),16,256);
    height=1+std::clamp(int(std::ceil(span.y*2)),16,256);
    const auto count=size_t(width)*height;
    if (used>sampleBudget || count>sampleBudget-used) throw std::length_error("Mountain sample budget reached. Reduce the number or size of relief layers.");
    used+=count;
    heights.resize(count);
    origin=lo;
    const auto step=span/glm::vec2(width-1,height-1);
    inverseStep=1.f/step;
    const float a=glm::radians(r.azimuth);
    const glm::vec2 axis{std::cos(a),std::sin(a)}, across{-axis.y,axis.x};
    FastNoiseLite field;
    field.SetSeed(r.seed);
    field.SetFrequency(1.f);
    auto noise=[&](glm::vec2 v){return field.GetNoise(v.x,v.y);};
    const auto axes=glm::vec2(glm::dot(glm::abs(axis),span),glm::dot(glm::abs(across),span));
    const float pitch=std::max(step.x,step.y);
    // Use the existing FastNoiseLite ridged implementation. Do not add
    // an octave if its wavelength would be below six source samples.
    FastNoiseLite spurs(r.seed+1);
    spurs.SetFrequency(1.f);
    spurs.SetFractalType(FastNoiseLite::FractalType_Ridged);
    int octaves=1;
    while (octaves<5 && r.scale>=6.f*pitch*float(1<<octaves)) ++octaves;
    spurs.SetFractalOctaves(octaves);
    spurs.SetFractalLacunarity(2.f);
    spurs.SetFractalGain(.38f);
    spurs.SetFractalWeightedStrength(.45f);
    const float amplitude=glm::smoothstep(3.f*pitch,6.f*pitch,r.scale)*
                          std::min(.21f*r.scale,.12f*r.height);
    // The crest runs along the authored azimuth. Bend it in footprint space
    // so changing the rock scale cannot move the entire mountain.
    for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
      const glm::vec2 uv=glm::vec2(x,y)/glm::vec2(width-1,height-1);
      const auto p=(uv-.5f)*span;
      const glm::vec2 q{glm::dot(axis,p),glm::dot(across,p)};
      auto d=q*2.f/axes;
      const float bend=noise({d.x*1.17f,3.2f});
      d.y=d.y/r.ridge+.13f*bend;
      // Broad shoulders along the divide and a sharper cross section.
      // Extend tributary spurs down the flanks rather than scattering
      // peaks over an isotropic cone.
      const float along=std::abs(d.x), acrossSlope=std::abs(d.y);
      const float ridge=std::sqrt(d.y*d.y+.0016f)-.04f;
      const float radial=std::max(.71f*along+.59f*ridge,
                                  std::max(.98f*ridge+.22f*along,.96f*along+.16f*ridge));
      const float edge=std::min({uv.x,1-uv.x,uv.y,1-uv.y});
      const float mask=glm::smoothstep(0.f,.15f,edge);
      const float body=glm::max(0.f,1.f-radial);
      const float base=r.height*body;
      const float flank=glm::smoothstep(0.f,.32f,acrossSlope);
      glm::vec2 f=q/glm::vec2(r.scale,r.scale*2.4f);
      f.x+=.36f*noise(f*.58f+13.f)+d.y*.35f;

      const float relief=amplitude*(spurs.GetNoise(f.x,f.y)-.22f);
      float h=base+r.fracture*relief*(.48f+.52f*flank)*glm::smoothstep(0.f,.28f,body);
      // Strata vary the local grade, not the overall height or the toe.
      // Fade sub-grid layers into the material instead of aliasing them.
      if (r.strata>.01f) {
        const float z=h/r.strata+.3f*bend;
        const float part=z-std::floor(z);
        const float layer=glm::smoothstep(1.5f*pitch,4.f*pitch,r.strata);
        h+=layer*std::min(r.strata,.08f*r.height)*.55f*(glm::smoothstep(.18f,.82f,part)-part)
           *glm::smoothstep(0.f,.15f,body);
      }
      heights[size_t(y)*width+x]=std::clamp(h*mask,0.f,r.height);
    }
    if (r.erosion>0) {
      // Three short steps, rerouting between them. The slider sets
      // erosion time. This is a terrain authoring scale, not years.
      for (int i=0;i<3;++i) {
        Incise(step,.055f*r.erosion);
        Settle(step,r.erosion,.78f);
      }
    }
  }

  // Implicit stream power, Braun & Willett (2013), n=1, m=1/2.
  // Contributing area in m^2, edge length in metres. Accumulate high to low,
  // then solve low to high using the already updated downstream height.
  // Base levels and internal sinks stay fixed. Incised rock exits the model.
  void Incise(glm::vec2 step,float kdt) {
    const size_t count=heights.size();
    std::vector<int> order(count),receiver(count);
    std::vector<float> area(count,step.x*step.y),length(count);
    std::iota(order.begin(),order.end(),0);
    std::sort(order.begin(),order.end(),[&](int i,int j) {
      return heights[i]!=heights[j]?heights[i]>heights[j]:i<j;
    });
    for (int i:order) {
      int to=i;
      float slope=0;
      for (int dy=-1;dy<=1;++dy) for (int dx=-1;dx<=1;++dx) {
        const int x=i%width+dx,y=i/width+dy;
        if ((!dx && !dy) || x<0 || y<0 || x>=width || y>=height) continue;
        const int j=y*width+x;
        const float dist=glm::length(glm::vec2(dx,dy)*step);
        const float s=(heights[i]-heights[j])/dist;
        if (s>slope) {to=j;slope=s;length[i]=dist;}
      }
      receiver[i]=to;
      if (to!=i) area[to]+=area[i];
    }
    for (auto it=order.rbegin();it!=order.rend();++it) {
      const int i=*it,j=receiver[i];
      if (i==j) continue;
      const float alpha=kdt*std::sqrt(area[i])/length[i];
      heights[i]=glm::mix(heights[i],heights[j],alpha/(1.f+alpha));
    }
  }

  // Eight-neighbour thermal transport with a talus threshold (Jako & Toth,
  // 2011). Here each edge exchanges a fraction of height above repose.
  // Each pair contributes equal and opposite flux, gathered simultaneously.
  // At most eight neighbours, each with weight <= 1/8, so a sink cannot
  // overshoot its donors. Limit transport per sweep in grid units.
  void Settle(glm::vec2 step,float rate,float repose) {
    std::vector<float> delta(heights.size(),0.f);
    const float amount=std::clamp(rate,0.f,1.f)*.125f;
    const float limit=.25f*std::min(step.x,step.y);
    for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
      const int i=y*width+x;
      for (int dy=0;dy<=1;++dy) for (int dx=dy?-1:1;dx<=1;++dx) {
        if (x+dx<0 || x+dx>=width || y+dy>=height) continue;
        const int j=i+dy*width+dx;
        const float diff=heights[i]-heights[j];
        const float threshold=repose*glm::length(glm::vec2(dx,dy)*step);
        const float flux=std::copysign(amount*std::clamp(std::abs(diff)-threshold,0.f,limit),diff);
        delta[i]-=flux;
        delta[j]+=flux;
      }
    }
    for (size_t i=0;i<heights.size();++i) heights[i]+=delta[i];
  }

  float Sample(glm::vec2 q) const {
    if (land) return land->Sample(q-origin);
    if (heights.empty()) return 0;
    const auto v=glm::clamp((q-origin)*inverseStep,glm::vec2(0),glm::vec2(width-1,height-1));
    const int x=std::min(int(v.x),width-2), y=std::min(int(v.y),height-2);
    const int i=y*width+x;
    return glm::mix(glm::mix(heights[i],heights[i+1],v.x-x),
                    glm::mix(heights[i+width],heights[i+width+1],v.x-x),v.y-y);
  }
};

} // namespace cave::carver
