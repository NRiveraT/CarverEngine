#pragma once
#include <engine/reflect/Reflect.h>

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cave {

// Authoring data only. Results are rebuilt from published Carver geometry
// and never enter the actor list, physics or static lighting inputs.
struct ScatterStamp {
  glm::vec3 center{};
  float radius=2.f;
  bool include=false;
  bool operator==(const ScatterStamp&) const = default;
};
BOOST_DESCRIBE_STRUCT(ScatterStamp,(),(center,radius,include))

struct ScatterRule {
  bool enabled=true;
  std::string model, modelId, material;
  glm::vec2 center{};
  float radius=12.f, spacing=1.5f, density=.45f;
  glm::vec2 slope{0,45}, altitude{-1000,1000}, scale{.25f,.65f};
  glm::vec3 tint{.48f,.44f,.42f};
  int seed=17;
  bool align=true, paintedOnly=false;
  float pathMargin=1, distance=80.f, offset=0;
  std::vector<ScatterStamp> stamps;
  bool operator==(const ScatterRule&) const = default;
};
BOOST_DESCRIBE_STRUCT(ScatterRule,(),(enabled,model,modelId,material,center,radius,spacing,density,slope,altitude,scale,tint,seed,align,paintedOnly,pathMargin,distance,offset,stamps))

struct ScatterData {
  static constexpr size_t maxRules=64, maxStamps=1024, maxCells=size_t(1)<<18;
  static constexpr size_t maxInstances=16384, maxRanges=32768, maxIndices=6000000;
  std::vector<ScatterRule> rules;
  bool operator==(const ScatterData&) const = default;
};

inline bool ValidScatter(const ScatterRule& r)
{
  auto range=[](glm::vec2 v,float lo,float hi) {return v.x>=lo && v.x<=v.y && v.y<=hi;};
  if (r.model.size()>256 || r.modelId.size()>256 || r.material.size()>256 || r.stamps.size()>ScatterData::maxStamps)
    return false;
  if (!(glm::all(glm::lessThanEqual(glm::abs(r.center),glm::vec2(100000))) &&
      glm::all(glm::greaterThanEqual(r.tint,glm::vec3(0))) && glm::all(glm::lessThanEqual(r.tint,glm::vec3(1))) &&
      r.radius>=.25f && r.radius<=512.f && r.spacing>=.1f && r.spacing<=64.f &&
      r.density>=0 && r.density<=1 && r.pathMargin>=0 && r.pathMargin<=32 &&
      std::abs(r.offset)<=32 && r.distance>=1 && r.distance<=1024 &&
      range(r.slope,0,90) && range(r.altitude,-100000,100000) && range(r.scale,.01f,100))) return false;
  for (const auto& stamp:r.stamps)
    if (!(stamp.radius>=.1f && stamp.radius<=128 &&
          glm::all(glm::lessThanEqual(glm::abs(stamp.center),glm::vec3(100000))))) return false;
  return true;
}

inline void to_json(json& j,const ScatterData& data) { j=data.rules; }

inline void from_json(const json& j,ScatterData& data)
{
  if (!j.is_array() || j.size()>ScatterData::maxRules) throw std::invalid_argument("Invalid number of scatter rules.");
  ScatterData result;
  for (const auto& row:j) {
    if (!row.is_object() || (row.contains("stamps") && (!row["stamps"].is_array() || row["stamps"].size()>ScatterData::maxStamps)))
      throw std::invalid_argument("Invalid scatter mask.");
    for (auto key:{"model","modelId","material"}) if (row.contains(key) &&
        (!row[key].is_string() || row[key].get_ref<const std::string&>().size()>256))
      throw std::invalid_argument("Invalid scatter asset name.");
    auto& r=result.rules.emplace_back();
    row.get_to(r);
    if (!ValidScatter(r)) throw std::invalid_argument("Invalid scatter dimensions or limits.");
  }
  data=std::move(result);
}
} // namespace cave
