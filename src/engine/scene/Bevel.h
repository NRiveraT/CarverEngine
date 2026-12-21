#pragma once

#include <engine/reflect/Reflect.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace cave {

inline constexpr int kMaxBevelSegments = 6;
inline int BevelSegments(int count) { return std::clamp(count, 1, kMaxBevelSegments); }

// Slots 0..11 are box edges grouped by running axis. 12..19 are
// corners (positive X/Y/Z bits), 20 and 21 are the lower and upper rim.
struct Bevels {
  std::array<float, 22> width{};
  std::array<uint8_t, 22> segments = [] {
    std::array<uint8_t, 22> s{};
    s.fill(1);
    return s;
  }();
  bool operator==(const Bevels&) const = default;
};

inline float BevelWidth(float value, float limit)
{
  return std::isfinite(value) && value > .0001f ? std::min(value, limit) : 0.f;
}

// Write only nonzero features. Decoding has a fixed upper bound.
inline void to_json(json& j, const Bevels& b)
{
  j = json::array();
  for (size_t i = 0; i < b.width.size(); ++i)
    if (b.width[i] > 0) {
      j.push_back({i, b.width[i]});
      if (b.segments[i] > 1) j.back().push_back(BevelSegments(b.segments[i]));
    }
}
inline void from_json(const json& j, Bevels& b)
{
  if (!j.is_array() || j.size() > b.width.size()) throw std::invalid_argument("Invalid bevel set");
  b = {};
  for (const auto& v : j) {
    if (!v.is_array() || (v.size() != 2 && v.size() != 3)) throw std::invalid_argument("Invalid bevel");
    const auto i = v.at(0).get<size_t>();
    b.width.at(i) = BevelWidth(v.at(1).get<float>(), 1000.f);
    b.segments.at(i) = uint8_t(b.width[i] && v.size() == 3 ? BevelSegments(v.at(2).get<int>()) : 1);
  }
}

inline glm::vec3 BoxFeature(int index)
{
  glm::vec3 sides(0);
  int bits = index < 12 ? index % 4 : index - 12;
  for (int i = 0; i < 3; ++i) {
    if (index < 12 && i == index / 4) continue;
    sides[i] = bits & 1 ? 1.f : -1.f;
    bits >>= 1;
  }
  return sides;
}

inline float FeatureLimit(int index, glm::vec3 half)
{
  if (index >= 20) return std::min({half.x,half.y,half.z}) * .99f;
  const auto sides = BoxFeature(index);
  float limit = 1000.f;
  for (int i = 0; i < 3; ++i)
    if (sides[i]) limit = std::min(limit, half[i] * .99f);
  return limit;
}

// Signed distance = dot(local position, xyz) + w. Width is measured
// along a face, in metres, before normalising the plane.
inline glm::vec4 BevelPlane(int index, glm::vec3 half, float width)
{
  const auto sides = BoxFeature(index);
  return glm::vec4(sides, width - glm::dot(glm::abs(sides), half)) / glm::length(sides);
}

// A cut belongs to a pair. Endpoints are in the storing brush's unscaled
// rotation frame. A changed topology can detach it, never rebind by list index.
struct CutBevel {
  uint32_t other = 0;
  glm::vec3 a{}, b{};
  float width = 0;
  int segments = 1;
  bool operator==(const CutBevel&) const = default;
};
BOOST_DESCRIBE_STRUCT(CutBevel, (), (other, a, b, width, segments))

struct CutBevels {
  static constexpr size_t limit = 64;
  std::vector<CutBevel> entries;
  bool operator==(const CutBevels&) const = default;
};
inline void to_json(json& j, const CutBevels& cuts) { j = cuts.entries; }
inline void from_json(const json& j, CutBevels& cuts)
{
  if (!j.is_array() || j.size() > CutBevels::limit) throw std::invalid_argument("Too many CSG cut bevels");
  j.get_to(cuts.entries);
  for (auto& cut : cuts.entries) cut.segments = BevelSegments(cut.segments);
}

inline bool MatchesCut(const CutBevel& cut, uint32_t other, glm::vec3 a, glm::vec3 b)
{
  if (cut.other != other) return false;
  const float length = glm::distance(cut.a, cut.b);
  if (!(length > .001f)) return false;
  const auto dir = (cut.b - cut.a) / length;
  a -= cut.a;
  b -= cut.a;
  if (glm::length(glm::cross(dir,a)) > .001f || glm::length(glm::cross(dir,b)) > .001f) return false;
  const float u = glm::dot(a,dir), v = glm::dot(b,dir);
  return std::min(length, std::max(u,v)) - std::max(0.f, std::min(u,v)) > .001f;
}
} // namespace cave
