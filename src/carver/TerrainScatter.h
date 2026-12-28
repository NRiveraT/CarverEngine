#pragma once
#include <carver/CaveMesh.h>
#include <engine/scene/Scatter.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace cave::carver {
struct ScatterPlacement {
  glm::mat4 model{1.f};
  glm::vec3 base{};
  float thinning=0;
};

// Stable cell positions come from the published terrain, independently
// of the camera or the current streamed detail set.
namespace dressing {
inline uint32_t CellHash(uint32_t n)
{
  n^=n>>16;
  n*=0x7feb352du;
  n^=n>>15;
  n*=0x846ca68bu;
  return n^(n>>16);
}

inline float ScatterUnit(uint32_t seed,uint32_t stream)
{
  return float(CellHash(seed+0x9e3779b9u*stream)>>8)*(1.f/16777216.f);
}

inline glm::vec2 ScatterXZ(glm::vec3 p) { return {p.x,p.z}; }

inline bool OnTrail(const TerrainField* terrain,glm::vec3 p,float margin)
{
  if (!terrain) return false;
  for (const auto& form:terrain->Forms()) {
    if (form.spans.empty() || form.bounds.Distance(p)>margin+3.f) continue;
    constexpr size_t group=TerrainField::spanGroupSize;
    for (size_t i=0;i<form.spans.size();++i) {
      if (i%group==0 && form.groups[i/group].Distance(p)>margin+3.f) {
        i+=group-1;
        continue;
      }
      const auto& span=form.spans[i];
      if (span.bounds.Distance(p)>margin+3.f) continue;
      const auto edge=ScatterXZ(span.b-span.a), offset=ScatterXZ(p-span.a);
      const float t=glm::clamp(glm::dot(edge,offset)/std::max(1.e-8f,glm::dot(edge,edge)),0.f,1.f);
      const float half=glm::mix(span.start.width,span.end.width,t)*.5f;
      const float bank=std::abs(glm::mix(span.start.bankDeg,span.end.bankDeg,t));
      if (glm::length(offset-edge*t)<=half+margin &&
          std::abs(p.y-glm::mix(span.a.y,span.b.y,t))<=3.f+half*std::tan(glm::radians(bank))) return true;
    }
  }
  return false;
}

struct DressingCell {
  glm::vec3 p{},normal{};
  uint32_t seed=0;
  bool enabled=false, covered=false;
};

// One bounded projection pass per dirty rule. The screen and the
// unordered chunk traversal must not decide which surface is highest.
inline std::string ScatterCells(const ScatterRule& rule,glm::vec3 spawn,const ChunkMap& chunks,
                         float voxel,const TerrainField* terrain,std::vector<ScatterPlacement>& out)
{
  out.clear();
  if (!rule.enabled) return {};
  if (!ValidScatter(rule) || !std::isfinite(voxel) || voxel<=0) return "Invalid scatter settings.";
  const float step=rule.spacing;
  const glm::ivec2 lo(glm::floor((rule.center-rule.radius)/step));
  const glm::ivec2 hi(glm::floor((rule.center+rule.radius)/step));
  const auto dims=hi-lo+glm::ivec2(1);
  const size_t count=size_t(dims.x)*size_t(dims.y);
  if (count>ScatterData::maxCells) return "The area has too many cells. Use larger cells or a smaller radius.";
  std::vector<DressingCell> cells(count);
  auto at=[&](int x,int z)->DressingCell& {
    return cells[size_t(z-lo.y)*dims.x+(x-lo.x)];
  };
  for (int z=lo.y;z<=hi.y;++z) for (int x=lo.x;x<=hi.x;++x) {
    auto& c=at(x,z);
    c.seed=CellHash(uint32_t(rule.seed)^CellHash(uint32_t(x))^CellHash(uint32_t(z)+0x5f356495u));
    if (ScatterUnit(c.seed,1)>=rule.density) continue;
    // At least half a cell between any two centres in this rule.
    c.p={(float(x)+.25f+.5f*ScatterUnit(c.seed,2))*step,0,
         (float(z)+.25f+.5f*ScatterUnit(c.seed,3))*step};
    c.enabled=glm::distance(ScatterXZ(c.p),rule.center)<=rule.radius;
  }

  auto cross=[](glm::vec2 a,glm::vec2 b) {return a.x*b.y-a.y*b.x;};
  size_t remaining=20000000;
  for (const auto& [key,chunk]:chunks) {
    const auto box=ChunkBounds(key,voxel);
    const float pad=rule.radius+2.f*voxel;
    if (glm::any(glm::lessThan(ScatterXZ(box.max),rule.center-pad)) ||
        glm::any(glm::greaterThan(ScatterXZ(box.min),rule.center+pad))) continue;
    const auto& mesh=chunk.mesh;
    for (size_t i=0;i+2<mesh.indices.size();i+=3) {
      if (mesh.indices[i]>=mesh.vertices.size() || mesh.indices[i+1]>=mesh.vertices.size() ||
          mesh.indices[i+2]>=mesh.vertices.size()) return "Invalid terrain triangle.";
      const auto& va=mesh.vertices[mesh.indices[i]];
      const auto& vb=mesh.vertices[mesh.indices[i+1]];
      const auto& vc=mesh.vertices[mesh.indices[i+2]];
      const auto a=ScatterXZ(va.position), b=ScatterXZ(vb.position), c=ScatterXZ(vc.position);
      // Reject malformed positions before converting projected cells to integers.
      auto valid=[](const auto& v){
        return glm::all(glm::lessThan(glm::abs(v.position),glm::vec3(1.e7f))) &&
               glm::all(glm::lessThan(glm::abs(v.normal),glm::vec3(2)));
      };
      if (!valid(va) || !valid(vb) || !valid(vc)) return "Invalid terrain vertex.";
      const float det=cross(b-a,c-a);
      if (std::abs(det)<1.e-9f) continue;
      const auto begin=glm::max(lo,glm::ivec2(glm::floor(glm::min(a,glm::min(b,c))/step)));
      const auto end=glm::min(hi,glm::ivec2(glm::floor(glm::max(a,glm::max(b,c))/step)));
      for (int z=begin.y;z<=end.y;++z) for (int x=begin.x;x<=end.x;++x) {
        if (!remaining--) return "Projection limit reached. Reduce the radius.";
        auto& cell=at(x,z);
        if (!cell.enabled) continue;
        const auto delta=ScatterXZ(cell.p)-a;
        const float u=cross(delta,c-a)/det, v=cross(b-a,delta)/det;
        if (u<0 || v<0 || u+v>1) continue;
        const float y=(1-u-v)*va.position.y + u*vb.position.y + v*vc.position.y;
        if (y<rule.altitude.x || y>rule.altitude.y || (cell.covered && y<cell.p.y)) continue;
        const auto normal=(1-u-v)*va.normal + u*vb.normal + v*vc.normal;
        if (!(normal.y>1.e-6f)) continue;
        const auto unit=glm::normalize(normal);
        if (cell.covered && y==cell.p.y &&
            std::tie(unit.y,unit.x,unit.z)<=std::tie(cell.normal.y,cell.normal.x,cell.normal.z)) continue;
        cell.p.y=y;
        cell.normal=unit;
        cell.covered=true;
      }
    }
  }

  // A fixed random rank avoids trimming just one edge of a dense patch.
  std::sort(cells.begin(),cells.end(),[](const auto& a,const auto& b){return a.seed<b.seed;});
  for (const auto& c:cells) {
    if (!c.covered) continue;
    const float slope=glm::degrees(std::acos(glm::clamp(c.normal.y,0.f,1.f)));
    if (slope<rule.slope.x || slope>rule.slope.y || glm::distance(c.p,spawn)<2.f) continue;
    bool allowed=!rule.paintedOnly;
    for (const auto& stamp:rule.stamps)
      if (glm::distance(c.p,stamp.center)<=stamp.radius) allowed=stamp.include;
    if (!allowed || OnTrail(terrain,c.p,rule.pathMargin)) continue;
    if (out.size()>=ScatterData::maxInstances) return "This rule stops at "+std::to_string(ScatterData::maxInstances)+" copies. Use larger cells or a smaller radius.";
    const float size=glm::mix(rule.scale.x,rule.scale.y,ScatterUnit(c.seed,4));
    const float yaw=6.283185307f*ScatterUnit(c.seed,5);
    const auto up=rule.align?c.normal:glm::vec3(0,1,0);
    const auto ref=std::abs(up.z)>.95f?glm::vec3(1,0,0):glm::vec3(0,0,1);
    const auto side=glm::normalize(glm::cross(up,ref));
    const auto x=std::cos(yaw)*side+std::sin(yaw)*glm::cross(side,up);
    // The built-in stone is a flattened unit sphere. Imported assets
    // retain the source pivot and scale, plus the authored burial offset.
    const bool stone=rule.model.empty();
    auto& p=out.emplace_back();
    p.base=c.p;
    p.thinning=ScatterUnit(c.seed,6);
    p.model[0]=glm::vec4(x*size,0);
    p.model[1]=glm::vec4(up*size*(stone?.55f:1.f),0);
    p.model[2]=glm::vec4(glm::cross(x,up)*size*(stone?.79f:1.f),0);
    p.model[3]=glm::vec4(c.p+up*(rule.offset+(stone?.16f*size:0.f)),1);
  }
  return {};
}

} // namespace dressing
} // namespace cave::carver
