// Level path resolution and the shared undo order.
#include <doctest/doctest.h>

#include <engine/App.h>
#include <engine/Paths.h>
#include <engine/UndoOrder.h>
#include <live/History.h>

#include <chrono>
#include <filesystem>
#include <fstream>

using namespace cave;
namespace fs = std::filesystem;

namespace {

// A tool with one integer document and a snapshot history, like the editors.
struct FakeTool : ToolLayer {
  int value = 0;
  SnapshotHistory history;
  FakeTool() { history.Reset(nlohmann::json(0)); }
  void Update(App&, float) override {}
  void Documents(App&, std::vector<Document>&) override {}
  std::optional<std::function<void()>> Recover(App&, const RecoveryCopy&) override { return std::nullopt; }
  void Edit(UndoOrder& order, int v, const char* label)
  {
    value = v;
    if (history.Commit(nlohmann::json(v))) order.Record(this, label);
  }
  bool Undo(App&) override
  {
    if (!history.CanUndo()) return false;
    value = history.Undo().get<int>();
    return true;
  }
  bool Redo(App&) override
  {
    if (!history.CanRedo()) return false;
    value = history.Redo().get<int>();
    return true;
  }
};

// What App does on kCmdUndo / kCmdRedo.
void Undo(App& app) { while (app.undo.NextUndo() && !app.undo.PopUndo().owner->Undo(app)) {} }
void Redo(App& app) { while (app.undo.NextRedo() && !app.undo.PopRedo().owner->Redo(app)) {} }

}  // namespace

TEST_CASE("Undo order: the most recent step in any tool, regardless of focus")
{
  App app;
  FakeTool scene, cave;
  scene.Edit(app.undo, 1, "World Settings");
  cave.Edit(app.undo, 10, "Cave edit");
  scene.Edit(app.undo, 2, "World Settings");
  REQUIRE(app.undo.NextUndo()->owner == &scene);

  Undo(app);
  CHECK(scene.value == 1);
  CHECK(cave.value == 10);
  Undo(app);
  CHECK(cave.value == 0);
  CHECK(scene.value == 1);
  Undo(app);
  CHECK(scene.value == 0);
  CHECK(app.undo.NextUndo() == nullptr);

  Redo(app);
  CHECK(scene.value == 1);
  Redo(app);
  CHECK(cave.value == 10);
  CHECK(app.undo.NextRedo()->label == "World Settings");

  // A new edit anywhere drops what could be redone, in every tool.
  cave.Edit(app.undo, 11, "Cave edit");
  CHECK(app.undo.NextRedo() == nullptr);
  Undo(app);
  CHECK(cave.value == 10);
  CHECK(scene.value == 1);
}

TEST_CASE("Undo order: a reloaded tool's steps are forgotten, a step that can't undo is skipped")
{
  App app;
  FakeTool scene, cave;
  scene.Edit(app.undo, 1, "Scene edit");
  cave.Edit(app.undo, 5, "Cave edit");
  app.undo.Forget(&cave);
  CHECK(app.undo.NextUndo()->owner == &scene);

  // The cave history was trimmed under the order: undo moves on to the scene.
  app.undo.Record(&cave, "Cave edit");
  cave.history.Reset(nlohmann::json(5));
  Undo(app);
  CHECK(scene.value == 0);
}

TEST_CASE("Static probe level settings survive saves, switches and explicit launch overrides")
{
  const auto id=std::chrono::steady_clock::now().time_since_epoch().count();
  const auto path=(fs::temp_directory_path() / ("carver_static_probe_"+std::to_string(id)+".scene.json")).string();
  REQUIRE_FALSE(fs::exists(path));
  struct Cleanup {
    std::string path;
    ~Cleanup() {std::error_code ec; fs::remove(path,ec);}
  } cleanup{path};
  Scene level;
  auto& r=level.render;
  r.lightingMode=LightingMode::StaticProbes;
  r.probeRays=128;
  r.probeBounces=3;
  r.probeSpacingCm=75;
  r.autoBakeProbes=false;
  r.probeFireflyClamp=4.25f;
  r.pathBake={50,256,2,.35f};
  REQUIRE(SaveScene(path,level));
  Scene loaded;
  REQUIRE(LoadScene(path,loaded));
  auto& current=loaded.render;
  AppOptions options;
  options.ApplyProbeOverrides(current);
  CHECK(current.StaticProbes());
  CHECK_FALSE(current.PathTraced());
  CHECK(current.probeRays==128);
  CHECK(current.probeBounces==3);
  CHECK(current.probeSpacingCm==75);
  CHECK_FALSE(current.autoBakeProbes);
  CHECK(current.probeFireflyClamp==4.25f);
  CHECK(current.pathBake==r.pathBake);

  options.probeRays=96;
  options.probeBounces=1;
  options.ApplyProbeOverrides(current);
  CHECK(current.probeRays==96);
  CHECK(current.probeBounces==1);
  CHECK(current.probeSpacingCm==75);
  options.tileCheck=1;
  options.ApplyProbeOverrides(current);
  CHECK(current.PathTraced());
  options.staticProbeGI=true;
  options.ApplyProbeOverrides(current);
  CHECK(current.StaticProbes());

  // Opening a legacy level replaces all settings, including any overrides.
  auto legacy=nlohmann::json(level);
  for(auto field:{"lightingMode","probeRays","probeBounces","probeSpacingCm","autoBakeProbes","probeFireflyClamp"})
    legacy["render"].erase(field);
  std::ofstream(path)<<legacy.dump();
  REQUIRE(LoadScene(path,loaded));
  CHECK(current.lightingMode==LightingMode::Approximate);
  CHECK(current.probeRays==96);
  CHECK(current.probeBounces==1);
  CHECK(current.probeSpacingCm==0);
  CHECK(current.autoBakeProbes);
  CHECK(current.probeFireflyClamp==0.f);

  r.probeRays=100000;
  r.probeBounces=-1;
  r.probeSpacingCm=100000;
  r.probeFireflyClamp=100000.f;
  REQUIRE(SaveScene(path,level));
  REQUIRE(LoadScene(path,loaded));
  CHECK(current.StaticProbes());
  CHECK(current.probeRays==192);
  CHECK(current.probeBounces==1);
  CHECK(current.probeSpacingCm==500);
  CHECK(current.probeFireflyClamp==256.f);
  r.probeFireflyClamp=-1.f;
  REQUIRE(SaveScene(path,level));
  REQUIRE(LoadScene(path,loaded));
  CHECK(current.probeFireflyClamp==0.f);
}

TEST_CASE("Level paths: relative ones come from the project root, not the current directory")
{
  const fs::path tmp = fs::temp_directory_path() / "cave_paths_test";
  fs::remove_all(tmp);
  fs::create_directories(tmp / "levels");
  fs::create_directories(tmp / "build" / "Release" / "bin" / "levels");  // a stray copy next to the exe
  std::ofstream(tmp / "CMakeLists.txt") << "# test\n";

  const fs::path bin = tmp / "build" / "Release" / "bin";
  CHECK(FindProjectRoot(bin) == tmp);
  CHECK(FindProjectRoot(tmp) == tmp);
  CHECK(FindProjectRoot(fs::temp_directory_path()).empty() == !fs::exists(fs::temp_directory_path() / "CMakeLists.txt"));

  const std::string resolved = ResolveLevelPath("levels/main.scene.json", FindProjectRoot(bin));
  CHECK(fs::path(resolved) == (tmp / "levels" / "main.scene.json").lexically_normal());
  CHECK(fs::path(resolved).is_absolute());

  const std::string absolute = (tmp / "x" / ".." / "a.scene.json").string();
  CHECK(fs::path(ResolveLevelPath(absolute, tmp)) == (tmp / "a.scene.json").lexically_normal());

  fs::remove_all(tmp);
}
