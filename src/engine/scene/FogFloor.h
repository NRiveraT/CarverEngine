#pragma once
#include <engine/scene/Scene.h>
#include <array>
#include <algorithm>
#include <cmath>

namespace cave {
// Height in the zone's local unit box (zero at its bottom). Each column
// keeps the highest static triangle inside the box. No scene copies or BVH.
struct FogFloor {
  static constexpr int side=16;
  std::array<glm::vec4,side*side/4> rows{};
  void Raster(const MeshData& mesh,const glm::mat4& toBox)
  {
    auto point=[&](uint32_t index) {
      auto p=glm::vec3(toBox*glm::vec4(mesh.vertices[index].position,1))+.5f;
      return glm::vec3(p.x*(side-1),p.z*(side-1),p.y);
    };
    for (size_t i=0;i+2<mesh.indices.size();i+=3) {
      auto a=point(mesh.indices[i]),b=point(mesh.indices[i+1]),c=point(mesh.indices[i+2]);
      auto lo=glm::min(a,glm::min(b,c)),hi=glm::max(a,glm::max(b,c));
      if (hi.z<0 || lo.z>1 || hi.x<0 || hi.y<0 || lo.x>side-1 || lo.y>side-1) continue;
      auto u=b-a,v=c-a;
      float det=u.x*v.y-u.y*v.x;
      if (!(std::abs(det)>1e-8f)) continue;
      for (int y=int(std::ceil(std::max(0.f,lo.y)));y<side && y<=hi.y;++y)
        for (int x=int(std::ceil(std::max(0.f,lo.x)));x<side && x<=hi.x;++x) {
          float s=((x-a.x)*v.y-(y-a.y)*v.x)/det;
          float t=((y-a.y)*u.x-(x-a.x)*u.y)/det;
          if (s<-.00001f || t<-.00001f || s+t>1.00001f) continue;
          float h=a.z+s*u.z+t*v.z;
          int k=y*side+x;
          if (h>=0 && h<=1) rows[k/4][k%4]=std::max(rows[k/4][k%4],h);
        }
    }
  }
};
static_assert(sizeof(FogFloor)==1024);

inline Transform FogTransform(Transform t)
{
  t.scale=glm::clamp(t.scale,glm::vec3(.05f),glm::vec3(500.f));
  return t;
}

template<class Chunks>
FogFloor BuildFogFloor(const FogZone& zone,const Scene& scene,const Chunks& chunks)
{
  FogFloor map{};
  auto inv=glm::inverse(ToMatrix(FogTransform(zone.transform)));
  for (const auto& [key,chunk]:chunks) map.Raster(chunk.mesh,inv);
  auto geometry=scene.Geometry();
  for (const auto& [id,mesh]:geometry->surfaces) if (mesh) map.Raster(*mesh,inv);
  for (auto& o:scene.objects) {
    if (o.brushType!=BrushType::Standalone || !o.Baked() || IsSkinned(scene,o.model)) continue;
    auto* asset=FindModel(scene,o.model);
    auto* mesh=o.model.empty() ? &UnitMesh(o.shape) : asset ? asset->Geometry() : nullptr;
    if (mesh) map.Raster(*mesh,inv*ToMatrix(o.transform));
  }
  return map;
}

struct FogFloorCache {
  struct Entry {
    uint64_t revision=0;
    uint32_t id=0;
    glm::mat4 model{0};
    FogFloor floor{};
  };
  std::array<Entry,FogZone::limit> entries{};
  template<class Chunks>
  void Update(uint64_t revision,const Scene& scene,const Chunks& chunks)
  {
    const auto& zones=scene.render.fogZones;
    for (size_t i=0;i<std::min(zones.size(),entries.size());++i) {
      const auto& z=zones[i];
      if (!z.enabled || !z.followFloor) continue;
      auto matrix=ToMatrix(FogTransform(z.transform));
      auto& entry=entries[i];
      if (entry.id==z.id && entry.model==matrix && entry.revision==revision) continue;
      entry={revision,z.id,matrix,BuildFogFloor(z,scene,chunks)};
    }
  }
};
} // namespace cave
