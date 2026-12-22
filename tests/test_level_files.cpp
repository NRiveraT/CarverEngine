#include <doctest/doctest.h>
#include <carver/LevelFiles.h>
#include <carver/Layout.h>
#include <engine/core/Files.h>
#include <engine/scene/Scene.h>
#include <chrono>
#include <filesystem>
#include <limits>

namespace {
using namespace cave;
namespace fs = std::filesystem;
struct PairFixture {
  fs::path dir;
  carver::LevelFiles files;
  Scene scene;
  carver::Layout layout = carver::NewWorld();
  std::string message;
  PairFixture() {
    dir = fs::temp_directory_path() / ("CarverPair-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    REQUIRE(fs::create_directory(dir));
    files = {(dir / "test.scene.json").string(), (dir / "test.carver.json").string()};
  }
  ~PairFixture() { std::error_code ec; fs::remove_all(dir, ec); }
  bool Save(int revision) {
    scene.playerStart.x = float(revision);
    layout.params.seed = revision;
    return files.Save(scene, layout, message);
  }
  void Check(int revision) {
    REQUIRE(files.Load(scene, layout, message));
    CHECK(scene.playerStart.x == float(revision));
    CHECK(layout.params.seed == revision);
  }
};
}

TEST_CASE("37L level recovery undoes an interruption between the layout and scene replacements")
{
  PairFixture level;
  REQUIRE(level.Save(1));
  auto first = ReadTextFile(level.files.scene);
  REQUIRE(first.has_value());
  REQUIRE(level.Save(2));
  // Recreate the exact state before the commit rename, with just the layout published.
  fs::rename(level.files.scene + ".recovery-index.json", level.files.scene + ".recovery-pending.json");
  REQUIRE(WriteFileAtomic(level.files.scene, *first));
  level.Check(1);
  CHECK_FALSE(level.message.empty());
  level.Check(1);
  CHECK(level.message.empty());
  REQUIRE(level.Save(3));
  level.Check(3);
}

TEST_CASE("37L invalid new input cannot replace valid files or the active in-memory pair")
{
  PairFixture level;
  REQUIRE(level.Save(1));
  level.scene.playerStart.x = std::numeric_limits<float>::infinity();
  CHECK_FALSE(level.files.Save(level.scene, level.layout, level.message));
  level.Check(1);
  CHECK_FALSE(level.files.Save(level.scene, level.layout, level.message, true));
  REQUIRE(WriteFileAtomic(level.files.layout, "null"));
  level.scene.playerStart.x = 5;
  level.layout.params.seed = 5;
  CHECK_FALSE(level.files.Load(level.scene, level.layout, level.message));
  CHECK(level.scene.playerStart.x == 5);
  CHECK(level.layout.params.seed == 5);
  CHECK_FALSE(level.Save(7));
  CHECK(ReadTextFile(level.files.layout).value() == "null");
}

TEST_CASE("37L backup recovery preserves damaged originals and checks generations")
{
  PairFixture level;
  REQUIRE(level.Save(1));
  REQUIRE(level.Save(2));
  REQUIRE(level.Save(3));
  REQUIRE(WriteFileAtomic(level.files.scene, "{"));
  level.Check(2);
  CHECK_FALSE(level.message.empty());
  CHECK(ReadTextFile(level.files.scene).value() == "{");
  CHECK_FALSE(level.Save(4));
  REQUIRE(WriteFileAtomic(level.files.layout + ".recovery-a.json", "[]"));
  level.Check(1);
  CHECK_FALSE(level.message.empty());
}

TEST_CASE("37L legacy scene-only level and size limit")
{
  PairFixture level;
  REQUIRE(SaveScene(level.files.scene, level.scene));
  REQUIRE(level.files.Load(level.scene, level.layout, level.message));
  REQUIRE(level.Save(1));
  level.Check(1);
  fs::resize_file(level.files.scene, 32u * 1024 * 1024 + 1);
  CHECK_FALSE(level.Save(2));
  CHECK(fs::file_size(level.files.scene) == 32u * 1024 * 1024 + 1);
}
