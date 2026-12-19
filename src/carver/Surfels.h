#pragma once
#include <glm/glm.hpp>
#include "Aabb.h"
#include <engine/scene/Light.h>
#include <engine/scene/RenderSettings.h>
#include <engine/gpu/Reflections.h>
#include <engine/gpu/SkyVolume.h>
#include <atomic>
#include <cstdint>
#include <compare>
#include <memory>
#include <vector>

namespace cave::carver {

enum class SurfelSource { Carver, CSG, Standalone };
struct SurfelOwner {
  SurfelSource source;
  uint32_t id = 0;
  int x = 0, y = 0, z = 0; // chunk coordinates
  auto operator<=>(const SurfelOwner&) const = default;
};

struct Surfel {
  glm::vec3 position, normal;
  float area; // represented square metres
  glm::vec3 diffuse{1}, emission{0};
};
struct SurfelBatch {
  SurfelOwner owner;
  Aabb bounds;
  uint64_t signature;
  glm::vec3 albedo;
  bool twoSided;
  std::vector<Surfel> samples;
};
// Linear irradiance in the renderer's diffuse units. Apply receiver
// albedo once for display or when this sample becomes a source.
struct SurfelLight {
  glm::vec3 direct{0}, first{0}, second{0};
  float accessibility = 1;
  float variance = 0;
  glm::vec3 rawIndirect{0};
};
struct SurfelLighting {
  glm::vec3 sunDirection{0,1,0}, sunlight{0}, skyTop{0}, skyHorizon{0};
  std::vector<Light> lights;
  float smoothing = 1.f;
  bool adaptive = false;
  bool automatic=false;
  std::vector<ReflectionProbe> captures;
  unsigned capturePass=1;
  // The editor sets this only on a settled, unchanged lighting revision.
  bool capturesOnly=false;
  glm::vec3 ground{0};
};
struct TransportCache;
struct SurfelSet {
  std::shared_ptr<const ReflectionField> reflections;
  std::shared_ptr<const TransportCache> transport;
  size_t reusedPaths = 0;
  size_t transportBytes = 0;
  unsigned completedPasses = 0;  // 16 hemisphere rays per completed pass
  // Parallel to batches and their immutable samples. Never mutate a
  // previous snapshot when relighting unchanged geometry.
  std::vector<std::vector<SurfelLight>> lighting;
  std::shared_ptr<const SkyVolume> preview;
  static constexpr size_t limit = 200000;
  std::vector<std::shared_ptr<const SurfelBatch>> batches;
  size_t count = 0, reused = 0;
  double area = 0;
  float targetSpacing = 0;
  bool limited = false;
  bool adaptive = false;
  bool densityPlanned = false;
  size_t settledSamples = 0;
};
struct BrickFit {
  unsigned pages = 0, capacity = 0;
  float cell = 0;
};
// Allocation-only CPU comparison. Does not allocate a volume or upload data.
BrickFit MeasureBricks(const SurfelSet& set, int interior, const std::atomic<bool>* cancel = nullptr);

// Build a temporary directional field for displaying solved indirect light.
std::shared_ptr<const SkyVolume> ReconstructSurfels(const SurfelSet& set, const std::atomic<bool>* cancel = nullptr);
std::shared_ptr<const SkyVolume> PackSurfacePages(const SurfelSet& set, SurfaceLayout layout,
                                                  const std::atomic<bool>* cancel = nullptr);
// CPU reference lookup for the same packed pages used by the fragment shader.
bool ReadSurfacePage(const SkyVolume& field, glm::vec3 point, glm::vec3 normal,
                     uint32_t objectId, SurfelLight& result);
}  // namespace cave::carver
