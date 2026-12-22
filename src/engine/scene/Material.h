#pragma once
#include <engine/scene/Types.h>
#include <memory>
#include <vector>
#include <string>
#include <cstdint>

namespace cave {
enum class Projection { Auto, Triplanar, Dominant, XY, XZ, ZY, Primitive, Authored };
BOOST_DESCRIBE_ENUM(Projection, Auto, Triplanar, Dominant, XY, XZ, ZY, Primitive, Authored)

// Procedural maps use the same resident and streamed pages as imported maps.
enum class Geology { Off, Granite, Strata, Scree };
BOOST_DESCRIBE_ENUM(Geology, Off, Granite, Strata, Scree)

struct SurfaceMaterial {
  std::string name = "Stone";
  Color3 baseColor, emission{{0,0,0}}, floorTint, dampTint;
  float roughness = .75f, metallic = 0, normalStrength = 1, opacity = 1;
  bool alphaMask=false, textureOpacity=false, alphaImported=false;
  float alphaCutoff=.5f;
  std::string baseMap, normalMap, ormMap, emissionMap;
  Projection projection = Projection::Auto;
  float tilesPerMeter = 1, offsetU = 0, offsetV = 0, rotationDeg = 0;
  // Parameter data only. No pipeline variant per material or instance.
  std::string assetId, shaderId="builtin/standard", parentId;
  // Stable serialized field names keep overrides independent of editor order.
  std::vector<std::string> overrides;
  bool Overrides(const std::string& field) const;
  void SetOverride(const std::string& field,bool enabled);
  float occlusionStrength = -1; // Negative selects legacy map detection.
  Geology geology = Geology::Off;
  float reliefCm=0; // Opaque triplanar terrain only. Zero preserves the original coverage.
  bool ormHeight=false; // Optional height in the linear ORM alpha channel.
  float floorSlope = .65f, dampHeight = 0, dampFalloff = 1, macroVariation = 0;
  static constexpr float maxEmissionStrength=1000.f;
  float emissionStrength=1.f;
  bool displacement=true; // Enable geometric and parallax relief without erasing the authored depth.
  bool operator==(const SurfaceMaterial&) const = default;
};
BOOST_DESCRIBE_STRUCT(SurfaceMaterial, (), (name,baseColor,roughness,metallic,normalStrength,opacity,emission,baseMap,normalMap,ormMap,emissionMap,projection,tilesPerMeter,offsetU,offsetV,rotationDeg,floorTint,floorSlope,dampTint,dampHeight,dampFalloff,macroVariation,assetId,shaderId,parentId,occlusionStrength,alphaMask,textureOpacity,alphaCutoff,alphaImported,overrides,geology,ormHeight,reliefCm,emissionStrength,displacement))

// Fixed page dimensions and count bound both upload staging and residency.
// Colour pages are decoded to linear before filtering. Data pages stay linear.
struct TexturePages {
  static constexpr unsigned side = 128, limit = 96;
  std::vector<std::string> names, requested;
  bool overflow = false;
  std::vector<uint8_t> pixels;
  std::vector<uint64_t> hashes;
  bool zeroRed[limit]{};
  std::string errors;
  int Find(const std::string& path, bool color) const;
  glm::vec4 SampleRGBA(int layer,glm::vec2 uv) const;
  glm::vec3 Sample(int layer, glm::vec2 uv) const;
};
struct SurfaceSample { glm::vec3 diffuse{1}, emission{0}; bool covered=true; };

// Kept in float4 groups to match the fragment uniform block.
struct MaterialParams {
  glm::vec4 tint{1}, pbr{.75f,0,0,0}, emission{0}, uv{1,0,0,0};
  glm::vec4 floorTint{1}, dampTint{1}, variation{1,0,0,0};
  glm::ivec4 layers{-1};
};
static_assert(sizeof(MaterialParams)==128);
struct DiffuseTerms {
  glm::vec3 base;
  float ao, metal, height=.5f;
};
struct MaterialInstance {
  MaterialParams params;
  glm::mat4 inverseModel{1};
  SurfaceSample Evaluate(const TexturePages& pages, glm::vec3 position, glm::vec3 normal, glm::vec2 authoredUV={},
                         DiffuseTerms* terms=nullptr) const;
};
static_assert(sizeof(MaterialInstance)==192);
// Opaque layers on unpainted Carver surfaces. Use the geometric slope
// before normal mapping so streamed detail never redistributes coverage.
struct TerrainCliff {
  bool enabled=false;
  std::string material;
  float slope=42.f, slopeFade=18.f, weathering=.5f;
  bool operator==(const TerrainCliff&) const = default;
};
BOOST_DESCRIBE_STRUCT(TerrainCliff, (), (enabled,material,slope,slopeFade,weathering))

struct CliffLayer {
  MaterialInstance surface;
  glm::vec4 limits{0}; // lower/upper up cosine, weathering strength, reserved
  bool Enabled() const { return limits.x < limits.y; }
};


struct TerrainSnow {
  bool enabled = false;
  std::string material;
  float elevation = 65.f, transition = 12.f;
  float slope = 42.f, slopeFade = 14.f;
  bool operator==(const TerrainSnow&) const = default;
};
BOOST_DESCRIBE_STRUCT(TerrainSnow, (), (enabled, material, elevation, transition, slope, slopeFade))

struct SnowLayer {
  MaterialInstance surface;
  glm::vec4 limits{0}; // lower and upper elevations, lower and upper normal.y
  bool Enabled() const { return limits.x < limits.y; }
  float Weight(float height, float up) const {
    return glm::smoothstep(limits.x, limits.y, height) * glm::smoothstep(limits.z, limits.w, up);
  }
};

// Relief adjusts coverage only where two materials overlap.
float TerrainBlendWeight(float coverage,float belowHeight,float overHeight,float contrast);

// Geometric masks before material relief. Cliff under snow, then snow.
glm::vec2 TerrainWeights(const CliffLayer&,const SnowLayer&,glm::vec3 world,float up);

struct MaterialLibrary {
  std::vector<SurfaceMaterial> entries;
  std::string rock;
  TerrainSnow snow;
  TerrainCliff cliff;
  float terrainContrast=.75f;
  MaterialInstance TerrainCoat(const std::string& name,const TexturePages& pages) const {
    auto m=Resolve(name,{.42f,.40f,.37f},Projection::Triplanar,0,glm::mat4(1),pages);
    if (!m.params.pbr.w) m.params.floorTint.w=.65f;
    m.params.pbr.w=float(Projection::Triplanar);
    m.params.tint.w=1;
    m.params.variation.w=0;
    return m;
  }
  CliffLayer ResolveCliff(const TexturePages& pages) const;
  SnowLayer ResolveSnow(const TexturePages& pages) const;
  // The authored values. The page cache is derived from them.
  bool operator==(const MaterialLibrary& o) const {
    return entries==o.entries && rock==o.rock && snow==o.snow && cliff==o.cliff && terrainContrast==o.terrainContrast;
  }
  mutable std::shared_ptr<const TexturePages> cached;
  static constexpr size_t maxChain=16;
  const SurfaceMaterial* Parent(const std::string& id) const;
  SurfaceMaterial Effective(const SurfaceMaterial&,std::string* issue=nullptr) const;
  std::shared_ptr<const TexturePages> Pages() const;
  MaterialInstance Resolve(const std::string& name, glm::vec3 legacy, Projection automatic,
                           int shape, const glm::mat4& model, const TexturePages& pages) const;
};
BOOST_DESCRIBE_STRUCT(MaterialLibrary, (), (entries,rock,snow,cliff,terrainContrast))
} // namespace cave
