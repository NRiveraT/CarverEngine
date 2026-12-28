#pragma once
#include <land/LandFile.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace cave::carver {

// The heights of a solved mountain with what grows and lies on it, ready to be read by the rock, collision and paths.
struct LandMap {
  land::LandFile file;
  uint64_t id=0;                    // which land this is. Rock made from another id is out of date
  float lowest=0, highest=0;
  static constexpr int tile=16;
  std::vector<glm::vec2> range;     // lowest and highest point of every tile of 16 x 16 points
  std::vector<uint8_t> turf, scree; // how much of the ground is grown over, or loose stone

  int Points() const { return file.points; }
  float Step() const { return file.step; }
  float Size() const { return (file.points-1)*file.step; }

  LandMap(land::LandFile source,uint64_t name): file(std::move(source)),id(name) {
    Measure();
    Cover();
  }
  // Level ground, until the first heights are there
  static std::shared_ptr<const LandMap> Flat(float size) {
    land::Land a;
    a.points=17;
    a.step=size/16;
    a.feature=size;
    for (auto* map : {&a.height,&a.flow,&a.loose,&a.wear,&a.stream,&a.road}) map->assign(17*17,0.f);
    return std::make_shared<LandMap>(land::LandFile(a,0),1);
  }

  // Loose stone lies where rock came down, in the beds of streams and on roads. Grass holds on ground that is not too steep, higher up only
  // in hollows, and it climbs steeper where water gathers. Lengths belong to a range 512 m wide and shrink with it.
  void Cover() {
    const int n=file.points;
    const float step=file.step, unit=file.feature/512;
    turf.resize(file.height.size());
    scree.resize(file.height.size());
    // Narrow borders: the simplifier must keep every triangle in which the mix of materials changes.
    const auto crisp=[](float w) { return glm::smoothstep(.36f,.64f,w); };
    float area[256], metres[256];
    for (int v=0;v<256;++v) { area[v]=land::LandFile::Area(uint8_t(v))/(unit*unit); metres[v]=land::LandFile::Metres(uint8_t(v)); }
    const int r=std::max(1,int(1.f/step+.5f));
    for (int y=0;y<n;++y) for (int x=0;x<n;++x) {
      const size_t i=size_t(y)*n+x;
      const auto at=[&](int a,int b) { return file.Height(size_t(std::clamp(b,0,n-1))*n+std::clamp(a,0,n-1)); };
      const float slope=glm::length(glm::vec2(at(x+r,y)-at(x-r,y),at(x,y+r)-at(x,y-r)))/(2*r*step);
      const float flow=area[file.flow[i]], loose=metres[file.loose[i]], above=metres[file.stream[i]]/unit;
      const float wet=glm::smoothstep(1.5f,4.f,std::log10(std::max(flow,1.f)));
      const float bed=glm::smoothstep(1500.f,5000.f,flow)*(1-glm::smoothstep(.3f,.9f,above));
      const float high=glm::smoothstep(55.f,105.f,file.Height(i));
      const float steepest=glm::mix(.86f,.5f,high)+.22f*wet+.06f*std::min(metres[file.wear[i]]/unit,2.f);
      const float grass=(1-glm::smoothstep(steepest-.14f,steepest+.10f,slope))*(1-bed)*(1-.8f*high);
      const float fallen=glm::smoothstep(.15f,.8f,loose)*glm::smoothstep(.40f,.62f,slope)*(1-glm::smoothstep(.95f,1.2f,slope));
      const float stone=crisp(std::max({bed,fallen,file.road[i]/255.f}));
      scree[i]=uint8_t(255*stone+.5f);
      turf[i]=uint8_t(255*std::min(crisp(grass),1-stone)+.5f);
    }
  }

  void Measure() {
    const int n=file.points, w=(n+tile-1)/tile;
    range.assign(size_t(w)*w,{1e9f,-1e9f});
    for (int y=0;y<n;++y) for (int x=0;x<n;++x) {
      auto& r=range[size_t(y/tile)*w+x/tile];
      const float v=file.Height(size_t(y)*n+x);
      r={std::min(r.x,v),std::max(r.y,v)};
    }
    lowest=1e9f; highest=-1e9f;
    for (const auto r : range) { lowest=std::min(lowest,r.x); highest=std::max(highest,r.y); }
    const float swing=.25f*(highest-lowest); // the cubic can pass its points, at most by an eighth of the largest difference in each direction
    lowest-=std::min(swing,2.f);
    highest+=std::min(swing,2.f);
  }
  // Lowest and highest height inside a rectangle: a chunk must not miss a peak that lies between its own points.
  glm::vec2 Range(glm::vec2 lo,glm::vec2 hi) const {
    const int n=file.points, w=(n+tile-1)/tile;
    const auto a=glm::clamp(glm::ivec2(glm::floor(lo/file.step))-2,glm::ivec2(0),glm::ivec2(n-1))/tile;
    const auto b=glm::clamp(glm::ivec2(glm::ceil(hi/file.step))+2,glm::ivec2(0),glm::ivec2(n-1))/tile;
    glm::vec2 r{1e9f,-1e9f};
    for (int y=a.y;y<=b.y;++y) for (int x=a.x;x<=b.x;++x) r={std::min(r.x,range[size_t(y)*w+x].x),std::max(r.y,range[size_t(y)*w+x].y)};
    return r;
  }

  // Interpolating cubic (Catmull-Rom): the slope has no jumps, and four equal values in a row give exactly that value.
  float Sample(glm::vec2 p) const {
    const int n=file.points;
    const auto v=glm::clamp(p/file.step,glm::vec2(0),glm::vec2(float(n-1)));
    const int x=std::min(int(v.x),n-2), y=std::min(int(v.y),n-2);
    const auto cubic=[](float a,float b,float c,float d,float t) { return b+.5f*t*((c-a)+t*((2*(a-b)+4*(c-b)-(d-b))+t*(3*(b-c)+(d-a)))); };
    float row[4];
    for (int j=0;j<4;++j) {
      const uint16_t* h=file.height.data()+size_t(std::clamp(y+j-1,0,n-1))*n;
      row[j]=cubic(h[std::max(x-1,0)],h[x],h[x+1],h[std::min(x+2,n-1)],v.x-x);
    }
    return file.low+file.unit*cubic(row[0],row[1],row[2],row[3],v.y-y);
  }
  // x: grass, y: loose stone. The rest is bare rock.
  glm::vec2 Ground(glm::vec2 p) const {
    const int n=file.points;
    const auto v=glm::clamp(p/file.step,glm::vec2(0),glm::vec2(float(n-1)));
    const int x=std::min(int(v.x),n-2), y=std::min(int(v.y),n-2);
    const size_t i=size_t(y)*n+x;
    const auto read=[&](const std::vector<uint8_t>& m) { return glm::mix(glm::mix(float(m[i]),float(m[i+1]),v.x-x),glm::mix(float(m[i+n]),float(m[i+n+1]),v.x-x),v.y-y)/255.f; };
    return {read(turf),read(scree)};
  }
};

} // namespace cave::carver
