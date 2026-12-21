#pragma once
#include "Skeleton.h"
#include <memory>
#include <filesystem>

namespace cave {
struct Scene;
struct ModelSlot {
  std::string key, material;
  uint32_t count = 0;
  glm::vec3 lo{},hi{};
};
BOOST_DESCRIBE_STRUCT(ModelSlot, (), (key,material,count,lo,hi))

// Only metadata is saved in a level. Immutable geometry lives in the project
// cache so undo, failed reimports and missing source files keep working.
struct ModelAsset {
  std::string name, source, revision;
  float scale = 1;
  std::vector<ModelSlot> slots;
  mutable std::shared_ptr<const MeshData> mesh;
  mutable bool attempted = false;
  // Stable project identity. Pre-registry level snapshots have no ID.
  std::string assetId;
  bool completeMaps=false;
  const MeshData* Geometry() const;
};
BOOST_DESCRIBE_STRUCT(ModelAsset, (), (name,source,revision,scale,slots,assetId,completeMaps))
const ModelAsset* FindModel(const Scene& scene,const std::string& name);
bool ImportModel(Scene& scene,const std::filesystem::path& path,const std::string& name,
                 float scale,std::string& error);
} // namespace cave
