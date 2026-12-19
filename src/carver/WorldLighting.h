#pragma once
#include <carver/CaveMesh.h>
#include <carver/Surfels.h>
#include <carver/SkyVisibility.h>
#include <engine/scene/Scene.h>
#include <array>
#include <map>

namespace cave::carver {

// Snapshot on the editor thread. Workers never touch live chunks or scene objects.
class WorldLighting {
public:
  WorldLighting(const Scene& scene, const ChunkMap& chunks);
  // Call before Bake, which partitions the triangle array in place.
  std::shared_ptr<const SurfelSet> GenerateSurfels(float spacing, const SurfelSet* previous = nullptr,
                                                   const std::atomic<bool>* cancel = nullptr, bool planDensity = false) const;
  std::shared_ptr<const SurfelSet> SolveSurfels(float spacing, const SurfelLighting& lighting,
                                              const SurfelSet* previous = nullptr,
                                              const std::atomic<bool>* cancel = nullptr,
                                              SurfaceLayout layout = SurfaceLayout::Dense,
                                              bool refineSameLighting = false, std::atomic<unsigned>* progress=nullptr);
  // A separate coarse pass for large continuous fields. Never mix its
  // sample locations or transport history into the final solve.
  float PreviewSpacing(float requested) const;
  size_t TriangleCount() const { return triangles_.size(); }
  const Aabb& Bounds() const { return bounds_; }
  bool Occluded(glm::vec3 p, glm::vec3 direction, float& distance) const;
  bool ClosestSurface(glm::vec3 p, glm::vec3 direction, float& distance, glm::vec3& normal, glm::vec3& color, bool* insideSolid = nullptr) const;
  bool InRock(glm::vec3 point, float radius) const;
  bool NearSurface(const Aabb& box) const;
  std::shared_ptr<SkyVolume> Bake(glm::vec3 sun, const SkyVisibilitySettings& settings,
                                  const std::atomic<bool>* cancel, SkyVisibilityStats& stats,
                                  SkyUpdate& update, const std::string& cachePath = {});

private:
  enum class Surface { Rock, Solid, Sheet };
  struct Triangle {
    glm::vec3 a, b, c;
    uint32_t material = 0, uvIndex = 0;
    glm::vec3 airNormal{};
    Surface surface = Surface::Solid;
    uint32_t batch = 0;
  };
  struct Node {
    Aabb box;
    size_t first = 0, count = 0, right = 0;
  };
  std::vector<MaterialInstance> materials_;
  std::vector<std::array<glm::vec2,3>> triangleUV_;
  SurfaceSample SampleMaterial(const Triangle& t,glm::vec3 point,glm::vec3 normal) const;
  std::shared_ptr<const TexturePages> pages_;
  void Add(const MeshData& mesh, const glm::mat4& transform, const MaterialInstance& material, Surface surface, SurfelOwner owner,
           const std::array<MaterialInstance,6>* faces=nullptr,size_t offset=0,size_t count=0);
  void NearestRock(size_t node, glm::vec3 p, float& best, bool& inside) const;
  size_t Build(size_t first, size_t end);
  bool Trace(size_t node, glm::vec3 p, glm::vec3 direction, glm::vec3 inverse, float& distance, glm::vec3* normal = nullptr, glm::vec3* color = nullptr, bool* insideSolid = nullptr, uint32_t* batch = nullptr, const uint8_t* exclude = nullptr) const;
  bool Near(size_t node, const Aabb& box) const;
  struct Part {
    uint64_t signature;
    size_t first, end;
    double area;
  };
  std::map<SurfelOwner, Part> sources_;
  Aabb bounds_;
  std::vector<Triangle> triangles_;
  std::vector<Node> nodes_;
  std::map<uint64_t, Aabb> parts_;
};

// Shared implementation with the cave-only field sampler.
std::shared_ptr<SkyVolume> WorldGrid(const Aabb& bounds, const SkyVisibilitySettings& settings);
std::shared_ptr<SkyVolume> BakeWorldSamples(const WorldLighting& world, std::shared_ptr<SkyVolume> grid,
    glm::vec3 sun, const SkyVisibilitySettings& settings, const std::atomic<bool>* cancel,
    SkyVisibilityStats& stats, SkyUpdate& update);
}  // namespace cave::carver
