#include "LiveEditor.h"
#include <carver_ui/CarverEditor.h>
#include <filesystem>
#include <algorithm>

namespace cave {
namespace fs = std::filesystem;

bool LiveEditor::ChangeScene(App& app)
{
  const std::string name(sceneName_);
  if (name.empty() || name.find_first_of("<>:\"/\\|?*") != std::string::npos ||
      name.front() == '.' || name.back() == '.' || name.back() == ' ') {
    fileError_ = "Enter a plain level name without extensions.";
    return false;
  }
  const auto folder = fs::path(app.options.scenePath).parent_path();
  const auto scenePath = (folder / (name + ".scene.json")).string();
  const auto cavePath = (folder / (name + ".carver.json")).string();
  Scene scene;
  carver::Layout layout;
  if (fileAction_ == FileAction::Open) {
    if (!LoadScene(scenePath, scene, &fileError_)) return false;
    if (fs::exists(cavePath) && !carver::LoadLayout(cavePath, layout, &fileError_)) return false;
  } else {
    if (fs::exists(scenePath) || fs::exists(cavePath)) {
      fileError_ = "That level already exists. Choose another name.";
      return false;
    }
    if (fileAction_ == FileAction::SaveAs) {
      scene = app.scene;
      layout = carver_.LayoutData();
    }
    if (!carver::SaveLayout(cavePath, layout, &fileError_)) return false;
    if (!SaveScene(scenePath, scene, &fileError_)) {
      std::error_code error;
      fs::remove(cavePath, error);
      return false;
    }
  }

  app.options.scenePath = scenePath;
  app.options.carverPath = cavePath;
  app.scene = std::move(scene);
  carver_.SwitchLayout(app, layout);
  app.undo.Forget(this);
  lastCommitted_ = json(app.scene);
  savedScene_ = recordedScene_ = app.scene;
  savedState_ = lastCommitted_.dump();
  history_.Reset(lastCommitted_);
  selection_ = lastSelection_ = {};
  app.focusOwner = nullptr;
  app.placing.clear();
  drag_ = {};
  handleObjectId_ = 0;
  layingFootprint_ = false;
  if (fileAction_ != FileAction::SaveAs)
    app.camera.position = app.scene.playerStart + glm::vec3(0, 1.6f, 0);
  app.MarkCollisionDirty();
  status_ = "Current scene: " + name;
  return true;
}

void LiveEditor::SceneDialog(App& app)
{
  if (fileAction_ == FileAction::None) return;
  const bool open = fileAction_ == FileAction::Open;
  const char* title = open ? "Open scene" : fileAction_ == FileAction::New ? "New scene" : "Save scene as";
  if (!ImGui::IsPopupOpen(title)) {
    snprintf(sceneName_,sizeof(sceneName_),"%s",open?openLevel.c_str():"");
    openLevel.clear();
    fileError_.clear();
    discardWarning_ = fileAction_ != FileAction::SaveAs &&
        (json(app.scene).dump() != savedState_ || carver_.Unsaved());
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
  const bool dirty = discardWarning_;
  if (dirty) ImGui::TextColored({1, .7f, .2f, 1}, "Unsaved scene or cave edits will be discarded.");
  if (!fileError_.empty()) ImGui::TextWrapped("%s", fileError_.c_str());
  bool close = false;
  if (ImGui::Button(dirty ? "Discard edits and continue" : title)) {
    try { close = ChangeScene(app); }
    catch (const std::exception& e) { fileError_ = e.what(); }
  }
  ImGui::SameLine();
  if (close || ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    fileAction_ = FileAction::None;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
}  // namespace cave
