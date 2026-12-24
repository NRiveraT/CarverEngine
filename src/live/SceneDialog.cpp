#include "LiveEditor.h"
#include <carver_ui/CarverEditor.h>
#include <carver/LevelFiles.h>
#include <filesystem>
#include <algorithm>

namespace cave {
namespace fs = std::filesystem;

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
  auto layout=carver::NewWorld();
  const carver::LevelFiles files{scenePath, cavePath};
  if (action == FileAction::Open) {
    if (!files.Load(scene, layout, fileError_)) return false;
  } else {
    if (action == FileAction::SaveAs) {
      Commit(app);
      scene = app.scene;
      layout = carver_.LayoutData();
    }
    if (!files.Save(scene, layout, fileError_, true)) return false;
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
  if (action != FileAction::SaveAs) {
    app.camera.position = app.scene.playerStart + glm::vec3(0, 1.6f, 0);
    app.SetCameraView(CameraView::Perspective);
  }
  app.MarkCollisionDirty();
  status_ = "Current scene: " + name;
  return true;
}

// Replaces the open level, after asking when that would drop its edits. The
// player and other assets stay open, so they are not part of the question.
void LiveEditor::LeaveLevel(App& app, FileAction action, const std::string& name)
{
  const bool open = action == FileAction::Open;
  app.leave.Ask({(open ? "opening " : "creating ") + name, open ? "open" : "continue",
                 [](const Document& d) { return d.kind == "level"; },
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
  const char* title = open ? "Open scene" : fileAction_ == FileAction::New ? "New scene" : "Save scene as";
  if (!ImGui::IsPopupOpen(title)) {
    if (fileError_.empty()) sceneName_[0] = '\0';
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
  ImGui::SetNextItemWidth(340);
  ImGui::InputText("Level name", sceneName_, sizeof(sceneName_));
  if (open && ImGui::BeginListBox("##levels", {340, 180})) {
    for (const auto& name : sceneList_) {
      if (ImGui::Selectable(name.c_str(), name == sceneName_))
        snprintf(sceneName_, sizeof(sceneName_), "%s", name.c_str());
    }
    ImGui::EndListBox();
  }
  if (!fileError_.empty()) ImGui::TextWrapped("%s", fileError_.c_str());
  bool close = false;
  if (ImGui::Button(title)) {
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
