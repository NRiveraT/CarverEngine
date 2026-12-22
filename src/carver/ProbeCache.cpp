#include "WorldLighting.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <type_traits>

namespace cave::carver {
namespace {
// Private, versioned sidecars. The diffuse file contains exactly the
// published bytes. Reflections depend on those bytes, never the reverse.
constexpr uint64_t diffuseVersion=0x4341564547490002ull;
constexpr uint64_t reflectionVersion=0x4341564552460002ull;
constexpr size_t diffuseLimit=4*1024*1024;

struct Fingerprint {
  uint64_t value=14695981039346656037ull;
  void Bytes(const void* data,size_t n) {
    auto p=static_cast<const unsigned char*>(data);
    for(size_t i=0;i<n;++i) value=(value^p[i])*1099511628211ull;
  }
  template<class... T> void Add(const T&... fields) {
    static_assert((std::is_trivially_copyable_v<T> && ...));
    (Bytes(&fields,sizeof(fields)),...);
  }
};
bool Stopped(const std::atomic<bool>* cancel) {return cancel && cancel->load();}

template<class V,class Fn> void Metadata(V& v,Fn visit) {
  if constexpr(std::is_same_v<std::remove_const_t<V>,SkyVolume>)
    visit(v.origin,v.cell,v.dims,v.probeGrid,v.occupiedCells);
  else
    visit(v.count,v.relocated,v.placement,v.rockChunks,v.coveredChunks,v.gridCandidates,
          v.gridPlaced,v.candidates,v.rejected,v.regions,v.demand,v.covered,v.passageAttempted,
          v.passageValid,v.passageCovered,v.excludedOwner,v.probeId,v.carverHits);
}

template<class V> auto& Payload(V& v) {
  if constexpr(std::is_same_v<std::remove_const_t<V>,SkyVolume>) return v.texels;
  else return v.data;
}
template<class V> uint64_t Checksum(const V& v,uint64_t key) {
  Fingerprint h;
  h.Add(key);
  Metadata(v,[&](const auto&... fields){h.Add(fields...);});
  const auto& data=Payload(v);
  h.Bytes(data.data(),data.size()*sizeof(data[0]));
  return h.value;
}
bool ValidGrid(const SkyVolume& v) {
  if(!ValidSurfaceVolume(v)) return false;
  if(!v.probeGrid.x) return true;
  const size_t points=size_t(v.probeGrid.x)*v.probeGrid.y*v.probeGrid.z;
  const size_t slots=(v.texels.size()/4-points)/24;
  std::bitset<65536> seen;
  size_t used=0;
  for(size_t i=0;i<points;++i) {
    const auto* entry=&v.texels[i*4];
    const unsigned slot=entry[0]+256u*entry[1];
    if(!slot) continue;
    if(slot>slots || seen[slot] || entry[3]>240) return false;
    ++used;
    seen.set(slot);
  }
  return used==v.occupiedCells;
}

// Bound the file and the declared shape independently before allocating.
// Stream straight to/from the published vector to avoid a second atlas.
template<class V>
bool Load(const std::string& path,uint64_t version,uint64_t key,V& v,uint64_t& digest) {
  std::ifstream f(path,std::ios::binary|std::ios::ate);
  if(!f) return false;
  const auto length=f.tellg();
  f.seekg(0);
  uint64_t header[3]{};
  auto get=[&](auto& field){f.read(reinterpret_cast<char*>(&field),sizeof(field));};
  get(header);
  if(!f || header[0]!=version || header[1]!=key) return false;
  Metadata(v,[&](auto&... fields){(get(fields),...);});
  if(!f) return false;
  size_t count=0;
  if constexpr(std::is_same_v<V,SkyVolume>) {
    const auto d=v.dims;
    if(glm::any(glm::lessThan(d,glm::ivec3(1))) || glm::any(glm::greaterThan(d,glm::ivec3(1024)))) return false;
    count=4ull*d.x*d.y*d.z;
    if(count>diffuseLimit) return false;
    v.layout=SurfaceLayout::StaticProbes;
  } else {
    if(!v.count || v.count>ReflectionField::limit) return false;
    count=ReflectionField::header+v.count*ReflectionField::stride;
  }
  auto& data=Payload(v);
  const auto bytes=std::streamsize(count*sizeof(data[0]));
  if(length-f.tellg()!=bytes) return false;
  data.resize(count);
  if(!f.read(reinterpret_cast<char*>(data.data()),bytes)) return false;
  digest=Checksum(v,key);
  if(digest!=header[2]) return false;
  if constexpr(std::is_same_v<V,SkyVolume>) return ValidGrid(v);
  else {
    if(!v.Valid()) return false;
    for(const auto& t:v.data)
      if(!glm::all(glm::lessThan(glm::abs(t),glm::vec4(1e20f)))) return false;
    return true;
  }
}
template<class V>
ProbeCacheState Save(const std::string& path,uint64_t version,uint64_t key,const V& v,
                     uint64_t digest,const std::atomic<bool>* cancel) {
  namespace fs=std::filesystem;
  if(Stopped(cancel)) return ProbeCacheState::Memory;
  const auto temp=path+".partial";
  std::ofstream f(temp,std::ios::binary|std::ios::trunc);
  if(!f) return ProbeCacheState::WriteFailed;
  const uint64_t header[]={version,key,digest};
  auto put=[&](const auto& field){f.write(reinterpret_cast<const char*>(&field),sizeof(field));};
  put(header);
  Metadata(v,[&](const auto&... fields){(put(fields),...);});
  const auto& data=Payload(v);
  f.write(reinterpret_cast<const char*>(data.data()),data.size()*sizeof(data[0]));
  f.close();
  std::error_code ec;
  if(f && !Stopped(cancel)) {
    fs::rename(temp,path,ec);
    if(!ec) return ProbeCacheState::Saved;
  }
  fs::remove(temp,ec);
  return ProbeCacheState::WriteFailed;
}
} // namespace

std::shared_ptr<SurfelSet> WorldLighting::CachedStaticProbes(const SurfelLighting& input,
    const std::string& path,bool force,const std::atomic<bool>* cancel,std::atomic<unsigned>* progress,bool cacheOnly) {
  if(Stopped(cancel)) return {};
  if(path.empty()) return cacheOnly ? nullptr : BakeStaticProbes(input,cancel,progress);
  Fingerprint h;
  h.Add(diffuseVersion,input.probeRays,input.probeBounces,input.probeSpacingCm,input.probeFireflyClamp,
        input.sunDirection,input.sunlight,input.skyTop,input.skyHorizon);
  // Freeze has already fingerprinted world triangles, UVs, material
  // parameters and texture contents. No live actors or camera state here.
  for(const auto& [owner,part]:sources_)
    h.Add(owner.source,owner.id,owner.x,owner.y,owner.z,part.signature);
  for(const auto& l:input.lights) if(l.enabled)
    h.Add(l.type,l.position,l.rotationDeg,l.color.rgb,l.intensity,l.range,l.spotAngleDeg,
          l.spotSoftness,l.castShadows);
  if(!force) {
    auto v=std::make_shared<SkyVolume>();
    uint64_t digest=0;
    if(Load(path,diffuseVersion,h.value,*v,digest)) {
      if(Stopped(cancel)) return {};
      auto field=std::make_shared<SurfelSet>();
      field->preview=v;
      field->targetSpacing=v->cell;
      field->completedPasses=1;
      field->probeCacheKey=digest;
      field->probeCacheState=ProbeCacheState::Loaded;
      if(progress) progress->store(100);
      return field;
    }
  }
  if(cacheOnly) return {};
  auto field=BakeStaticProbes(input,cancel,progress);
  if(!field || Stopped(cancel)) return {};
  field->probeCacheKey=Checksum(*field->preview,h.value);
  field->probeCacheState=Save(path,diffuseVersion,h.value,*field->preview,field->probeCacheKey,cancel);
  return field;
}

uint64_t WorldLighting::ReflectionKey(const SurfelSet& field,const SurfelLighting& input) const {
  Fingerprint h;
  h.Add(reflectionVersion,field.probeCacheKey,input.reflectionGIIntensity,input.ground,
        input.automatic,ReflectionField::limit,ReflectionField::side,ReflectionField::autoSpacing);
  // The diffuse digest already covers GI geometry and shading. Hash
  // visibility exceptions here so changing only captures can reuse GI.
  for (const auto& [owner,part]:sources_) if (!part.visibility.reflections)
    h.Add(uint8_t(0),owner.source,owner.id,owner.x,owner.y,owner.z,part.signature);
  for (const auto& [owner,part]:reflectionOnly_)
    h.Add(uint8_t(1),owner.source,owner.id,owner.x,owner.y,owner.z,part.signature);
  for(const auto& p:input.captures) if(p.enabled)
    h.Add(p.id,p.transform.position,p.transform.rotationDeg,p.transform.scale);
  if(input.automatic) for(const auto& site:passages_) h.Add(site.p,site.yaw,site.metres,site.route);
  return h.value;
}
bool WorldLighting::RestoreProbeReflections(SurfelSet& field,const SurfelLighting& input,
                                            const std::string& path,const std::atomic<bool>* cancel) const {
  if(path.empty() || !field.probeCacheKey || Stopped(cancel)) return false;
  auto captures=std::make_shared<ReflectionField>();
  uint64_t digest=0;
  if(!Load(path+".reflections",reflectionVersion,ReflectionKey(field,input),*captures,digest) || Stopped(cancel))
    return false;
  captures->reused=captures->count;
  field.reflections=captures;
  field.reflectionCacheState=ProbeCacheState::Loaded;
  return true;
}
void WorldLighting::SaveProbeReflections(SurfelSet& field,const SurfelLighting& input,
                                        const std::string& path,const std::atomic<bool>* cancel) const {
  if(path.empty() || !field.probeCacheKey || !field.reflections || !field.reflections->Valid() || Stopped(cancel))
    return;
  const auto key=ReflectionKey(field,input);
  field.reflectionCacheState=Save(path+".reflections",reflectionVersion,key,*field.reflections,
                                 Checksum(*field.reflections,key),cancel);
}
} // namespace cave::carver
