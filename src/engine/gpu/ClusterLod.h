#pragma once
#include <engine/scene/MeshData.h>
#include "Frustum.h"
#include "TerrainProxy.h"
#include <meshoptimizer.h>
#include <engine/scene/TerrainCoverage.h>
#include <algorithm>
#include <cmath>
#include <span>

namespace cave {
// Every record covers one contiguous interval of the leaf ordering. A parent
// draws only its own simplified copy. Original vertices and indices are never
// reordered, so paint, picking, static lighting and collision keep their IDs.
struct ClusterRange {
  glm::vec3 lo,hi;
  uint32_t first,count,coarseFirst=0,coarseCount=0;
  float error=0;
  uint32_t parent=0; // local record + 1, zero at the root
  unsigned depth=0;
  uint32_t extraBytes=0;
  std::shared_ptr<TerrainProxy> lighting{};
  size_t Bytes() const { return extraBytes+(lighting ? lighting->Bytes():0); }
  uint32_t sourceFirst=0,sourceCount=0; // original draw before spatial sorting
};

struct ClusterLod {
  static constexpr uint32_t span=128*3, limit=4096, levels=2;
  static constexpr size_t indexBudget=4*1024*1024;
  std::vector<ClusterRange> ranges;
  std::vector<uint32_t> extra;

  size_t Bytes() const {
    size_t bytes=0;
    for(const auto& r:ranges) bytes+=r.Bytes();
    return bytes;
  }

  // Evaluate once for the published bake, even when the renderer binds
  // a diagnostic copy. Parents follow their children in each material run.
  static void ValidateLighting(std::span<const ClusterRange> groups,
                               const std::shared_ptr<const SkyVolume>& volume,unsigned first,unsigned count) {
    size_t start=0;
    for(size_t i=0;i<groups.size();++i) {
      const auto& r=groups[i];
      if(r.sourceFirst!=groups[start].sourceFirst) start=i;
      if(!r.lighting || (r.lighting->base==first && !r.lighting->checked.owner_before(volume) &&
                         !volume.owner_before(r.lighting->checked))) continue;
      r.lighting->checked=volume;
      r.lighting->base=first;
      r.lighting->error=volume ? r.lighting->Measure(*volume,first,count) : TerrainProxy::reject;
      // A grandparent cannot replace a rejected child. Both sides of
      // the GPU cut use exactly this same monotone error.
      if(r.depth>1) for(size_t k=start;k<i;++k) {
        const auto& child=groups[k];
        if(child.parent==i-start+1 && child.depth)
          r.lighting->error=std::max(r.lighting->error,child.lighting ? child.lighting->error:TerrainProxy::reject);
      }
    }
  }

  static std::span<const ClusterRange> Match(std::span<const ClusterRange> groups,uint32_t first,uint32_t count) {
    auto start=std::lower_bound(groups.begin(),groups.end(),first,[](const auto& r,uint32_t f){return r.sourceFirst<f;});
    if(start==groups.end() || start->sourceFirst!=first || start->sourceCount!=count) return {};
    auto end=std::upper_bound(start,groups.end(),first,[](uint32_t f,const auto& r){return f<r.sourceFirst;});
    return {start,end};
  }

  // Separate shared pool for all rigid imports. Each content revision is built
  // once. Keep the original slot prefix intact even for indirect shadows.
  static constexpr size_t importBudget=4*1024*1024;
  static constexpr size_t maxSlotIndices=3*131072; // < 6 MiB sort workspace including destination
  template<class Slots>
  void BuildImported(const MeshData& mesh,const Slots& slots,size_t budget=importBudget,
                     unsigned available=limit) {
    ranges.clear();
    extra.clear();
    budget=std::min(budget,importBudget);
    available=std::min(available,limit);
    if(mesh.skin || mesh.vertices.empty() || mesh.indices.size()>UINT32_MAX-importBudget/4 ||
       mesh.indices.size()<2*span || slots.size()>limit || !available) return;

    // Reserve all spatial leaves first, then share proxy space proportionally.
    // Small slots and oversized slots still use their ordinary draw.
    size_t first=0,bytes=0;
    unsigned nodes=0;
    auto cost=[](size_t count) {
      const unsigned leaves=unsigned((count+span-1)/span);
      return leaves+(leaves+3)/4+(leaves+15)/16;
    };
    auto fits=[&](size_t n) {
      return n>=2*span && n<=maxSlotIndices && n*4<=budget-bytes && cost(n)<=available-nodes;
    };
    for(const auto& slot:slots) {
      const auto n=slot.count;
      if(n%3 || n>mesh.indices.size()-first) return;
      if(fits(n)) {
        for(size_t j=first;j<first+n;++j) {
          const auto id=mesh.indices[j];
          if(id>=mesh.vertices.size() ||
             !glm::all(glm::lessThan(glm::abs(mesh.vertices[id].position),glm::vec3(1e15f)))) return;
        }
        bytes+=4ull*n;
        nodes+=cost(n);
      }
      first+=n;
    }
    if(first!=mesh.indices.size() || !bytes) return;
    const auto fine=bytes;
    ranges.reserve(nodes);
    extra.reserve(std::min(budget,3*fine)/4);
    first=bytes=nodes=0;
    for(const auto& slot:slots) {
      const auto n=slot.count;
      if(fits(n)) {
        const auto proxies=(budget-fine)*(4ull*n)/fine;
        Append(mesh,uint32_t(first),n,4ull*n+proxies,true);
        bytes+=4ull*n;
        nodes+=cost(n);
      }
      first+=n;
    }
  }

  // Upper bound on the maximum stretch from the row sums of M^T M.
  // Exact for ordinary TRS, conservative for shear from nested transforms.
  static float ErrorScale(const glm::mat4& model) {
    const glm::mat3 m(model), gram=glm::transpose(m)*m;
    const auto sum=glm::abs(gram[0])+glm::abs(gram[1])+glm::abs(gram[2]);
    return std::sqrt(std::max({sum.x,sum.y,sum.z}));
  }
  static void WorldBounds(const ClusterRange& r,const glm::mat4& model,glm::vec3& lo,glm::vec3& hi) {
    TransformAabb(model,r.lo,r.hi,lo,hi);
    // Include cancellation at translated, mirrored and rotated boundaries.
    const auto margin=1e-6f*(glm::abs(glm::vec3(model[3]))+glm::max(glm::abs(lo),glm::abs(hi))+1.f);
    lo-=margin;
    hi+=margin;
  }

  void Build(const MeshData& mesh,size_t budget) {
    ranges.clear();
    extra.clear();
    if(Eligible(mesh)) Append(mesh,0,uint32_t(mesh.indices.size()),std::min(budget,indexBudget));
  }

  template<class Runs> void BuildRuns(const MeshData& mesh,size_t budget,const Runs& runs) {
    if(runs.size()<2) { Build(mesh,budget); return; }
    ranges.clear();
    extra.clear();
    if(!Eligible(mesh)) return;
    budget=std::min(budget,indexBudget);
    uint32_t first=0;
    size_t used=0;
    for(const auto& run:runs) {
      if(run.first!=first || run.count>mesh.indices.size()-first || run.count%3) {
        ranges.clear(); extra.clear(); return;
      }
      if(run.count>=span) {
        const size_t start=ranges.size();
        Append(mesh,first,run.count,budget-used);
        for(size_t j=start;j<ranges.size();++j) used+=ranges[j].Bytes();
      }
      first+=run.count;
    }
    if(first!=mesh.indices.size()) {ranges.clear();extra.clear();}
  }

private:
  static bool Eligible(const MeshData& mesh) {
    if(mesh.indices.size()<span || mesh.indices.size()>128*span ||
       mesh.vertices.empty() || mesh.vertices.size()>65536 || mesh.indices.size()%3) return false;
    for(auto i:mesh.indices) if(i>=mesh.vertices.size()) return false;
    return true;
  }

  void Append(const MeshData& mesh,uint32_t firstIndex,uint32_t n,size_t budget,bool imported=false) {
    const auto start=ranges.size();
    const auto* positions=&mesh.vertices.front().position.x;
    const auto* original=mesh.indices.data()+firstIndex;
    const uint32_t suffix=uint32_t(mesh.indices.size()+extra.size());
    std::vector<uint32_t> sorted;
    // Prefer spatial leaves. Under a tight index budget the existing Carver
    // ordering still supports exact cuts, with less compact bounding boxes.
    const bool spatial=imported || (n>span && budget>=size_t(n)*8);
    if(spatial) {
      sorted.resize(n);
      meshopt_spatialSortTriangles(sorted.data(),original,n,
                                  positions,mesh.vertices.size(),sizeof(Vertex));
      extra.insert(extra.end(),sorted.begin(),sorted.end());
      budget-=size_t(n)*4;
    }
    const auto* src=spatial?sorted.data():original;
    const uint32_t base=spatial?suffix:firstIndex;
    std::vector<uint32_t> frontier;
    // Equalize leaf sizes so a 129-triangle patch cannot leave a one-face tail.
    const auto leaves=(n+span-1)/span;
    for(uint32_t j=0;j<leaves;++j) {
      uint32_t first=(j*(n/3)/leaves)*3;
      uint32_t end=((j+1)*(n/3)/leaves)*3;
      ClusterRange r{glm::vec3(1e30f),glm::vec3(-1e30f),base+first,end-first};
      for(auto k=first;k<end;++k) {
        auto p=mesh.vertices[src[k]].position;
        r.lo=glm::min(r.lo,p);
        r.hi=glm::max(r.hi,p);
      }
      if(spatial) r.extraBytes=r.count*4;
      frontier.push_back(uint32_t(ranges.size()));
      ranges.push_back(r);
    }

    std::vector<unsigned char> coverage;
    if (!imported && frontier.size()>1 && budget>=12)
      coverage=TerrainCoverageLocks(mesh,{original,n});
    std::vector<uint32_t> simplified;
    for(unsigned level=1;level<=levels && frontier.size()>1 && budget>=12;++level) {
      std::vector<uint32_t> next;
      for(size_t i=0;i<frontier.size();i+=4) {
        const auto end=std::min(i+4,frontier.size());
        if(end-i<2) break;
        const auto& head=ranges[frontier[i]];
        ClusterRange r{head.lo,head.hi,head.first,0};
        r.depth=level;
        bool adjacent=true;
        for(size_t j=i;j<end;++j) {
          const auto& child=ranges[frontier[j]];
          adjacent &= child.first==r.first+r.count;
          r.lo=glm::min(r.lo,child.lo);
          r.hi=glm::max(r.hi,child.hi);
          r.count+=child.count;
          r.error=std::max(r.error,child.error);
        }
        // Never bridge an omitted group. A rejected simplification simply
        // leaves independent roots for its children.
        if(!adjacent) continue;
        simplified.resize(r.count);
        float measured=0;
        // Sparse remaps only this group's referenced vertices. Limit the
        // imported proxy deviation relative to its local extent as well.
        const float errorLimit=imported?glm::length(r.hi-r.lo)*.008f:.15f;
        const auto size=meshopt_simplifyWithAttributes(simplified.data(),src+(r.first-base),r.count,
            positions,mesh.vertices.size(),sizeof(Vertex),nullptr,0,nullptr,0,
            coverage.empty()?nullptr:coverage.data(),r.count/(level==1?2:4),errorLimit,
            meshopt_SimplifyLockBorder|meshopt_SimplifyErrorAbsolute|meshopt_SimplifySparse,&measured);
        if(!size || size%3 || size*5>r.count*4 || size*4>budget || !std::isfinite(measured)) continue;
        if(!imported) {
          r.lighting=TerrainProxy::Build(mesh,{src+(r.first-base),r.count},
                                         {simplified.data(),size},budget-size*4);
          if(!r.lighting) continue;
        }
        // A flat proxy has zero measured error. Keep its smaller children
        // independently cullable until the group footprint is small too.
        r.error=std::max({r.error,measured,glm::length(r.hi-r.lo)/(level==1?280.f:160.f),imported?1e-7f:.001f});
        r.coarseFirst=uint32_t(mesh.indices.size()+extra.size());
        r.coarseCount=uint32_t(size);
        r.extraBytes=r.coarseCount*4;
        extra.insert(extra.end(),simplified.begin(),simplified.begin()+size);
        budget-=r.Bytes();
        const auto parent=uint32_t(ranges.size());
        for(size_t j=i;j<end;++j) ranges[frontier[j]].parent=parent+1-uint32_t(start);
        next.push_back(parent);
        ranges.push_back(r);
      }
      frontier=std::move(next);
    }
    for(size_t j=start;j<ranges.size();++j) {
      ranges[j].sourceFirst=firstIndex;
      ranges[j].sourceCount=n;
    }
  }
};
} // namespace cave
