#include "Peaks.h"

#include <meshoptimizer.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>

namespace cave::peaks {
namespace {

using json = nlohmann::json;
constexpr char kMagic[8] = {'C', 'A', 'R', 'V', 'P', 'E', 'A', 'K'};
constexpr int kVersion = 1, kBand = 64;

template <class Work>
void Each(int count, const Work& work)
{
  std::atomic<int> next{0};
  const auto run = [&] { for (int i; (i = next++) < count;) work(i); };
  std::vector<std::jthread> pool;
  const int threads = std::min<int>(count, std::clamp<int>(int(std::thread::hardware_concurrency()) - 1, 1, 8));
  for (int i = 1; i < threads; ++i) pool.emplace_back(run);
  run();
}

int Side(size_t values) { return int(std::lround(std::sqrt(double(values)))); }

// A band of 64 rows is one vertex buffer of meshoptimizer, a column of it one vertex, and its values are the
// differences to the row above. The codec stores how they change from column to column, so what is left is how far each
// value lies off the plane through its three neighbours.
template <class T>
std::vector<std::vector<uint8_t>> Pack(const std::vector<T>& map)
{
  const int side = Side(map.size()), bands = (side + kBand - 1) / kBand;
  std::vector<std::vector<uint8_t>> packed(bands);
  Each(bands, [&](int b) {
    std::vector<T> columns(size_t(side) * kBand);
    for (int r = 0; r < kBand && b * kBand + r < side; ++r) {
      const T* row = map.data() + size_t(b * kBand + r) * side;
      const T* above = r ? row - side : nullptr;
      for (int c = 0; c < side; ++c) columns[size_t(c) * kBand + r] = T(row[c] - (above ? above[c] : 0));
    }
    auto& out = packed[b];
    out.resize(meshopt_encodeVertexBufferBound(size_t(side), kBand * sizeof(T)));
    out.resize(meshopt_encodeVertexBuffer(out.data(), out.size(), columns.data(), size_t(side), kBand * sizeof(T)));
  });
  return packed;
}

template <class T>
void Unpack(std::vector<T>& map, int side, const std::vector<std::vector<uint8_t>>& packed)
{
  map.resize(size_t(side) * side);
  std::atomic<bool> bad{false};
  Each(int(packed.size()), [&](int b) {
    std::vector<T> columns(size_t(side) * kBand);
    if (meshopt_decodeVertexBuffer(columns.data(), size_t(side), kBand * sizeof(T), packed[b].data(), packed[b].size())) {
      bad = true;
      return;
    }
    for (int r = 0; r < kBand && b * kBand + r < side; ++r) {
      T* row = map.data() + size_t(b * kBand + r) * side;
      const T* above = r ? row - side : nullptr;
      for (int c = 0; c < side; ++c) row[c] = T(columns[size_t(c) * kBand + r] + (above ? above[c] : 0));
    }
  });
  if (bad) throw std::runtime_error("The file with the mountains is damaged.");
}

void Mix(uint64_t& id, const void* data, size_t size)
{
  const auto* p = static_cast<const uint8_t*>(data);
  uint64_t v = 0;
  for (; size >= 8; p += 8, size -= 8) {
    std::memcpy(&v, p, 8);
    id = (id ^ v) * 0x9e3779b97f4a7c15ull;
    id ^= id >> 32;
  }
  v = 0;
  std::memcpy(&v, p, size);
  id = (id ^ v ^ size) * 0x9e3779b97f4a7c15ull;
  id ^= id >> 32;
}

struct Named {
  const char* name;
  Field Peaks::*field;
};
constexpr Named kFields[] = {{"main", &Peaks::main}, {"wide", &Peaks::wide}};

}  // namespace

uint16_t Field::Value(float metres) const
{
  return highest > lowest ? uint16_t(std::lround(std::clamp((metres - lowest) / (highest - lowest), 0.f, 1.f) * 65535.f)) : uint16_t(0);
}

float Field::At(glm::vec2 fromMiddle) const
{
  const float last = float(points - 1);
  const glm::vec2 p = glm::clamp(fromMiddle / step + .5f * last, glm::vec2(0), glm::vec2(last));
  const int x = std::min(int(p.x), points - 2), y = std::min(int(p.y), points - 2);
  const float u = p.x - float(x), v = p.y - float(y);
  const uint16_t* row = height.data() + size_t(y) * points + x;
  const float a = float(row[0]) + (float(row[1]) - float(row[0])) * u;
  const float b = float(row[points]) + (float(row[points + 1]) - float(row[points])) * u;
  return lowest + (highest - lowest) / 65535.f * (a + (b - a) * v);
}

std::string Field::Problem() const
{
  if (points < 64 || points > 16384 || !(step > 0)) return "Mountains need 64 to 16384 points per side and a distance between them.";
  if (height.size() != size_t(points) * points) return "The heights do not fill a square.";
  if (!(highest >= lowest) || !std::isfinite(highest - lowest)) return "The lowest height is above the highest.";
  for (const auto& mask : masks) {
    const auto& map = this->*mask.map;
    if (map.empty()) continue;
    const int side = Side(map.size());
    if (size_t(side) * side != map.size() || points % side || (points / side & (points / side - 1)))
      return std::string("The mask ") + mask.name + " needs as many points as the heights, or a half, a quarter ... per side.";
  }
  return {};
}

uint64_t ContentId(const Peaks& peaks)
{
  uint64_t id = 0xcbf29ce484222325ull;
  for (const auto& [name, field] : kFields) {
    const Field& f = peaks.*field;
    const float shape[] = {float(f.points), f.step, f.lowest, f.highest};
    Mix(id, shape, sizeof(shape));
    Mix(id, f.height.data(), f.height.size() * sizeof(uint16_t));
    for (const auto& mask : masks) Mix(id, (f.*mask.map).data(), (f.*mask.map).size());
  }
  return id ? id : 1;
}

float MainShare(const Field& main, glm::vec2 p)
{
  const float width = main.Width(), edge = .5f * width - std::max(std::abs(p.x), std::abs(p.y));
  const float t = std::clamp(edge / (width / 16.f), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

glm::vec3 ToLand(glm::vec3 level, glm::vec3 centre, float turnDeg)
{
  const float a = glm::radians(turnDeg), c = std::cos(a), s = std::sin(a);
  const glm::vec3 p = level - centre;
  return {c * p.x - s * p.z, p.y, s * p.x + c * p.z};
}

glm::vec3 ToLevel(glm::vec3 p, glm::vec3 centre, float turnDeg)
{
  const float a = glm::radians(turnDeg), c = std::cos(a), s = std::sin(a);
  return centre + glm::vec3(c * p.x + s * p.z, p.y, c * p.z - s * p.x);
}

float HeightFromMiddle(const Peaks& peaks, glm::vec2 p)
{
  const bool wide = !peaks.wide.Empty();
  const float share = peaks.main.Empty() ? 0.f : wide ? MainShare(peaks.main, p) : 1.f;
  float h = 0;
  if (share > 0) h += share * peaks.main.At(p);
  if (share < 1 && wide) h += (1.f - share) * peaks.wide.At(p);
  return h;
}

float Height(const Peaks& peaks, glm::vec2 xz)
{
  const glm::vec3 p = ToLand({xz.x, 0, xz.y}, {peaks.centre.x, 0, peaks.centre.z}, peaks.turnDeg);
  return peaks.centre.y + HeightFromMiddle(peaks, {p.x, p.z});
}

bool Raycast(const Peaks& peaks, glm::vec3 from, glm::vec3 way, float& t, float reach)
{
  const Field& outer = peaks.wide.Empty() ? peaks.main : peaks.wide;
  if (outer.Empty() || !(glm::dot(way, way) > 0)) return false;
  way = ToLand(glm::normalize(way), glm::vec3(0), peaks.turnDeg);
  // Only the part of the ray over the land and between its lowest and highest point can meet it.
  const float top = std::max(peaks.main.Empty() ? -1e30f : peaks.main.highest, peaks.wide.Empty() ? -1e30f : peaks.wide.highest);
  const float half = .5f * outer.Width();
  float begin = 0, end = reach;
  const auto clip = [&](float at, float speed, float lo, float hi) {
    if (std::abs(speed) < 1e-9f) return at >= lo && at <= hi;
    const float a = (lo - at) / speed, b = (hi - at) / speed;
    begin = std::max(begin, std::min(a, b));
    end = std::min(end, std::max(a, b));
    return begin <= end;
  };
  const glm::vec3 p = ToLand(from, peaks.centre, peaks.turnDeg);
  if (!clip(p.x, way.x, -half, half) || !clip(p.z, way.z, -half, half) || !clip(p.y, way.y, -1e9f, top + 1.f)) return false;
  const auto above = [&](float s) {
    const glm::vec3 q = p + s * way;
    return q.y - HeightFromMiddle(peaks, {q.x, q.z});
  };
  // Steps of half a cell. High above the ground they grow: no slope is steeper than about 84 degrees over a cell.
  const float flat = std::max(std::hypot(way.x, way.z), .05f);
  float last = begin, gap = above(begin);
  if (gap < 0) return false;
  while (last < end) {
    const glm::vec3 q = p + last * way;
    const bool inner = !peaks.main.Empty() && std::max(std::abs(q.x), std::abs(q.z)) < .5f * peaks.main.Width();
    const float cell = (inner ? peaks.main : outer).step;
    const float next = std::min(end, last + std::max(.5f * cell / flat, gap * .1f));
    const float here = above(next);
    if (here < 0) {
      float a = last, b = next;
      for (int i = 0; i < 24; ++i) (above(.5f * (a + b)) < 0 ? b : a) = .5f * (a + b);
      t = b;
      return true;
    }
    if (next >= end) break;
    last = next;
    gap = here;
  }
  return false;
}

// "CARVPEAK", the length of the description, the description as JSON text, then the bands one after the other in the
// order of the description.
void Write(const std::string& path, const Peaks& peaks)
{
  json about{{"version", kVersion}, {"id", std::to_string(peaks.id ? peaks.id : ContentId(peaks))}, {"credit", peaks.credit},
             {"centre", {peaks.centre.x, peaks.centre.y, peaks.centre.z}}, {"turn", peaks.turnDeg}};
  std::vector<std::vector<std::vector<uint8_t>>> data;
  const auto keep = [&](json& out, const char* name, int side, std::vector<std::vector<uint8_t>> bands) {
    json sizes = json::array();
    for (const auto& band : bands) sizes.push_back(band.size());
    out["maps"].push_back({{"name", name}, {"side", side}, {"bands", std::move(sizes)}});
    data.push_back(std::move(bands));
  };
  for (const auto& [name, field] : kFields) {
    const Field& f = peaks.*field;
    if (f.Empty()) continue;
    if (const auto problem = f.Problem(); !problem.empty()) throw std::runtime_error(problem);
    json out{{"points", f.points}, {"step", f.step}, {"lowest", f.lowest}, {"highest", f.highest}, {"maps", json::array()}};
    keep(out, "height", f.points, Pack(f.height));
    for (const auto& mask : masks)
      if (const auto& map = f.*mask.map; !map.empty()) keep(out, mask.name, Side(map.size()), Pack(map));
    about[name] = std::move(out);
  }
  const std::string text = about.dump();
  const uint32_t length = uint32_t(text.size());
  const std::string partial = path + ".partial";
  {
    std::ofstream file(std::filesystem::path(partial), std::ios::binary);
    file.write(kMagic, sizeof(kMagic));
    file.write(reinterpret_cast<const char*>(&length), sizeof(length));
    file.write(text.data(), length);
    for (const auto& map : data)
      for (const auto& band : map) file.write(reinterpret_cast<const char*>(band.data()), std::streamsize(band.size()));
    file.close();
    if (!file) throw std::runtime_error("Cannot write " + path + ".");
  }
  std::error_code error;
  std::filesystem::rename(partial, path, error);
  if (error) throw std::runtime_error("Cannot write " + path + ": " + error.message());
}

std::shared_ptr<Peaks> Read(const std::string& path)
{
  std::ifstream file(std::filesystem::path(path), std::ios::binary);
  if (!file) throw std::runtime_error("Cannot read " + path + ".");
  char magic[8]{};
  uint32_t length = 0;
  file.read(magic, sizeof(magic));
  file.read(reinterpret_cast<char*>(&length), sizeof(length));
  if (!file || std::memcmp(magic, kMagic, sizeof(magic)) || length > 1u << 24) throw std::runtime_error(path + " does not hold mountains.");
  std::string text(length, '\0');
  file.read(text.data(), length);
  const json about = json::parse(text, nullptr, false);
  if (!file || !about.is_object()) throw std::runtime_error(path + " is damaged.");
  if (about.value("version", 0) != kVersion) throw std::runtime_error(path + " was written by another version of Carver. Make the mountains again.");
  auto peaks = std::make_shared<Peaks>();
  try {
    peaks->id = std::stoull(about.value("id", std::string("0")));
    peaks->credit = about.value("credit", std::string());
    for (int i = 0; i < 3; ++i) peaks->centre[i] = about.at("centre").at(i).get<float>();
    peaks->turnDeg = about.value("turn", 0.f);
    for (const auto& [name, field] : kFields) {
      if (!about.contains(name)) continue;
      const json& in = about.at(name);
      Field& f = (*peaks).*field;
      f.points = in.at("points").get<int>();
      f.step = in.at("step").get<float>();
      f.lowest = in.at("lowest").get<float>();
      f.highest = in.at("highest").get<float>();
      for (const auto& map : in.at("maps")) {
        const int side = map.at("side").get<int>();
        const auto& sizes = map.at("bands");
        if (side < 1 || side > 16384 || int(sizes.size()) != (side + kBand - 1) / kBand) throw std::runtime_error(path + " is damaged.");
        std::vector<std::vector<uint8_t>> bands(sizes.size());
        for (size_t b = 0; b < bands.size(); ++b) {
          const auto bytes = sizes[b].get<size_t>();
          if (bytes > meshopt_encodeVertexBufferBound(size_t(side), 2 * kBand)) throw std::runtime_error(path + " is damaged.");
          bands[b].resize(bytes);
          file.read(reinterpret_cast<char*>(bands[b].data()), std::streamsize(bytes));
        }
        if (!file) throw std::runtime_error(path + " ends too early. It was not written completely.");
        const auto kind = map.at("name").get<std::string>();
        if (kind == "height") Unpack(f.height, side, bands);
        else for (const auto& mask : masks) if (kind == mask.name) Unpack(f.*mask.map, side, bands);
      }
      if (const auto problem = f.Problem(); !problem.empty()) throw std::runtime_error(path + ": " + problem);
    }
  } catch (const json::exception&) {
    throw std::runtime_error(path + " is damaged.");
  }
  if (!peaks->id) peaks->id = ContentId(*peaks);
  return peaks;
}

}  // namespace cave::peaks
