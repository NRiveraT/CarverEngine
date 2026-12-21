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
constexpr unsigned bins=16;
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
std::vector<Direction> Directions(unsigned rays) {
  std::vector<Direction> table(rays);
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
template<class Classify,class Stopped>
std::shared_ptr<SkyVolume> ProbeGrid(const Aabb& box,int cm,Classify classify,Stopped stopped) {
  const V size=box.max-box.min;
  if(!glm::all(glm::greaterThanEqual(size,V(0))) || !std::isfinite(glm::length(size)))
    throw std::runtime_error("Invalid bounds for probe lighting.");
  // Start close enough to resolve gaps between props. Increase spacing
  // uniformly until the complete world fits the same fixed allocation.
  float cell=cm?std::clamp(cm,25,500)*.01f:.75f;
  for(int iteration=0;iteration<96;++iteration,cell*=1.125f) {
    const V extent=glm::ceil(size/cell)+V(3);
    if(stopped()) return {};
    if(glm::any(glm::greaterThan(extent,V(1024)))) continue;
    const glm::ivec3 d(extent);
    const size_t count=size_t(d.x)*d.y*d.z;
    const bool compact=count>maxGrid || d.x>256 || d.y>256;
    if(compact && (count>262144 || glm::any(glm::greaterThan(d,glm::ivec3(1023))))) continue;
    auto volume=std::make_shared<SkyVolume>();
    volume->layout=SurfaceLayout::StaticProbes;
    volume->cell=cell;
    volume->origin=box.min+(size-(V(d)-1.f)*cell)*.5f;
    if(compact) {
      // One logical address per lattice point followed by 24 texels per
      // candidate. Duplicating two bounds in each moment keeps the gather
      // at five loads, including indirection. Never publish a partial grid.
      constexpr size_t slice=256*256;
      const auto capacity=(16*slice-count)/24;
      volume->probeGrid=d;
      auto& data=volume->texels;
      data.reserve(4*16*slice);
      data.resize(4*count);
      unsigned slots=0;
      for(unsigned id=0;id<count;++id) {
        if((id&63)==0 && stopped()) return {};
        const V p=volume->origin+V(id%d.x,(id/d.x)%d.y,id/(d.x*d.y))*cell;
        const auto state=classify(p,cell);
        if(state!=StaticProbeDebug::Active) {data[4*id+2]=state;continue;}
        if(++slots>capacity) break;
        data[4*id]=uint8_t(slots);
        data[4*id+1]=uint8_t(slots>>8);
      }
      if(slots>capacity || !slots) continue;
      const auto slices=(count+24*slots+slice-1)/slice;
      volume->dims={256,256,int(slices)};
      data.resize(4*slices*slice);
      return volume;
    }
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
  auto classify=[&](V p,float cell) {
    if(!NearSurface(Aabb{p,p}.Inflated(1.25f*cell))) return StaticProbeDebug::Skipped;
    if(InRock(p,std::sqrt(3.f)*cell)) return StaticProbeDebug::Rock;
    return StaticProbeDebug::Active;
  };
  auto field=ProbeGrid(bounds_,env.probeSpacingCm,classify,stopped);
  if(!field) return {};
  const bool compact=field->probeGrid.x!=0;
  const auto d=compact?field->probeGrid:field->dims/glm::ivec3(4,4,1);
  const unsigned count=d.x*d.y*d.z;
  const auto lights=bake::Emitters(env);
  const unsigned rays=std::clamp(env.probeRays,32,192);
  const int bounces=std::clamp(env.probeBounces,1,4);
  const bool emissive=std::any_of(materials_.begin(),materials_.end(),[](const auto& m){
    return glm::any(glm::greaterThan(V(m.params.emission),V(0)));
  });
  const auto table=Directions(rays);
  std::vector<Lobes> linear(compact?(field->texels.size()/4-count)/24:count);
  const float cell=field->cell, diagonal=std::sqrt(3.f)*cell;
  const float reach=glm::length(bounds_.max-bounds_.min)+4*cell;
  auto slot=[&](unsigned id) {return field->texels[4*id]+256u*field->texels[4*id+1];};
  auto index=[&](unsigned id) {return compact?slot(id)-1:id;};
  auto tile=[&](unsigned id)->uint8_t* {
    if(compact) {
      if(!slot(id)) return nullptr;
      if(index(id)>=linear.size()) throw std::out_of_range("Invalid lighting probe index");
      return field->texels.data()+4*(count+24*index(id));
    }
    const unsigned x=id%d.x,y=(id/d.x)%d.y,z=id/(d.x*d.y);
    return field->texels.data()+4*((z*field->dims.y+4*y)*field->dims.x+4*x);
  };
  auto offset=[&](int k) {return 4*(compact?k:k/4*field->dims.x+k%4);};
  auto moveCode=[&](unsigned id,uint8_t* dst)->uint8_t& {
    return compact?field->texels[4*id+3]:dst[offset(14)+3];
  };
  auto traceProbe=[&](unsigned id) {
    const int x=id%d.x,y=(id/d.x)%d.y,z=id/(d.x*d.y);
    V p=field->origin+V(x,y,z)*cell;
    auto* dst=tile(id);
    if(!dst) return false;
    auto pixel=[&](int k) {return dst+offset(k);};
    auto* info=pixel(compact?22:15);
    info[2]=uint8_t(rays);
    info[3]=uint8_t(bounces);
    auto reject=[&](StaticProbeDebug::State reason) {
      info[0]=reason;
      if(compact) {
        auto* address=field->texels.data()+4*id;
        address[0]=address[1]=address[3]=0;
        address[2]=reason;
      }
      return false;
    };
    if(!compact) {
      const auto state=classify(p,cell);
      if(state!=StaticProbeDebug::Active) return reject(state);
    }
    // A regular lattice can put the only possible contributor inside a
    // solid. Seek a nearby air gap across its closest exit, then trace
    // again from exactly the quantized position used by the shader.
    float nearest=.43f*cell;
    unsigned move=0;
    for(int k=0;k<6;++k) {
      V dir(0),n{};
      dir[k/2]=(k&1)?-1.f:1.f;
      float t=nearest;
      bool inside=false;
      if(!Trace(0,p,dir,dir,t,&n,nullptr,&inside) || !inside) continue;
      float gap=.9f*cell;
      Trace(0,p+dir*(t+.001f*cell),dir,dir,gap,&n);
      if(gap<.04f*cell) continue;
      const int steps=std::clamp(int(std::lround((t+.5f*gap)/(.01125f*cell))),1,40);
      const unsigned code=1+k*40+steps-1;
      const V candidate=p+cell*StaticProbeDebug::Offset(code);
      if(InRock(candidate,diagonal)) continue;
      nearest=t;
      move=code;
    }
    moveCode(id,dst)=uint8_t(move);
    p+=cell*StaticProbeDebug::Offset(move);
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
        if(inside) return reject(StaticProbeDebug::Solid);
        if(t<.0125f*cell) return reject(StaticProbeDebug::TooClose);
        ++info[1];
        if(normal!=V(0)) {
          for(int axis=0;axis<3;++axis) {
            const int k=2*axis+(dir[axis]<0);
            if(limit[k]>0 && std::abs(normal[axis])>.999999f &&
               std::abs(std::abs(dir[axis])*t-limit[k])<.001f*cell) ++support[k];
          }
          V q=p+dir*t,throughput(1);
          // Independent deterministic dimensions for light selection and
          // continuation. The cosine PDF cancels the Lambertian cosine/pi.
          uint32_t seed=(id+1)*0x9e3779b9u^(i+1)*0x85ebca6bu;
          auto random=[&]() {
            uint32_t z=(seed+=0x9e3779b9u);
            z=(z^(z>>16))*0x7feb352du;
            z=(z^(z>>15))*0x846ca68bu;
            return z^(z>>16);
          };
          for(int depthIndex=0;;++depthIndex) {
            incoming+=throughput*hit.emission;
            if(depthIndex==bounces) break;
            throughput*=glm::clamp(hit.diffuse,0.f,1.f);
            if(throughput==V(0)) break;
            const auto a=glm::abs(q);
            const V origin=q+normal*std::max(.0002f,4*std::numeric_limits<float>::epsilon()*std::max({a.x,a.y,a.z}));
            const int choice=lights.size()>4?int((uint64_t(random())*lights.size())>>32):-1;
            incoming+=throughput*bake::Incident(*this,origin,normal,env,lights,reach,choice);
            const float y=1.f-2.f*(float(random()>>8)+.5f)/16777216.f;
            const float phi=float(random()>>8)*(6.283185307f/16777216.f);
            const float r=std::sqrt(std::max(0.f,1-y*y));
            const V s=normal+V(r*std::cos(phi),y,r*std::sin(phi));
            if(glm::dot(s,s)<=1.e-10f) break;
            const V w=glm::normalize(s);
            float far=reach;
            const bool last=depthIndex+1==bounces && !emissive;
            if(last && w.y<=0) break;
            if(last?Occluded(origin,w,far):Trace(0,origin,w,1.f/w,far,&normal,nullptr,nullptr,nullptr,nullptr,&hit)) {
              if(last || normal==V(0)) break;
              q=origin+w*far;
            } else {
              if(w.y>0) incoming+=throughput*glm::max(V(0),glm::mix(env.skyHorizon,env.skyTop,w.y));
              break;
            }
          }
        }
      }
      for(unsigned axis=0;axis<3;++axis)
        irradiance[axis*2+(dir[axis]<0)]+=glm::vec4(incoming,1)*std::abs(dir[axis]);
      const float r=std::min(1.f,t/diagonal);
      for(unsigned b=0;b<bins;++b) depth[b]+=glm::vec2(r,r*r)*table[i].weight[b];
    }
    for(int k=0;k<6;++k) {
      linear[index(id)][k]=V(irradiance[k])/irradiance[k].a;
      const uint8_t bound=support[k]>=(rays+31)/32?std::max<uint8_t>(1,Byte(limit[k]/(1.5f*cell))):255;
      // Both sign lobes share a nonzero -axis bound in alpha. Zero means
      // invalid. Indexed records share the positive limits with depth.
      if(k&1) pixel(k)[3]=pixel(k-1)[3]=bound;
      else if(!compact) pixel(14)[k/2]=bound;
      else if(k==2) field->texels[4*id+2]=bound;
      else for(int b=0;b<16;++b) pixel(6+b)[2+k/4]=bound;
    }
    for(int k=0;k<16;++k) {
      auto* out=compact?pixel(6+k):pixel(6+k/2)+2*(k%2);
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
    auto* dst=tile(id);
    if(!dst || !dst[3]) continue;
    Lobes smooth=linear[index(id)];
    const V shift=StaticProbeDebug::Offset(moveCode(id,dst));
    const V origin=field->origin+V(p)*cell+shift*cell;
    float total=1;
    for(int j=0;j<27;++j) {
      if(j==13) continue;
      const glm::ivec3 q=p+glm::ivec3(j%3-1,(j/3)%3-1,j/9-1);
      if(glm::any(glm::lessThan(q,glm::ivec3(0))) || glm::any(glm::greaterThanEqual(q,d))) continue;
      const unsigned neighbour=(q.z*d.y+q.y)*d.x+q.x;
      auto* other=tile(neighbour);
      if(!other || !other[3]) continue;
      const V delta=V(q-p)+StaticProbeDebug::Offset(moveCode(neighbour,other))-shift;
      const float dist=glm::length(delta);
      float t=dist*cell;
      if(Occluded(origin,delta/dist,t)) continue;
      const float weight=1.f/(1.f+glm::dot(delta,delta));
      const auto& l=linear[index(neighbour)];
      for(int k=0;k<6;++k) smooth[k]+=weight*l[k];
      total+=weight;
    }
    for(int k=0;k<6;++k) {
      auto* out=dst+offset(k);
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
