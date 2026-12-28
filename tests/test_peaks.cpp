// Mountains as a height field: what is written is what is read, heights, the seam between the two squares, rays.
#include <doctest/doctest.h>
#include <engine/scene/Scene.h>
#include <peaks/Peaks.h>

#include <cmath>
#include <filesystem>
#include <fstream>

using namespace cave;
using namespace cave::peaks;
namespace fs = std::filesystem;

namespace {

Field Waves(int points, float step, float height, float length)
{
  Field f{.points = points, .step = step, .lowest = -20.f, .highest = height + 20.f};
  f.height.resize(size_t(points) * points);
  for (int r = 0; r < points; ++r)
    for (int c = 0; c < points; ++c) {
      const float x = (float(c) + .5f) * step - .5f * f.Width(), z = (float(r) + .5f) * step - .5f * f.Width();
      f.height[size_t(r) * points + c] = f.Value(height * (.5f + .25f * std::sin(x / length) + .25f * std::cos(z / length * 1.3f)));
    }
  return f;
}

struct Folder {
  fs::path path = fs::temp_directory_path() / "carver_peaks_test";
  Folder() { fs::create_directories(path); }
  ~Folder() { std::error_code e; fs::remove_all(path, e); }
};

}  // namespace

TEST_CASE("peaks: a file gives back what was written") {
  const Folder folder;
  Peaks p;
  p.main = Waves(256, 2, 400, 90);
  p.wide = Waves(128, 32, 700, 600);
  p.main.snow.resize(256 * 256);
  for (size_t i = 0; i < p.main.snow.size(); ++i) p.main.snow[i] = uint8_t(i * 7 / 256);
  p.main.flow.assign(64 * 64, 13);
  p.centre = {100, -30, 7};
  p.turnDeg = 25;
  p.credit = "Somebody";
  p.id = ContentId(p);
  const auto path = (folder.path / "a.peaks").string();
  Write(path, p);
  const auto q = Read(path);
  CHECK(q->main.height == p.main.height);
  CHECK(q->wide.height == p.wide.height);
  CHECK(q->main.snow == p.main.snow);
  CHECK(q->main.flow == p.main.flow);
  CHECK(q->main.loose.empty());
  CHECK(q->main.highest == p.main.highest);
  CHECK(q->centre == p.centre);
  CHECK(q->turnDeg == p.turnDeg);
  CHECK(q->credit == p.credit);
  CHECK(q->id == p.id);
  CHECK(ContentId(*q) == p.id);
  CHECK(fs::file_size(path) < p.main.height.size() * 2);

  // Cut off, or something else: a sentence, no crash.
  { std::ofstream file(folder.path / "short.peaks", std::ios::binary);
    std::ifstream whole(path, std::ios::binary);
    std::string bytes(3000, '\0');
    whole.read(bytes.data(), 3000);
    file.write(bytes.data(), 3000); }
  CHECK_THROWS_AS(Read((folder.path / "short.peaks").string()), std::runtime_error);
  { std::ofstream file(folder.path / "other.peaks", std::ios::binary); file << "something else that is long enough"; }
  CHECK_THROWS_AS(Read((folder.path / "other.peaks").string()), std::runtime_error);
  CHECK_THROWS_AS(Read((folder.path / "missing.peaks").string()), std::runtime_error);
}

TEST_CASE("peaks: heights, the seam between both squares and a turned land") {
  Peaks p;
  p.main = Waves(256, 2, 400, 90);
  p.wide = Waves(128, 32, 700, 600);
  CHECK(p.main.Problem().empty());
  // A point of the field lies in the middle of its cell.
  CHECK(p.main.At({1, 1}) == doctest::Approx(p.main.Metres(p.main.height[128 * 256 + 128])));
  CHECK(MainShare(p.main, {0, 0}) == 1.f);
  CHECK(MainShare(p.main, {255.9f, 0}) < .001f);
  CHECK(MainShare(p.main, {300, 0}) == 0.f);
  CHECK(HeightFromMiddle(p, {0, 0}) == doctest::Approx(p.main.At({0, 0})));
  CHECK(HeightFromMiddle(p, {900, 0}) == doctest::Approx(p.wide.At({900, 0})));
  // No step anywhere on the way out: over 10 cm the height changes by less than the steepest slope allows.
  float last = HeightFromMiddle(p, {0, 3}), worst = 0;
  for (float x = .1f; x < 600; x += .1f) {
    const float h = HeightFromMiddle(p, {x, 3});
    worst = std::max(worst, std::abs(h - last));
    last = h;
  }
  CHECK(worst < 1.2f);
  p.centre = {1000, 50, -400};
  p.turnDeg = 90;
  const glm::vec3 level = ToLevel({40, 0, 10}, p.centre, p.turnDeg);
  CHECK(level.x == doctest::Approx(1010));
  CHECK(level.z == doctest::Approx(-440));
  CHECK(Height(p, {level.x, level.z}) == doctest::Approx(50 + HeightFromMiddle(p, {40, 10})));
  const glm::vec3 back = ToLand(level, p.centre, p.turnDeg);
  CHECK(back.x == doctest::Approx(40));
  CHECK(back.z == doctest::Approx(10));
  p.main.snow.resize(100);
  CHECK_FALSE(p.main.Problem().empty());
}

TEST_CASE("peaks: a ray stops where the land is") {
  Peaks p;
  p.main = Waves(256, 2, 400, 90);
  p.wide = Waves(128, 32, 700, 600);
  p.centre = {30, 12, 5};
  p.turnDeg = 33;
  float t = 0;
  REQUIRE(Raycast(p, {40, 3000, -20}, {0, -1, 0}, t));
  CHECK(3000 - t == doctest::Approx(Height(p, {40, -20})).epsilon(.0001));
  int hits = 0;
  for (int i = 0; i < 64; ++i) {
    const float a = float(i) * .0981747f;
    const glm::vec3 from{30, 12 + 500, 5}, way = glm::normalize(glm::vec3(std::cos(a), -.35f, std::sin(a)));
    if (!Raycast(p, from, way, t)) continue;
    ++hits;
    const glm::vec3 q = from + way * t;
    CHECK(std::abs(q.y - Height(p, {q.x, q.z})) < .05f);
    // Nothing of the land lies between the start and the hit.
    for (float s = 0; s < t - 3; s += 1.f) {
      const glm::vec3 r = from + way * s;
      CHECK(r.y > Height(p, {r.x, r.z}) - 1.f);
    }
  }
  CHECK(hits == 64);
  CHECK_FALSE(Raycast(p, {40, 3000, -20}, {0, 1, 0}, t));
  CHECK_FALSE(Raycast(p, {40, 3000, -20}, {0, 0, 0}, t));
}

TEST_CASE("peaks: a level says where its mountains stand") {
  Scene scene;
  scene.peaks = {"Alps.peaks", {10, 20, 30}, 45, true};
  const json j = scene;
  Scene back;
  from_json(j, back);
  CHECK(back.peaks == scene.peaks);
}
