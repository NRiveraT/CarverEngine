#include "LocalShadows.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <bit>
#include <cmath>

namespace cave {

static float FaceSlope(const Light& light)
{
  if (light.type != LightType::Spot) return 1;
  return std::tan(glm::radians(std::clamp(light.spotAngleDeg, 1.f, LightSettings::maxSpotAngle) * .5f));
}

float LocalShadows::Texels(const Light& light, float pixel)
{
  return FaceSlope(light) * light.range / pixel;
}

int LocalShadows::Add(const Light& light, float wanted, int source)
{
  if (!light.enabled || !light.castShadows || light.intensity <= 0 || light.range <= 0) return 0;
  const int count = light.type == LightType::Spot ? 1 : 6;
  const int first = lamps.empty() ? 0 : lamps.back().first + lamps.back().count;
  if (first + count > Capacity) {
    ++skipped;
    return 0;
  }
  lamps.push_back({source < 0 ? int(lamps.size()) : source, first, count, wanted, 0, FaceSlope(light),
                   std::max(light.range, .01f), light.position, RotationMatrix(light.rotationDeg)});
  std::fill_n(needed.begin() + first, count, true);
  return first + 1;
}

int LocalShadows::Count() const
{
  return int(std::count(needed.begin(), needed.end(), true));
}

glm::ivec2 LocalShadows::Corner(int cell)
{
  // Every second bit counts right, the others down.
  const auto half = [](unsigned v) {
    v &= 0x55555555u;
    v = (v | v >> 1) & 0x33333333u;
    v = (v | v >> 2) & 0x0f0f0f0fu;
    return int((v | v >> 4) & 0x00ff00ffu);
  };
  return Cell * glm::ivec2(half(unsigned(cell)), half(unsigned(cell) >> 1));
}

glm::ivec2 LocalShadows::Size(int cells)
{
  if (!cells) return glm::ivec2(0);
  const int bits = std::countr_zero(unsigned(cells));
  return {Cell << (bits + 1) / 2, Cell << bits / 2};
}

// The same lamp in another frame.
static const LocalShadows::Lamp* Find(const LocalShadows& frame, const LocalShadows::Lamp& lamp)
{
  for (const auto& other : frame.lamps)
    if (other.source == lamp.source && other.count == lamp.count) return &other;
  return nullptr;
}

static int Widest(int cells) { return std::countr_zero(unsigned(cells)) / 2; }

// The size nearest to a texel per pixel, up to the whole atlas. A lamp about halfway
// between two keeps the one it has.
static int Nearest(const LocalShadows::Lamp& lamp, const LocalShadows::Lamp* was, int cells)
{
  const int widest = Widest(cells);
  const float level = std::log2(std::min(std::max(1.f, lamp.wanted / LocalShadows::Cell), float(1 << widest)));
  if (was && std::abs(level - float(was->level)) < .75f) return std::min(was->level, widest);
  return int(std::round(level));
}

int LocalShadows::Wanted(const LocalShadows& last, int most) const
{
  unsigned total = 0;
  for (const auto& lamp : lamps) total += unsigned(lamp.count) << 2 * Nearest(lamp, Find(last, lamp), most);
  return std::clamp(int(std::bit_ceil(total)), Least, most);
}

void LocalShadows::Place(const LocalShadows& last)
{
  std::vector<const Lamp*> was(lamps.size());
  std::vector<int> nearest(lamps.size());
  int total = 0;
  for (size_t i = 0; i < lamps.size(); ++i) {
    auto& lamp = lamps[i];
    was[i] = Find(last, lamp);
    nearest[i] = Nearest(lamp, was[i], cells);
    lamp.level = 0;
    total += lamp.count;
  }

  // All start with the smallest tiles. The lamp whose texels cover the most pixels goes
  // up a size, again and again, while there is room. A lamp that had the size already is
  // worth half as much again, or two alike would take turns.
  static_assert(Capacity <= Least);
  for (;;) {
    Lamp* next = nullptr;
    float most = 0;
    for (size_t i = 0; i < lamps.size(); ++i) {
      auto& lamp = lamps[i];
      if (lamp.level >= nearest[i] || total + 3 * lamp.count * lamp.Cells() > cells) continue;
      const float pixels = lamp.wanted / float(Cell << lamp.level) * (was[i] && was[i]->level > lamp.level ? 1.5f : 1.f);
      if (next && !(pixels > most)) continue;
      next = &lamp;
      most = pixels;
    }
    if (!next) break;
    total += 3 * next->count * next->Cells();
    ++next->level;
  }

  // A tile stays where it was, or it would have to be drawn again.
  std::vector<char> taken(size_t(cells), 0);
  const auto put = [&](int face, int at, int run) {
    cell[size_t(face)] = at;
    std::fill_n(taken.begin() + at, run, char(1));
  };
  cell.fill(-1);
  before.fill(-1);
  for (size_t i = 0; i < lamps.size(); ++i) if (was[i]) for (int k = 0; k < lamps[i].count; ++k) {
    const int face = lamps[i].first + k, old = was[i]->first + k;
    before[size_t(face)] = old;
    if (last.cells == cells && was[i]->level == lamps[i].level) put(face, last.cell[size_t(old)], lamps[i].Cells());
  }
  // The rest go to the first gap, largest first. In that order an empty atlas fills
  // without gaps, so if the free cells are too scattered, every tile moves once.
  const auto fill = [&] {
    for (int level = Widest(cells); level >= 0; --level) for (const auto& lamp : lamps) if (lamp.level == level)
      for (int face = lamp.first; face < lamp.first + lamp.count; ++face) {
        if (cell[size_t(face)] >= 0) continue;
        const int run = lamp.Cells();
        int at = 0;
        while (at < cells && std::find(taken.begin() + at, taken.begin() + at + run, char(1)) != taken.begin() + at + run) at += run;
        if (at >= cells) return false;
        put(face, at, run);
      }
    return true;
  };
  if (!fill()) {
    std::fill(taken.begin(), taken.end(), char(0));
    cell.fill(-1);
    fill();
  }

  // Matches the dominant-axis selection in local_light.hlsli.
  constexpr glm::vec3 axes[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};
  for (const auto& lamp : lamps) {
    const int pixels = Cell << lamp.level;
    // Two guard texels protect the filter across cube seams and cone edges.
    const float slope = lamp.slope * pixels / (pixels - 4);
    const auto projection = glm::perspectiveRH_ZO(2.f * std::atan(slope), 1.f, std::min(.025f, lamp.range * .01f), lamp.range);
    const bool spot = lamp.count == 1;
    for (int k = 0; k < lamp.count; ++k) {
      const auto direction = spot ? -lamp.rotation[2] : axes[k];
      const auto up = spot ? lamp.rotation[1] : (k == 2 || k == 3 ? glm::vec3(0,0,1) : glm::vec3(0,1,0));
      auto& face = faces[size_t(lamp.first + k)];
      face.projection = projection * glm::translate(glm::lookAtRH(glm::vec3(0), direction, up), -lamp.position);
      face.tile = glm::vec4(Corner(cell[size_t(lamp.first + k)]), pixels, 2.f * slope / pixels);
    }
  }
}

}  // namespace cave
