#include "WorldCheck.h"
#include <carver/Terrain.h>
#include <engine/scene/Scene.h>
#include <glm/gtx/intersect.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace cave::carver {

namespace {
// Test the vertical player capsule against published collision triangles.
// Shrink the radius by a centimetre so resting contact is accepted. The
// minimum is either on a triangle edge or above its projected interior.
struct StartCapsule {
  glm::vec3 bottom,top;
  float radius;
  StartCapsule(glm::vec3 feet,const PlayerDims& p):
      bottom(feet+glm::vec3(0,p.radius,0)),top(feet+glm::vec3(0,std::max(p.radius,p.height-p.radius),0)),
      radius(std::max(.001f,p.radius-.01f)) {}

  bool Edge(glm::vec3 a,glm::vec3 b) const {
    const auto d=b-a;
    auto close=[&](float t) {
      const auto q=a+glm::clamp(t,0.f,1.f)*d;
      const auto delta=q-glm::vec3(bottom.x,glm::clamp(q.y,bottom.y,top.y),bottom.z);
      return glm::dot(delta,delta)<radius*radius;
    };
    const float len2=glm::dot(d,d);
    if (len2<1.e-14f) return close(0);
    if (close(glm::dot(bottom-a,d)/len2) || close(glm::dot(top-a,d)/len2)) return true;
    const glm::vec3 xz(d.x,0,d.z);
    return glm::dot(xz,xz)>1.e-14f && close(glm::dot(bottom-a,xz)/glm::dot(xz,xz));
  }

  bool Triangle(glm::vec3 a,glm::vec3 b,glm::vec3 c) const {
    if (glm::any(glm::greaterThan(glm::min(a,glm::min(b,c)),top+radius)) ||
        glm::any(glm::lessThan(glm::max(a,glm::max(b,c)),bottom-radius))) return false;
    if (Edge(a,b) || Edge(b,c) || Edge(c,a)) return true;
    const auto n=glm::cross(b-a,c-a);
    float lo=0,hi=1;
    auto clip=[&](glm::vec3 p,glm::vec3 q) {
      const auto inward=glm::cross(n,q-p);
      const float u=glm::dot(inward,bottom-p), v=glm::dot(inward,top-p);
      if (u<0 && v<0) return false;
      if (u<0) lo=std::max(lo,u/(u-v));
      if (v<0) hi=std::min(hi,u/(u-v));
      return lo<=hi;
    };
    if (!clip(a,b) || !clip(b,c) || !clip(c,a)) return false;
    const float u=glm::dot(n,glm::mix(bottom,top,lo)-a);
    const float v=glm::dot(n,glm::mix(bottom,top,hi)-a);
    const float extent=radius*glm::length(n);
    return std::min(u,v)<extent && std::max(u,v)>-extent;
  }

  // Accumulate parity over the whole Boolean island. A cut can contribute
  // faces to several solids, so its own triangle range is not a closed hull.
  bool Overlap(const MeshData& mesh,const std::vector<uint32_t>& indices,
               const glm::mat4* transform=nullptr,unsigned* crossings=nullptr) const {
    auto vertex=[&](size_t i) {
      const auto p=mesh.vertices[indices[i]].position;
      return transform?glm::vec3(*transform*glm::vec4(p,1)):p;
    };
    for (size_t i=0;i+2<indices.size();i+=3) {
      const auto a=vertex(i),b=vertex(i+1),c=vertex(i+2);
      if (Triangle(a,b,c)) return true;
      if (crossings) {
        glm::vec2 uv;
        float t;
        if (glm::intersectRayTriangle(bottom,glm::vec3(.29771f,1,.13517f),a,b,c,uv,t) && t>0) ++*crossings;
      }
    }
    return false;
  }
};
} // namespace

std::vector<CheckIssue> CheckWorld(const Scene& scene,const Layout& layout,
                                   const CaveSdf* sdf,const PlayerDims& player,const ChunkMap* chunks)
{
  using K=LevelKind;
  std::vector<CheckIssue> issues;
  constexpr size_t limit=256;
  const auto spawn=scene.playerStart;
  auto report=[&](Severity severity,std::string text,glm::vec3 at,uint32_t select=0,
                  IssueKind kind=IssueKind::World) {
    if (issues.size()>=limit) {
      if (issues.size()==limit)
        issues.push_back({IssueKind::World,Severity::Error,"More issues remain. Repair these and check again.",{},spawn});
      return;
    }
    if (!glm::all(glm::lessThan(glm::abs(at),glm::vec3(1.e8f)))) at=spawn;
    auto& issue=issues.emplace_back(CheckIssue{kind,severity,std::move(text),{},at});
    if (select) issue.elements.push_back(select);
  };
  constexpr auto error=Severity::Error, warning=Severity::Warning;
  size_t items=scene.objects.size()+scene.actors.size()+scene.lights.size()+scene.render.fogZones.size()+
               scene.render.reflectionProbes.size()+scene.render.water.bodies.size()+layout.shapes.size()+layout.chambers.size()+
               layout.passages.size();
  if (items>65536 || scene.organization.size()>4096) {
    report(error,"World check exceeded the item or link limit.",spawn);
    return issues;
  }
  std::map<LevelKey,glm::vec3> positions;
  std::set<uint32_t> carverIds;
  auto add=[&](K kind,uint32_t id,glm::vec3 pos) {
    const LevelKey key{kind,id};
    if (!id || !positions.emplace(key,pos).second || (key.Carver() && !carverIds.insert(id).second))
      report(error,"Missing or duplicate item ID "+std::to_string(id),pos);
  };
  for (const auto& o:scene.objects) add(K::Object,o.id,o.transform.position);
  for (const auto& x:scene.lights) add(K::Light,x.id,x.position);
  for (const auto& x:scene.actors) add(K::Actor,x.id,x.transform.position);
  for (const auto& x:scene.render.reflectionProbes) add(K::Reflection,x.id,x.transform.position);
  for (const auto& x:scene.render.fogZones) add(K::Fog,x.id,x.transform.position);
  for (const auto& x:scene.render.water.bodies) add(K::Water,x.id,x.position);
  for (const auto& x:layout.chambers) add(K::Chamber,x.id,x.pos);
  for (const auto& x:layout.passages) add(K::Passage,x.id,x.points.empty()?spawn:x.points.front().pos);
  for (const auto& x:layout.shapes) {
    CaveSdf::ShapeInfo info;
    add(K::Shape,x.id,sdf && sdf->FindShape(x.id,info)?info.frame.origin:x.pos);
  }

  std::map<LevelKey,const LevelLink*> links;
  for (const auto& link:scene.organization) {
    if (!positions.contains(link.key)) report(error,"An organization entry has no object.",spawn);
    else if (!links.emplace(link.key,&link).second)
      report(error,"Duplicate organization entry for item "+std::to_string(link.key.id),positions.at(link.key));
  }
  for (auto [key,link]:links) {
    for (bool prototype:{false,true}) {
      const auto first=prototype?link->prototype:link->parent;
      if (!first) continue;
      const std::string what="Item "+std::to_string(key.id)+(prototype?" has a broken source link.":" has a broken parent link.");
      auto cur=first;
      for (size_t depth=0;cur;++depth) {
        if (cur==key || depth>=(prototype?32u:links.size()) || !positions.contains(cur) ||
            (prototype && cur.kind!=key.kind)) {
          report(error,what,positions.at(key),key.Carver()?key.id:0);
          break;
        }
        const auto it=links.find(cur);
        if (it==links.end()) break;
        cur=prototype?it->second->prototype:it->second->parent;
      }
    }
  }
  std::set<std::string> known;
  for (const auto& m:scene.materials.entries) {
    known.insert(m.name);
    if (!m.assetId.empty()) known.insert("asset://"+m.assetId);
  }
  auto checkMaterial=[&](const std::string& name,glm::vec3 p,uint32_t id=0) {
    if (!name.empty() && !known.contains(name)) report(error,"Missing material "+name.substr(0,128),p,id);
  };
  checkMaterial(scene.materials.rock,spawn);
  if (scene.materials.snow.enabled) checkMaterial(scene.materials.snow.material,spawn);
  if (scene.materials.cliff.enabled) checkMaterial(scene.materials.cliff.material,spawn);
  auto checkModel=[&](const std::string& model,glm::vec3 p) {
    if (model.empty()) return;
    const auto* asset=FindModel(scene,model);
    if (!asset || !asset->Geometry()) report(error,"Missing mesh "+model.substr(0,128),p);
  };
  for (const auto& r:scene.scatter.rules) if (r.enabled) {
    const glm::vec3 p(r.center.x,spawn.y,r.center.y);
    checkMaterial(r.material,p);
    checkModel(r.model,p);
  }
  const auto geometry=scene.Geometry();
  if (!scene.geometryError.empty()) report(error,scene.geometryError,spawn);
  std::set<uint32_t> additive,collidable;
  for (const auto& o:scene.objects) {
    const auto p=o.transform.position;
    if (o.collides) collidable.insert(o.id);
    checkMaterial(o.material,p);
    for (int i=0;i<6;++i) checkMaterial(o.faceMaterials.At(i),p);
    for (const auto& slot:o.overrides) checkMaterial(slot.material,p);
    if (o.brushType==BrushType::Standalone) { checkModel(o.model,p); continue; }
    if (o.brushType==BrushType::Additive) additive.insert(o.booleanScope);
    else if (!o.cut.Rock() && !additive.contains(o.booleanScope))
      report(warning,o.name+" has no earlier solid in its Boolean scope.",p);
    const bool cutsRock=o.brushType==BrushType::Subtractive && o.cut.Rock();
    if (geometry && scene.geometryError.empty() && !cutsRock && !geometry->surfaces.contains(o.id) && !geometry->Cuts(o.id))
      report(warning,o.name+" contributes no faces. Check its order and overlap.",p);
  }
  for (const auto& c:layout.chambers) checkMaterial(c.cut.material,c.pos,c.id);
  for (const auto& p:layout.passages) checkMaterial(p.cut.material,p.points.empty() ? spawn:p.points.front().pos,p.id);
  for (const auto& s:layout.shapes) checkMaterial(s.cut.material,s.pos,s.id);
  for (const auto& s:layout.shapes) if (s.Active() && s.IsTerrain()) {
    checkMaterial(s.terrain.material,s.pos,s.id);
    if (s.terrain.kind!=TerrainKind::SurfacePath || !s.terrain.relative || !s.layer.support) continue;
    const auto* base=layout.FindShape(s.layer.support);
    if (!base || base->terrain.kind!=TerrainKind::Landmass)
      report(error,s.name+" needs a valid supporting landmass.",s.pos,s.id);
    else if (!base->Active()) report(warning,s.name+" is suspended by a muted landmass.",s.pos,s.id);
  }
  if (sdf && sdf->Land()) for (const auto& form:sdf->Land()->Forms()) {
    if (form.settings.kind!=TerrainKind::SurfacePath) continue;
    bool steep=false,narrow=false;
    const auto* shape=layout.FindShape(form.id);
    const float design=shape?shape->terrain.slopeLimit:0.f;
    const float slope=design>0 ? std::min(design,player.maxSlopeDeg) : player.maxSlopeDeg;
    for (const auto& span:form.spans) {
      const auto delta=span.b-span.a;
      if (!steep && glm::degrees(std::atan2(std::abs(delta.y),std::hypot(delta.x,delta.z)))>slope) {
        report(warning,"Path exceeds the walking or design slope.",(span.a+span.b)*.5f,form.id,IssueKind::Steep);
        steep=true;
      }
      if (!narrow && std::min(span.start.width,span.end.width)<2*player.radius) {
        report(warning,"Path is narrower than the player.",span.start.width<span.end.width?span.a:span.b,form.id,IssueKind::TooNarrow);
        narrow=true;
      }
    }
  }
  const StartCapsule capsule(spawn,player);
  bool inRock=sdf && (!layout.chambers.empty() || !layout.passages.empty() || !layout.shapes.empty()) &&
              sdf->Eval(capsule.bottom)>0;
  if (chunks && !inRock) for (const auto& [k,chunk]:*chunks) {
    if (ChunkBounds(k,layout.params.voxelSize).Distance(spawn)>player.height+2*layout.params.voxelSize) continue;
    if (capsule.Overlap(chunk.mesh,chunk.CollisionIndices())) { inRock=true; break; }
  }
  if (inRock) report(error,"Rock obstructs the player start.",spawn,0,IssueKind::NoSpace);
  if (geometry && scene.geometryError.empty()) {
    for (const auto& [key,island]:geometry->islands) {
      unsigned crossings=0;
      bool closed=true,overlap=false;
      uint32_t owner=key;
      for (const auto& [id,mesh]:island->meshes) {
        if (!collidable.contains(id)) {closed=false;continue;}
        if (capsule.Overlap(mesh,mesh.indices,nullptr,&crossings)) {owner=id;overlap=true;break;}
      }
      if (overlap || (closed && (crossings&1u)))
        report(error,"Brush "+std::to_string(owner)+" obstructs the player start.",spawn,0,IssueKind::NoSpace);
    }
    for (const auto& o:scene.objects) if (o.collides && o.brushType==BrushType::Standalone) {
      const auto* model=o.model.empty()?nullptr:FindModel(scene,o.model);
      const auto* mesh=o.model.empty()?&UnitMesh(o.shape):model?model->Geometry():nullptr;
      if (!mesh) continue;
      const auto transform=ToMatrix(o.transform);
      unsigned crossings=0;
      const bool closed=o.model.empty() && o.shape!=PrimitiveShape::Plane;
      if (capsule.Overlap(*mesh,mesh->indices,&transform,closed?&crossings:nullptr) || (crossings&1u))
        report(error,o.name+" obstructs the player start.",spawn,0,IssueKind::NoSpace);
    }
  }
  std::stable_sort(issues.begin(),issues.end(),[](const auto& a,const auto& b){return a.severity>b.severity;});
  return issues;
}
} // namespace cave::carver
