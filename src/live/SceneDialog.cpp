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
  auto layout=carver::NewWorld();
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
  app.ResolveModels(true);
  carver_.SwitchLayout(app, layout);
  app.undo.Forget(this);
  savedScene_ = recordedScene_ = app.scene;
  savedState_ = json(app.scene).dump();
  ResetLevelHistory(app);
  selection_ = {};
  selected_={}; hover_={}; candidates_.clear(); marquee_=false;
  carver_.ClearPoint();carver_.multi_=false;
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
  // Consume the browser selection on the following frame, outside its asset iteration.
  if (open && !openLevel.empty()) {
    const auto selected=fs::path(app.options.scenePath).parent_path()/(openLevel+".scene.json");
    std::error_code ec;
    if (fs::equivalent(selected,app.options.scenePath,ec)) {
      openLevel.clear();
      fileAction_=FileAction::None;
      return;
    }
    if (openLevel.size()>=sizeof(sceneName_)) {
      status_="Level name too long to open";
      openLevel.clear();
      fileAction_=FileAction::None;
      return;
    }
    if (json(app.scene).dump()!=savedState_ || carver_.Unsaved()) {
      constexpr auto warning="Unsaved changes";
      if (!ImGui::IsPopupOpen(warning)) ImGui::OpenPopup(warning);
      if (!ImGui::BeginPopupModal(warning,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
      ImGui::Text("Discard unsaved scene and cave changes and open %s?",openLevel.c_str());
      const bool discard=ImGui::Button("Discard and open");
      ImGui::SameLine();
      const bool cancel=ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
      if (cancel || discard) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      if (cancel) {
        openLevel.clear();
        fileAction_=FileAction::None;
        return;
      }
      if (!discard) return;
    }
    snprintf(sceneName_,sizeof(sceneName_),"%s",openLevel.c_str());
    openLevel.clear();
    fileError_.clear();
    try { if (!ChangeScene(app)) status_=fileError_; }
    catch (const std::exception& e) { status_=e.what(); }
    fileAction_=FileAction::None;
    return;
  }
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
