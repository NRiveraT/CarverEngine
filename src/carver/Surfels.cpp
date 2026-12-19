#include "WorldLighting.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace cave::carver {
namespace {
// Split the longest edge in proportion to the child quotas. Each leaf
// represents the same area, including on long, thin architectural faces.
void Scatter(std::vector<Surfel>& out, glm::vec3 a, glm::vec3 b, glm::vec3 c,
             glm::vec3 normal, size_t count, float area, bool sheet)
{
  if (count == 1) {
    const auto center = (a + b + c) / 3.f;
    out.push_back({center, normal, area});
    if (sheet) out.push_back({center, -normal, area});
    return;
  }
  auto squared = [](glm::vec3 v) { return glm::dot(v, v); };
  const float ab = squared(a-b), bc = squared(b-c), ca = squared(c-a);
  if (bc > ab && bc >= ca) std::swap(a,c);
  else if (ca > ab && ca > bc) std::swap(b,c);
  const size_t left = count / 2;
  const auto mid = glm::mix(a, b, float(left) / float(count));
  Scatter(out, a, mid, c, normal, left, area, sheet);
  Scatter(out, mid, b, c, normal, count-left, area, sheet);
}
}  // namespace

std::shared_ptr<const SurfelSet> WorldLighting::GenerateSurfels(
    float spacing, const SurfelSet* previous, const std::atomic<bool>* cancel, bool planDensity) const
{
  if (!nodes_.empty()) throw std::logic_error("Generate surfels before BVH partitioning");
  if (!std::isfinite(spacing) || spacing <= 0) throw std::invalid_argument("Invalid surfel spacing");
  auto result = std::make_shared<SurfelSet>();
  result->targetSpacing = spacing;
  std::map<SurfelOwner, std::shared_ptr<const SurfelBatch>> old;
  if (previous) for (const auto& batch : previous->batches) old.emplace(batch->owner, batch);

  size_t minimum = 0;
  for (const auto& [owner, part] : sources_) {
    const int sides = triangles_[part.first].surface == Surface::Sheet ? 2 : 1;
    minimum += sides;
    result->area += part.area * sides;
  }
  if (sources_.empty()) return result;
  if (minimum > SurfelSet::limit || !std::isfinite(result->area) || result->area <= 0)
    throw std::length_error("Invalid surface area or too many surfel owners");
  // Leave room for rounding each owner up, including the second sheet side.
  const double requested = 1.0 / (double(spacing) * spacing);
  // Discrete density tiers avoid changing every owner's quota for each
  // tiny edit when a large world reaches the global cap.
  const double available = (SurfelSet::limit - minimum) / result->area;
  double density = std::min(requested,available);
  if (density > 0 && density < requested)
    density = std::min(density,std::exp2(std::floor(std::log2(density)*12.0)/12.0));
  result->limited = density < requested;
  // Use the completed pilot once. Freeze the resulting quotas for later
  // passes so accumulation never averages different surface locations.
  bool plan = planDensity && previous && previous->targetSpacing == spacing &&
              previous->batches.size() == sources_.size() && previous->lighting.size() == sources_.size();
  size_t index = 0;
  if (plan) for (const auto& [owner,part] : sources_) {
    const auto& b = *previous->batches[index];
    if (b.owner != owner || b.signature != part.signature || b.samples.size() != previous->lighting[index].size()) {
      plan = false;
      break;
    }
    ++index;
  }
  result->densityPlanned = plan;
  const bool frozen = plan && previous->densityPlanned;
  if (frozen) result->limited = previous->limited;
  std::vector<float> weights;
  if (plan && !frozen) {
    double weightedArea = 0;
    weights.reserve(sources_.size());
    index = 0;
    for (const auto& [owner,part] : sources_) {
      if (cancel && cancel->load()) return {};
      const auto& lights = previous->lighting[index];
      glm::dvec3 mean(0);
      double variance = 0, spread = 0;
      size_t seen = 0;
      for (const auto& l : lights) {
        const glm::dvec3 rgb(l.first+l.second);
        const auto delta = rgb-mean;
        mean += delta/double(++seen);
        spread += glm::dot(delta,rgb-mean);
        variance += l.variance;
      }
      // Equal-area samples per mesh owner keep the energy accounting and
      // filter valid. Increase density only for resolved indirect contrast.
      // A single hot texel should not promote a whole chamber. Estimate
      // spatial variation after accounting for sampling noise.
      const double rms = std::sqrt(std::max(0.0,spread-variance)/std::max<size_t>(1,seen));
      const float contrast = float(rms/(.03+glm::length(mean)));
      const float weight = 1.f+1.25f*glm::smoothstep(.12f,.7f,contrast);
      weights.push_back(weight);
      weightedArea += part.area*(previous->batches[index]->twoSided ? 2 : 1)*weight;
      ++index;
    }
    // Bound extra CPU storage even in small scenes. Reserve a rounding
    // allowance for each owner and each side of a sheet.
    const size_t cap = std::min(SurfelSet::limit,previous->count+previous->count/2);
    const double budget = double(cap > minimum ? cap-minimum : 0)/weightedArea;
    result->limited |= budget < density;
    density = std::min(density,budget);
  }
  size_t reserved=0;
  index = 0;
  for (const auto& [owner, part] : sources_) {
    if (cancel && cancel->load()) return {};
    const auto& first = triangles_[part.first];
    const bool sheet = first.surface == Surface::Sheet;
    const double weight = weights.empty() ? 1.0 : weights[index];
    const size_t quota = frozen ? previous->batches[index]->samples.size()/(sheet ? 2 : 1) :
        std::max<size_t>(1, size_t(std::ceil(part.area*density*weight)));
    ++index;
    const size_t count = quota * (sheet ? 2 : 1);
    if (count > SurfelSet::limit - reserved) throw std::length_error("Surfel budget exceeded");
    reserved+=count;
    const auto prior = old.find(owner);
    if (prior != old.end() && prior->second->signature == part.signature &&
        prior->second->samples.size() == count) {
      // Reused batches may have spare capacity from rejected cutouts.
      const auto unused=prior->second->samples.capacity()-count;
      if (unused>SurfelSet::limit-reserved) throw std::length_error("Surfel budget exceeded");
      reserved+=unused;
      result->batches.push_back(prior->second);
      result->count+=count;
      result->reused += count;
      continue;
    }
    auto batch = std::make_shared<SurfelBatch>();
    batch->owner = owner;
    batch->bounds = parts_.at(part.signature);
    batch->signature = part.signature;
    const auto& material = materials_[first.material];
    batch->albedo = glm::vec3(material.params.tint);
    batch->twoSided = sheet;
    batch->samples.reserve(count);
    // Allocate by cumulative area. Tiny triangles share a quota instead
    // of forcing the density to follow tessellation.
    double cumulative = 0;
    size_t emitted = 0;
    for (size_t i = part.first; i < part.end; ++i) {
      if (cancel && cancel->load()) return {};
      const auto& t = triangles_[i];
      cumulative += 0.5 * glm::length(glm::dvec3(glm::cross(t.b-t.a, t.c-t.a)));
      const size_t target = i+1 == part.end ? quota :
          std::min(quota, size_t(std::round(cumulative / part.area * quota)));
      const auto start=batch->samples.size();
      if (target > emitted)
        Scatter(batch->samples, t.a, t.b, t.c, t.airNormal, target-emitted, float(part.area/quota), sheet);
      for (size_t j=start;j<batch->samples.size();) {
        auto& sample=batch->samples[j];
        const auto response = SampleMaterial(t,sample.position,sample.normal);
        if (!response.covered) {
          sample=batch->samples.back();
          batch->samples.pop_back();
          continue;
        }
        sample.diffuse = response.diffuse;
        sample.emission = response.emission;
        ++j;
      }
      emitted = target;
    }
    result->count+=batch->samples.size();
    result->batches.push_back(std::move(batch));
  }
  return result;
}
}  // namespace cave::carver
