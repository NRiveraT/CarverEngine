#include "SculptProjection.h"
#include <carver/CompoundProjection.h>
#include <carver/Terrain.h>
#include <carver/Sdf.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace cave::carver {
namespace {
TerrainField Surface(const Shape& s,int seed)
{
  auto layout=NewWorld();
  layout.params.seed=seed;
  auto& shape=layout.shapes.emplace_back(s);
  shape.sculpt={};
  shape.layer.enabled=true;
  return TerrainField(layout);
}

using Column=std::array<int,4>; // source grid, level, x, z
struct Heights {
  std::array<float,16> top{},edge{};
  SculptLift lift;
  bool published=false;
};

// An upright landmass has a unique top at each horizontal position. Keep
// the entire signed stencil at its original depth relative to that top.
// Only occupied XZ columns need data, even after many changes of seed.
bool ReprojectMountain(const Shape& before,Shape& after,int oldSeed,int newSeed,size_t capacity)
{
  if (before.pos!=after.pos || before.rotationDeg!=after.rotationDeg ||
      before.pathPoints!=after.pathPoints || before.LayerStrength()!=after.LayerStrength()) return false;
  const auto oldTerrain=Surface(before,oldSeed),newTerrain=Surface(after,newSeed);
  const auto* a=oldTerrain.Find(before.id);
  const auto* b=newTerrain.Find(after.id);
  if (!a || !b || glm::length(a->frame.rot[1]-glm::vec3(0,1,0))>1.e-5f) return false;

  const auto& src=before.sculpt;
  (void)SculptField(src);
  std::map<Column,const SculptLift*> previous;
  for (const auto& t:src.lifts) previous.emplace(Column{t.grid,t.level,t.x,t.z},&t);
  std::map<Column,Heights> columns;
  // A newly drawn block may straddle both the top and the underside.
  // A fixed and a moving block can share coordinates in distinct grids.
  std::vector<std::array<int,2>> indices(src.grids.size()+1);
  SculptLayer result;
  result.enabled=after.sculpt.enabled;
  result.spacing=src.spacing;
  for (const auto& block:src.blocks) {
    const auto grid=block.grid ? src.grids[block.grid-1] : SculptGrid{};
    if (!(grid.y.y>0) || grid.y.x!=0 || grid.y.z!=0) return false;
    const float pitch=std::ldexp(src.spacing,block.level);
    const auto origin=4.f*glm::vec3(block.x,block.y,block.z);
    const Column key{block.grid,block.level,block.x,block.z};
    const auto prior=previous.find(key);
    auto [it,fresh]=columns.try_emplace(key);
    auto& tile=it->second;
    if (fresh) {
      tile.lift={block.x,block.z,block.level};
      for (int i=0;i<16;++i) {
        const glm::vec3 node(origin.x+float(i&3),0,origin.z+float(i/4));
        const auto p=a->frame.ToWorld(grid.offset+grid.Basis()*(node*pitch));
        const glm::vec2 q(p.x,p.z);
        const float top=a->Top(q);
        tile.top[i]=top;
        tile.edge[i]=SdPolygon(a->outline,a->Domain(q));
        const float base=prior==previous.end()?0.f:prior->second->values[i];
        tile.lift.values[i]=base+(b->Top(q)-top)/grid.y.y;
      }
    }
    SculptBlock split[2]={block,block};
    bool used[2]={};
    if (prior!=previous.end()) {
      used[1]=true; // already attached, even when the new peak is very low
    } else {
      for (int i=0;i<64;++i) if (block.values[i]) {
        const glm::vec3 node=origin+glm::vec3(i&3,(i>>2)&3,i>>4);
        const float y=a->frame.ToWorld(grid.offset+grid.Basis()*(node*pitch)).y;
        const int column=(i&3)+4*(i>>4);
        const float top=tile.top[column],bottom=a->bounds.min.y;
        // Mirror the cap, skirt and underside coordinates used by Form::Rock.
        // A mark on an upright side or the underside stays on that surface.
        const float skirt=a->settings.skirt*glm::clamp((top-y)/std::max(top-bottom,.00001f),0.f,1.f);
        const float wall=(skirt-tile.edge[column])*a->settings.domainScale.y;
        const bool follows=top-y<=std::min(y-bottom,wall);
        used[follows]=true;
        split[!follows].values[i]=0;
      }
      if (!used[1]) used[0]=true;
    }
    for (int side=0;side<2;++side) if (used[side]) {
      if (result.blocks.size()>=capacity) return false;
      auto& slot=indices[block.grid][side];
      if (!slot && (block.grid || side)) {
        result.grids.push_back(grid);
        slot=int(result.grids.size());
      }
      split[side].grid=slot;
      result.blocks.push_back(split[side]);
      if (side && !tile.published) {
        tile.lift.grid=slot;
        result.lifts.push_back(tile.lift);
        tile.published=true;
      }
    }
  }
  (void)SculptField(result);
  after.sculpt=std::move(result);
  return true;
}

bool ElevationChanged(const TerrainSettings& a,const TerrainSettings& b,int oldSeed,int newSeed)
{
  return ((a.relief.enabled || b.relief.enabled) && a.relief!=b.relief) ||
         a.noise!=b.noise || (b.noise>0 && (a.frequency!=b.frequency || oldSeed!=newSeed));
}
} // namespace

ProjectionReport ReprojectSculpts(const Layout& before,Layout& after)
{
  ProjectionReport report;
  size_t total=after.SculptBlockCount();
  for (auto& shape:after.shapes) {
    if (shape.sculpt.blocks.empty()) continue;
    const auto* old=before.FindShape(shape.id);
    if (!old) continue;
    const bool land=old->terrain.kind==TerrainKind::Landmass && shape.terrain.kind==TerrainKind::Landmass &&
        ElevationChanged(old->terrain,shape.terrain,before.params.seed,after.params.seed);
    const bool compound=!old->IsTerrain() && !shape.IsTerrain() &&
        (old->primitives.size()>1 || shape.primitives.size()>1) && old->primitives!=shape.primitives;
    if (!land && !compound) continue;
    // A whole-object scale, an explicit stroke or a restored layer already
    // carries its own mapping. Never apply the change twice.
    const auto& src=old->sculpt;
    auto& dst=shape.sculpt;
    if (src.spacing!=dst.spacing || src.blocks!=dst.blocks || src.grids!=dst.grids || src.lifts!=dst.lifts) continue;
    const size_t others=total-dst.blocks.size();
    const size_t capacity=SculptLayer::limit-std::min(others,SculptLayer::limit);
    bool ok=false;
    try {
      ok=land ? ReprojectMountain(*old,shape,before.params.seed,after.params.seed,capacity)
              : ReprojectCompound(*old,shape,capacity);
    } catch (const std::logic_error&) {
      // An intermediate invalid terrain edit must still be undoable.
    }
    if (ok) {
      total=others+dst.blocks.size();
      ++report.transferred;
    } else {
      if (!report.skipped++) report.firstSkipped=shape.id;
    }
  }
  return report;
}

} // namespace cave::carver
