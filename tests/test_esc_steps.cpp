#include <doctest/doctest.h>

#include <live/AxisDrag.h>
#include <live/EscSteps.h>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace cave;

TEST_CASE("esc: every press takes back exactly one step, from any state")
{
  for (int bits = 0; bits < 128; ++bits) {
    EscState s{bool(bits & 1), bool(bits & 2), bool(bits & 4), bool(bits & 8), bool(bits & 16), bool(bits & 32), bool(bits & 64)};
    const bool taken = s.taken, dragged = s.drag;
    int left = s.drag + s.shape + s.gameView + s.tool + s.point + s.selection;
    if (taken) left = dragged;  // a drag owns the mouse, the rest belongs to the popup
    for (; left > 0; --left) {
      switch (NextEsc(s)) {
      case EscStep::Drag: CHECK(s.drag); s.drag = false; break;
      case EscStep::Shape: CHECK((s.shape && !s.drag)); s.shape = false; break;
      case EscStep::GameView: CHECK((s.gameView && !s.shape)); s.gameView = false; break;
      case EscStep::Tool: CHECK((s.tool && !s.shape)); s.tool = false; break;
      case EscStep::Point: CHECK((s.point && !s.tool)); s.point = false; break;
      case EscStep::Selection: CHECK((s.selection && !s.point && !s.tool)); s.selection = false; break;
      case EscStep::Nothing: FAIL("a press without effect"); break;
      }
    }
    CHECK(NextEsc(s) == EscStep::Nothing);
  }
}

TEST_CASE("esc: the level view reads the key at one place")
{
  // Windows of their own and Play decide for themselves.
  const std::vector<std::string> own = {"BehaviorCanvas.inl", "LevelViewport.inl", "PlayerEditor.cpp", "SceneDialog.cpp", "WorkDialogs.cpp", "OwnModel.cpp",
                                        "PeopleBody.cpp", "PeopleEditor.cpp", "PeopleMoves.cpp", "StatesEditor.cpp", "ValueBar.cpp", "ToolBar.cpp"};
  if (!std::filesystem::exists("src/live")) return;
  for (const char* folder : {"src/live", "src/carver_ui"})
    for (const auto& file : std::filesystem::directory_iterator(folder)) {
      const std::string name = file.path().filename().string();
      if (std::find(own.begin(), own.end(), name) != own.end()) continue;
      std::stringstream text;
      text << std::ifstream(file.path()).rdbuf();
      INFO(name, ": let LiveEditor::EscKey take the step back");
      CHECK(text.str().find("IsKeyPressed(ImGuiKey_Escape") == std::string::npos);
    }
}

TEST_CASE("axis drag: the point of the line under the pointer, near and far away")
{
  const glm::vec3 eye(0, 2, 10), origin(1, 0, 0), dir(1, 0, 0);
  for (float along : {-3.f, 0.f, .5f, 40.f}) {
    const auto s = NearestOnAxis(origin, dir, eye, glm::normalize(origin + dir * along - eye));
    REQUIRE(s);
    CHECK(*s == doctest::Approx(along).epsilon(.001));
  }
  CHECK_FALSE(NearestOnAxis(origin, dir, origin - 5.f * dir, dir));  // looking along it
}
