#include "WorldLighting.h"
#include "BakeDirect.h"
#include "ProbeFilter.h"
#include <algorithm>
#include <cmath>
#include <tuple>
#include <numeric>
#include <bitset>
#include <stdexcept>

namespace cave::carver {
// Reuse geometry-dependent hemisphere paths only. Direct light, sky color,
// donor energy caps and both bounces are always evaluated for the new scene.
struct TransportCache {
  static constexpr size_t rays = 16;
  struct Row {
    std::array<uint32_t,rays> donors;
    Aabb influence;
    float accessibility;
    uint32_t escapeMask;
  };
  static constexpr size_t capacity = (8u << 20) / sizeof(Row);
  std::vector<Row> rows;
};

namespace {
using V = glm::vec3;
constexpr uint32_t rays = TransportCache::rays;
constexpr uint32_t miss = UINT32_MAX;
constexpr float bias = 0.001f;

// IDs are flattened in batch order. Only immutable shared batches can
// carry paths forward. A dirty box includes removed AND added geometry.
struct Remap {
  std::vector<uint32_t> oldToNew, newToOld;
  Aabb dirty;

  Remap(const SurfelSet& data, const SurfelSet* old) {
    if (!old || !old->transport) return;
    oldToNew.assign(old->count,miss);
    newToOld.assign(data.count,miss);
    size_t i = 0, j = 0;
    uint32_t from = 0, to = 0;
    while (i < old->batches.size() || j < data.batches.size()) {
      const auto* a = i < old->batches.size() ? old->batches[i].get() : nullptr;
      const auto* b = j < data.batches.size() ? data.batches[j].get() : nullptr;
      if (a == b) {
        for (size_t k = 0; k < a->samples.size(); ++k) {
          oldToNew[from] = to;
          newToOld[to++] = from++;
        }
        ++i;
        ++j;
      } else if (!b || (a && a->owner < b->owner)) {
        dirty.Expand(a->bounds);
        from += uint32_t(a->samples.size());
        ++i;
      } else {
        dirty.Expand(b->bounds);
        to += uint32_t(b->samples.size());
        ++j;
      }
    }
  }

  // Sky rays are unbounded. Test the new dirty region, even when it
  // extends outside the old scene. A finite hit box alone would miss it.
  static bool Intersects(const Aabb& box, V p, V d) {
    float enter = 0, exit = 1e30f;
    for (int axis = 0; axis < 3; ++axis) {
      if (d[axis] == 0) {
        if (p[axis] < box.min[axis] || p[axis] > box.max[axis]) return false;
        continue;
      }
      const float a = (box.min[axis]-p[axis])/d[axis];
      const float b = (box.max[axis]-p[axis])/d[axis];
      enter = std::max(enter,std::min(a,b));
      exit = std::min(exit,std::max(a,b));
    }
    return enter <= exit;
  }

  template<class Direction>
  bool Restore(uint32_t i, const SurfelSet* old, TransportCache::Row& row, V p, Direction direction) const {
    if (newToOld.empty() || newToOld[i] >= old->transport->rows.size()) return false;
    const auto& prior = old->transport->rows[newToOld[i]];
    if (dirty.Valid()) {
      const auto box = dirty.Inflated(0.002f);
      if (prior.influence.Overlaps(box)) return false;
      for (uint32_t k = 0; k < rays; ++k)
        if ((prior.escapeMask & (1u<<k)) && Intersects(box,p,direction(k))) return false;
    }
    row = prior;
    for (auto& j : row.donors) {
      if (j == miss) continue;
      j = oldToNew[j];
      if (j == miss) return false;
    }
    return true;
  }
};

struct Sample {
  const Surfel* surface;
  const SurfelBatch* owner;
  SurfelLight* light;
  V Origin() const { return surface->position + bias * surface->normal; }
};

// Each owner has a separate range in one balanced k-d tree array. A hit
// cannot pick up a material from another brush, chunk or standalone mesh.
class Lookup {
  const std::vector<Sample>& samples;
  std::vector<uint32_t> order;

  void Build(size_t lo, size_t hi, int axis)
  {
    if (hi <= lo+1) return;
    const auto mid = (lo+hi)/2;
    std::nth_element(order.begin()+lo, order.begin()+mid, order.begin()+hi, [&](auto i, auto j) {
      const float a = samples[i].surface->position[axis], b = samples[j].surface->position[axis];
      return a == b ? i < j : a < b;
    });
    Build(lo,mid,(axis+1)%3);
    Build(mid+1,hi,(axis+1)%3);
  }

  void Search(size_t lo, size_t hi, int axis, V p, V n, float& best, uint32_t& id) const
  {
    if (lo >= hi) return;
    const auto mid = (lo+hi)/2;
    const auto& s = *samples[order[mid]].surface;
    const V delta = p - s.position;
    const float d2 = glm::dot(delta,delta);
    // Reject opposite faces and parallel surfaces at different depths.
    const float tolerance = 0.12f * std::sqrt(s.area);
    if (d2 < best && glm::dot(n,s.normal) > 0.8f &&
        std::abs(glm::dot(delta,n)) < tolerance && std::abs(glm::dot(delta,s.normal)) < tolerance) {
      best = d2;
      id = order[mid];
    }
    const int next = (axis+1)%3;
    const float split = delta[axis];
    if (split < 0) {
      Search(lo,mid,next,p,n,best,id);
      if (split*split < best) Search(mid+1,hi,next,p,n,best,id);
    } else {
      Search(mid+1,hi,next,p,n,best,id);
      if (split*split < best) Search(lo,mid,next,p,n,best,id);
    }
  }

  struct Nearby {
    std::array<uint32_t,6> ids{};
    std::array<float,6> distances{};
    size_t count = 0;
    float range, inner;
  };
  void Gather(size_t lo, size_t hi, int axis, uint32_t i, Nearby& nearSet) const
  {
    if (lo>=hi) return;
    const auto mid = (lo+hi)/2;
    const auto j = order[mid];
    const auto& a = *samples[i].surface;
    const auto& b = *samples[j].surface;
    const auto delta = a.position - b.position;
    const float d2 = glm::dot(delta,delta);
    const float plane = 0.12f*std::sqrt(a.area);
    if (j > i && d2 >= nearSet.inner && d2 < nearSet.range && glm::dot(a.normal,b.normal) >= 0.94f &&
        std::abs(glm::dot(delta,a.normal)) <= plane && std::abs(glm::dot(delta,b.normal)) <= plane) {
      size_t pos = std::min<size_t>(nearSet.count,5);
      while (pos && d2 < nearSet.distances[pos-1]) {
        nearSet.ids[pos] = nearSet.ids[pos-1];
        nearSet.distances[pos] = nearSet.distances[pos-1];
        --pos;
      }
      nearSet.ids[pos] = j;
      nearSet.distances[pos] = d2;
      if (nearSet.count < 6) ++nearSet.count;
      if (nearSet.count == 6) nearSet.range = nearSet.distances[5];
    }
    const int next = (axis+1)%3;
    const float split = delta[axis];
    if (split <= 0 || split*split < nearSet.range) Gather(lo,mid,next,i,nearSet);
    if (split >= 0 || split*split < nearSet.range) Gather(mid+1,hi,next,i,nearSet);
  }

public:
  std::vector<size_t> offsets{0};
  Nearby Neighbours(uint32_t i, int level) const
  {
    const auto end = std::upper_bound(offsets.begin(),offsets.end(),i);
    Nearby neighbours{};
    // Disjoint rings sample increasingly broad features without keeping
    // a per-surfel adjacency list. Only six candidates per ring.
    neighbours.range = float(4 << (2*level))*samples[i].surface->area;
    neighbours.inner = level ? neighbours.range*.25f : 0.f;
    Gather(*(end-1),*end,0,i,neighbours);
    return neighbours;
  }
  Lookup(const std::vector<Sample>& all, const SurfelSet& set) : samples(all), order(all.size())
  {
    std::iota(order.begin(),order.end(),0u);
    for (const auto& b : set.batches) {
      const auto start = offsets.back();
      offsets.push_back(start + b->samples.size());
      Build(start, offsets.back(), 0);
    }
  }
  uint32_t Find(uint32_t batch, V p, V normal) const
  {
    // Masked coverage can reject every receiver in a valid triangle batch.
    if(size_t(batch)+1>=offsets.size() || offsets[batch]==offsets[batch+1]) return miss;
    float best = 4.f * samples[offsets[batch]].surface->area;
    uint32_t id = miss;
    Search(offsets[batch], offsets[batch+1], 0, p, normal, best, id);
    return id;
  }
};

bool Clear(const WorldLighting& world, V start, V end)
{
  const auto delta = end-start;
  const float distance = glm::length(delta);
  if (distance <= bias) return true;
  float limit = distance - 0.0001f;
  return !world.Occluded(start,delta/distance,limit);
}

using bake::Emitters;

V Direct(const WorldLighting& world,const Sample& s,const SurfelLighting& env,
         const std::vector<bake::Emitter>& lights,float farDistance)
{
  return bake::Incident(world,s.Origin(),s.surface->normal,env,lights,farDistance);
}

// Symmetric pairwise diffusion within each owner. Every sample in a
// batch represents equal area. Exchange preserves the batch's total flux.
void Filter(const WorldLighting& world, const std::vector<Sample>& samples,
            const Lookup& index, uint32_t i, std::vector<V>& values,
            const std::vector<float>& noise, float strength, int level)
{
  const auto& a = samples[i];
  const auto neighbours = index.Neighbours(i,level);
  for (size_t k = 0; k < neighbours.count; ++k) {
    const auto j = neighbours.ids[k];
    if (!Clear(world,a.Origin(),samples[j].Origin())) continue;
    // Suppress exchange across a resolved irradiance edge. A large
    // difference supported by only one bright ray is less reliable.
    const auto delta = values[j]-values[i];
    const float variance = noise[i]+noise[j];
    const float scale = glm::dot(values[i],values[i])+glm::dot(values[j],values[j]);
    const float tolerance = 1e-9f+0.08f*scale+4*variance;
    const float range = tolerance/(tolerance+glm::dot(delta,delta));
    const float angular = glm::smoothstep(0.94f,1.f,glm::dot(a.surface->normal,samples[j].surface->normal));
    const float spatial = 1-neighbours.distances[k]/(float(4 << (2*level))*a.surface->area);
    // Broad passes should not smear stable features. Only exchange energy
    // when estimated sampling error explains the difference.
    const float confidence = level ? variance/(variance+.04f*scale+1e-9f) : 1.f;
    const float w = strength*angular*spatial*range*confidence;
    const auto change = (values[j]-values[i])*w;
    values[i] += change;
    values[j] -= change;
  }
}
}  // namespace

std::shared_ptr<const SurfelSet> WorldLighting::SolveSurfels(
    float spacing, const SurfelLighting& env, const SurfelSet* previous, const std::atomic<bool>* cancel, SurfaceLayout layout,
    bool refineSameLighting, std::atomic<unsigned>* progress)
{
  auto stopped = [&] { return cancel && cancel->load(); };
  if (stopped()) return {};
  const bool offline=env.pathSamples && !env.capturesOnly && !env.standalone;
  if(offline && env.tiles) {
    auto out=BakeTiles(spacing,env,cancel,progress);
    if(!out || env.tiles->planOnly || stopped()) return out;
    // Reflection capture needs a small donor set indexed by original
    // material batch. Static pixels always read the fixed tiles directly.
    if(!env.automatic && env.captures.empty()) return out;
    const auto donorStep=std::max(out->targetSpacing,float(std::sqrt(out->area/16000.)));
    const auto donors=GenerateSurfels(donorStep,nullptr,cancel);
    if(!donors || stopped()) return {};
    out->batches=donors->batches;
    out->count=donors->count;
    auto probeInput=env;
    probeInput.capturesOnly=true;
    probeInput.tiles.reset();
    return SolveSurfels(out->targetSpacing,probeInput,out.get(),cancel,layout,false,progress);
  }
  if(env.capturesOnly && previous && previous->tiles && previous->batches.empty()) {
    const auto step=std::max(previous->targetSpacing,float(std::sqrt(previous->area/16000.)));
    const auto donors=GenerateSurfels(step,nullptr,cancel);
    if(!donors || donors->batches.empty() || stopped()) return {};
    auto ready=std::make_shared<SurfelSet>(*previous);
    ready->batches=donors->batches;
    ready->count=donors->count;
    return SolveSurfels(ready->targetSpacing,env,ready.get(),cancel,layout,false,progress);
  }
  if(offline || (previous && previous->pathSamples && !env.capturesOnly)) previous=nullptr;
  const bool adaptive = !offline && env.adaptive && layout == SurfaceLayout::Continuous;
  const bool pilotReady = adaptive && refineSameLighting && previous && previous->adaptive && previous->completedPasses;
  bool refresh=env.capturesOnly && previous && previous->completedPasses>0 &&
      previous->targetSpacing==spacing && previous->batches.size()==sources_.size();
  if(refresh) for(const auto& batch:previous->batches) {
    const auto it=sources_.find(batch->owner);
    if(it==sources_.end() || it->second.signature!=batch->signature) {refresh=false;break;}
  }
  std::shared_ptr<SurfelSet> result;
  if(env.forceCaptures && env.capturesOnly && previous && !refresh)
    throw std::runtime_error("Geometry changed. Wait for lighting to finish before refreshing reflections.");
  if(refresh) {
    result=std::make_shared<SurfelSet>(*previous);
    result->reflections.reset();
  } else {
    const auto geometry = GenerateSurfels(spacing, previous, cancel, pilotReady);
    if(offline && geometry && !stopped()) {
      if(!geometry->count) throw std::runtime_error("No covered static receivers in this world");
      if(geometry->limited) {
        const auto cm=std::ceil(100*std::sqrt(geometry->area/std::max(1.,double(SurfelSet::limit)-2.*geometry->batches.size())));
        throw std::runtime_error("200,000 receiver limit. Try at least "+std::to_string(int(cm))+" cm spacing.");
      }
    }
    const bool manualOnly=env.standalone && !reflectionOnly_.empty() && !env.captures.empty();
    if (!geometry || (!geometry->count && !manualOnly) || stopped()) return stopped() ? nullptr : geometry;
    result=std::make_shared<SurfelSet>(*geometry);
  }
  if(!refresh) result->adaptive = adaptive;
  result->lighting.resize(result->batches.size());
  std::vector<Sample> samples;
  samples.reserve(result->count);
  for (uint32_t i = 0; i < result->batches.size(); ++i) {
    const auto& b = *result->batches[i];
    auto& output = result->lighting[i];
    output.resize(b.samples.size());
    for (size_t j = 0; j < b.samples.size(); ++j)
      samples.push_back({&b.samples[j], &b, &output[j]});
  }
  if(!Prepare(cancel)) return {};
  if (stopped()) return {};
  const Lookup index(samples,*result);
  const auto lights = Emitters(env);
  const float farDistance = bounds_.Valid() ? glm::length(bounds_.max-bounds_.min)+1.f : 1.f;
  // Probe GI stores indirect light only. Use the standalone capture's
  // direct and visible sky terms once, at the same hit as the GI gather.
  const auto* captureGI=env.standalone ? env.reflectionGI.get() : nullptr;
  auto captureDirect=[&](V origin,V normal) {
    V direct=bake::Incident(*this,origin,normal,env,lights,farDistance);
    float reach=farDistance;
    if (normal.y>0 && !Occluded(origin,normal,reach))
      direct+=glm::mix(env.skyHorizon,env.skyTop,normal.y);
    return direct;
  };
  auto capture=[&]() -> std::shared_ptr<const ReflectionField> {
    if(!env.automatic && env.captures.empty()) return {};
    #include "ReflectionBake.inl"
  };
  // Standalone probes need surface radiance, but no transport cache,
  // indirect passes or packed surface atlas. Reuse unchanged captures.
  if (env.standalone && !refresh && !captureGI) {
    for (const auto& sample:samples) {
      if (stopped()) return {};
      sample.light->direct=captureDirect(sample.Origin(),sample.surface->normal);
    }
    result->completedPasses=1;
  }
  if(refresh && result->tiles && result->preview && previous->lighting.empty()) {
    // The two packed channels store bounce only. Recover receiver sky
    // once, with the same upper-hemisphere convention as TraceDiffuse.
    // A probe move can reuse all donor lighting, even when the cube moves.
    result->probePageMisses=0;
    const auto rays=std::min<size_t>(16,256000/std::max<size_t>(1,samples.size()));
    for(const auto& sample:samples) {
      if(stopped()) return {};
      auto& l=*sample.light;
      const auto& owner=sample.owner->owner;
      const auto n=sample.surface->normal;
      l={};
      if(!ReadSurfacePage(*result->preview,sample.surface->position,n,
                          owner.source==SurfelSource::Carver?0:owner.id,l,true)) {
        l={};
        ++result->probePageMisses;
      }
      l.direct=Direct(*this,sample,env,lights,farDistance);
      if(!rays || (env.skyTop==V(0) && env.skyHorizon==V(0))) continue;
      const auto u=glm::normalize(glm::cross(n,std::abs(n.y)<.9f?V(0,1,0):V(1,0,0)));
      const auto v=glm::cross(n,u);
      V sky(0);
      for(size_t k=0;k<rays;++k) {
        const float r2=(float(k)+.5f)/float(rays), phi=float(k)*2.39996323f;
        const auto d=std::sqrt(1-r2)*n+std::sqrt(r2)*(std::cos(phi)*u+std::sin(phi)*v);
        float reach=farDistance;
        if(d.y>0 && !Occluded(sample.Origin(),d,reach))
          sky+=glm::max(glm::mix(env.skyHorizon,env.skyTop,d.y),V(0));
      }
      l.direct+=sky/float(rays);
    }
  }
  if(refresh || env.standalone) {
    result->reflections=capture();
    return stopped() ? nullptr : result;
  }
  if(offline) {
    // Prove the display layout fits *before* spending time on light paths.
    const auto maxCell=std::max(spacing,float(std::sqrt(result->area/result->count)));
    {
      auto check=PackSurfacePages(*result,layout,cancel);
      if(stopped()) return {};
      if(!check) throw std::runtime_error("No space for offline lighting pages");
      if(check->cell>maxCell*1.001f)
        throw std::runtime_error("Display atlas limit. Try "+std::to_string(int(std::ceil(100*check->cell)))+
                                 " cm spacing or switch to Continuous sparse.");
    }
    if(!TraceDiffuse(*result,env,cancel,progress)) return {};
    // Filter only within a connected, visible, similarly oriented receiver
    // neighbourhood. Keep the original HDR estimate for comparisons.
    const float strength=.21f*std::clamp(env.smoothing,0.f,1.f);
    if(strength>0) {
      std::vector<V> values(samples.size());
      std::vector<float> noise(samples.size());
      for(int pass=0;pass<2;++pass) {
        for(size_t i=0;i<samples.size();++i) {
          auto& l=*samples[i].light;
          values[i]=pass?l.second:l.first;
          noise[i]=l.variance;
        }
        for(int sweep=0;sweep<3;++sweep) for(uint32_t j=0;j<samples.size();++j) {
          if(stopped()) return {};
          uint32_t i=sweep==1?uint32_t(samples.size())-1-j:j;
          Filter(*this,samples,index,i,values,noise,strength/(1.f+.5f*sweep),sweep);
        }
        for(size_t i=0;i<samples.size();++i)
          (pass?samples[i].light->second:samples[i].light->first)=values[i];
      }
    }
    if(stopped()) return {};
    result->reflections=capture();
    if(stopped()) return {};
    result->preview=PackSurfacePages(*result,layout,cancel);
    if(stopped()) return {};
    if(!result->preview || result->preview->cell>maxCell*1.001f)
      throw std::runtime_error("Final bake did not fit the display atlas");
    return result;
  }
  // The caller only requests accumulation while the scene and light revision
  // are unchanged. Verify immutable geometry identity before indexing history.
  const bool refine = refineSameLighting && previous && previous->adaptive == adaptive && previous->completedPasses &&
      previous->completedPasses < 8 && previous->batches == result->batches &&
      previous->lighting.size() == result->batches.size();
  const unsigned iteration = refine ? previous->completedPasses : 0;
  const Remap remap(*result,refine ? nullptr : previous);
  auto cache = std::make_shared<TransportCache>();
  cache->rows.resize(std::min(samples.size(),TransportCache::capacity));
  result->transport = cache;
  result->transportBytes = cache->rows.capacity()*sizeof(TransportCache::Row);
  // Large scenes retain a bounded prefix. The remaining links are transient.
  const size_t retained = cache->rows.size();
  std::vector<std::array<uint32_t,rays>> overflow(samples.size()-retained);
  auto links = [&](size_t i) -> const std::array<uint32_t,rays>& {
    return i < retained ? cache->rows[i].donors : overflow[i-retained];
  };
  // Only stop after two independent passes. Keep the original donor row
  // in the demand calculation, even when a stable sample needs no new rays.
  std::vector<uint8_t> stable;
  if (adaptive && iteration >= 2 && previous->transport) {
    stable.reserve(retained);
    for (const auto& batch : previous->lighting) {
      for (const auto& l : batch) {
        if (stable.size() >= retained || stable.size() >= previous->transport->rows.size()) break;
        const auto& row = previous->transport->rows[stable.size()];
        const float energy = glm::dot(l.rawIndirect,l.rawIndirect);
        const bool converged = row.escapeMask == 0 && l.variance <= .0004f*energy &&
                               l.accessibility > .99f && energy > 1e-8f;
        stable.push_back(converged);
        if (converged) ++result->settledSamples;
      }
    }
  }
  std::vector<float> demand(samples.size(),0);
  for (uint32_t i = 0; i < samples.size(); ++i) {
    if (progress && !(i%256)) progress->store(unsigned(100*i/samples.size()));
    if (stopped()) return {};
    const auto& s = samples[i];
    const auto n = s.surface->normal, p = s.Origin();
    const auto u = glm::normalize(glm::cross(n, std::abs(n.y)<0.9f ? V(0,1,0) : V(1,0,0)));
    const auto v = glm::cross(n,u);
    auto direction = [&](uint32_t k) {
      // Keep the original preview samples. Shift both dimensions within
      // subsequent stratified passes so each contributes new paths.
      const float r2 = (k+std::fmod(0.5f+iteration*0.75487767f,1.f))/rays;
      const float phi = k*2.39996323f + iteration*2.39996323f;
      return std::sqrt(1-r2)*n + std::sqrt(r2)*(std::cos(phi)*u+std::sin(phi)*v);
    };
    TransportCache::Row row{};
    if (i < stable.size() && stable[i]) {
      row = previous->transport->rows[i];
    } else if (remap.Restore(i,previous,row,p,direction)) {
      ++result->reusedPaths;
    } else {
      row.influence.Expand(p);
      row.accessibility = 1;
      row.donors.fill(miss);
      for (uint32_t k = 0; k < rays; ++k) {
        const V d = direction(k);
        V inv(0), normal(0);
        for (int a = 0; a < 3; ++a) if (d[a] != 0) inv[a] = 1.f/d[a];
        float t = farDistance;
        uint32_t batch = 0;
        if (!Trace(0,p,d,inv,t,&normal,nullptr,nullptr,&batch)) {
          // Misses extend beyond the previous world bounds. An inserted
          // blocker there must invalidate this row as well.
          row.escapeMask |= 1u<<k;
          continue;
        }
        row.influence.Expand(p+d*t);
        row.accessibility -= std::max(0.f,1.f-t/1.5f)/rays;
        if (normal == V(0)) continue;
        const auto j = index.Find(batch,p+d*t,normal);
        if (j == miss || j == i) continue;
        const auto& donor = samples[j];
        row.influence.Expand(donor.Origin());
        const auto delta = donor.Origin()-p;
        if (glm::dot(n,delta)<=0 || glm::dot(donor.surface->normal,delta)>=0 ||
            !Clear(*this,p,donor.Origin())) continue;
        row.donors[k] = j;
      }
    }
    if (i < retained) cache->rows[i] = row;
    else overflow[i-retained] = row.donors;
    auto& out = *s.light;
    out.accessibility = row.accessibility;
    out.direct = Direct(*this,s,env,lights,farDistance);
    for (uint32_t k = 0; k < rays; ++k) {
      if (row.escapeMask & (1u<<k)) {
        const float y = direction(k).y;
        if (y > 0) out.direct += glm::max(glm::mix(env.skyHorizon,env.skyTop,y),V(0))/float(rays);
      }
      if (row.donors[k] != miss) demand[row.donors[k]] += s.surface->area / rays;
    }
  }
  // Cap the aggregate area requesting each donor's exitance. Row sums
  // are already <= 1. This also bounds total area-weighted energy.
  for (size_t j = 0; j < samples.size(); ++j)
    demand[j] = samples[j].surface->area / std::max(demand[j],samples[j].surface->area);
  if (progress) progress->store(100);
  std::vector<V> values(samples.size());
  std::vector<float> noise(samples.size());
  for (int pass = 0; pass < 2; ++pass) {
    for (size_t i = 0; i < samples.size(); ++i) {
      if (stopped()) return {};
      V incoming(0);
      float squares = 0;
      for (const auto j : links(i)) {
        if (j == miss) continue;
        const auto& source = samples[j];
        const auto incident = pass ? source.light->first : source.light->direct;
        const V outgoing = source.surface->diffuse * incident + (pass ? V(0) : source.surface->emission);
        const V contribution = outgoing * (demand[j]/rays);
        incoming += contribution;
        squares += glm::dot(contribution,contribution);
      }
      values[i] = incoming;
      samples[i].light->rawIndirect += incoming;
      // Estimated variance of the mean, counting misses as zero.
      noise[i] = std::max(0.f,(rays*squares-glm::dot(incoming,incoming))/(rays-1));
      samples[i].light->variance += noise[i];
    }
    // Reverse the sweep to reduce ordering bias. The second bounce
    // carries broader gradients and tolerates a stronger filter.
    const float strength = (pass ? 0.31f : 0.23f)*std::clamp(env.smoothing,0.f,1.f);
    if (strength > 0) {
      // Narrow, medium and broad diffusion. Pair updates conserve RGB
      // within each equal-area owner. Skip stable samples at broad scales.
      for (int sweep = 0; sweep < 4; ++sweep) {
        for (uint32_t j = 0; j < samples.size(); ++j) {
          if (stopped()) return {};
          const auto i = (sweep & 1) ? uint32_t(samples.size()-1)-j : j;
          const int level = std::max(0,sweep-1);
          if (level && noise[i] <= .0025f*glm::dot(values[i],values[i])+1e-10f) continue;
          Filter(*this,samples,index,i,values,noise,strength/(1.f+.5f*level),level);
        }
      }
    }
    for (size_t i = 0; i < samples.size(); ++i)
      (pass ? samples[i].light->second : samples[i].light->first) = values[i];
  }
  result->completedPasses = iteration + 1;
  if (refine) {
    // Only pass zero is reusable for a future edit. Rotated donor indices
    // would be invalid for the original directions and escape mask.
    result->transport = previous->transport;
    const float weight = 1.f / result->completedPasses;
    size_t flat = 0;
    for (size_t b = 0; b < result->lighting.size(); ++b) {
      if (stopped()) return {};
      auto& batch = result->lighting[b];
      const auto& history = previous->lighting[b];
      if (batch.size() != history.size()) throw std::logic_error("Surfel history mismatch");
      for (size_t i = 0; i < batch.size(); ++i) {
        auto& light = batch[i];
        const auto& old = history[i];
        const auto sample = flat++;
        if (sample < stable.size() && stable[sample]) {
          light = old;
          continue;
        }
        light.rawIndirect = glm::mix(old.rawIndirect,light.rawIndirect,weight);
        light.variance = (1-weight)*(1-weight)*old.variance + weight*weight*light.variance;
        light.direct = glm::mix(old.direct,light.direct,weight);
        light.first = glm::mix(old.first,light.first,weight);
        light.second = glm::mix(old.second,light.second,weight);
        light.accessibility = glm::mix(old.accessibility,light.accessibility,weight);
      }
    }
  }
  // The transport BVH and owner lookup are still live. Never construct
  // a second world snapshot or render six extra views on the GPU.
  // Publish the first useful result, then reuse it until final refinement.
  // A density replan still represents the same scene and lighting.
  if(result->completedPasses>=env.capturePass || !refineSameLighting ||
     !previous || !previous->reflections)
    result->reflections=capture();
  else
    result->reflections=previous->reflections;
  result->preview = PackSurfacePages(*result,layout,cancel);
  if (!result->preview && !stopped()) throw std::runtime_error("Surface page budget exhausted");
  if (stopped()) return {};
  return result;
}
}  // namespace cave::carver
