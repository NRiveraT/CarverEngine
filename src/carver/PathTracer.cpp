#include "BakeDirect.h"
#include <array>
#include <bit>
#include <exception>
#include <thread>
#include <numbers>
#include <stdexcept>

namespace cave::carver {
namespace {
using V=glm::vec3;
using D=glm::dvec3;
constexpr double pi=std::numbers::pi;

uint32_t Scramble(uint32_t v)
{
  v^=v>>16; v*=0x7feb352du;
  v^=v>>15; v*=0x846ca68bu;
  return v^(v>>16);
}

// No shared RNG state. A receiver can move to another tile without changing
// its paths, and longer runs keep all the samples of a shorter run.
struct Sequence {
  uint32_t key;
  float Next() { return float(Scramble(key+=0x9e3779b9u)>>9)*(1.f/8388608.f); }
  V Cosine(V n,glm::vec2 pair) {
    const auto u=glm::normalize(glm::cross(n,std::abs(n.y)<.9f ? V(0,1,0):V(1,0,0)));
    const auto v=glm::cross(n,u);
    // Keep the subsequent independent dimensions at their original offsets.
    const float u0=Next(),u1=Next();
    const float r2=pair.x<0 ? u0:pair.x,phi=float(2*pi)*(pair.x<0 ? u1:pair.y);
    return glm::normalize(std::sqrt(1-r2)*n+std::sqrt(r2)*(std::cos(phi)*u+std::sin(phi)*v));
  }
};

float Offset(V p)
{
  const V a=glm::abs(p);
  return std::max(.0002f,4*std::numeric_limits<float>::epsilon()*std::max({a.x,a.y,a.z}));
}

double PowerWeight(double a,double b)
{
  return a*a/(a*a+b*b);
}
} // namespace


// The pilot supplies directions only. No irradiance, triangle ID, visibility
// or material from it is ever reused in the estimate. A cone can cover empty
// air, several layers, an alpha cutout or the back of a wall.
struct WorldLighting::SunGuide {
  struct Patch {
    V center, normal;
    float radius, power;
  };
  static constexpr unsigned tiles=16, clusters=8;
  std::array<Patch,tiles*tiles*clusters> patches;
  unsigned count=0;

  struct Mixture {
    struct Cone {
      V axis;
      float cosine;
      double end;
      const Patch* source;
    };
    std::array<Cone,4> cones{};
    unsigned count=0;
    double total=0;

    void Add(const Patch& patch,V axis,float distance,float score) {
      const float ratio=patch.radius/distance;
      const float cosine=std::min(.9999f,std::sqrt(std::max(0.f,1.f-ratio*ratio)));
      total+=score;
      cones[count++]={axis,cosine,total,&patch};
    }

    // Reuse only the shortlist, never a visibility decision or a hit.
    // Reprojecting the cones at the new path vertex costs at most four
    // candidates, even for a large level. Cosine still spans the hemisphere.
    Mixture Retarget(V p,V n) const {
      Mixture result{};
      for(unsigned k=0;k<count;++k) {
        const auto& patch=*cones[k].source;
        const V delta=patch.center-p;
        const float d2=glm::dot(delta,delta);
        const float a=glm::dot(delta,n),b=-glm::dot(delta,patch.normal);
        if(d2<=1.e-8f || a<=0 || b<=0) continue;
        const float score=patch.power*(a*b/d2)/std::max(d2,patch.radius*patch.radius);
        if(!(score>0) || !std::isfinite(score)) continue;
        const float distance=std::sqrt(d2);
        result.Add(patch,delta/distance,distance,score);
      }
      return result;
    }

    // Density per steradian. Overlapping cones are distinct ways to
    // generate the same direction. Include all of them in both weights.
    double Pdf(V d) const {
      double sum=0,begin=0;
      for(unsigned i=0;i<count;++i) {
        const auto& c=cones[i];
        if(glm::dot(c.axis,d)>=c.cosine) sum+=(c.end-begin)/(1.-c.cosine);
        begin=c.end;
      }
      return sum/(2*pi*total);
    }

    V Sample(double u,double v) const {
      const double target=u*total;
      unsigned k=0;
      while(k+1<count && target>=cones[k].end) ++k;
      const auto& c=cones[k];
      const double begin=k?cones[k-1].end:0.;
      const double z=1.-(1.-c.cosine)*(target-begin)/(c.end-begin);
      const auto x=glm::normalize(glm::cross(c.axis,std::abs(c.axis.y)<.9f ? V(0,1,0):V(1,0,0)));
      const auto y=glm::cross(c.axis,x);
      return glm::normalize(float(z)*c.axis+float(std::sqrt(std::max(0.,1.-z*z)))*
                            (float(std::cos(2*pi*v))*x+float(std::sin(2*pi*v))*y));
    }
  };

  // Keep this distribution fixed for the whole receiver. Ranking and
  // rejecting blocked proposals may affect variance, never visibility.
  Mixture At(const WorldLighting& world,V p,V n,bool relay=false) const {
    struct Candidate { const Patch* patch; float score; };
    std::array<Candidate,12> best;
    unsigned used=0;
    for(unsigned i=0;i<count;++i) {
      const auto& patch=patches[i];
      const V delta=patch.center-p;
      const float a=glm::dot(delta,n),b=-glm::dot(delta,patch.normal);
      if(b<=0 || (!relay && a<=0)) continue;
      const float d2=glm::dot(delta,delta);
      if(d2<=1.e-8f) continue;
      // At a later bounce the receiver horizon is irrelevant. A lit
      // patch on this same floor can send light back via the ceiling.
      // Retarget evaluates both cosines again at the actual path point.
      const float score=patch.power*(relay ? 1.f : a*b/d2)/std::max(d2,patch.radius*patch.radius);
      if(!(score>0) || !std::isfinite(score)) continue;
      if(used==best.size() && best.back().score>=score) continue;
      if(used<best.size()) ++used;
      unsigned j=used-1;
      while(j && best[j-1].score<score) {best[j]=best[j-1];--j;}
      best[j]={&patch,score};
    }
    Mixture mixture{};
    for(unsigned i=0;i<used && mixture.count<mixture.cones.size();++i) {
      const auto& patch=*best[i].patch;
      const V delta=patch.center-p;
      const float distance=glm::length(delta);
      const V axis=delta/distance;
      float nearSide=distance-patch.radius;
      if(nearSide>0 && world.Occluded(p,axis,nearSide)) continue;
      mixture.Add(patch,axis,distance,best[i].score);
    }
    return mixture;
  }
};

std::shared_ptr<const WorldLighting::SunGuide> WorldLighting::BuildSunGuide(
    const SurfelLighting& env,const std::atomic<bool>* cancel) const
{
  if(!env.tiles || !env.tiles->guideSun || !(env.sunDirection.y>0) ||
     !glm::any(glm::greaterThan(env.sunlight,V(0)))) return {};
  // Trace the first visible layer from the sun. Equal projected areas
  // already include the cosine at the reflecting surface. Keep separate
  // depth groups so a small opening is not averaged into its own roof.
  const V sun=glm::normalize(env.sunDirection);
  const V x=glm::normalize(glm::cross(sun,std::abs(sun.y)<.9f ? V(0,1,0):V(1,0,0)));
  const V y=glm::cross(sun,x);
  const V center=(bounds_.min+bounds_.max)*.5f,extent=(bounds_.max-bounds_.min)*.5f;
  const float width=glm::dot(glm::abs(x),extent),height=glm::dot(glm::abs(y),extent);
  constexpr unsigned side=12,tiles=SunGuide::tiles;
  const float pitch=std::max(.02f,2*std::max(width,height)/(side*tiles));
  const float range=glm::dot(glm::abs(sun),extent)+1.f;
  auto guide=std::make_shared<SunGuide>();
  struct Cluster {
    Aabb bounds;
    V axis;
    float power;
  };
  static_assert(sizeof(SunGuide)+SunGuide::clusters*sizeof(Cluster)+
                24*sizeof(SunGuide::Mixture)<512*1024);
  for(unsigned row=0;row<tiles;++row) for(unsigned column=0;column<tiles;++column) {
    if(cancel && cancel->load()) return {};
    std::array<Cluster,SunGuide::clusters> groups{};
    unsigned used=0;
    for(unsigned j=0;j<side;++j) for(unsigned i=0;i<side;++i) {
      const float u=pitch*(column*side+i+.5f)-width,v=pitch*(row*side+j+.5f)-height;
      if(u>width || v>height) continue;
      const V origin=center+x*u+y*v+sun*range;
      float distance=2*range;
      V n{},albedo{};
      if(!ClosestSurface(origin,-sun,distance,n,albedo)) continue;
      const float power=std::max({albedo.x,albedo.y,albedo.z});
      if(!(power>0)) continue;
      const V hit=origin-sun*distance;
      unsigned k=0;
      while(k<used && (glm::dot(groups[k].axis,n)<.75f ||
                       groups[k].bounds.Distance(hit)>pitch*side*.5f)) ++k;
      // The baseline cosine proposal always covers omitted clusters.
      if(k==used) {
        if(used==groups.size()) continue;
        groups[used++].axis=n;
      }
      groups[k].bounds.Expand(hit);
      groups[k].power+=power;
    }
    for(unsigned k=0;k<used;++k) {
      const auto& g=groups[k];
      const float radius=.5f*glm::length(g.bounds.max-g.bounds.min)+.71f*pitch;
      guide->patches[guide->count++]={(g.bounds.min+g.bounds.max)*.5f,g.axis,radius,g.power};
    }
  }
  if(!guide->count) return {};
  return guide;
}

bool WorldLighting::TraceDiffuse(SurfelSet& set,const SurfelLighting& env,
    const std::atomic<bool>* cancel,std::atomic<unsigned>* progress,const uint64_t* texelSeeds,
    size_t offset,size_t total,const SunGuide* sunGuide) const
{
  std::atomic<bool> failed{false};
  const auto stopped=[&]{return failed.load(std::memory_order_relaxed) || (cancel && cancel->load());};
  const auto paths=env.pathSamples,depth=env.pathDepth;
  if(!paths || paths>4096 || !depth || depth>12)
    throw std::invalid_argument("Choose 1-4096 paths and 1-12 diffuse bounces");
  const auto lights=bake::Emitters(env);
  const float reach=glm::length(bounds_.max-bounds_.min)+1.f;

  // Sample uniformly in emissive area. Uncovered texels have zero radiance,
  // without a retry which would change the PDF. If the bounded distribution
  // overflows, use the unbiased cosine estimator alone for every emitter.
  struct Patch { double end; const Part* part; uint32_t triangle; };
  std::vector<Patch> patches;
  double area=0;
  constexpr size_t maxPatches=131072;
  bool overflow=false;
  const bool emissive=layerEmitter_ || std::any_of(materials_.begin(),materials_.end(),[](const auto& m){
    return glm::any(glm::greaterThan(V(m.params.emission),V(0)));
  });
  if(emissive) for(const auto& [owner,part]:sources_) {
    for(uint32_t i=0;i<part.end;++i) {
      if((i&255)==0 && stopped()) return false;
      auto t=At(part,i);
      if(!(t.terrainLayers && layerEmitter_) && !glm::any(glm::greaterThan(V(materials_[t.material].params.emission),V(0)))) continue;
      if(t.airNormal==V(0)) continue;
      if(patches.size()==maxPatches) {overflow=true;break;}
      area+=.5*glm::length(glm::cross(D(t.b-t.a),D(t.c-t.a)));
      patches.push_back({area,&part,i});
    }
    if(overflow) { patches.clear(); area=0; break; }
  }
  auto samplePatch=[&](V p,V n,Sequence& rng)->D {
    if(patches.empty()) return {};
    const double choice=rng.Next()*area;
    const auto& patch=*std::upper_bound(patches.begin(),patches.end(),choice,
      [](double a,const Patch& b){return a<b.end;});
    const auto t=At(*patch.part,patch.triangle);
    const float u=std::sqrt(rng.Next()),v=rng.Next();
    const auto q=t.a*(1-u)+u*((1-v)*t.b+v*t.c);
    const auto delta=q-p;
    const float distance=glm::length(delta);
    if(distance<=.0001f) return {};
    const auto d=delta/distance;
    const auto normal=t.surface==Surface::Sheet && glm::dot(t.airNormal,d)>0 ? -t.airNormal:t.airNormal;
    const double atLight=-glm::dot(normal,d),atPoint=glm::dot(n,d);
    if(atLight<=0 || atPoint<=0) return {};
    auto material=SampleMaterial(t,q,normal);
    if(!material.covered) return {};
    float limit=distance-Offset(q);
    if(Occluded(p,d,limit)) return {};
    const double pdf=double(distance)*distance/(area*atLight);
    const double cosine=atPoint/pi;
    return D(material.emission)*(cosine/pdf*PowerWeight(pdf,cosine));
  };

  // Receiver direct lighting is for reflection capture only. The packed
  // bounce channels contain one interaction and subsequent interactions.
  // Resident pages and material samples are immutable during tracing.
  // Spilled pages share one mutable disk cache and must have one reader.
  const unsigned cores=std::thread::hardware_concurrency();
  const unsigned limit=texelSeeds && env.tiles && !Paged()
    ? std::clamp(env.tiles->maxWorkers,1u,std::min(8u,cores>2?cores-2:1u)) : 1u;
  std::atomic<size_t> completed{offset};
  const auto report=[&](size_t count) {
    if(!progress) return;
    const auto points=completed.fetch_add(count,std::memory_order_relaxed)+count;
    const unsigned percent=unsigned((total?98:100)*points/(total?total:set.count));
    auto previous=progress->load();
    while(previous<percent && !progress->compare_exchange_weak(previous,percent)) {}
  };
  size_t base=0;
  for(size_t b=0;b<set.batches.size();++b) {
    const auto& batch=*set.batches[b];
    const auto key=Scramble(uint32_t(batch.signature)^uint32_t(batch.signature>>32));
    const auto trace=[&](size_t i) {
      const size_t done=base+i;
      const auto& sample=batch.samples[i];
      const auto receiver=sample.position+sample.normal*Offset(sample.position);
      const auto guide=sunGuide?sunGuide->At(*this,receiver,sample.normal):SunGuide::Mixture{};
      // Prefer the visible front-facing list. Behind a roof the outside
      // face must never displace the light patch inside the room.
      const auto relay=sunGuide && depth>1 && !guide.count ?
          sunGuide->At(*this,receiver,sample.normal,true) : guide;
      D first{},rest{},directSky{};
      double squares=0,ao=0;
      const auto seed=texelSeeds ? Scramble(uint32_t(texelSeeds[done])^Scramble(uint32_t(texelSeeds[done]>>32)))
                                 : Scramble(key^Scramble(uint32_t(i)));
      // Progressive, digitally shifted 2D Sobol. Vary the shift by
      // receiver, never by batch, worker or target sample count.
      static constexpr auto directions=[] {
        std::array<uint32_t,32> d{};
        d[0]=1u<<31;
        for(unsigned k=1;k<32;++k) d[k]=d[k-1]^(d[k-1]>>1);
        return d;
      }();
      uint32_t sx=Scramble(seed^0x8a7c1e53u),sy=Scramble(seed^0x791cc57bu);
      // A separate digital shift leaves every original cosine path intact.
      const uint32_t guideX=Scramble(seed^0x1c342817u),guideY=Scramble(seed^0x375eae71u);
      for(unsigned path=0;path<paths;++path) {
        if((texelSeeds || sunGuide) && path) {
          const unsigned bit=std::countr_zero(path);
          sx^=1u<<(31-bit);
          sy^=directions[bit];
        }
        const auto pair=glm::vec2(sx>>9,sy>>9)*(1.f/8388608.f);
        if((path&15)==0 && stopped()) return false;
        V p=receiver,n=sample.normal;
        D throughput(1),one{},later{};
        for(unsigned bounce=0;bounce<=depth;++bounce) {
          // At each of the first three diffuse vertices take one extra
          // sample of reflected sun, with the same path throughput as
          // its cosine competitor. The last ray samples sky/emission only.
          SunGuide::Mixture secondary{};
          if(bounce && bounce<depth && bounce<3 && relay.count)
            secondary=relay.Retarget(p,n);
          const auto& proposal=bounce ? secondary : guide;
          if(proposal.count) {
            // Independent digital shifts keep secondary guide samples
            // decorrelated from the directions that led to this vertex.
            const uint32_t u=bounce ? Scramble(seed^Scramble(path)^Scramble(0xa7b2u+bounce)) : sx^guideX;
            const uint32_t v=bounce ? Scramble(seed^Scramble(path)^Scramble(0xc0deu+bounce)) : sy^guideY;
            const auto ray=proposal.Sample((u+.5)*0x1p-32,(v+.5)*0x1p-32);
            const double pdf=glm::dot(n,ray)/pi;
            if(pdf>0) {
              float reachSun=reach;
              V normal{},diffuse{};
              if(ClosestSurface(p,ray,reachSun,normal,diffuse) && normal!=V(0)) {
                const V q=p+reachSun*ray;
                const V sun=bake::SunIncident(*this,q+normal*Offset(q),normal,env,reach);
                (bounce ? later:one)+=throughput*D(diffuse)*D(sun)*(pdf/(pdf+proposal.Pdf(ray)));
              }
            }
          }
          Sequence rng{Scramble(seed^Scramble(path+1)^Scramble(bounce+0x4321u))};
          const auto d=rng.Cosine(n,texelSeeds && !bounce ? pair:glm::vec2(-1));
          if(bounce<depth) (bounce?later:one)+=throughput*samplePatch(p,n,rng);
          float t=reach;
          V hitNormal{};
          SurfaceSample hit;
          if(!Trace(0,p,d,1.f/d,t,&hitNormal,nullptr,nullptr,nullptr,nullptr,&hit)) {
            // The cosine sample is the only sky estimator. Receiver sky
            // belongs to ambient, so it never enters either packed channel.
            if(!bounce) ao+=1;
            if(d.y>0) {
              D sky=glm::max(D(glm::mix(env.skyHorizon,env.skyTop,d.y)),D(0));
              if(!bounce) directSky+=sky;
              else (bounce==1?one:later)+=throughput*sky;
            }
            break;
          }
          if(!bounce) ao+=std::min(1.f,t/1.5f);
          if(hitNormal==V(0)) break;
          if(bounce==depth) {
            // The final cosine ray also samples emitters. There is no
            // competing area sample at this vertex, so its weight is one.
            (bounce==1?one:later)+=throughput*D(hit.emission);
            break;
          }
          const double facing=-glm::dot(hitNormal,d);
          const double weight=area>0 && facing>0 ?
              PowerWeight(std::max(0.f,glm::dot(n,d))/pi,double(t)*t/(area*facing)):1.;
          auto& band=bounce?later:one;
          band+=throughput*D(hit.emission)*weight;
          throughput*=D(hit.diffuse);
          if(throughput==D(0)) break;
          const auto q=p+d*t;
          // Only the reflected sun has a competing proposal. Sky,
          // accessibility, emitters and local lamps retain full weight.
          float sunWeight=1;
          if(proposal.count) {
            const double pdf=std::max(0.f,glm::dot(n,d))/pi;
            if(pdf>0) sunWeight=float(pdf/(pdf+proposal.Pdf(d)));
          }
          n=hitNormal;
          p=q+n*Offset(q);
          // Enumerate small light lists. On long lists sample one local
          // light with probability 1/N. The sun is always evaluated.
          const int choice=lights.size()>4 ? int(rng.Next()*lights.size()) : -1;
          band+=throughput*D(bake::Incident(*this,p,n,env,lights,reach,choice,sunWeight));
        }
        first+=one;
        rest+=later;
        squares+=glm::dot(one+later,one+later);
      }
      auto& out=set.lighting[b][i];
      out.direct=bake::Incident(*this,receiver,sample.normal,env,lights,reach)+V(directSky/double(paths));
      out.first=V(first/double(paths));
      out.second=V(rest/double(paths));
      const D mean=(first+rest)/double(paths);
      out.rawIndirect=V(mean);
      out.variance=paths>1?float(std::max(0.,(squares/paths-glm::dot(mean,mean))/(paths-1))):0;
      out.accessibility=float(ao/paths);
      if(!std::isfinite(glm::dot(out.rawIndirect,out.rawIndirect)) || !std::isfinite(out.variance))
        throw std::runtime_error("Non-finite path radiance. Check emissive and light intensities.");
      return true;
    };

    // Each worker owns whole receivers, including the sum in path order.
    // The batch remains alive until all workers join, even on cancellation.
    const size_t size=batch.samples.size();
    const auto workers=std::min(limit,1u+unsigned(size/128));
    std::atomic<size_t> next{0};
    std::exception_ptr error;
    auto work=[&] {
      try {
        constexpr size_t grain=16;
        while(!stopped()) {
          const size_t start=next.fetch_add(grain,std::memory_order_relaxed);
          if(start>=size) return;
          const size_t end=std::min(start+grain,size);
          for(size_t i=start;i<end;++i) if(!trace(i)) return;
          report(end-start);
        }
      } catch(...) {
        if(!failed.exchange(true)) error=std::current_exception();
      }
    };
    {
      std::vector<std::jthread> pool;
      for(unsigned j=1;j<workers;++j) pool.emplace_back(work);
      work();
    }
    if(error) std::rethrow_exception(error);
    if(stopped()) return false;
    base+=size;
  }
  set.pathSamples=paths;
  set.pathDepth=depth;
  set.completedPasses=1;
  if(progress && !total) progress->store(100);
  return !stopped();
}
} // namespace cave::carver
