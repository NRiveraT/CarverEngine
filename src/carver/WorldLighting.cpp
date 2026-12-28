#include "WorldLighting.h"
#include <glm/gtc/packing.hpp>
#include <engine/core/Files.h>
#include <cmath>
#include <algorithm>
#include <bit>
#include <fstream>
#include <tuple>
#include <stdexcept>

namespace cave::carver {
namespace {
// Carver has no authored UVs. On layered terrain reuse those three words
// for interpolated vertex normals without enlarging any triangle pages.
uint32_t PackTerrainNormal(glm::vec3 n)
{
  const float sum=glm::dot(glm::abs(n),glm::vec3(1));
  if (!(sum>0) || !std::isfinite(sum)) return 0;
  n/=sum;
  glm::vec2 p(n);
  if (n.z<0) p={(1-std::abs(n.y))*(n.x<0?-1.f:1.f),(1-std::abs(n.x))*(n.y<0?-1.f:1.f)};
  return glm::packSnorm2x16(p);
}
// The layered variant stores two octahedral normal components and two
// coverage weights. Keep the same page footprint as the ordinary rock path.
uint32_t PackCoated(const Vertex& v)
{
  const auto p=glm::unpackSnorm2x16(PackTerrainNormal(v.normal));
  const auto w=glm::unpackHalf2x16(v.texcoord);
  return (glm::packSnorm4x8(glm::vec4(p,0,0))&0xffffu) | glm::packUnorm4x8(glm::vec4(0,0,w));
}
glm::vec3 TerrainNormal(uint32_t bits,bool coated)
{
  const auto p=coated ? glm::vec2(glm::unpackSnorm4x8(bits)) : glm::unpackSnorm2x16(bits);
  glm::vec3 n(p,1-std::abs(p.x)-std::abs(p.y));
  const float t=std::max(0.f,-n.z);
  n.x+=n.x<0?t:-t;
  n.y+=n.y<0?t:-t;
  return glm::normalize(n);
}
// Project along the dominant ray axis. Adjacent triangles evaluate a shared
// edge with the same two projected endpoints, even with opposite winding.
bool HitBothSides(glm::dvec3 origin, glm::dvec3 ray, glm::dvec3 a,
                  glm::dvec3 b, glm::dvec3 c, double& hit)
{
  const auto mag = glm::abs(ray);
  int z = mag.x > mag.y ? 0 : 1;
  if (mag.z > mag[z]) z = 2;
  if (ray[z] == 0) return false;
  const int x = (z+1)%3, y = (z+2)%3;
  const double sx = ray[x]/ray[z], sy = ray[y]/ray[z];
  auto project = [&](glm::dvec3 v) {
    v -= origin;
    return glm::dvec3(v[x]-sx*v[z], v[y]-sy*v[z], v[z]);
  };
  a = project(a);
  b = project(b);
  c = project(c);
  const double u = b.x*c.y-b.y*c.x;
  const double v = c.x*a.y-c.y*a.x;
  const double w = a.x*b.y-a.y*b.x;
  if ((u < 0 || v < 0 || w < 0) && (u > 0 || v > 0 || w > 0)) return false;
  const double det = u+v+w;
  if (det == 0) return false;
  hit = (u*a.z+v*b.z+w*c.z)/(det*ray[z]);
  return true;
}

uint64_t Mix(uint64_t hash, uint64_t value)
{
  return (hash ^ value) * 1099511628211ull;
}
uint64_t MixPoint(uint64_t hash, glm::vec3 point)
{
  for (int axis = 0; axis < 3; ++axis) hash = Mix(hash, std::bit_cast<uint32_t>(point[axis]));
  return hash;
}
uint64_t Checksum(uint64_t signature, const SkyVolume& volume)
{
  for (auto b : volume.texels) signature = Mix(signature, b);
  for (const auto& probe : volume.probes) {
    signature = Mix(signature, static_cast<uint8_t>(probe.state));
    signature = Mix(signature, static_cast<uint8_t>(probe.x));
    signature = Mix(signature, static_cast<uint8_t>(probe.y));
    signature = Mix(signature, static_cast<uint8_t>(probe.z));
  }
  return signature;
}
}  // namespace

WorldLighting::WorldLighting(const Scene& scene, const ChunkMap& chunks, const std::vector<ActorDraw>& actors,BakeLimits limits)
    : WorldLighting(scene,chunks,actors,limits,SnapshotMode::Full) {}

WorldLighting::WorldLighting(const Scene& scene,const ChunkMap& chunks,const std::vector<ActorDraw>& actors,
                             BakeLimits limits,SnapshotMode mode)
{
  // Resolve the regular scene CSG cache once, before counting any bake data.
  const auto geometry=scene.Geometry();
  pages_ = scene.materials.Pages();
  snow_ = scene.materials.ResolveSnow(*pages_);
  cliff_ = scene.materials.ResolveCliff(*pages_);
  contrast_=glm::clamp(scene.materials.terrainContrast,0.f,1.f);
  const auto rock = scene.materials.Resolve(scene.materials.rock,{.42f,.40f,.37f},Projection::Triplanar,0,glm::mat4(1),*pages_);
  PaintField paint;
  for (const auto& stamp:scene.rockPaint) if (!paint.Add(stamp)) break;
  for (const auto& [key, chunk] : chunks) {
    if (chunk.mesh.indices.empty()) continue;
    if (chunk.palette.Active()) {
      // Coverage already includes paint. Keep one owner per chunk and put
      // its assigned materials immediately after the base in the snapshot.
      Add(chunk.mesh,glm::mat4(1),rock,Surface::Rock,{SurfelSource::Carver,0,key.x,key.y,key.z},nullptr,0,0,true);
      auto& draw=pending_.back();
      draw.terrainLayers=true;
      for (const auto& name:chunk.palette.names) if (!name.empty()) {
        if (materials_.size()>=65536) throw std::length_error("Bake material budget exceeded");
        materials_.push_back(scene.materials.TerrainCoat(name,*pages_));
        ++draw.coats;
      }
      continue;
    }
    auto runs=PaintRuns(chunk.mesh,paint,chunk.terrainSlots);
    if (runs.empty()) Add(chunk.mesh,glm::mat4(1),rock,Surface::Rock,{SurfelSource::Carver,0,key.x,key.y,key.z},nullptr,0,0,true);
    for (const auto& run:runs) {
      auto mat=run.slot.empty()?rock:scene.materials.Resolve(run.slot,{.42f,.40f,.37f},Projection::Triplanar,0,glm::mat4(1),*pages_);
      Add(chunk.mesh,glm::mat4(1),mat,Surface::Rock,{SurfelSource::Carver,run.first,key.x,key.y,key.z},nullptr,run.first,run.count,run.slot.empty());
    }
  }
  // CSG vertices are already in world space. Cutters contribute only the
  // exposed cut faces returned by Manifold, never their original solids.
  for (const auto* solid : geometry->Solids(scene.objects)) {
    const auto& object = *solid;
    const Visibility visibility{object.affectsGI,object.visibleInReflectionProbes};
    if (!object.Baked() || (!visibility.gi && !visibility.reflections) || IsSkinned(scene,object.model)) continue;
    const bool standalone = object.brushType == BrushType::Standalone;
    if (standalone && !object.model.empty()) {
      const auto* asset=FindModel(scene,object.model);
      if (!asset || !asset->Geometry()) continue;
      const auto model=ToMatrix(object.transform);
      size_t offset=0;
      int slotIndex=0;
      for (const auto& slot:asset->slots) {
        const auto& name=object.SlotName(slot.key,slot.material);
        auto response=scene.materials.Resolve(name,object.albedo.rgb,Projection::Authored,0,model,*pages_);
        Add(*asset->Geometry(),model,response,Surface::Solid,{SurfelSource::Standalone,object.id,slotIndex++},
            nullptr,offset,slot.count,false,visibility);
        offset+=slot.count;
      }
      continue;
    }
    auto material = scene.materials.Resolve(object.material,object.albedo.rgb,
      standalone ? Projection::Primitive : Projection::Dominant,int(object.shape),
      standalone ? ToMatrix(object.transform) : glm::mat4(1),*pages_);
    if (standalone)
      Add(UnitMesh(object.shape), ToMatrix(object.transform), material,
          object.shape == PrimitiveShape::Plane ? Surface::Sheet : Surface::Solid,
          {SurfelSource::Standalone, object.id},nullptr,0,0,false,visibility);
    else if (auto it = geometry->surfaces.find(object.id); it != geometry->surfaces.end()) {
      std::array<MaterialInstance,6> faces;
      const bool custom=object.faceMaterials.Any();
      if (custom) for (int f=0;f<6;++f) {
        const auto& slot=object.faceMaterials.At(f);
        faces[f]=slot.empty() ? material : scene.materials.Resolve(slot,object.albedo.rgb,
            Projection::Dominant,int(object.shape),glm::mat4(1),*pages_);
      }
      Add(*it->second,glm::mat4(1),material,Surface::Solid,{SurfelSource::CSG,object.id},custom ? &faces : nullptr,0,0,false,visibility);
    }
  }
  int component=0, reflectionComponent=0;
  for (const auto& draw:actors) {
    const Visibility visibility{draw.affectsGI,draw.visibleInReflectionProbes};
    if (draw.mobility==Mobility::Movable || (!visibility.gi && !visibility.reflections) || IsSkinned(scene,draw.modelAsset)) continue;
    const int ordinal=visibility.gi ? ++component : -(++reflectionComponent);
    SurfelOwner owner{SurfelSource::Standalone,draw.instance,0,ordinal};
    if (draw.modelAsset.empty()) {
      auto mat=scene.materials.Resolve(draw.material,draw.albedo,Projection::Primitive,int(draw.shape),draw.model,*pages_);
      Add(UnitMesh(draw.shape),draw.model,mat,draw.shape==PrimitiveShape::Plane ? Surface::Sheet : Surface::Solid,owner,nullptr,0,0,false,visibility);
    } else if (const auto* asset=FindModel(scene,draw.modelAsset); asset && asset->Geometry()) {
      size_t offset=0;
      int slotIndex=0;
      for (const auto& slot:asset->slots) {
        auto mat=scene.materials.Resolve(draw.material.empty()?slot.material:draw.material,draw.albedo,Projection::Authored,0,draw.model,*pages_);
        Add(*asset->Geometry(),draw.model,mat,Surface::Solid,{SurfelSource::Standalone,draw.instance,slotIndex++,ordinal},nullptr,offset,slot.count,false,visibility);
        offset+=slot.count;
      }
    }
  }
  Freeze(limits,mode);
}
void WorldLighting::Add(const MeshData& mesh, const glm::mat4& transform, const MaterialInstance& material, Surface surface, SurfelOwner owner,
                        const std::array<MaterialInstance,6>* faces,size_t offset,size_t count,bool terrainBase,Visibility visibility)
{
  if(!count && offset) return;
  if(offset>mesh.indices.size() || count>mesh.indices.size()-offset)
    throw std::invalid_argument("Invalid bake material range");
  if(!count) count=mesh.indices.size();
  if(!count) return;
  if(count%3 || offset%3 || offset>UINT32_MAX || count>24000000 || count/3>8000000-counts_.placed)
    throw std::length_error("Bake placement work exceeds 8 million triangles or contains an invalid range");
  if(pending_.size()>=32768 || materials_.size()+(faces?6:1)>65536)
    throw std::length_error("Bake owner or material budget exceeded");
  const auto determinant=glm::determinant(glm::mat3(transform));
  if(!std::isfinite(determinant) || determinant==0)
    throw std::invalid_argument("Singular bake transform. Check object scale.");
  for(int i=0;i<4;++i) for(int j=0;j<4;++j)
    if(!std::isfinite(transform[i][j])) throw std::invalid_argument("Non-finite bake transform");
  const auto index=uint32_t(materials_.size());
  for(int i=0;i<(faces?6:1);++i) materials_.push_back(faces?(*faces)[i]:material);
  pending_.push_back({&mesh,transform,owner,index,uint32_t(offset),uint32_t(count),0,surface,faces!=nullptr,false,terrainBase && (snow_.Enabled() || cliff_.Enabled()),visibility});
  counts_.placed+=count/3;
  if(owner.source==SurfelSource::Carver) counts_.terrain+=count/3;
  else if(owner.source==SurfelSource::CSG) counts_.csg+=count/3;
  else if(owner.y) counts_.actors+=count/3;
  else counts_.models+=count/3;
  if(!faces) {
    if(material.params.variation.w>=1) counts_.masked+=count/3;
  } else for(int i=0;i<6;++i)
    if((*faces)[i].params.variation.w>=1) counts_.masked+=mesh.faceCounts[i]/3;
}

WorldLighting::Triangle WorldLighting::Place(const BakeFace& f,const Part& part)
{
  auto point=[&](glm::vec3 p){return part.identity?p:glm::vec3(part.model*glm::vec4(p,1));};
  Triangle t{point(f.a),point(f.b),point(f.c),{},f.uv,part.material+f.face,part.surface,part.terrainLayers,part.coats};
  // Canonical world endpoints, including the UV permutation, preserve the
  // watertight shared-edge test across pages and mirrored placements.
  auto sortPair=[&](glm::vec3& a,glm::vec3& b,int i,int j) {
    if(std::tie(b.x,b.y,b.z)<std::tie(a.x,a.y,a.z)) {
      std::swap(a,b);
      std::swap(t.uv[i],t.uv[j]);
    }
  };
  sortPair(t.a,t.b,0,1);
  sortPair(t.b,t.c,1,2);
  sortPair(t.a,t.b,0,1);
  const auto n=glm::cross(t.b-t.a,t.c-t.a);
  if(glm::dot(n,n)>1e-18f) {
    t.airNormal=glm::normalize(n);
    if(glm::dot(part.normals*f.outward,t.airNormal)<0) t.airNormal=-t.airNormal;
  }
  return t;
}

void WorldLighting::Freeze(BakeLimits limits, SnapshotMode mode)
{
  const bool full=mode==SnapshotMode::Full;
  auto& plan=counts_;
  // The source pointers live only during this editor-thread pass. No mesh or
  // scene is borrowed by the worker. A slot's material is per placement.
  using Key=std::tuple<const MeshData*,uint32_t,uint32_t,bool,bool,bool>;
  std::map<Key,uint32_t> ranges;
  constexpr auto capacity=BakePages::capacity;
  for(auto& draw:pending_) {
    const bool projected=draw.terrainLayers ||
      (draw.surface==Surface::Rock && materials_[draw.material].params.variation.y<0);
    auto [it,inserted]=ranges.try_emplace({draw.mesh,draw.offset,draw.count,draw.custom,projected,draw.coats!=0},uint32_t(plan.pages));
    draw.first=it->second;
    draw.unique=full && inserted;
    const auto pages=(draw.count/3+capacity-1)/capacity;
    plan.references+=pages;
    if(inserted) {
      plan.pages+=pages;
      plan.unique+=draw.count/3;
    }
  }
  // All products below use 64-bit counters bounded above by Add().
  plan.ranges=pending_.size();
  plan.materials=materials_.capacity()*sizeof(MaterialInstance)+(snow_.Enabled()?sizeof(SnowLayer):0)+
                 (cliff_.Enabled()?sizeof(CliffLayer):0);
  plan.textures=pages_->pixels.capacity();
  plan.acceleration=BakeTree::Bytes(plan.references)+BakeTree::LocalBytes(plan.unique);
  plan.metadata=plan.materials+pending_.capacity()*sizeof(Pending)+plan.ranges*640+
      plan.pages*224+plan.references*(sizeof(PlacedPage)+BakeTree::Bytes(1))+BakePages::Cost(capacity);
  flat_=limits.flatReference;
  if (full) {
    storage_.Allocate(plan,limits);
    placements_.reserve(plan.references);
  } else if (plan.metadata>std::min(limits.resident,BakeLimits{}.resident)) {
    throw std::length_error("Lighting signatures exceed the metadata budget.");
  }
  for(const auto& draw:pending_) {
    const auto& mesh=*draw.mesh;
    Part part;
    part.visibility=draw.visibility;
    part.model=draw.model;
    part.identity=draw.model==glm::mat4(1);
    part.inverse=glm::inverse(draw.model);
    part.normals=glm::transpose(glm::mat3(part.inverse));
    part.material=draw.material;
    part.surface=draw.surface;
    part.terrainLayers=draw.terrainLayers;
    part.coats=draw.coats;
    part.first=draw.first;
    part.end=draw.count/3;
    uint64_t hash=Mix(kRevision,uint64_t(part.surface));
    for(int f=0;f<(draw.custom?6:1+draw.coats);++f) {
      const auto& mat=materials_[draw.material+f];
      if (draw.coats && f) layerEmitter_|=glm::any(glm::greaterThan(glm::vec3(mat.params.emission),glm::vec3(0)));
      for(auto byte:std::bit_cast<std::array<unsigned char,sizeof(mat.params)>>(mat.params)) hash=Mix(hash,byte);
      for(int i=0;i<4;++i) {
        const int layer=mat.params.layers[i];
        if(layer>=0) hash=Mix(hash,pages_->hashes.at(layer));
        hash=MixPoint(hash,glm::vec3(mat.inverseModel[i]));
      }
      if(draw.custom) hash=Mix(hash,mesh.faceCounts[f]);
    }
    if (part.terrainLayers) {
      hash=Mix(Mix(hash,0x434f41540001ull+part.coats),std::bit_cast<uint32_t>(contrast_));
      auto hashLayer=[&](const auto& layer) {
        const auto& params=layer.surface.params;
        layerEmitter_|=glm::any(glm::greaterThan(glm::vec3(params.emission),glm::vec3(0)));
        for (auto byte:std::bit_cast<std::array<unsigned char,sizeof(params)>>(params)) hash=Mix(hash,byte);
        for (int i=0;i<4;++i) {
          hash=Mix(hash,std::bit_cast<uint32_t>(layer.limits[i]));
          if (params.layers[i]>=0) hash=Mix(hash,pages_->hashes.at(params.layers[i]));
        }
      };
      if (cliff_.Enabled()) {
        hash=Mix(hash,0x434c49464601ull); // cliff mask revision
        hashLayer(cliff_);
      }
      if (snow_.Enabled()) hashLayer(snow_);
    }
    // An assigned scree or stone material uses the same interpolated
    // triplanar orientation as the visible mesh, without automatic layers.
    const bool projected=part.terrainLayers ||
      (part.surface==Surface::Rock && materials_[part.material].params.variation.y<0);
    auto& owners=draw.visibility.gi ? sources_ : reflectionOnly_;
    auto [it,inserted]=owners.try_emplace(draw.owner);
    if(!inserted) throw std::invalid_argument("Duplicate bake owner");
    uint32_t face=0;
    size_t endFace=mesh.faceCounts[0];
    Aabb box;
    for(uint32_t start=0;start<part.end;start+=capacity) {
      const auto count=std::min(capacity,part.end-start);
      BakePage data;
      if(draw.unique) data.faces.reserve(count);
      Aabb bounds;
      for(uint32_t j=0;j<count;++j) {
        const auto i=size_t(draw.offset)+size_t(start+j)*3;
        while(draw.custom && face<5 && i>=endFace) endFace+=mesh.faceCounts[++face];
        auto vertex=[&](size_t k)->const Vertex& {return mesh.vertices.at(mesh.indices[i+k]);};
        const auto& a=vertex(0); const auto& b=vertex(1); const auto& c=vertex(2);
        BakeFace f{a.position,b.position,c.position,a.normal+b.normal+c.normal,
                   {a.texcoord,b.texcoord,c.texcoord},face};
        if (part.coats) f.uv={PackCoated(a),PackCoated(b),PackCoated(c)};
        else if (projected) f.uv={PackTerrainNormal(a.normal),PackTerrainNormal(b.normal),PackTerrainNormal(c.normal)};
        const auto t=Place(f,part);
        if(draw.unique) {
          // Canonicalize identity pages once. Most bake queries traverse
          // static terrain and only need to test whether a face blocks light.
          if(part.identity) {
            f.a=t.a; f.b=t.b; f.c=t.c;
            f.uv=t.uv;
          }
          data.faces.push_back(f);
        }
        for(auto v:{t.a,t.b,t.c})
          if(!glm::all(glm::lessThan(glm::abs(v),glm::vec3(1e15f))))
            throw std::invalid_argument("Unsafe bake vertex");
        if(t.airNormal==glm::vec3(0)) continue;
        if(draw.visibility.gi) ++triangleCount_;
        hash=MixPoint(hash,t.airNormal);
        for(auto uv:t.uv) hash=Mix(hash,uv);
        for(auto v:{t.a,t.b,t.c}) { bounds.Expand(v); hash=MixPoint(hash,v); }
        part.area+=.5*glm::length(glm::dvec3(glm::cross(t.b-t.a,t.c-t.a)));
      }
      if(draw.unique) storage_.Append(std::move(data));
      if(!bounds.Valid()) continue;
      box.Expand(bounds);
      if (full) placements_.push_back({bounds,&it->second,part.first+start/capacity});
    }
    if(!box.Valid()) { owners.erase(it); continue; }
    part.signature=hash;
    it->second=part;
    if (draw.visibility.reflections) reflectionBounds_.Expand(box);
    if (draw.visibility.gi) {
      parts_[hash]=box;
      bounds_.Expand(box);
    } else it->second.batch=UINT32_MAX;
  }
  uint32_t batch=0;
  for(auto& [key,part]:sources_) part.batch=batch++;
  std::vector<Pending>().swap(pending_);
}

WorldLighting::Triangle WorldLighting::At(const Part& part,uint32_t i) const
{
  const auto& page=storage_.Get(part.first+i/BakePages::capacity);
  return Place(page.faces[i%BakePages::capacity],part);
}

bool WorldLighting::Prepare(const std::atomic<bool>* cancel)
{
  if(cancel && cancel->load()) return false;
  if(prepared_) return true;
  if(!storage_.Prepare(cancel)) return false;
  tree_.Build(uint32_t(placements_.size()),[&](auto i){return placements_[i].bounds;},1);
  prepared_=true;
  return !(cancel && cancel->load());
}

SurfaceSample WorldLighting::SampleMaterial(const Triangle& t,glm::vec3 point,glm::vec3 normal) const
{
  glm::vec2 uv(0);
  const bool projected=t.terrainLayers ||
    (t.surface==Surface::Rock && materials_[t.material].params.variation.y<0);
  if (projected || t.uv[0] || t.uv[1] || t.uv[2]) {
    const auto u=t.b-t.a, v=t.c-t.a, d=point-t.a, cross=glm::cross(u,v);
    const float inv=1.f/glm::dot(cross,cross);
    const float b=glm::dot(glm::cross(d,v),cross)*inv;
    const float c=glm::dot(glm::cross(u,d),cross)*inv;
    if (projected) {
      auto unpack=[&](int i){ return TerrainNormal(t.uv[i],t.coats!=0); };
      const auto n=unpack(0)*(1-b-c)+unpack(1)*b+unpack(2)*c;
      if (glm::dot(n,n)>1e-12f) normal=glm::normalize(n);
      if (!t.terrainLayers) return materials_[t.material].Evaluate(*pages_,point,normal);
      const auto w=TerrainWeights(cliff_,snow_,point,normal.y);
      DiffuseTerms terms;
      auto base=materials_[t.material].Evaluate(*pages_,point,normal,{},&terms);
      auto blend=[&](const MaterialInstance& layer,float weight) {
        if (weight<=0) return;
        DiffuseTerms shaded;
        const auto sample=layer.Evaluate(*pages_,point,normal,{},&shaded);
        weight=TerrainBlendWeight(weight,terms.height,shaded.height,contrast_);
        terms.height=glm::mix(terms.height,shaded.height,weight);
        terms.base=glm::mix(terms.base,shaded.base,weight);
        if (weight>=1.f) base.covered=sample.covered;
        terms.ao=glm::mix(terms.ao,shaded.ao,weight);
        terms.metal=glm::mix(terms.metal,shaded.metal,weight);
        base.emission=glm::mix(base.emission,sample.emission,weight);
      };
      if (w.y<1) blend(cliff_.surface,w.x);
      blend(snow_.surface,w.y);
      if (t.coats) {
        auto masks=[&](int i) {
          const auto v=glm::unpackUnorm4x8(t.uv[i]);
          return glm::vec2(v.z,v.w);
        };
        auto a=glm::clamp(masks(0)*(1-b-c)+masks(1)*b+masks(2)*c,0.f,1.f);
        if (a.x+a.y>=.9995f) a.x=1-a.y;
        blend(materials_[t.material+1],glm::clamp(a.x/std::max(1-a.y,1e-7f),0.f,1.f));
        if (t.coats>1) blend(materials_[t.material+2],a.y);
      }
      base.diffuse=terms.base*terms.ao*(1.f-terms.metal);
      return base;
    }
    const glm::vec2 coords[]={glm::unpackHalf2x16(t.uv[0]),glm::unpackHalf2x16(t.uv[1]),glm::unpackHalf2x16(t.uv[2])};
    uv=coords[0]*(1-b-c)+coords[1]*b+coords[2]*c;
  }
  return materials_[t.material].Evaluate(*pages_,point,normal,uv);
}

bool WorldLighting::InRock(glm::vec3 p,float radius) const
{
  bool inside=false;
  float best=radius*radius;
  auto near=[&](const Aabb& box) {
    const auto delta=p-glm::clamp(p,box.min,box.max);
    return glm::dot(delta,delta)<=best;
  };
  tree_.Walk(near,[&](auto index){
    const auto& placement=placements_[index];
    if(placement.part->surface!=Surface::Rock) return false;
    const auto& page=storage_.Get(placement.page);
    return page.tree.Walk(near,[&](auto i){
      const auto t=Place(page.faces[i],*placement.part);
      if(t.airNormal==glm::vec3(0)) return false;
      const auto n=glm::cross(t.b-t.a,t.c-t.a);
      const float side=glm::dot(p-t.a,t.airNormal);
      if(side*side>best) return false;
      float distance2=side*side;
      if(glm::dot(glm::cross(t.b-t.a,p-t.a),n)<0 ||
         glm::dot(glm::cross(t.c-t.b,p-t.b),n)<0 ||
         glm::dot(glm::cross(t.a-t.c,p-t.c),n)<0) {
        auto edge=[p](glm::vec3 a,glm::vec3 b){
          const auto ab=b-a;
          const auto d=p-a-ab*glm::clamp(glm::dot(p-a,ab)/glm::dot(ab,ab),0.f,1.f);
          return glm::dot(d,d);
        };
        distance2=std::min({edge(t.a,t.b),edge(t.b,t.c),edge(t.c,t.a)});
      }
      if(distance2<best) { best=distance2; inside=side<=0; }
      else if(distance2==best && side<=0) inside=true;
      return false;
    });
  });
  return inside;
}

bool WorldLighting::NearSurface(const Aabb& box) const
{
  auto overlaps=[&](const Aabb& b){return b.Overlaps(box);};
  return tree_.Walk(overlaps,[&](auto i){
    const auto& placed=placements_[i];
    if(!placed.part->visibility.gi) return false;
    if(!placed.part->identity) return true; // world placement bounds already overlap
    return storage_.Get(placed.page).tree.Walk(overlaps,[](auto){return true;});
  });
}

namespace {
bool Intersects(const Aabb& box,glm::vec3 p,glm::vec3 d,glm::vec3 inv,float distance,float padding=0)
{
  float enter=0,exit=distance;
  for(int axis=0;axis<3;++axis) {
    const float lo=box.min[axis]-p[axis]-padding,hi=box.max[axis]-p[axis]+padding;
    if(d[axis]==0) {
      if(lo>0 || hi<0) return false;
      continue;
    }
    enter=std::max(enter,(d[axis]>0?lo:hi)*inv[axis]);
    exit=std::min(exit,(d[axis]>0?hi:lo)*inv[axis]);
    if(exit<enter-1e-6f*std::max(1.f,enter)) return false;
  }
  return true;
}
}

bool WorldLighting::Trace(size_t,glm::vec3 p,glm::vec3 d,glm::vec3 inv,float& distance,
    glm::vec3* normal,glm::vec3* color,bool* insideSolid,uint32_t* batch,const uint8_t* exclude,SurfaceSample* hitMaterial,bool reflectionRay) const
{
  bool found=false;
  auto world=[&](const Aabb& b){return Intersects(b,p,d,inv,distance);};
  tree_.Walk(world,[&](auto index){
    const auto& placed=placements_[index];
    const auto& part=*placed.part;
    if(!(reflectionRay ? part.visibility.reflections : part.visibility.gi)) return false;
    if(exclude && part.visibility.gi && exclude[part.batch]) return false;
    const auto& page=storage_.Get(placed.page);
    // Only the bounds test uses local coordinates. Never normalize the
    // transformed direction: t remains a distance in world ray units.
    auto origin=p,dir=d,inverse=inv;
    float pad=0;
    if(!part.identity) {
      origin=glm::vec3(part.inverse*glm::vec4(p,1));
      dir=glm::mat3(part.inverse)*d;
      for(int i=0;i<3;++i) if(dir[i]!=0) inverse[i]=1.f/dir[i];
      pad=4e-6f*(1+glm::length(origin)+glm::length(p)*glm::length(glm::mat3(part.inverse)*glm::vec3(1)));
    }
    auto local=[&](const Aabb& b){return Intersects(b,origin,dir,inverse,distance,pad);};
    return page.tree.Walk(local,[&](auto i){
      const auto& f=page.faces[i];
      double hit;
      if(part.identity && (!HitBothSides(p,d,f.a,f.b,f.c,hit) || hit<=.0001 || hit>=distance)) return false;
      const auto t=Place(f,part);
      if(t.airNormal==glm::vec3(0)) return false;
      if(!part.identity && (!HitBothSides(p,d,t.a,t.b,t.c,hit) || hit<=.0001 || hit>=distance)) return false;
      if(materials_[t.material].params.variation.w>=1 &&
          !SampleMaterial(t,p+d*float(hit),t.airNormal).covered) return false;
      distance=float(hit);
      found=true;
      if(!normal) return true;
      if(batch) *batch=part.batch;
      const bool front=glm::dot(t.airNormal,d)<0;
      if(insideSolid) *insideSolid=!front && t.surface==Surface::Solid;
      const bool reflects=front || t.surface==Surface::Sheet;
      *normal=reflects?(front?t.airNormal:-t.airNormal):glm::vec3(0);
      if(hitMaterial && reflects) *hitMaterial=SampleMaterial(t,p+d*distance,*normal);
      if(color) *color=reflects?SampleMaterial(t,p+d*distance,*normal).diffuse:glm::vec3(0);
      return false;
    },flat_);
  },flat_);
  return found;
}

float WorldLighting::PreviewSpacing(float requested) const
{
  double area=0;
  for (auto& [owner,part]:sources_)
    area+=part.area*(part.surface==Surface::Sheet ? 2 : 1);
  if (area<65536.*requested*requested || sources_.size()>4096) return requested;
  return float(std::sqrt(area/8192.));
}

bool WorldLighting::ClosestSurface(glm::vec3 p, glm::vec3 d, float& distance, glm::vec3& normal, glm::vec3& color, bool* insideSolid) const
{
  glm::vec3 inv(0);
  for (int i = 0; i < 3; ++i) if (d[i] != 0) inv[i] = 1.0f / d[i];
  return prepared_ && Trace(0, p, d, inv, distance, &normal, &color, insideSolid);
}
bool WorldLighting::Occluded(glm::vec3 p, glm::vec3 d, float& distance) const
{
  glm::vec3 inv(0);
  for (int i = 0; i < 3; ++i) if (d[i] != 0) inv[i] = 1.0f / d[i];
  return prepared_ && Trace(0, p, d, inv, distance);
}

std::shared_ptr<SkyVolume> WorldLighting::Bake(glm::vec3 sun, const SkyVisibilitySettings& settings,
                                               const std::atomic<bool>* cancel, SkyVisibilityStats& stats,
                                               SkyUpdate& update, const std::string& path,bool cacheOnly,bool forceRefresh)
{
  stats = {};
  update.next.reset();
  if (!triangleCount_ || (cancel && cancel->load())) return {};
  auto grid = WorldGrid(bounds_, settings);
  if (!grid) return {};
  const size_t cells = size_t(grid->dims.x) * grid->dims.y * grid->dims.z;
  stats.cells = int(cells);
  stats.triangles = triangleCount_;
  // Sky sampling and packing version. Surface lighting keys stay independent.
  uint64_t signature = MixPoint(MixPoint(Mix(kRevision,2u), sun), grid->origin);
  signature = MixPoint(signature, glm::vec3(grid->dims));
  signature = Mix(signature, std::bit_cast<uint32_t>(grid->cell));
  signature = Mix(signature, settings.rays);
  for (const auto& [hash, box] : parts_) signature = Mix(signature, hash);

  // Derive dimensions locally. Never allocate based on a file header.
  if (!path.empty() && !forceRefresh) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (file && file.tellg() == std::streamoff(16 + (SkyVolume::worldStride + sizeof(ProbeRecord)) * cells)) {
      uint64_t header[2]{};
      file.seekg(0);
      file.read(reinterpret_cast<char*>(header), sizeof(header));
      if (header[0] == signature) {
        grid->texels.resize(SkyVolume::worldStride * cells);
        grid->probes.resize(cells);
        if (file.read(reinterpret_cast<char*>(grid->texels.data()), grid->texels.size()) &&
            file.read(reinterpret_cast<char*>(grid->probes.data()), cells * sizeof(ProbeRecord)) &&
            header[1] == Checksum(signature, *grid)) {
          stats.diskHit = true;
          return grid;
        }
      }
    }
  }
  if(cacheOnly) return {};
  if (update.previous) {
    const auto& old = update.previous->parts;
    for (const auto& [id, box] : old) if (!parts_.contains(id)) update.dirty.push_back(box);
    for (const auto& [id, box] : parts_) if (!old.contains(id)) update.dirty.push_back(box);
    if (update.dirty.size() > 128) update.previous.reset();
  }
  if(!Prepare(cancel)) return {};
  auto result = BakeWorldSamples(*this, std::move(grid), sun, settings, cancel, stats, update);
  if (!result || (cancel && cancel->load())) return {};
  update.next->parts = parts_;
  if (!path.empty()) {
    const uint64_t header[] = {signature, Checksum(signature, *result)};
    std::string bytes(reinterpret_cast<const char*>(header), sizeof(header));
    bytes.append(reinterpret_cast<const char*>(result->texels.data()), result->texels.size());
    bytes.append(reinterpret_cast<const char*>(result->probes.data()), cells * sizeof(ProbeRecord));
    stats.writeFailed = !WriteFileAtomic(path, bytes);
  }
  return result;
}
}  // namespace cave::carver
