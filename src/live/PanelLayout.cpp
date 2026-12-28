// The frame of the editor: the bar at the top, the status bar, and the panels
// around the level. An arrangement from before this screen is kept in a file
// beside imgui.ini, and Window > My old panels brings it back.
#include "LiveEditor.h"

#include <carver/Checks.h>
#include <carver_ui/CarverEditor.h>
#include <live/EditorUi.h>
#include <live/Icons.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace cave {

// The right part of the menu bar: the level, Play above the middle of the level, and undo, redo and save at the end.
void LiveEditor::TopBar(App& app)
{
  const float unit = ImGui::GetFontSize(), height = ImGui::GetWindowHeight(), button = unit * 1.9f;
  const float top = ImGui::GetWindowPos().y, left = ImGui::GetWindowPos().x;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(ImVec2(left, top), ImVec2(left + ImGui::GetWindowWidth(), top + height), false);
  const float text = top + (height - ImGui::GetTextLineHeight()) * 0.5f;

  // Play. Over the middle of the level, where the eyes are.
  const char* label = "Play";
  const float width = unit * 5.6f, center = viewRectPoints_.z > 0 ? viewRectPoints_.x + viewRectPoints_.z * 0.5f : left + ImGui::GetWindowWidth() * 0.5f;
  const float play = std::floor(center - width * 0.5f);
  float x = ImGui::GetCursorScreenPos().x + unit * 1.6f;

  // The level and whether its file holds it.
  const std::string name = LevelName(app);
  const std::string state = !app.unsaved.empty() ? "not saved" : savedAt_.empty() ? "saved" : "saved " + savedAt_;
  ImFont* bold = ui::boldFont ? ui::boldFont : ImGui::GetFont();
  const float nameWidth = bold->CalcTextSizeA(unit, FLT_MAX, 0, name.c_str()).x;
  const float stateWidth = ImGui::CalcTextSize(state.c_str()).x;
  if (x + nameWidth < play - unit) {
    draw->AddText(bold, unit, ImVec2(x, text), ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
    ImGui::SetCursorScreenPos(ImVec2(x, top));
    ImGui::Dummy(ImVec2(nameWidth + unit * 0.6f + stateWidth, height));
    ImGui::SetItemTooltip("%s%s%s", app.options.scenePath.c_str(), app.unsaved.empty() ? "" : "\nNot saved: ",
                          app.unsaved.empty() ? "" : NameList(app.unsaved).c_str());
    if (x + nameWidth + unit * 0.6f + stateWidth < play - unit)
      draw->AddText(ImVec2(x + nameWidth + unit * 0.6f, text), ImGui::GetColorU32(app.unsaved.empty() ? ImGuiCol_TextDisabled : ImGuiCol_Text),
                    state.c_str());
  }

  const ImVec2 at(play, std::floor(top + (height - button) * 0.5f));
  ImGui::SetCursorScreenPos(at);
  if (ImGui::InvisibleButton(label, ImVec2(width, button))) app.Request(App::kCmdPlay);
  const bool hovered = ImGui::IsItemHovered();
  ImGui::SetItemTooltip("Play the level (F1). Esc returns here.");
  draw->AddRectFilled(at, ImVec2(at.x + width, at.y + button), ImGui::GetColorU32(hovered ? ui::Rgb(0x35994d) : ui::Rgb(0x2a7f40)), unit * 0.35f);
  const float words = ImGui::CalcTextSize(label).x, icon = unit * 1.4f;
  draw->AddText(ImVec2(at.x + (width - words - icon) * 0.5f, text), IM_COL32_WHITE, ICON_LC_PLAY);
  draw->AddText(ImVec2(at.x + (width - words - icon) * 0.5f + icon, text), IM_COL32_WHITE, label);

  const UndoOrder::Step* undo = app.undo.NextUndo();
  const UndoOrder::Step* redo = app.undo.NextRedo();
  ImGui::SetCursorScreenPos(ImVec2(left + ImGui::GetWindowWidth() - button * 3 - unit * 0.5f, at.y));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::BeginDisabled(!undo);
  if (ui::BarButton({.name = "Undo", .icon = ICON_LC_UNDO_2, .tip = undo ? ("Undo " + undo->label + " (Ctrl+Z)").c_str() : "", .width = button, .height = button}))
    app.Request(App::kCmdUndo);
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(!redo);
  if (ui::BarButton({.name = "Redo", .icon = ICON_LC_REDO_2, .tip = redo ? ("Redo " + redo->label + " (Ctrl+Y)").c_str() : "", .width = button, .height = button}))
    app.Request(App::kCmdRedo);
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ui::BarButton({.name = "Save", .icon = ICON_LC_SAVE, .tip = "Save the level and every changed asset (Ctrl+S)", .dim = app.unsaved.empty(), .width = button, .height = button}))
    app.RequestSave();
  ImGui::PopStyleVar();
  draw->PopClipRect();
}

// Left: what the editor is busy with or wants you to know. Right: the panels that open below the level.
void LiveEditor::StatusBar(App& app)
{
  const float unit = ImGui::GetFontSize(), height = std::floor(unit * 1.75f);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(unit * 0.9f, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  if (ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, height, flags)) {
    const float line = std::floor((height - ImGui::GetTextLineHeight()) * 0.5f);
    char fps[48];
    std::snprintf(fps, sizeof(fps), "%.1f ms", app.frameMs);
    struct Panel { const char* name; const char* key; bool* open; const char* tip; };
    const Panel panels[] = {{"Assets", "Ctrl+Space", &app.view.contentOpen, "Meshes, materials and actors of this project"},
                            {"Log", nullptr, &app.view.logOpen, "Messages of the editor"},
                            {"Stats", nullptr, &app.view.caveStatsOpen, "How the rock was built. F4 shows the times of a frame."}};
    const float fpsWidth = unit * 4.2f, gap = unit * 1.6f;
    float right = fpsWidth;
    for (const Panel& p : panels) right += ImGui::CalcTextSize(p.name).x + (p.key ? ImGui::CalcTextSize(p.key).x + unit * 0.5f : 0) + gap;
    const float rightAt = ImGui::GetWindowWidth() - right - unit * 0.6f;

    ImGui::PushClipRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + rightAt - unit, ImGui::GetWindowPos().y + height), true);
    ImGui::SetCursorPosY(line);
    bool first = true;
    const auto say = [&](const ImVec4& color, const std::string& words, const char* tip = nullptr) {
      if (words.empty()) return;
      if (!first) ImGui::SameLine(0, gap);
      first = false;
      ImGui::TextColored(color, "%s", words.c_str());
      if (tip && *tip) ImGui::SetItemTooltip("%s", tip);
    };
    const std::string busy = app.Tools()->Status(app);
    say(ui::kWarning, busy);
    if (const std::string problem = app.recovery.Problem(); !problem.empty())
      say(ui::kWarning, "Unsaved work is not backed up", problem.c_str());
    if (!app.strayLevels.empty())
      say(ui::kWarning, "Stray levels in the build folder (not loaded)",
          ("Unused levels in " + app.strayLevels + "\nCurrent level is " + app.options.scenePath).c_str());
    if (!app.rendererNotice.empty())
      say(ui::kWarning, "Vulkan cannot start: SDL's renderer draws", app.rendererNotice.c_str());
    if (!app.playerLoadFailure.empty()) {
      // Stays while it is true. A click leads to the window Player & Actors, where the reason stands with the ways out.
      if (!first) ImGui::SameLine(0, gap);
      first = false;
      const char* words = app.LevelPlayerFailed() ? "The player of this level cannot be read" : "The player file cannot be read";
      const ImVec2 at = ImGui::GetCursorScreenPos();
      if (ImGui::InvisibleButton("Player trouble", ImGui::CalcTextSize(words))) openActorIndex = -1;
      ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ui::kWarning), words);
      if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(unit * 28.0f);
        ImGui::TextUnformatted(app.playerLoadFailure.c_str());
        ImGui::TextUnformatted("Click to open Player & Actors, where the ways out are.");
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
      }
    }
    if (!status_.empty()) say(ui::kTextDim, status_);
    else if (busy.empty()) say(ui::kTextDim, "Level ready");
    if (const int count = carver_.IssueCount(); count > 0 && carver_.checksOn_) {
      if (!first) ImGui::SameLine(0, gap);
      const std::string words = std::to_string(count) + (count == 1 ? " check" : " checks");
      const ImVec2 at = ImGui::GetCursorScreenPos();
      if (ImGui::InvisibleButton("Checks", ImGui::CalcTextSize(words.c_str()))) app.view.checksOpen = !app.view.checksOpen;
      ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ui::kWarning), words.c_str());
      ImGui::SetItemTooltip("Things in this level that may be wrong, such as a cave nobody can reach. Click to see them.");
    }
    ImGui::PopClipRect();

    float x = rightAt;
    for (const Panel& p : panels) {
      ImGui::SetCursorPos(ImVec2(x, 0));
      const ImVec2 at = ImGui::GetCursorScreenPos();
      const float word = ImGui::CalcTextSize(p.name).x, key = p.key ? ImGui::CalcTextSize(p.key).x + unit * 0.5f : 0;
      if (ImGui::InvisibleButton(p.name, ImVec2(word + key, height))) *p.open = !*p.open;
      const bool hovered = ImGui::IsItemHovered();
      ImGui::SetItemTooltip("%s", p.tip);
      ImDrawList* draw = ImGui::GetWindowDrawList();
      draw->AddText(ImVec2(at.x, at.y + line), ImGui::GetColorU32(*p.open ? ui::kAccent : hovered ? ui::Rgb(0xffffff) : ui::kText), p.name);
      if (p.key) draw->AddText(ImVec2(at.x + word + unit * 0.5f, at.y + line), ImGui::GetColorU32(ui::kTextDim), p.key);
      x += word + key + gap;
    }
    ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - unit * 0.9f - ImGui::CalcTextSize(fps).x, line));
    ImGui::TextDisabled("%s", fps);
    ImGui::SetItemTooltip("Time of a frame. F4 shows where it goes.");
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
}

void LiveEditor::BuildDefaultLayout(App& app, unsigned int dockId)
{
  const ImVec2 size = ImGui::GetMainViewport()->WorkSize;
  ImGui::DockBuilderRemoveNode(dockId);
  ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockId, size);
  ImGuiID center = dockId;
  // As wide as names and three numbers need, whatever the window: the rest belongs to the level.
  const float share = std::clamp(26.0f * ImGui::GetFontSize() / std::max(size.x, 1.0f), 0.18f, 0.25f);
  const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, share, nullptr, &center);
  // These two take no room while their panels are closed.
  const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.30f, nullptr, &center);
  const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.22f, nullptr, &center);
  ImGuiID details = 0;
  const ImGuiID outliner = ImGui::DockBuilderSplitNode(right, ImGuiDir_Up, 0.45f, nullptr, &details);
  ImGui::DockBuilderDockWindow("Place", left);
  ImGui::DockBuilderDockWindow("Outliner", outliner);
  ImGui::DockBuilderDockWindow("Details", details);
  ImGui::DockBuilderDockWindow("World Settings", details);
  ImGui::DockBuilderGetNode(details)->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr("Details"));  // in front
  for (const char* name : {"Content Browser", "Output Log", "Checks", "Cave Stats"}) ImGui::DockBuilderDockWindow(name, bottom);
  ImGui::DockBuilderFinish(dockId);
}

// The arrangement of an earlier version is copied once and that copy is never written over by a new one. After "My old
// panels" it is up to date with what was changed there since.
bool LiveEditor::KeepOldPanels(App& app)
{
  const std::string file = app.PanelFile();
  if (file.empty()) return true;
  const std::string copy = file + ".old";
  std::error_code problem;
  if (app.view.oldPanels) ImGui::SaveIniSettingsToDisk(copy.c_str());
  else if (app.view.layoutVersion < kPanelLayout && !std::filesystem::exists(copy, problem))
    std::filesystem::copy_file(file, copy, problem);
  if (!problem) return true;
  SDL_Log("The old panels could not be kept in %s: %s", copy.c_str(), problem.message().c_str());
  return false;
}

void LiveEditor::NewPanels(App& app)
{
  auto& v = app.view;
  v.placeOpen = v.checksOpen = v.caveStatsOpen = v.contentOpen = v.logOpen = v.performanceOpen = false;
}

void LiveEditor::CleanView(App& app)
{
  // Not the wall paths: they show only on the selected room or tunnel, and clicking them needs the switch. The same is
  // true of the light icons and the player start.
  auto& s = app.view.show;
  s.grid = s.stats = s.lightLabels = s.lightRanges = s.collision = s.checks = s.chambers = s.passages = s.shapes = false;
}

void LiveEditor::DockSpace(App& app)
{
  const ImGuiID id = ImGui::GetID(ui::kEditorDockName);
  const bool empty = !ImGui::DockBuilderGetNode(id), earlier = app.view.layoutVersion < kPanelLayout;
  if (empty || earlier || resetLayout_) {
    if (!empty && !KeepOldPanels(app) && !resetLayout_) {
      app.view.layoutVersion = kPanelLayout;
      app.view.oldPanels = true;
      status_ = "Your panels stay as they were, they could not be copied. Window > Reset layout opens the new screen.";
    } else {
      if (empty || earlier || app.view.oldPanels) CleanView(app);
      ImGui::SetWindowFocus(nullptr);
      BuildDefaultLayout(app, id);
      NewPanels(app);
      app.view.layoutVersion = kPanelLayout;
      app.view.oldPanels = app.view.helpersHidden = resetLayout_ = false;
    }
  }
  ImGui::DockSpaceOverViewport(id, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
  // The 3D view goes in the central (empty) node.
  const ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(id);
  viewCovered_ = central && !central->Windows.empty();
  app.viewportCovered=viewCovered_;
  if (!central || central->Size.x < 8.0f || central->Size.y < 8.0f) {
    app.SetViewRect(glm::vec4(0.0f));  // the whole window
    viewRectPoints_ = glm::vec4(0.0f, 0.0f, ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
    return;
  }
  const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
  const float sx = scale.x > 0.0f ? scale.x : 1.0f, sy = scale.y > 0.0f ? scale.y : 1.0f;
  viewRectPoints_ = glm::vec4(central->Pos.x, central->Pos.y, central->Size.x, central->Size.y);
  app.SetViewRect(glm::vec4(central->Pos.x * sx, central->Pos.y * sy, central->Size.x * sx, central->Size.y * sy));
}

void LiveEditor::PanelFrame(App& app)
{
  const ImGuiIO& io = ImGui::GetIO();
  if (!io.KeyCtrl || io.KeyShift || io.KeyAlt || io.KeySuper || io.WantTextInput || ImGui::IsAnyItemActive() || app.actorEditorFocused ||
      fileAction_ != FileAction::None || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) return;
  if (!ImGui::IsKeyPressed(ImGuiKey_Space, false)) return;
  app.view.contentOpen = !app.view.contentOpen;
  ImGui::SetKeyOwner(ImGuiKey_Space, ImGuiKeyOwner_Any, ImGuiInputFlags_LockThisFrame);  // it does not also press a button
}

}  // namespace cave
