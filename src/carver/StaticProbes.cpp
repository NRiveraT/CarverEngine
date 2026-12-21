#include "BakeDirect.h"
#include <engine/gpu/StaticProbeDebug.h>
#include <array>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace cave::carver {
namespace {
using V = glm::vec3;
constexpr unsigned rays=96, bins=16;
constexpr size_t maxGrid=65536;
using Lobes=std::array<V,6>;
// The transient linear data and final packed field stay below the existing
// 12 MiB working allocation. No spatial grid or adjacency list survives.
static_assert(maxGrid*(sizeof(Lobes)+64)<=12u*1024*1024);
static_assert(maxGrid*16<=12*kSurfaceCells);

struct Direction {
  V dir;
  std::array<float,bins> weight{};
};

// Match the octahedral lookup in static_probes.hlsli. Compute normalized
// cosine-power lobes once, before workers touch the immutable scene.
std::array<Direction,rays> Directions() {
  std::array<Direction,rays> table{};
  for(unsigned i=0;i<rays;++i) {
    const float y=1-(i+.5f)*2/rays, r=std::sqrt(1-y*y), a=i*2.39996323f;
    table[i].dir={r*std::cos(a),y,r*std::sin(a)};
  }
  for(unsigned b=0;b<bins;++b) {
    const float x=(b%4+.5f)*.5f-1, y=(b/4+.5f)*.5f-1;
    V n(x,y,1-std::abs(x)-std::abs(y));
    if(n.z<0) {
      n.x=std::copysign(1-std::abs(y),x);
      n.y=std::copysign(1-std::abs(x),y);
    }
    n=glm::normalize(n);
    float sum=0;
    for(auto& ray:table) {
      float a=std::max(glm::dot(ray.dir,n),0.f);
      a*=a; a*=a; a*=a; a*=a;
      sum+=ray.weight[b]=a;
    }
    for(auto& ray:table) ray.weight[b]/=sum;
  }
  return table;
}

uint8_t Byte(float x) {
  return uint8_t(std::lround(std::clamp(x,0.f,1.f)*255.f));
}

// Keep an air sample beyond the outer surfaces. Fit all three dimensions
// together. A distant object can reduce detail but cannot truncate a room.
std::shared_ptr<SkyVolume> ProbeGrid(const Aabb& box) {
  const V size=box.max-box.min;
  if(!glm::all(glm::greaterThanEqual(size,V(0))) || !std::isfinite(glm::length(size)))
    throw std::runtime_error("Invalid bounds for probe lighting.");
  float cell=1.25f;
  for(int iteration=0;iteration<96;++iteration,cell*=1.125f) {
    const V extent=glm::ceil(size/cell)+V(3);
    if(glm::any(glm::greaterThan(extent,V(256,256,1024)))) continue;
    const glm::ivec3 d(extent);
    const size_t count=size_t(d.x)*d.y*d.z;
    if(count>maxGrid) continue;
    auto volume=std::make_shared<SkyVolume>();
    volume->layout=SurfaceLayout::StaticProbes;
    volume->cell=cell;
    volume->origin=box.min+(size-(V(d)-1.f)*cell)*.5f;
    volume->dims=d*glm::ivec3(4,4,1);
    volume->texels.resize(count*64);
    return volume;
  }
  throw std::length_error("Level bounds exceed the probe grid range.");
}
} // namespace

std::shared_ptr<SurfelSet> WorldLighting::BakeStaticProbes(const SurfelLighting& env,
    const std::atomic<bool>* cancel,std::atomic<unsigned>* progress) {
  auto stopped=[&] {return cancel && cancel->load();};
  if(stopped() || !Prepare(cancel)) return {};
  auto field=ProbeGrid(bounds_);
  const auto d=field->dims/glm::ivec3(4,4,1);
  const unsigned count=unsigned(field->texels.size()/64);
  const auto lights=bake::Emitters(env);
  const auto table=Directions();
  std::vector<Lobes> linear(count);
  const float cell=field->cell, diagonal=std::sqrt(3.f)*cell;
  const float reach=glm::length(bounds_.max-bounds_.min)+4*cell;
  // Grid coordinates are logical probes. Expand X and Y just once into
  // physical texels. Both passes share this checked addressing function.
  auto tile=[&](glm::ivec3 p) {
    const auto i=4*((size_t(p.z)*field->dims.y+4*p.y)*field->dims.x+4*p.x);
    if(i+4*(3*field->dims.x+4)>field->texels.size())
      throw std::out_of_range("Static probe tile outside volume");
    return field->texels.data()+i;
  };
  auto traceProbe=[&](unsigned id) {
    const int x=id%d.x,y=(id/d.x)%d.y,z=id/(d.x*d.y);
    const V p=field->origin+V(x,y,z)*cell;
    auto* dst=tile({x,y,z});
    auto pixel=[&](int k) {
      return dst+4*((k/4)*field->dims.x+k%4);
    };
    auto* info=pixel(15);
    if(!NearSurface(Aabb{p,p}.Inflated(1.25f*cell))) {info[0]=StaticProbeDebug::Skipped;return false;}
    if(InRock(p,diagonal)) {info[0]=StaticProbeDebug::Rock;return false;}
    std::array<glm::vec4,6> irradiance{};
    std::array<glm::vec2,bins> depth{};
    // An average depth cannot represent a thin wall beside an opening.
    // Find broad, planar axial blockers and confirm extent with the same
    // sphere rays used for radiance. Leave curved surfaces to the moments.
    std::array<float,6> limit{};
    std::array<unsigned,6> support{};
    for(int k=0;k<6;++k) {
      V dir(0),n(0);
      dir[k/2]=(k&1)?-1.f:1.f;
      float t=1.5f*cell;
      if(Trace(0,p,dir,dir,t,&n) && glm::dot(n,dir)<-.999999f) limit[k]=t;
    }
    for(unsigned i=0;i<rays;++i) {
      if((i&15)==0 && stopped()) return false;
      const V dir=table[i].dir;
      float t=reach;
      V incoming(0),normal{};
      SurfaceSample hit{};
      bool inside=false;
      if(Trace(0,p,dir,1.f/dir,t,&normal,nullptr,&inside,nullptr,nullptr,&hit)) {
        // Trace resolves alpha and flips the hit normal for two-sided sheets.
        // Reject points inside a solid, including grazing grid coincidences.
        if(inside) {info[0]=StaticProbeDebug::Solid;return false;}
        if(t<.0125f*cell) {info[0]=StaticProbeDebug::TooClose;return false;}
        ++info[1];
        if(normal!=V(0)) {
          for(int axis=0;axis<3;++axis) {
            const int k=2*axis+(dir[axis]<0);
            if(limit[k]>0 && std::abs(normal[axis])>.999999f &&
               std::abs(std::abs(dir[axis])*t-limit[k])<.001f*cell) ++support[k];
          }
          const auto q=p+dir*t;
          const auto a=glm::abs(q);
          const V origin=q+normal*std::max(.0002f,4*std::numeric_limits<float>::epsilon()*std::max({a.x,a.y,a.z}));
          const int choice=lights.size()>4 ? int((i*2654435761u+id)%lights.size()) : -1;
          V light=bake::Incident(*this,origin,normal,env,lights,reach,choice);
          // Sample sky at the first hit only. The receiver's own sky
          // and all direct lighting are still evaluated by the renderer.
          const V s=normal+table[(i*37+id*17)%rays].dir;
          if(s.y>0 && glm::dot(s,s)>1.e-10f) {
            const V w=glm::normalize(s);
            float far=reach;
            if(!Occluded(origin,w,far)) light+=glm::max(V(0),glm::mix(env.skyHorizon,env.skyTop,w.y));
          }
          incoming=hit.emission+hit.diffuse*light;
        }
      }
      for(unsigned axis=0;axis<3;++axis)
        irradiance[axis*2+(dir[axis]<0)]+=glm::vec4(incoming,1)*std::abs(dir[axis]);
      const float r=std::min(1.f,t/diagonal);
      for(unsigned b=0;b<bins;++b) depth[b]+=glm::vec2(r,r*r)*table[i].weight[b];
    }
    for(int k=0;k<6;++k) {
      linear[id][k]=V(irradiance[k])/irradiance[k].a;
      const uint8_t bound=support[k]>=3?std::max<uint8_t>(1,Byte(limit[k]/(1.5f*cell))):255;
      // Both sign lobes share a nonzero -axis bound in alpha. Zero means
      // invalid. +axis bounds share one extra load across all three axes.
      if(k&1) pixel(k)[3]=pixel(k-1)[3]=bound;
      else pixel(14)[k/2]=bound;
    }
    for(int k=0;k<16;++k) {
      auto* out=pixel(6+k/2)+2*(k%2);
      out[0]=Byte(depth[k].x);
      out[1]=Byte(depth[k].y);
    }
    info[0]=StaticProbeDebug::Active;
    return true;
  };
  std::atomic<unsigned> next{},active{},done{};
  std::atomic<bool> failed{};
  std::exception_ptr failure;
  std::mutex errorLock;
  auto worker=[&] {
    try {
      while(!failed.load() && !stopped()) {
        const auto id=next.fetch_add(1);
        if(id>=count) return;
        if(traceProbe(id)) ++active;
        const unsigned n=++done;
        if(progress && (n&63)==0) progress->store(78*n/count);
      }
    } catch(...) {
      std::lock_guard lock(errorLock);
      if(!failure) failure=std::current_exception();
      failed=true;
    }
  };
  // The disk page cache has one owner. Match the path tracer's worker cap.
  const auto cores=std::thread::hardware_concurrency();
  const auto workers=Paged()?1u:std::min(8u,cores>2?cores-2:1u);
  {
    std::vector<std::jthread> threads;
    for(unsigned i=1;i<workers;++i) threads.emplace_back(worker);
    worker();
  }
  if(failure) std::rethrow_exception(failure);
  if(stopped()) return {};
  // A small opening is easy for an individual sphere of rays to miss.
  // Reconstruct the low frequency lobes in linear space from one immutable
  // ring of unobstructed neighbours. Keep visibility local to each origin.
  for(unsigned id=0;id<count;++id) {
    if((id&63)==0) {
      if(stopped()) return {};
      if(progress) progress->store(78+21*id/count);
    }
    const glm::ivec3 p(id%d.x,(id/d.x)%d.y,id/(d.x*d.y));
    auto* dst=tile(p);
    if(!dst[3]) continue;
    Lobes smooth=linear[id];
    const V origin=field->origin+V(p)*cell;
    float total=1;
    for(int j=0;j<27;++j) {
      if(j==13) continue;
      const glm::ivec3 q=p+glm::ivec3(j%3-1,(j/3)%3-1,j/9-1);
      if(glm::any(glm::lessThan(q,glm::ivec3(0))) || glm::any(glm::greaterThanEqual(q,d)) ||
         !tile(q)[3]) continue;
      const V delta=V(q-p);
      const float dist=glm::length(delta);
      float t=dist*cell;
      if(Occluded(origin,delta/dist,t)) continue;
      const float weight=1.f/(1.f+glm::dot(delta,delta));
      const auto& l=linear[(q.z*d.y+q.y)*d.x+q.x];
      for(int k=0;k<6;++k) smooth[k]+=weight*l[k];
      total+=weight;
    }
    for(int k=0;k<6;++k) {
      auto* out=dst+4*(k%4+field->dims.x*(k/4));
      for(int c=0;c<3;++c) out[c]=Byte(std::log2(1+std::max(0.f,smooth[k][c]/total)*256.f)/16.f);
    }
  }
  field->occupiedCells=active.load();
  if(!field->occupiedCells || !ValidSurfaceVolume(*field))
    throw std::runtime_error("No usable lighting probes. Check static geometry.");
  auto result=std::make_shared<SurfelSet>();
  result->preview=field;
  result->targetSpacing=cell;
  result->completedPasses=1;
  if(progress) progress->store(100);
  return result;
}
} // namespace cave::carver
