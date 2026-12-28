#include "Mountain.h"
#include <engine/scene/Scene.h>
#include <algorithm>
#include <cstdio>

namespace cave::carver {
namespace {

constexpr const char* snow="Mountain snow";

void Add(MaterialLibrary& all,SurfaceMaterial m) {
  if (std::none_of(all.entries.begin(),all.entries.end(),[&](const auto& e) { return e.name==m.name; }))
    all.entries.push_back(std::move(m));
}

SurfaceMaterial Look(const char* name,glm::vec3 colour,float roughness) {
  SurfaceMaterial m;
  m.name=name;
  m.baseColor.rgb=colour;
  m.floorTint.rgb=m.dampTint.rgb=glm::vec3(1);
  m.emission.rgb=glm::vec3(0);
  m.roughness=roughness;
  m.projection=Projection::Triplanar;
  return m;
}

} // namespace

Shape MakeMountain(const land::Preset& preset,glm::vec3 centre) {
  const auto plan=land::LandPlan::Read(preset.text);
  const float half=plan.size/2;
  Shape s;
  s.name=preset.name;
  s.pos=centre;
  s.closedPath=true;
  s.pathPoints={{-half,0,-half},{half,0,-half},{half,0,half},{-half,0,half}};
  s.terrain.kind=TerrainKind::Landmass;
  s.terrain.depth=6;
  auto& r=s.terrain.relief;
  r.enabled=true;
  r.plan=preset.text;
  r.turf=kLandGrass;
  r.scree=kLandScree;
  r.height=0;
  for (const auto& line : plan.lines) for (const auto& p : line.points) r.height=std::max(r.height,p.z);
  return s;
}

float MountainVoxel(float size) { return size>256 ? 1.f : size>96 ? .5f : .25f; }

// Photographed rock and rubble, CC0 (assets/textures/locker/README.md).
static SurfaceMaterial Stone(float width) {
  auto stone=Look(kLandRock,{.5f,.8f,1.f},.89f);
  stone.geology=Geology::Strata;
  stone.baseMap="locker/cliff_side_diff_1k.jpg";
  stone.normalMap="locker/cliff_side_nor_dx_1k.jpg";
  stone.ormMap="locker/cliff_side_ormh_1k.png";
  stone.ormHeight=true;
  stone.tilesPerMeter=width>256 ? .07f : .12f; // seen from far, a small tile repeats too often
  stone.normalStrength=1.1f;
  stone.macroVariation=.29f;
  stone.occlusionStrength=.83f;
  stone.reliefCm=8;
  return stone;
}

void AddLandSurface(Scene& scene,const std::string& material) {
  if (material!=kLandRock && material!=kMeadowRock) return;
  auto stone=Stone(0);
  if (material==kMeadowRock) {
    // Tint upward-facing rock only. A vertical cut must still show stone,
    // even if this outline later becomes a solved mountain.
    stone.name=kMeadowRock;
    stone.floorSlope=.62f;
    stone.floorTint.rgb={.45f,.86f,.33f};
  }
  Add(scene.materials,std::move(stone));
}

void AddLandMaterials(Scene& scene,float width) {
  auto& all=scene.materials;
  Add(all,Stone(width));
  auto loose=Look(kLandScree,{.7f,.74f,.78f},.95f);
  loose.geology=Geology::Scree;
  loose.baseMap="locker/rocks_ground_08_diff_1k.jpg";
  loose.normalMap="locker/rocks_ground_08_nor_dx_1k.jpg";
  loose.ormMap="locker/rocks_ground_08_ormh_1k.png";
  loose.ormHeight=true;
  loose.tilesPerMeter=.5f;
  loose.macroVariation=.22f;
  loose.reliefCm=3;
  Add(all,std::move(loose));
  Add(all,Look(kLandGrass,{.105f,.125f,.045f},.95f));
}

std::string DressLevel(Scene& scene,Layout& layout,const land::Preset& preset,const Shape* becoming) {
  const auto plan=land::LandPlan::Read(preset.text);
  AddLandMaterials(scene,plan.size);
  auto& all=scene.materials;
  // What changes for the whole level is said, the coarser steps first: a status line shows the start of a long text.
  std::string news,look;
  const bool first=std::none_of(layout.shapes.begin(),layout.shapes.end(),[&](const auto& s) { return s.IsTerrain() && &s!=becoming; });
  if (first && all.rock!=kLandRock) {
    look=" The level's rock is "+std::string(kLandRock)+" now"+(all.rock.empty() ? std::string() : " instead of "+all.rock)+".";
    all.rock=kLandRock;
  }
  float highest=0;
  for (const auto& line : plan.lines) for (const auto& p : line.points) highest=std::max(highest,p.z);
  if (highest>100 && !all.snow.enabled) {
    auto white=Look(snow,{.80f,.85f,.92f},.7f);
    white.macroVariation=.03f;
    Add(all,std::move(white));
    all.snow.enabled=true;
    all.snow.material=snow;
    all.snow.elevation=72;
    all.snow.transition=30;
    all.snow.slope=56;
    all.snow.slopeFade=18;
    look+=" The level has snow from 72 m up now.";
  }
  const float voxel=MountainVoxel(plan.size);
  if (layout.params.voxelSize<voxel) {
    char text[160];
    std::snprintf(text,sizeof text,"Rock of this level is now made in steps of %.2g m instead of %.2g m, because the land is %.0f m wide.",
                  voxel,layout.params.voxelSize,plan.size);
    news=text;
    layout.params.voxelSize=voxel;
  }
  news+=look;
  if (!news.empty() && news.front()==' ') news.erase(0,1);
  return news;
}

} // namespace cave::carver
