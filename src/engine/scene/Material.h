#pragma once
#include <engine/scene/Types.h>
#include <memory>
#include <vector>
#include <string>
#include <cstdint>

namespace cave {
enum class Projection { Auto, Triplanar, Dominant, XY, XZ, ZY, Primitive, Authored };
BOOST_DESCRIBE_ENUM(Projection, Auto, Triplanar, Dominant, XY, XZ, ZY, Primitive, Authored)

struct SurfaceMaterial {
  std::string name = "Stone";
  Color3 baseColor, emission{{0,0,0}}, floorTint, dampTint;
  float roughness = .75f, metallic = 0, normalStrength = 1, opacity = 1;
  std::string baseMap, normalMap, ormMap, emissionMap;
  Projection projection = Projection::Auto;
  float tilesPerMeter = 1, offsetU = 0, offsetV = 0, rotationDeg = 0;
  // Parameter data only. No pipeline variant per material or instance.
  std::string assetId, shaderId="builtin/standard", parentId;
  float occlusionStrength = -1; // Negative selects legacy map detection.
  float floorSlope = .65f, dampHeight = 0, dampFalloff = 1, macroVariation = 0;
};
BOOST_DESCRIBE_STRUCT(SurfaceMaterial, (), (name,baseColor,roughness,metallic,normalStrength,opacity,emission,baseMap,normalMap,ormMap,emissionMap,projection,tilesPerMeter,offsetU,offsetV,rotationDeg,floorTint,floorSlope,dampTint,dampHeight,dampFalloff,macroVariation,assetId,shaderId,parentId,occlusionStrength))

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
  glm::vec3 Sample(int layer, glm::vec2 uv) const;
};
struct SurfaceSample { glm::vec3 diffuse{1}, emission{0}; };

// Kept in float4 groups to match the fragment uniform block.
struct MaterialParams {
  glm::vec4 tint{1}, pbr{.75f,0,0,0}, emission{0}, uv{1,0,0,0};
  glm::vec4 floorTint{1}, dampTint{1}, variation{1,0,0,0};
  glm::ivec4 layers{-1};
};
static_assert(sizeof(MaterialParams)==128);
struct MaterialInstance {
  MaterialParams params;
  glm::mat4 inverseModel{1};
  SurfaceSample Evaluate(const TexturePages& pages, glm::vec3 position, glm::vec3 normal, glm::vec2 authoredUV={}) const;
};
static_assert(sizeof(MaterialInstance)==192);
struct MaterialLibrary {
  std::vector<SurfaceMaterial> entries;
  std::string rock;
  mutable std::shared_ptr<const TexturePages> cached;
  std::shared_ptr<const TexturePages> Pages() const;
  MaterialInstance Resolve(const std::string& name, glm::vec3 legacy, Projection automatic,
                           int shape, const glm::mat4& model, const TexturePages& pages) const;
};
BOOST_DESCRIBE_STRUCT(MaterialLibrary, (), (entries,rock))
} // namespace cave
