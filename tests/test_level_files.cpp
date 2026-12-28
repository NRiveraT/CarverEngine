#include <doctest/doctest.h>
#include <carver/LevelFiles.h>
#include <carver/LandStore.h>
#include <carver/Layout.h>
#include <carver/Mountain.h>
#include <engine/core/Files.h>
#include <engine/reflect/Reflect.h>
#include <engine/scene/Scene.h>
#include <chrono>
#include <filesystem>
#include <limits>
#include <map>
#include <vector>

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

// A level with one mountain. The layout holds its plan, and <level>.land.txt holds a copy that somebody can edit.
struct MountainFixture : PairFixture {
  static std::string Plan(int revision) {
    return "size 64\npoints 256\nedge 4\nrain .5\n\ncrest 20 30 9  40 30 12\nseed " + std::to_string(revision) + "\n";
  }
  MountainFixture() {
    const auto plan = Plan(0);
    auto hill = carver::MakeMountain({"Hill", "", plan.c_str()}, {10, 3, -5});
    hill.id = layout.NewId();
    layout.shapes.push_back(hill);
    carver::LandStore::Name(layout, files.scene);
    // Every file of the mountain lies in the folder that this fixture made and removes.
    REQUIRE(fs::weakly_canonical(fs::path(TextFile()).parent_path()) == fs::weakly_canonical(dir));
  }
  static carver::MountainRelief& Hill(carver::Layout& of) {
    for (auto& s : of.shapes) if (!s.terrain.relief.plan.empty()) return s.terrain.relief;
    FAIL("The level has no mountain.");
    return of.shapes.front().terrain.relief;
  }
  carver::MountainRelief& Hill() { return Hill(layout); }
  std::string TextFile() { return carver::LandStore::TextFile(Hill()); }
  std::string Text() { return ReadTextFile(TextFile()).value_or("no text file"); }
  bool Save(int revision) {
    scene.playerStart.x = float(revision);
    layout.params.seed = revision;
    Hill().plan = Plan(revision);
    return files.Save(scene, layout, message);
  }
  // Scene, layout and mountain come from the same save.
  void Check(int revision) {
    REQUIRE(files.Load(scene, layout, message));
    CHECK(scene.playerStart.x == float(revision));
    CHECK(layout.params.seed == revision);
    CHECK(Hill().plan == Plan(revision));
  }
  // The text of the mountain cannot be replaced while a folder has the name of its temporary file. That stops a save
  // after the level files are committed, where a crash would stop it too.
  void BlockText(bool block) {
    const auto partial = TextFile() + ".partial";
    if (block) REQUIRE(fs::create_directory(partial));
    else REQUIRE(fs::remove(partial));
  }
  // What the recovery record of the level says about texts that a save still has to bring along.
  json UnfinishedTexts() const {
    const auto record = json::parse(ReadTextFile(files.scene + ".recovery-index.json").value_or("{}"));
    return record.value("texts", json::array());
  }
  // Every file of this level with what it holds, to see that none was touched.
  std::map<std::string, std::string> Files() const {
    std::map<std::string, std::string> all;
    for (const auto& entry : fs::directory_iterator(dir))
      if (const auto name = entry.path().filename().string(); name.starts_with("test."))
        all[name] = ReadTextFile(entry.path().string()).value_or("");
    return all;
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

TEST_CASE("Startup only supplies a sample cave when both documents are absent")
{
  PairFixture level;
  REQUIRE(level.files.Load(level.scene,level.layout,level.message,true));
  REQUIRE_FALSE(level.layout.chambers.empty());
  REQUIRE(SaveScene(level.files.scene,level.scene));
  REQUIRE(level.files.Load(level.scene,level.layout,level.message,true));
  CHECK(level.layout.background==carver::Background::Empty);
  CHECK(level.layout.chambers.empty());
  CHECK(level.layout.passages.empty());
  CHECK(level.layout.shapes.empty());
  CHECK_FALSE(fs::exists(level.files.layout));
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

TEST_CASE("A level opened from its backup keeps the mountain of that backup")
{
  for (const bool damagedLayout : {false, true}) {
    CAPTURE(damagedLayout);
    MountainFixture level;
    REQUIRE(level.Save(17));
    REQUIRE(level.Save(64));
    level.Check(64);  // the control: a good level opens with its last save
    CHECK(level.message.empty());
    CHECK(level.Text() == MountainFixture::Plan(64));
    REQUIRE(WriteFileAtomic(damagedLayout ? level.files.layout : level.files.scene, "broken"));
    const auto damaged = level.Files();
    level.Check(17);
    // What to do comes first: the status bar shows the beginning of a long message.
    CHECK(level.message.starts_with("Opened the previous backup of this level. Use Save As to keep it."));
    CHECK(level.message.find("Cannot load") != std::string::npos);
    CHECK(level.Files() == damaged);  // the newer text of the mountain is still there
  }
}

TEST_CASE("Save As after a backup was opened keeps the scene, the layout and the mountain text of that backup")
{
  MountainFixture level;
  REQUIRE(level.Save(17));
  REQUIRE(level.Save(64));
  REQUIRE(WriteFileAtomic(level.files.scene, "broken"));
  level.Check(17);
  const auto damaged = level.Files();
  // A save over files that cannot be read is refused. The message begins with what to do instead.
  CHECK_FALSE(level.files.Save(level.scene, level.layout, level.message));
  CHECK(level.message.starts_with("The saved files of this level cannot be read. Use Save As to keep your work."));
  CHECK(level.message.find("Cannot load") != std::string::npos);
  // What the editor does for Save As (LiveEditor::ChangeScene): the mountain gets files beside the new level, then the level is created.
  const carver::LevelFiles kept{(level.dir / "kept.scene.json").string(), (level.dir / "kept.carver.json").string()};
  CHECK(carver::LandStore::Name(level.layout, kept.scene));
  REQUIRE(kept.Save(level.scene, level.layout, level.message, true));
  Scene scene;
  carver::Layout layout;
  REQUIRE(kept.Load(scene, layout, level.message));
  CHECK(level.message.empty());
  CHECK(scene.playerStart.x == 17);
  CHECK(layout.params.seed == 17);
  auto& hill = MountainFixture::Hill(layout);
  CHECK(hill.plan == MountainFixture::Plan(17));
  CHECK(fs::path(carver::LandStore::TextFile(hill)).filename() == "kept.land.txt");
  CHECK(ReadTextFile(carver::LandStore::TextFile(hill)).value_or("no text file") == MountainFixture::Plan(17));
  CHECK(level.Files() == damaged);
}

TEST_CASE("Reading the layout of an open level again takes nothing from a backup")
{
  for (const bool damagedLayout : {false, true}) {
    CAPTURE(damagedLayout);
    MountainFixture level;
    REQUIRE(level.Save(17));
    REQUIRE(level.Save(64));
    // The control: with good files the layout comes back as it was saved.
    level.layout.params.seed = 99;
    level.Hill().plan = MountainFixture::Plan(99);
    REQUIRE(level.files.Reload(level.layout, level.message));
    CHECK(level.message.empty());
    CHECK(level.layout.params.seed == 64);
    CHECK(level.Hill().plan == MountainFixture::Plan(64));
    // A file is damaged while the level is open. The backup holds save 17, which is not the scene on screen.
    REQUIRE(WriteFileAtomic(damagedLayout ? level.files.layout : level.files.scene, "broken"));
    const auto damaged = level.Files();
    level.layout.params.seed = 99;
    CHECK_FALSE(level.files.Reload(level.layout, level.message));
    CHECK(level.message.starts_with("The saved files of this level cannot be read. Use Save As to keep your work."));
    CHECK(level.message.find("Cannot load") != std::string::npos);
    CHECK(level.layout.params.seed == 99);  // what is open stays as it is
    CHECK(level.Hill().plan == MountainFixture::Plan(64));
    CHECK(level.Files() == damaged);
  }
}

TEST_CASE("Saving a level writes the text of its mountain")
{
  MountainFixture level;
  level.Hill().plan = MountainFixture::Plan(3);
  REQUIRE(level.files.Save(level.scene, level.layout, level.message));
  CHECK(level.Text() == MountainFixture::Plan(3));
  level.Hill().plan = MountainFixture::Plan(4);
  REQUIRE(level.files.Save(level.scene, level.layout, level.message));
  CHECK(level.Text() == MountainFixture::Plan(4));
  CHECK(level.UnfinishedTexts().empty());
}

TEST_CASE("A save that stops between the level files and the mountain text is finished when the level is opened")
{
  MountainFixture level;
  REQUIRE(level.Save(1));
  level.BlockText(true);
  CHECK_FALSE(level.Save(2));
  CHECK(level.message.find(".land.txt") != std::string::npos);
  CHECK(level.Text() == MountainFixture::Plan(1));  // the state of the interruption: level files of save 2, text of save 1
  CHECK(level.UnfinishedTexts().size() == 1);
  level.Check(2);  // the text still cannot be written, and the mountain is that of save 2 all the same
  CHECK(level.message.empty());
  CHECK(level.Text() == MountainFixture::Plan(1));
  level.BlockText(false);
  level.Check(2);
  CHECK(level.message.empty());
  CHECK(level.Text() == MountainFixture::Plan(2));
  CHECK(level.UnfinishedTexts().empty());
  level.Check(2);
}

TEST_CASE("The next save brings along the mountain text that an earlier save could not write")
{
  MountainFixture level;
  REQUIRE(level.Save(1));
  level.BlockText(true);
  CHECK_FALSE(level.Save(2));
  level.BlockText(false);
  REQUIRE(level.Save(3));
  CHECK(level.Text() == MountainFixture::Plan(3));
  CHECK(level.UnfinishedTexts().empty());
  level.Check(3);
  CHECK(level.message.empty());
}

TEST_CASE("A save is done when only its recovery record could not be tidied afterwards")
{
  MountainFixture level;
  REQUIRE(level.Save(1));
  // The record cannot be rewritten while a folder has the name of its temporary file. The commit itself is a rename.
  const auto partial = level.files.scene + ".recovery-index.json.partial";
  REQUIRE(fs::create_directory(partial));
  CHECK(level.Save(2));
  CHECK(level.message.empty());
  CHECK(level.Text() == MountainFixture::Plan(2));
  CHECK(level.UnfinishedTexts().size() == 1);  // still named, though it is written
  REQUIRE(fs::remove(partial));
  level.Check(2);
  CHECK(level.message.empty());
  CHECK(level.Text() == MountainFixture::Plan(2));
  CHECK(level.UnfinishedTexts().empty());
}

TEST_CASE("A change of the mountain text by somebody is taken over, also after a save that stopped")
{
  MountainFixture level;
  REQUIRE(level.Save(1));
  REQUIRE(level.Save(2));
  SUBCASE("a new text after a finished save") {
    REQUIRE(WriteFileAtomic(level.TextFile(), MountainFixture::Plan(5)));
    REQUIRE(level.files.Load(level.scene, level.layout, level.message));
    CHECK(level.Hill().plan == MountainFixture::Plan(5));
  }
  SUBCASE("the text of the save before, put back by hand") {
    REQUIRE(WriteFileAtomic(level.TextFile(), MountainFixture::Plan(1)));
    REQUIRE(level.files.Load(level.scene, level.layout, level.message));
    CHECK(level.Hill().plan == MountainFixture::Plan(1));
    CHECK(level.Text() == MountainFixture::Plan(1));
  }
  SUBCASE("a new text after a save that stopped before the text") {
    level.BlockText(true);
    CHECK_FALSE(level.Save(4));
    level.BlockText(false);
    REQUIRE(WriteFileAtomic(level.TextFile(), MountainFixture::Plan(5)));
    REQUIRE(level.files.Load(level.scene, level.layout, level.message));
    CHECK(level.scene.playerStart.x == 4);
    CHECK(level.Hill().plan == MountainFixture::Plan(5));
    CHECK(level.Text() == MountainFixture::Plan(5));
    CHECK(level.UnfinishedTexts().empty());
  }
  CHECK(level.message.empty());
}

TEST_CASE("Of two mountains, the text that a stopped save left is written and the one that somebody changed is read")
{
  MountainFixture level;
  const auto plan = MountainFixture::Plan(0);
  auto second = carver::MakeMountain({"Hill", "", plan.c_str()}, {90, 3, -5});
  second.id = level.layout.NewId();
  level.layout.shapes.push_back(second);
  CHECK(carver::LandStore::Name(level.layout, level.files.scene));
  const auto reliefs = [](carver::Layout& of) {
    std::vector<carver::MountainRelief*> all;
    for (auto& s : of.shapes) if (!s.terrain.relief.plan.empty()) all.push_back(&s.terrain.relief);
    REQUIRE(all.size() == 2);
    return all;
  };
  const auto text = [](const carver::MountainRelief& r) { return ReadTextFile(carver::LandStore::TextFile(r)).value_or("no text file"); };
  auto hills = reliefs(level.layout);
  REQUIRE(fs::path(carver::LandStore::TextFile(*hills[1])).filename() == "test.2.land.txt");
  REQUIRE(level.files.Save(level.scene, level.layout, level.message));
  level.BlockText(true);  // the text of the first mountain
  level.scene.playerStart.x = 2;
  hills[0]->plan = MountainFixture::Plan(2);
  hills[1]->plan = MountainFixture::Plan(3);
  CHECK_FALSE(level.files.Save(level.scene, level.layout, level.message));
  level.BlockText(false);
  CHECK(text(*hills[0]) == plan);  // left behind
  CHECK(text(*hills[1]) == MountainFixture::Plan(3));
  CHECK(level.UnfinishedTexts().size() == 2);
  REQUIRE(WriteFileAtomic(carver::LandStore::TextFile(*hills[1]), MountainFixture::Plan(5)));  // somebody's edit
  REQUIRE(level.files.Load(level.scene, level.layout, level.message));
  CHECK(level.message.empty());
  hills = reliefs(level.layout);
  CHECK(level.scene.playerStart.x == 2);
  CHECK(hills[0]->plan == MountainFixture::Plan(2));
  CHECK(text(*hills[0]) == MountainFixture::Plan(2));
  CHECK(hills[1]->plan == MountainFixture::Plan(5));
  CHECK(text(*hills[1]) == MountainFixture::Plan(5));
  CHECK(level.UnfinishedTexts().empty());
}

TEST_CASE("A level without a recovery record reads a changed mountain text as before")
{
  MountainFixture level;
  std::string error;
  level.scene.playerStart.x = 7;
  level.layout.params.seed = 7;
  level.Hill().plan = MountainFixture::Plan(7);
  REQUIRE(SaveScene(level.files.scene, level.scene, &error));  // two plain files, as an editor without recovery wrote them
  REQUIRE(carver::SaveLayout(level.files.layout, level.layout, &error));
  level.Check(7);
  CHECK(level.Text() == "no text file");  // opening a level makes no files
  REQUIRE(WriteFileAtomic(level.TextFile(), MountainFixture::Plan(8)));
  REQUIRE(level.files.Load(level.scene, level.layout, level.message));
  CHECK(level.message.empty());
  CHECK(level.scene.playerStart.x == 7);
  CHECK(level.Hill().plan == MountainFixture::Plan(8));
  CHECK_FALSE(fs::exists(level.files.scene + ".recovery-index.json"));
}

TEST_CASE("What a stopped save noted about a mountain text holds for the level files of that save only")
{
  MountainFixture level;
  REQUIRE(level.Save(1));
  level.BlockText(true);
  CHECK_FALSE(level.Save(2));
  level.BlockText(false);
  // Somebody puts other level files there without the editor. The text of save 1 is now a text like any other.
  std::string error;
  level.scene.playerStart.x = 3;
  level.Hill().plan = MountainFixture::Plan(3);
  REQUIRE(SaveScene(level.files.scene, level.scene, &error));
  REQUIRE(carver::SaveLayout(level.files.layout, level.layout, &error));
  REQUIRE(level.files.Load(level.scene, level.layout, level.message));
  CHECK(level.scene.playerStart.x == 3);
  CHECK(level.Hill().plan == MountainFixture::Plan(1));
  CHECK(level.Text() == MountainFixture::Plan(1));
}

TEST_CASE("An interruption before the level files were replaced leaves the mountain of the save before")
{
  MountainFixture level;
  REQUIRE(level.Save(1));
  const auto first = ReadTextFile(level.files.scene);
  REQUIRE(first.has_value());
  REQUIRE(level.Save(2));
  // The state before the commit, with just the layout published: the text of the mountain was not written yet.
  fs::rename(level.files.scene + ".recovery-index.json", level.files.scene + ".recovery-pending.json");
  REQUIRE(WriteFileAtomic(level.files.scene, *first));
  REQUIRE(WriteFileAtomic(level.TextFile(), MountainFixture::Plan(1)));
  level.Check(1);
  CHECK_FALSE(level.message.empty());
  CHECK(level.Text() == MountainFixture::Plan(1));
  level.Check(1);
  CHECK(level.message.empty());
}

TEST_CASE("An interrupted save after a stopped one leaves the stopped one to be finished")
{
  MountainFixture level;
  REQUIRE(level.Save(0));
  level.BlockText(true);
  CHECK_FALSE(level.Save(1));  // level files of save 1, text of save 0
  level.BlockText(false);
  const auto index = level.files.scene + ".recovery-index.json";
  const auto stopped = ReadTextFile(index);
  const auto first = ReadTextFile(level.files.scene);
  REQUIRE(stopped.has_value());
  REQUIRE(first.has_value());
  REQUIRE(level.Save(2));
  // The state of save 2 before its commit, with just the layout published. The record of save 1 is still the
  // committed one, and save 2 has written no text yet.
  fs::rename(index, level.files.scene + ".recovery-pending.json");
  REQUIRE(WriteFileAtomic(index, *stopped));
  REQUIRE(WriteFileAtomic(level.files.scene, *first));
  REQUIRE(WriteFileAtomic(level.TextFile(), MountainFixture::Plan(0)));
  level.Check(1);
  CHECK(level.message == "Restored the last complete level after an interrupted save.");
  CHECK(level.Text() == MountainFixture::Plan(1));
  CHECK(level.UnfinishedTexts().empty());
  level.Check(1);
  CHECK(level.message.empty());
}

TEST_CASE("A level saved under another name leaves the mountain text of the first level alone")
{
  MountainFixture level;
  REQUIRE(level.Save(1));
  const auto first = level.Files();
  // No new names for the files of the mountain: it still names those of the first level.
  const carver::LevelFiles copy{(level.dir / "copy.scene.json").string(), (level.dir / "copy.carver.json").string()};
  level.Hill().plan = MountainFixture::Plan(2);
  REQUIRE(copy.Save(level.scene, level.layout, level.message, true));
  CHECK(level.Files() == first);
}

TEST_CASE("A finished save leaves the recovery record as earlier editors read it")
{
  MountainFixture level;
  REQUIRE(level.Save(1));
  REQUIRE(level.Save(2));
  const auto file = level.files.scene + ".recovery-index.json";
  const auto record = json::parse(ReadTextFile(file).value_or("{}"));
  CHECK(record.size() == 5);
  for (const char* key : {"version", "slot", "before", "after", "older"}) CHECK(record.contains(key));
  CHECK(record.value("version", 0) == 1);
  CHECK(fs::file_size(file) <= 1024);
}
