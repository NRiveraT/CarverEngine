#include "Scene.h"
#include "BakeFile.h"
#include "ModelUse.h"
#include "Material.inl"
#include <engine/core/Files.h>
#include <engine/Paths.h>
#include <fstream>
#include "Motion.h"
#include "MoveLibrary.h"
#include "States.h"
#include <glm/gtx/quaternion.hpp>
#include "Skinning.inl"
#include "ImportModel.inl"

#include <engine/core/Files.h>
#include <algorithm>


namespace cave {

Scene MakeDefaultScene()
{
  Scene s;
  auto addObject = [&](const char* name, PrimitiveShape shape, glm::vec3 pos, glm::vec3 scale, glm::vec3 color) {
    Object o;
    o.id = s.NewId();
    o.name = name;
    o.shape = shape;
    o.transform.position = pos;
    o.transform.scale = scale;
    o.albedo.rgb = color;
    s.objects.push_back(o);
  };
  addObject("Ground", PrimitiveShape::Plane, {0, 0, 0}, {60, 1, 60}, {0.45f, 0.43f, 0.4f});
  addObject("Step 0.3m", PrimitiveShape::Box, {-3, 0.15f, 0}, {1.5f, 0.3f, 1.5f}, {0.6f, 0.5f, 0.4f});
  addObject("Step 0.6m", PrimitiveShape::Box, {-3, 0.3f, -2}, {1.5f, 0.6f, 1.5f}, {0.6f, 0.4f, 0.4f});
  addObject("Ramp 30deg", PrimitiveShape::Box, {3, 0.5f, -2}, {2, 0.2f, 4}, {0.4f, 0.5f, 0.6f});
  s.objects.back().transform.rotationDeg = {30, 0, 0};
  addObject("Pillar", PrimitiveShape::Cylinder, {0, 1.5f, -6}, {1, 3, 1}, {0.5f, 0.5f, 0.55f});
  addObject("Boulder", PrimitiveShape::Sphere, {4, 1, 3}, {2, 2, 2}, {0.5f, 0.45f, 0.4f});

  Light l;
  l.id = s.NewId();
  l.name = "Torch";
  l.position = {1, 2, 1};
  s.lights.push_back(l);
  return s;
}

// Read the original local operations once. All subsequent saves use world objects.
struct LegacyBrush {
  std::string operation = "Subtract";
  PrimitiveShape shape = PrimitiveShape::Box;
  glm::vec3 center{0}, rotationDeg{0}, size{.5f, .8f, 1.2f};
};
BOOST_DESCRIBE_STRUCT(LegacyBrush, (), (operation, shape, center, rotationDeg, size))

static void ExpandLegacyBrushes(Scene& scene, const json& data)
{
  for (const auto& actor : scene.actors) scene.nextId = std::max(scene.nextId, actor.id + 1);
  if (!data.contains("objects")) return;
  for (const auto& o : scene.objects) scene.nextId = std::max(scene.nextId, o.id + 1);
  for (const auto& l : scene.lights) scene.nextId = std::max(scene.nextId, l.id + 1);
  std::vector<Object> objects;
  for (size_t i = 0; i < scene.objects.size(); ++i) {
    const auto& base = scene.objects[i];
    objects.push_back(base);
    const auto& record = data.at("objects").at(i);
    if (!record.contains("brushes")) continue;
    const auto& tr = base.transform;
    const auto axes = RotationMatrix(tr.rotationDeg);
    for (const auto& brush : record.at("brushes").get<std::vector<LegacyBrush>>()) {
      Object child;
      child.id = scene.NewId();
      child.name = base.name + " " + brush.operation + " " + std::to_string(child.id);
      child.shape = brush.shape;
      child.brushType = brush.operation == "Subtract" ? BrushType::Subtractive : BrushType::Additive;
      child.albedo = base.albedo;
      child.collides = base.collides;
      child.transform.position = tr.position + axes * (tr.scale * brush.center);
      child.transform.rotationDeg = RotationDegFromMatrix(axes * RotationMatrix(brush.rotationDeg));
      child.transform.scale = tr.scale * brush.size;
      if (child.shape == PrimitiveShape::Plane) child.transform.scale.y /= kPlaneThickness;
      objects.push_back(child);
    }
  }
  scene.objects = std::move(objects);
}

void SettleWater(Scene& scene)
{
  scene.render.water.Settle();
  for (const auto& body:scene.render.water.bodies) scene.nextId=std::max(scene.nextId,body.id+1);
}

bool LoadScene(const std::string& path, Scene& out, std::string* error)
{
  auto text = ReadTextFile(path);
  if (!text) {
    if (error) *error = "cannot read " + path;
    return false;
  }
  try {
    Scene s;
    const json j = json::parse(*text);
    if (!j.is_object()) throw std::runtime_error("Invalid scene document");
    if (const auto objects = j.find("objects"); objects != j.end()) {
      for (const auto& entry : *objects) {
        auto it = entry.find("profile");
        if (it == entry.end()) continue;
        if (!it->is_object() || !it->contains("kind")) throw std::runtime_error("Invalid brush profile.");
        if ((it->contains("points") && it->at("points").size() > BrushProfile::maxPoints) ||
            (it->contains("path") && it->at("path").size() > BrushProfile::maxPath))
          throw std::runtime_error("Brush profile has too many points.");
        const auto kind = it->at("kind").get<ProfileKind>();
        if (it->at("kind") != json(kind)) throw std::runtime_error("Unknown brush profile.");
      }
    }
    j.get_to(s);
    ExpandLegacyBrushes(s, j);
    for (auto& o : s.objects) KeepOldCut(o, CutScope::Buildings);
    for (const auto& o : s.objects) {
      if (o.profile.kind == ProfileKind::Primitive) continue;
      if (o.shape != PrimitiveShape::Box || o.brushType == BrushType::Standalone || !o.model.empty())
        throw std::runtime_error("Only a CSG box can hold a profile.");
      std::string reason;
      if (!BuildProfile(o.profile, glm::abs(o.transform.scale), reason))
        throw std::runtime_error(o.name + ": " + reason);
    }
    auto& render=s.render;
    const auto block=j.find("render");
    if(block==j.end() || !block->contains("lightingMode")) {
      // Old hybrid levels without a bake keep the interactive solver.
      // Never infer a mode from disk after the author has saved a choice.
      bakefile::Header header{};
      if(render.hybridLighting && bakefile::ReadHeader(path+".lighttiles",header)) {
        render.lightingMode=LightingMode::PathTraced;
        render.pathBake={int(std::lround(100*header.spacing)),int(header.paths),
                         int(header.depth),render.bounceSmoothing};
      }
    }
    if(!render.PathTraced() && !render.StaticProbes()) render.lightingMode=LightingMode::Approximate;
    auto& clouds=render.clouds;
    clouds.base=std::clamp(clouds.base,-100000.f,100000.f);
    clouds.thickness=std::clamp(clouds.thickness,.5f,5000.f);
    clouds.size=std::clamp(clouds.size,1.f,5000.f);
    clouds.reach=std::clamp(clouds.reach,5.f,50000.f);
    clouds.coverage=std::clamp(clouds.coverage,0.f,1.f);
    clouds.density=std::clamp(clouds.density,0.f,2.f);
    clouds.wind=glm::clamp(clouds.wind,-100.f,100.f);
    clouds.quality=std::clamp(clouds.quality,0,2);
    clouds.seed=std::clamp(clouds.seed,0,1000000);
    SettleWater(s);  // new water takes the level's next number
    render.probeRays=std::clamp(render.probeRays,32,192);
    render.probeBounces=std::clamp(render.probeBounces,1,4);
    render.probeFireflyClamp=std::clamp(render.probeFireflyClamp,0.f,256.f);
    if(render.probeSpacingCm!=0) render.probeSpacingCm=std::clamp(render.probeSpacingCm,25,500);
    auto& settings=render.pathBake;
    settings.spacingCm=std::clamp(settings.spacingCm,5,1000);
    settings.samples=std::clamp(settings.samples,1,4096);
    settings.bounces=std::clamp(settings.bounces,1,12);
    settings.smoothing=std::clamp(settings.smoothing,0.f,1.f);
    modelio::Require(s.render.reflectionProbes.size()<=ReflectionProbe::limit,"Reflection volume limit exceeded");
    for(const auto& probe:s.render.reflectionProbes) {
      const auto& tr=probe.transform;
      for(auto v:{tr.position,tr.rotationDeg,tr.scale})
        modelio::Require(glm::all(glm::lessThan(glm::abs(v),glm::vec3(1e7f))),"Invalid probe transform");
      modelio::Require(glm::all(glm::greaterThan(tr.scale,glm::vec3(0))),"Invalid probe dimensions");
    }
    modelio::Require(s.render.fogZones.size()<=FogZone::limit,"Local fog volume limit exceeded");
    modelio::Require(s.models.size()<=modelio::levelModels,"The level has more than 4096 models");
    size_t total=0;
    std::set<std::string> names;
    for (const auto& m:s.models) {
      modelio::Require(!m.name.empty() && names.insert(m.name).second && m.slots.size()<=64,
                       "Invalid model name or slot count");
      modelio::Require(!m.revision.empty() && m.revision.size()<=20 &&
                       m.revision.find_first_not_of("0123456789")==std::string::npos,"Invalid mesh cache key");
      std::error_code ec;
      auto size=modelio::ResidentBytes(modelio::Revision(m.revision),ec);
      if (!ec) {
        modelio::Require(size<=modelio::levelBytes-total,"The models of the level need more than 4 GB");
        total+=size;
      }
    }
    modelio::Require(ModelPlacementsFit(s),"Static instance geometry limit exceeded");
    // Upgrade only matching revisions. Preserve level-specific names,
    // geometry and overrides. Missing catalogs leave legacy levels usable.
    for (size_t i=0;i<s.models.size();i++) {
      auto& old=s.models[i];
      if (old.assetId.empty()) continue;
      if (old.completeMaps && std::none_of(s.materials.entries.begin(),s.materials.entries.end(),
          [&](const auto& m){return !m.alphaImported && m.assetId.starts_with(old.assetId+"/");})) continue;
      try {
        auto a=ReadContent(old.assetId);
        if (a.model.revision!=old.revision) continue;
        std::string warning;
        if (!AttachContent(s,a,warning)) continue;
      } catch (const std::exception&) {continue;}
    }
    if (auto it = j.find("player"); it != j.end()) s.legacyPlayer = *it;
    out = std::move(s);
    return true;
  } catch (const std::exception& e) {
    if (error) *error = e.what();
    return false;
  }
}

bool SaveScene(const std::string& path, const Scene& scene, std::string* error)
{
  const std::string text = json(scene).dump(2);
  if (!WriteFileAtomic(path, text)) {
    if (error) *error = "cannot write " + path;
    return false;
  }
  return true;
}

}  // namespace cave
