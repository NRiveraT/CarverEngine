#include "LandFile.h"

#include "LandMath.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace cave::land {
namespace {

struct Head {
  char name[4] = {'L', 'A', 'N', 'D'};
  uint32_t version = 3;
  uint32_t points = 0, reserved = 0;
  float step = 1, feature = 512, low = 0, unit = 1;
  uint64_t key = 0;
};
static_assert(sizeof(Head) == 40);

uint8_t Code(float metres) { return uint8_t(std::min(255.f, std::sqrt(std::max(0.f, metres) * 1024) + .5f)); }

}  // namespace

float LandFile::Area(uint8_t v) { return Exp2(v / 8.f); }

LandFile::LandFile(const Land& land, uint64_t made)
    : points(land.points), step(land.step), feature(land.feature), key(made)
{
  const size_t n = land.height.size();
  const auto [least, most] = std::minmax_element(land.height.begin(), land.height.end());
  low = std::floor(*least);
  while ((*most - low) / unit < 32767) unit *= .5f;
  while ((*most - low) / unit > 65535) unit *= 2;
  height.resize(n);
  for (auto* map : {&flow, &loose, &wear, &stream, &road}) map->resize(n);
  for (size_t i = 0; i < n; ++i) {
    height[i] = uint16_t((land.height[i] - low) / unit + .5f);
    flow[i] = uint8_t(std::clamp(Log2(std::max(1.f, land.flow[i])) * 8 + .5f, 0.f, 255.f));
    loose[i] = Code(land.loose[i]);
    wear[i] = Code(land.wear[i]);
    stream[i] = Code(land.stream[i]);
    road[i] = uint8_t(255 * land.road[i] + .5f);
  }
}

void LandFile::Write(const std::string& path) const
{
  namespace fs = std::filesystem;
  const fs::path to(path), part(path + ".partial");
  std::error_code error;
  if (to.has_parent_path()) fs::create_directories(to.parent_path(), error);
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    Head head;
    head.points = uint32_t(points);
    head.step = step; head.feature = feature; head.low = low; head.unit = unit;
    head.key = key;
    out.write(reinterpret_cast<const char*>(&head), sizeof head);
    out.write(reinterpret_cast<const char*>(height.data()), std::streamsize(height.size() * 2));
    for (const auto* map : {&flow, &loose, &wear, &stream, &road}) out.write(reinterpret_cast<const char*>(map->data()), std::streamsize(map->size()));
    out.flush();
    if (!out) throw std::runtime_error("Cannot write " + path + ". Is the disk full?");
  }
  fs::rename(part, to, error);
  if (error) throw std::runtime_error("Cannot replace " + path + ". " + error.message());
}

LandFile LandFile::Read(const std::string& path)
{
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("Cannot find the land file " + path + ".");
  Head head, wanted;
  in.read(reinterpret_cast<char*>(&head), sizeof head);
  if (!in || std::memcmp(head.name, wanted.name, 4) || head.version != wanted.version || head.points < 8 || head.points > 8192 ||
      !(head.step > .01f && head.step <= 64) || !(head.unit > 0 && head.unit <= 1) || !(std::fabs(head.low) <= 1024) || !(head.feature > 0))
    throw std::runtime_error("This is not a land file of this Carver: " + path + ".");
  LandFile r;
  r.points = int(head.points);
  r.step = head.step; r.feature = head.feature; r.low = head.low; r.unit = head.unit;
  r.key = head.key;
  const size_t n = size_t(r.points) * r.points;
  r.height.resize(n);
  in.read(reinterpret_cast<char*>(r.height.data()), std::streamsize(n * 2));
  for (auto* map : {&r.flow, &r.loose, &r.wear, &r.stream, &r.road}) {
    map->resize(n);
    in.read(reinterpret_cast<char*>(map->data()), std::streamsize(n));
  }
  if (!in) throw std::runtime_error("The land file is cut short: " + path + ".");
  return r;
}

uint64_t Key(const LandPlan& plan)
{
  uint64_t h = 1469598103934665603ull;
  const auto add = [&](uint32_t word) { h = (h ^ word) * 1099511628211ull; };
  const auto number = [&](float v) { add(std::bit_cast<uint32_t>(v == 0 ? 0.f : v)); };
  add(3);  // counts up when the solver gives another land for the same text
  for (const auto& v : LandPlan::Values()) v.whole ? add(uint32_t(plan.*v.whole)) : number(plan.*v.number);
  for (const Line& l : plan.lines) {
    add(l.kind);
    number(l.width);
    for (const Point& p : l.points) { number(p.x); number(p.y); number(p.z); }
  }
  return h ? h : 1;
}

}  // namespace cave::land
