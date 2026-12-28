// PeaksFile: puts measured or generated land into the file that a level reads (src/peaks/Peaks.h).
//
//   PeaksFile <folder> <out.peaks> [--wide <folder>] [--mirror] [--centre x,y,z] [--floor metres]
//
// A folder holds height.r32 (32 bit floats, metres, square, row 0 = north, column 0 = west) and about.json with "points"
// and "step". These maps may lie beside it, as .r32 in the same layout or as .r8 with finished bytes:
//   snow, deposit (or loose), wear, ice   metres
//   flow                                  square metres that drain through the point
//   hard (or rock), plants                0 .. 1
// --wide     the land around it, a second folder of the same kind, coarser
// --mirror   without a wide folder: mirrored copies of the land, so that a test does not end at its edge
// --centre   where the middle of the land lies in the level. --floor: this height (metres) lies at y = 0
#include <peaks/Peaks.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>

using namespace cave::peaks;
namespace fs = std::filesystem;

namespace {

template <class T>
std::vector<T> ReadAll(const fs::path& path)
{
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) return {};
  std::vector<T> data(size_t(in.tellg()) / sizeof(T));
  in.seekg(0);
  in.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size() * sizeof(T)));
  return data;
}

uint8_t Byte(float share) { return uint8_t(std::lround(std::clamp(share, 0.f, 1.f) * 255.f)); }

Field ReadField(const fs::path& folder, std::string* credit)
{
  Field f;
  const auto heights = ReadAll<float>(folder / "height.r32");
  if (heights.empty()) throw std::runtime_error("No height.r32 in " + folder.string());
  f.points = int(std::lround(std::sqrt(double(heights.size()))));
  std::ifstream text(folder / "about.json");
  const auto about = nlohmann::json::parse(text, nullptr, false);
  if (!about.is_object() || !about.contains("step")) throw std::runtime_error("about.json with \"step\" is missing in " + folder.string());
  f.step = about["step"].get<float>();
  if (credit) *credit = about.value("credit", std::string());
  const auto [lo, hi] = std::minmax_element(heights.begin(), heights.end());
  f.lowest = *lo;
  f.highest = *hi;
  f.height.resize(heights.size());
  for (size_t i = 0; i < heights.size(); ++i) f.height[i] = f.Value(heights[i]);
  const float cell = f.step * f.step;
  const struct {
    const char* file;
    std::vector<uint8_t> Field::*map;
    std::function<float(float)> share;
  } maps[] = {{"snow", &Field::snow, [](float m) { return m / 4; }},
              {"deposit", &Field::loose, [](float m) { return m / 4; }},
              {"loose", &Field::loose, [](float m) { return m / 4; }},
              {"wear", &Field::wear, [](float m) { return m / 100; }},
              {"ice", &Field::ice, [](float m) { return m / 50; }},
              {"flow", &Field::flow, [=](float a) { return std::log2(std::max(a / cell, 1.f)) / 24; }},
              {"hard", &Field::rock, [](float v) { return v; }},
              {"rock", &Field::rock, [](float v) { return v; }},
              {"plants", &Field::plants, [](float v) { return v; }}};
  for (const auto& m : maps) {
    auto& map = f.*m.map;
    if (auto bytes = ReadAll<uint8_t>(folder / (std::string(m.file) + ".r8")); !bytes.empty()) map = std::move(bytes);
    else if (const auto values = ReadAll<float>(folder / (std::string(m.file) + ".r32")); !values.empty()) {
      map.resize(values.size());
      for (size_t i = 0; i < values.size(); ++i) map[i] = Byte(m.share(values[i]));
    } else continue;
    std::printf("  %s\n", m.file);
  }
  std::printf("%s: %d x %d points, %g m apart, %.0f to %.0f m\n", folder.string().c_str(), f.points, f.points, f.step, f.lowest, f.highest);
  return f;
}

// 2048 points, eight times as wide as the land: the land itself in the middle, mirrored copies around it.
Field Mirrored(const Field& main)
{
  Field f;
  f.points = 2048;
  f.step = 8 * main.Width() / float(f.points);
  f.lowest = main.lowest;
  f.highest = main.highest;
  f.height.resize(size_t(f.points) * f.points);
  const int cells = std::max(1, int(std::lround(f.step / main.step)));  // points of the land in one of the wide field
  const auto fold = [&](int i) {
    const int period = 2 * main.points;
    i = ((i % period) + period) % period;
    return i < main.points ? i : period - 1 - i;
  };
  const auto fill = [&](auto& out, const auto& in, int side) {
    const int ratio = main.points / side, taps = std::max(1, cells / ratio);
    for (int r = 0; r < f.points; ++r) for (int c = 0; c < f.points; ++c) {
      double sum = 0;
      const int row = (r - f.points / 2) * cells + main.points / 2, column = (c - f.points / 2) * cells + main.points / 2;
      for (int y = 0; y < taps; ++y) for (int x = 0; x < taps; ++x)
        sum += in[size_t(fold(row + y * ratio) / ratio) * side + fold(column + x * ratio) / ratio];
      out[size_t(r) * f.points + c] = std::remove_reference_t<decltype(out[0])>(std::lround(sum / (taps * taps)));
    }
  };
  fill(f.height, main.height, main.points);
  for (const auto& mask : masks) if (const auto& map = main.*mask.map; !map.empty()) {
    (f.*mask.map).resize(f.height.size());
    fill(f.*mask.map, map, int(std::lround(std::sqrt(double(map.size())))));
  }
  return f;
}

}  // namespace

int main(int argc, char** argv)
{
  try {
    if (argc < 3) throw std::runtime_error("PeaksFile <folder> <out.peaks> [--wide <folder>] [--mirror] [--centre x,y,z] [--floor metres]");
    Peaks peaks;
    peaks.main = ReadField(argv[1], &peaks.credit);
    for (int i = 3; i < argc; ++i) {
      const std::string option = argv[i];
      if (option == "--mirror") peaks.wide = Mirrored(peaks.main);
      else if (option == "--wide" && i + 1 < argc) peaks.wide = ReadField(argv[++i], nullptr);
      else if (option == "--floor" && i + 1 < argc) peaks.centre.y = -float(std::atof(argv[++i]));
      else if (option == "--centre" && i + 1 < argc && std::sscanf(argv[++i], "%f,%f,%f", &peaks.centre.x, &peaks.centre.y, &peaks.centre.z) == 3) {}
      else throw std::runtime_error("Cannot read the option " + option);
    }
    peaks.id = ContentId(peaks);
    Write(argv[2], peaks);
    std::printf("%s: %.1f MB\n", argv[2], double(fs::file_size(argv[2])) / 1e6);
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 2;
  }
}
