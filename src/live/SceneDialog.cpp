#include "LiveEditor.h"
#include <carver_ui/CarverEditor.h>
#include <carver/LevelFiles.h>
#include <carver/LandStore.h>
#include <game/Person.h>
#include <live/EditorUi.h>
#include <filesystem>
#include <algorithm>
#include <initializer_list>

namespace cave {
namespace fs = std::filesystem;
namespace {

// What a new level begins with, drawn as a small model of it: x and z in metres from the middle of its floor, seen from the corner
// behind the player.
struct Model {
  ImDrawList* draw;
  ImVec2 middle;
  float metre;  // in pixels
  ImVec2 At(float x, float y, float z) const { return {middle.x + (x + z) * metre * 0.72f, middle.y + (z - x) * metre * 0.36f - y * metre * 0.9f}; }
  void Face(std::initializer_list<glm::vec3> points, ImVec4 color) const
  {
    std::vector<ImVec2> at;
    for (const auto& p : points) at.push_back(At(p.x, p.y, p.z));
    // Dear ImGui wants the corners clockwise.
    if ((at[1].x - at[0].x) * (at[2].y - at[0].y) < (at[1].y - at[0].y) * (at[2].x - at[0].x)) std::reverse(at.begin(), at.end());
    draw->AddConvexPolyFilled(at.data(), int(at.size()), ImGui::GetColorU32(color));
  }
  // Its top and the two sides that are seen from there.
  void Box(glm::vec3 lo, glm::vec3 hi, ImVec4 c) const
  {
    const auto shade = [&](float s) { return ImVec4(c.x * s, c.y * s, c.z * s, 1); };
    Face({{lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}}, shade(0.78f));
    Face({{lo.x, lo.y, lo.z}, {lo.x, lo.y, hi.z}, {lo.x, hi.y, hi.z}, {lo.x, hi.y, lo.z}}, shade(0.58f));
    Face({{lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}}, c);
  }
};

void DrawLevel(const Model& m, bool yard)
{
  const ImVec4 floor(0.72f, 0.74f, 0.76f, 1), white(0.95f, 0.94f, 0.91f, 1), orange(0.93f, 0.58f, 0.25f, 1), rock(0.60f, 0.44f, 0.30f, 1),
      water(0.20f, 0.62f, 0.68f, 1), wood(0.95f, 0.82f, 0.52f, 1);
  m.Box({-20, -3, -20}, {20, 0, 20}, floor);
  for (int i = -15; i < 20; i += 5) {
    m.draw->AddLine(m.At(float(i), 0, -20), m.At(float(i), 0, 20), IM_COL32(110, 116, 122, 130));
    m.draw->AddLine(m.At(-20, 0, float(i)), m.At(20, 0, float(i)), IM_COL32(110, 116, 122, 130));
  }
  if (!yard) return;
  // From the back to the front.
  m.Face({{11.5f, 0, -9}, {18.5f, 0, -9}, {18.5f, 0, -2}, {11.5f, 0, -2}}, water);
  m.Box({-3, 0, -15.5f}, {9, 5, -9}, rock);
  m.Box({0.8f, 0, -9}, {5.2f, 3.6f, -8.5f}, white);
  m.Face({{1.7f, 0, -8.5f}, {4.3f, 0, -8.5f}, {4.3f, 2.8f, -8.5f}, {1.7f, 2.8f, -8.5f}}, {0.16f, 0.13f, 0.11f, 1});
  m.Box({5.5f, 0, 0.3f}, {10.5f, 1.2f, 0.8f}, white);
  m.Box({4.5f, 0, 4.5f}, {6.5f, 1.8f, 6}, wood);
  m.Face({{-13.8f, 0, -8.3f}, {-5.2f, 0, -8.3f}, {-5.2f, 1.6f, -5}, {-13.8f, 1.6f, -5}}, orange);
  m.Box({-13.8f, 0, -5}, {-5.2f, 1.6f, -2.5f}, white);
  m.Box({-13.8f, 0, -0.5f}, {-5.2f, 1.6f, 2.5f}, white);
  for (int i = 0; i < 3; ++i) m.Box({-13.8f, 0, 2.5f + 0.8f * i}, {-5.2f, 1.2f - 0.4f * i, 3.3f + 0.8f * i}, white);
}

// One of the two things a new level can begin with. True when it was clicked.
bool Choice(const char* name, const char* about, bool yard, bool chosen)
{
  const float unit = ImGui::GetFontSize(), line = ImGui::GetTextLineHeightWithSpacing();
  const ImVec2 a = ImGui::GetCursorScreenPos(), size(unit * 14, unit * 7.5f + line * 2 + unit), b(a.x + size.x, a.y + size.y);
  const bool clicked = ImGui::InvisibleButton(name, size), hovered = ImGui::IsItemHovered();
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->AddRectFilled(a, b, ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), 6);
  if (chosen) draw->AddRect(a, b, ImGui::GetColorU32(ui::kAccent), 6.0f, 2.0f);
  draw->PushClipRect(a, b, true);
  DrawLevel({draw, {a.x + size.x * 0.5f, a.y + unit * 4.2f}, size.x / 66}, yard);
  draw->PopClipRect();
  const float x = a.x + unit * 0.7f, y = a.y + unit * 8;
  draw->AddText(ui::boldFont ? ui::boldFont : ImGui::GetFont(), unit, {x, y}, ImGui::GetColorU32(ImGuiCol_Text), name);
  draw->AddText({x, y + line}, ImGui::GetColorU32(ImGuiCol_TextDisabled), about);
  return clicked;
}

// "Level 1", or the first number that is free in this folder.
std::string FreeLevelName(const fs::path& folder)
{
  std::error_code ec;
  for (int n = 1;; ++n)
    if (const auto name = "Level " + std::to_string(n); !fs::exists(folder / (name + ".scene.json"), ec) && !fs::exists(folder / (name + ".carver.json"), ec)) return name;
}
}  // namespace

std::string LevelName(const App& app)
{
  const std::string file = fs::path(app.options.scenePath).filename().string();
  return file.substr(0, file.find(".scene.json"));
}

// Opens, creates or saves as level `name` and works on that one from then on.
bool LiveEditor::ChangeScene(App& app, FileAction action, const std::string& name)
{
  const auto folder = fs::path(app.options.scenePath).parent_path();
  const auto scenePath = (folder / (name + ".scene.json")).string();
  const auto cavePath = (folder / (name + ".carver.json")).string();
  Scene scene;
  carver::Layout layout;
  std::string note;
  const carver::LevelFiles files{scenePath, cavePath};
  if (action == FileAction::Open) {
    if (!files.Load(scene, layout, fileError_)) return false;
  } else {
    if (action == FileAction::SaveAs) {
      Commit(app);
      scene = app.scene;
      layout = carver_.LayoutData();
    } else note = carver::MakeNewLevel(newLevel_, TemplatePerson(), scene, layout);
    carver::LandStore::Name(layout, scenePath);  // its mountains get files of their own
    if (!files.Save(scene, layout, fileError_, true)) return false;  // with the texts of its mountains
    for (const auto& s : layout.shapes)
      if (const auto& r = s.terrain.relief; !r.plan.empty() && !carver::LandStore::SaveLand(r, fileError_)) return false;
  }

  app.options.scenePath = scenePath;
  app.options.carverPath = cavePath;
  app.scene = std::move(scene);
  app.ResolveModels(true);
  carver_.SwitchLayout(app, layout);
  carver_.levelMessage_ = std::exchange(fileError_, {});  // a level opened from its backup
  app.undo.Forget(this);
  ResetLevelHistory(app);
  MarkLevelSaved(app);
  selection_ = {};
  selected_={}; hover_={}; candidates_.clear(); marquee_=false;
  carver_.ClearPoint();carver_.multi_=false;
  app.focusOwner = nullptr;
  app.placing.clear();
  drag_ = {};
  handleObjectId_ = 0;
  layingFootprint_ = false;
  // A new level is free behind the player: there one sees him and what lies ahead. Elsewhere may be a wall.
  if (action == FileAction::New) app.ShowStart(app.scene.playerStart + glm::vec3(1.3f, 2.7f, 4.8f), 5, -9);
  else if (action == FileAction::Open) app.ShowStart(app.scene.playerStart + glm::vec3(0, app.Dims().eyeHeight, 0));
  app.MarkCollisionDirty();
  status_ = !note.empty() ? note : action == FileAction::New ? name + " is ready. Play (F1) starts it." : "Current level: " + name;
  return true;
}

// Replaces the open level, after asking when that would drop its edits. The
// other assets stay open, so they are not part of the question.
void LiveEditor::LeaveLevel(App& app, FileAction action, const std::string& name)
{
  const bool open = action == FileAction::Open;
  app.leave.Ask({(open ? "opening " : "creating ") + name, open ? "open" : "continue",
                 // Another level may bring its own player.
                 [](const Document& d) { return d.kind == "level" || d.kind == "player"; },
                 [this, &app, action, name] {
                   try {
                     if (ChangeScene(app, action, name)) return;
                   } catch (const std::exception& e) { fileError_ = e.what(); }
                   snprintf(sceneName_, sizeof(sceneName_), "%s", name.c_str());
                   fileAction_ = action;  // the dialog says why
                 }});
}

void LiveEditor::SceneDialog(App& app)
{
  if (fileAction_ == FileAction::None) return;
  const bool open = fileAction_ == FileAction::Open;
  const bool fresh = fileAction_ == FileAction::New;
  const char* title = open ? "Open level" : fresh ? "New level" : "Save level as";
  if (!ImGui::IsPopupOpen(title)) {
    if (fileError_.empty())
      snprintf(sceneName_, sizeof(sceneName_), "%s", fresh ? FreeLevelName(fs::path(app.options.scenePath).parent_path()).c_str() : "");
    sceneList_.clear();
    if (open) {
      const auto folder = fs::path(app.options.scenePath).parent_path();
      const std::string suffix = ".scene.json";
      std::error_code error;
      for (fs::directory_iterator it(folder, error); !error && it != fs::directory_iterator{}; it.increment(error)) {
        auto name = it->path().filename().string();
        if (name.ends_with(suffix)) sceneList_.push_back(name.substr(0, name.size() - suffix.size()));
      }
      if (error) fileError_ = error.message();
      std::sort(sceneList_.begin(), sceneList_.end());
    }
    ImGui::OpenPopup(title);
  }
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  bool go = false;
  if (fresh) {
    using carver::NewLevel;
    if (Choice("Test yard", "Stairs, ramps, water, rock", true, newLevel_ == NewLevel::Yard)) newLevel_ = NewLevel::Yard;
    go |= ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0);
    ImGui::SameLine();
    if (Choice("Empty", "A floor, sun and sky", false, newLevel_ == NewLevel::Empty)) newLevel_ = NewLevel::Empty;
    go |= ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0);
    ImGui::Spacing();
  }
  ImGui::SetNextItemWidth(340);
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  go |= ImGui::InputText("Level name", sceneName_, sizeof(sceneName_), ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
  if (open && ImGui::BeginListBox("##levels", {340, 180})) {
    for (const auto& name : sceneList_) {
      if (ImGui::Selectable(name.c_str(), name == sceneName_))
        snprintf(sceneName_, sizeof(sceneName_), "%s", name.c_str());
    }
    ImGui::EndListBox();
  }
  if (!fileError_.empty()) ImGui::TextWrapped("%s", fileError_.c_str());
  bool close = false;
  if (ImGui::Button(fresh ? "Create level" : open ? "Open" : "Save") || go) {
    const std::string name(sceneName_);
    if (name.empty() || name.find_first_of("<>:\"/\\|?*") != std::string::npos ||
        name.front() == '.' || name.back() == '.' || name.back() == ' ') {
      fileError_ = "Enter a plain level name without extensions.";
    } else if (fileAction_ != FileAction::SaveAs) {
      LeaveLevel(app, fileAction_, name);
      close = true;
    } else {
      try { close = ChangeScene(app, fileAction_, name); }
      catch (const std::exception& e) { fileError_ = e.what(); }
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) close = true;
  if (close) {
    fileAction_ = FileAction::None;
    fileError_.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
}  // namespace cave
