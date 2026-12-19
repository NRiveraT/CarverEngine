#pragma once
// Bakes the sky visibility volume (engine/gpu/SkyVolume.h) from the cave's
// SDF: for each open cell, rays to the sky (cosine-weighted over the upper
// hemisphere) and one to the sun, sphere-traced through the field. A ray
// reaches the sky when it leaves the cave through an opening: it ends in the
// air above the ground (the patch's limiting sphere) or goes on past maxT.
// Without openings the whole cave sees nothing, and nothing is traced.

#include <carver/Sdf.h>
#include <engine/gpu/SkyVolume.h>

#include <atomic>
#include <memory>
#include <map>

namespace cave::carver {

struct SkyVisibilitySettings {
  float cell = 1.0f;      // metres per texel
  int rays = 32;          // sky rays per cell
  float reach = 40.0f;    // cells further than this from every opening see nothing (not traced)
  int maxCells = 2000000;  // the cell grows when the cave would need more
};

struct SkyVisibilityStats {
  int cells = 0, traced = 0;  // grid cells, cells traced
  int reused = 0;
  size_t triangles = 0;
  bool diskHit = false, writeFailed = false;
  int openings = 0;
  double ms = 0.0;
};

// Cache raw visibility before neighbour filtering. The caller supplies all
// changed SDF regions since the previous successful bake, or discards it.
struct SkyCache {
  struct Sample {
    Aabb rays;
    ProbeRecord probe;
    float sky = 0, sun = 0, bounce = 0;
    glm::vec3 reflected{}, albedo{}, normal{};
    float weight = 0, planeDistance = 0;
  };
  glm::vec3 origin{}, sunDir{};
  glm::ivec3 dims{};
  float cell = 0, reach = 0;
  int rays = 0;
  bool shells = false;
  std::vector<glm::vec3> openings;
  std::vector<Sample> samples;
  std::map<uint64_t, Aabb> parts;
};

struct SkyUpdate {
  std::shared_ptr<const SkyCache> previous;
  std::vector<Aabb> dirty;
  std::shared_ptr<SkyCache> next;
};

// Null when cancelled. sunDir points towards the sun.
std::shared_ptr<SkyVolume> BakeSkyVisibility(const CaveSdf& sdf, const glm::vec3& sunDir, const SkyVisibilitySettings& settings,
                                             const std::atomic<bool>* cancel = nullptr, SkyVisibilityStats* stats = nullptr,
                                             SkyUpdate* update = nullptr);

}  // namespace cave::carver
