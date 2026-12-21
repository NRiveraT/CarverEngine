#pragma once
#include "SkyVolume.h"
#include <engine/scene/MeshData.h>
#include "../../../shaders/tile_depth.hlsli"
#include <algorithm>
#include <limits>
#include <span>

namespace cave {

// A proxy can be geometrically perfect and still remove a sunlit vertex.
// Store the interpolation the replacement triangle would give that vertex.
// Built once with the real index suffix. No camera work or GPU storage.
struct TerrainProxy {
  using V=glm::vec3;
  struct Witness {
    uint16_t point,a,b,c,u,v;
  };
  static_assert(sizeof(Witness)==12);
  std::vector<Witness> checks;
  std::weak_ptr<const SkyVolume> checked;
  unsigned base=~0u;
  static constexpr float reject=std::numeric_limits<float>::infinity();
  float error=reject;
  size_t Bytes() const { return sizeof(TerrainProxy)+checks.capacity()*sizeof(Witness); }

  // Closest point on abc in barycentric coordinates. Handle degenerate
  // triangles in the caller. Test edges too at non-planar simplifications.
  static V Closest(V p,V a,V b,V c) {
    const V ab=b-a,ac=c-a;
    const float d1=glm::dot(ab,p-a),d2=glm::dot(ac,p-a);
    if(d1<=0 && d2<=0) return {1,0,0};
    const float d3=glm::dot(ab,p-b),d4=glm::dot(ac,p-b);
    if(d3>=0 && d4<=d3) return {0,1,0};
    const float vc=d1*d4-d3*d2;
    if(vc<=0 && d1>=0 && d3<=0) {
      const float t=d1/(d1-d3);
      return {1-t,t,0};
    }
    const float d5=glm::dot(ab,p-c),d6=glm::dot(ac,p-c);
    if(d6>=0 && d5<=d6) return {0,0,1};
    const float vb=d5*d2-d1*d6;
    if(vb<=0 && d2>=0 && d6<=0) {
      const float t=d2/(d2-d6);
      return {1-t,0,t};
    }
    const float va=d3*d6-d5*d4;
    if(va<=0 && d4>=d3 && d5>=d6) {
      const float t=(d4-d3)/((d4-d3)+(d5-d6));
      return {0,1-t,t};
    }
    return V(va,vb,vc)/(va+vb+vc);
  }

  static std::shared_ptr<TerrainProxy> Build(const MeshData& mesh,
      std::span<const uint32_t> original,std::span<const uint32_t> coarse,size_t budget) {
    if(budget<sizeof(TerrainProxy) || original.empty() || coarse.empty() ||
       coarse.size()%3 || mesh.vertices.size()>65536) return {};
    // Input indices are validated by ClusterLod. Both hierarchy levels
    // are simplified from their full leaf interval, never the last proxy.
    std::vector<uint8_t> dropped(mesh.vertices.size());
    for(auto id:original) dropped[id]=1;
    for(auto id:coarse) dropped[id]=0;
    size_t count=0;
    for(auto id:original) if(dropped[id]==1) {dropped[id]=2; ++count;}
    if(count>(budget-sizeof(TerrainProxy))/sizeof(Witness)) return {};
    auto result=std::make_shared<TerrainProxy>();
    result->checks.reserve(count);
    if(result->Bytes()>budget) return {};
    const auto pos=[&](unsigned id){return mesh.vertices[id].position;};
    for(auto id:original) if(dropped[id]) {
      dropped[id]=0;
      const V p=pos(id);
      float best=reject;
      Witness hit{};
      for(size_t j=0;j<coarse.size();j+=3) {
        const auto ia=coarse[j],ib=coarse[j+1],ic=coarse[j+2];
        const V a=pos(ia),b=pos(ib),c=pos(ic);
        const V lower=glm::max(glm::max(glm::min(a,glm::min(b,c))-p,
                           p-glm::max(a,glm::max(b,c))),V(0));
        if(glm::dot(lower,lower)>=best) continue;
        const V n=glm::cross(b-a,c-a);
        if(glm::dot(n,n)<1.e-18f) continue;
        const V w=Closest(p,a,b,c);
        const V offset=w.x*a+w.y*b+w.z*c-p;
        const float d=glm::dot(offset,offset);
        if(!(d<best)) continue;
        best=d;
        const auto u=std::clamp(std::lround(w.y*65535),0L,65535L);
        const auto v=std::clamp(std::lround(w.z*65535),0L,65535L-u);
        hit={uint16_t(id),uint16_t(ia),uint16_t(ib),uint16_t(ic),uint16_t(u),uint16_t(v)};
      }
      if(!std::isfinite(best)) return {};
      result->checks.push_back(hit);
    }
    return result;
  }

  // Bound contrast after linear interpolation, separately for each bounce
  // band and accessibility. A bright feature lost entirely stays at full
  // detail. Smaller errors cost a fraction of a sample's world footprint.
  float Measure(const SkyVolume& volume,unsigned first,unsigned count) const {
    const auto total=TerrainCount(volume);
    if(!volume.preciseBounce || !total || first>=total || count>total-first ||
       !ValidSurfaceVolume(volume)) return reject;
    const auto stride=14400u*((volume.dims.z-8)/2);
    const auto* bytes=volume.texels.data()+4*(8*14400+TerrainStart(volume)+first);
    static const auto linear=[] {
      std::array<float,256> lut{};
      for(unsigned i=0;i<256;++i) lut[i]=(std::exp2(i*(TILE_LOG_STOPS/255.f))-1)/TILE_LOG_SCALE;
      return lut;
    }();
    float peak=0;
    for(const auto& h:checks) {
      if(std::max({h.point,h.a,h.b,h.c})>=count) return reject;
      const float u=h.u/65535.f,v=h.v/65535.f;
      for(unsigned layer=0;layer<2;++layer) {
        const auto* data=bytes+4*layer*stride;
        if(!layer && std::min({data[h.point*4+3],data[h.a*4+3],data[h.b*4+3],data[h.c*4+3]})<253)
          return reject;
        for(unsigned c=0;c<3+layer;++c) {
          auto at=[&](unsigned i) {
            const auto value=data[4*i+c];
            return c==3 ? value/255.f : linear[value];
          };
          const float target=at(h.point),predicted=(1-u-v)*at(h.a)+u*at(h.b)+v*at(h.c);
          // At the 2.5% tolerance, ignore about 0.0001 linear units near
          // black. A 0.001 change already spans several display codes.
          // AO is already normalised to its full physical range.
          constexpr float darkFloor=.004f;
          const float delta=std::abs(target-predicted);
          peak=std::max(peak,c==3 ? delta : delta/(darkFloor+target+predicted));
        }
      }
    }
    return peak>.65f ? reject : volume.cell*std::max(0.f,peak-.025f);
  }
};

} // namespace cave
