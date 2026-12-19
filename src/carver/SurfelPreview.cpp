#include "Surfels.h"
#include "Aabb.h"
#include <algorithm>
#include <cmath>

namespace cave::carver {

std::shared_ptr<const SkyVolume> ReconstructSurfels(const SurfelSet& set, const std::atomic<bool>* cancel)
{
  if (!set.count || set.batches.size() != set.lighting.size()) return {};
  auto stopped = [&] { return cancel && cancel->load(); };
  Aabb bounds;
  for (size_t b = 0; b < set.batches.size(); ++b) {
    if (stopped() || set.batches[b]->samples.size() != set.lighting[b].size()) return {};
    for (const auto& s : set.batches[b]->samples) bounds.Expand(s.position);
  }
  if (!bounds.Valid()) return {};
  // One ordinary RGBA8 volume. Three columns select X/Y/Z and two
  // rows select positive/negative. Stay below the editor's 8 MB budget.
  auto out = std::make_shared<SkyVolume>();
  float cell = std::max(set.targetSpacing, float(std::sqrt(set.area / set.count)));
  if (!(cell > 0) || !std::isfinite(cell)) return {};
  glm::ivec3 dims(0);
  for (int step = 0; step < 96; ++step, cell *= 1.2f) {
    const auto lo = glm::floor(bounds.min/cell) - 2.f;
    const auto size = glm::ceil(bounds.max/cell) + 2.f - lo;
    if (glm::all(glm::greaterThan(size,glm::vec3(0))) &&
        glm::all(glm::lessThanEqual(size,glm::vec3(341,512,512))) &&
        double(size.x)*size.y*size.z <= kSurfaceCells) {
      dims = glm::ivec3(size);
      out->origin = lo * cell;
      break;
    }
  }
  if (dims.x == 0) return {};
  out->cell = cell;
  out->dims = dims * glm::ivec3(3,2,2);
  const auto physical = out->dims;
  out->texels.resize(size_t(physical.x)*physical.y*physical.z*4);
  // Accumulate one orientation at a time to bound scratch memory.
  const size_t cells = size_t(dims.x)*dims.y*dims.z;
  const size_t layerBytes = cells*6*4;
  std::vector<glm::vec4> sums(cells), secondary(cells);
  for (int face = 0; face < 6; ++face) {
    const int axis = face % 3;
    const float sign = face < 3 ? 1.f : -1.f;
    std::fill(sums.begin(),sums.end(),glm::vec4(0));
    std::fill(secondary.begin(),secondary.end(),glm::vec4(0));
    for (size_t b = 0; b < set.batches.size(); ++b) {
      const auto& samples = set.batches[b]->samples;
      for (size_t i = 0; i < samples.size(); ++i) {
        if (stopped()) return {};
        const auto& s = samples[i];
        const float facing = sign * s.normal[axis];
        if (facing <= 0.001f) continue;
        const auto& light = set.lighting[b][i];
        const auto p = (s.position - out->origin)/cell - 0.5f;
        const auto base = glm::ivec3(glm::floor(p));
        const auto f = glm::fract(p);
        for (int k = 0; k < 8; ++k) {
          const glm::ivec3 bit(k&1,(k>>1)&1,k>>2);
          const auto q = base + bit;
          if (glm::any(glm::lessThan(q,glm::ivec3(0))) || glm::any(glm::greaterThanEqual(q,dims))) continue;
          const auto w = glm::mix(1.f-f,f,glm::vec3(bit));
          const float weight = w.x*w.y*w.z * facing*facing * s.area;
          const auto index = (size_t(q.z)*dims.y+q.y)*dims.x+q.x;
          sums[index] += glm::vec4(light.first,1.f)*weight;
          secondary[index] += glm::vec4(light.second,light.accessibility)*weight;
        }
      }
    }
    for (int z = 0; z < dims.z; ++z) {
      if (stopped()) return {};
      for (int y = 0; y < dims.y; ++y)
        for (int x = 0; x < dims.x; ++x) {
          const auto& sum = sums[(size_t(z)*dims.y+y)*dims.x+x];
          if (sum.w <= 0) continue;
          const size_t dest = (size_t(z)*physical.y+y+(face/3)*dims.y)*physical.x+x+axis*dims.x;
          auto* rgba = out->texels.data()+dest*4;
          const auto& second = secondary[(size_t(z)*dims.y+y)*dims.x+x];
          auto encode = [&](float value) {
            const float code = std::log2(1.f + 64.f*std::max(0.f,value)/sum.w)/12.f;
            return uint8_t(std::lround(std::clamp(code,0.f,1.f)*255.f));
          };
          for (int c = 0; c < 3; ++c) {
            rgba[c] = encode(sum[c]);
            rgba[layerBytes+c] = encode(second[c]);
          }
          rgba[3] = 255; // validity shared by both layers
          rgba[layerBytes+3] = uint8_t(std::lround(std::clamp(second.w/sum.w,0.f,1.f)*255.f));
        }
    }
  }
  return out;
}
}  // namespace cave::carver
