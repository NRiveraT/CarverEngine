#pragma once
#include <engine/gpu/SkyVolume.h>
#include <array>
#include <cmath>

namespace cave {
// Slot 15 is CPU diagnostic metadata. Slot zero alpha is authoritative
// for occupancy, exactly as it is for the GPU. Never use sky-grid addressing.
struct StaticProbeDebug {
  enum State : uint8_t { Unknown, Skipped, Rock, Solid, TooClose, Active, Error };
  glm::vec3 position{};
  std::array<glm::vec3,6> lobes{};
  State state=Unknown;
  unsigned hits=0, rays=96, bounces=1;
  bool valid=false;

  // Zero is the nominal lattice position. Other codes move along one
  // signed axis by at most 0.45 cells, in steps of 0.01125 cells.
  static glm::vec3 Offset(unsigned code) {
    glm::vec3 offset(0);
    if(code && code<=240) {
      const auto k=(code-1)/40;
      offset[k/2]=(k&1?-1.f:1.f)*((code-1)%40+1)*(.45f/40);
    }
    return offset;
  }
  static glm::ivec3 Grid(const SkyVolume& v) {
    if(v.layout!=SurfaceLayout::StaticProbes || !ValidSurfaceVolume(v)) return {};
    if(v.probeGrid.x) return v.probeGrid;
    return v.dims/glm::ivec3(4,4,1);
  }
  static StaticProbeDebug Read(const SkyVolume& v,glm::ivec3 q) {
    StaticProbeDebug p;
    if(glm::any(glm::lessThan(q,glm::ivec3(0))) || glm::any(glm::greaterThanEqual(q,Grid(v)))) return p;
    p.position=v.origin+glm::vec3(q)*v.cell;
    const auto g=v.probeGrid;
    auto start=(size_t(q.z)*v.dims.y+4*q.y)*v.dims.x+4*q.x;
    if(g.x) {
      const auto* entry=&v.texels[4*((q.z*g.y+q.y)*g.x+q.x)];
      const unsigned slot=entry[0]+256u*entry[1];
      if(!slot) {
        p.state=entry[2]<Active?State(entry[2]):Error;
        return p;
      }
      start=size_t(g.x)*g.y*g.z+24*(slot-1);
      if(start+24>v.texels.size()/4) {p.state=Error;return p;}
    }
    auto pixel=[&](int k){return &v.texels[4*(start+(g.x?(k==15?22:k):(k/4)*v.dims.x+k%4))];};
    const auto* info=pixel(15);
    p.valid=pixel(0)[3]!=0;
    if(p.valid) p.position+=v.cell*Offset(g.x?v.texels[4*((q.z*g.y+q.y)*g.x+q.x)+3]:pixel(14)[3]);
    p.state=info[0]<=Active ? State(info[0]):Error;
    p.hits=info[1];
    if(info[2]) p.rays=info[2];
    if(info[3]) p.bounces=info[3];
    if(p.state!=Unknown && ((p.state==Active)!=p.valid || p.hits>p.rays || p.rays>192 || p.bounces>4)) p.state=Error;
    for(int k=0;k<6;++k) {
      const auto* t=pixel(k);
      if((t[3]!=0)!=p.valid) p.state=Error;
      if(p.valid) for(int c=0;c<3;++c) p.lobes[k][c]=(std::exp2(16.f*t[c]/255.f)-1.f)/256.f;
    }
    return p;
  }
  glm::vec3 Evaluate(glm::vec3 n) const {
    glm::vec3 light(0);
    for(int k=0;k<3;++k) light+=n[k]*n[k]*lobes[2*k+(n[k]<0)];
    return light;
  }
};
} // namespace cave
