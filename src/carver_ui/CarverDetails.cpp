// Carver in the live editor's panels: the cave in the Outliner (chambers,
// passages, shapes), the selection's Details, the cave's World Settings
// (generation, exterior) and its File menu items.
#include "CarverEditor.h"

#include <carver/Sdf.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/Inspector.h>

#include <imgui.h>

#include <algorithm>

namespace cave {

using namespace carver;

void CarverEditor::OutlinerItems(App& app, OutlinerBuilder& out)
{
  const int count = static_cast<int>(layout_.chambers.size() + layout_.passages.size() + layout_.shapes.size());
  if (!out.BeginFolder(ICON_LC_MOUNTAIN, "Cave", count)) return;
  const bool focused = app.focusOwner == this;
  auto pick = [&](uint32_t id) {
    SelectElement(id);
    app.focusOwner = this;
  };
  if (out.BeginFolder(ICON_LC_FOLDER, "Chambers", static_cast<int>(layout_.chambers.size()))) {
    for (const Chamber& c : layout_.chambers)
      if (out.Row(ICON_LC_CIRCLE_DOT, c.name, "Chamber", focused && c.id == chamber_)) pick(c.id);
    out.EndFolder();
  }
  if (out.BeginFolder(ICON_LC_FOLDER, "Passages", static_cast<int>(layout_.passages.size()))) {
    for (const Passage& p : layout_.passages) {
      const bool branch = p.toAttach.kind == AttachKind::Passage || p.fromAttach.kind == AttachKind::Passage;
      if (out.Row(ICON_LC_SPLINE, p.name, branch ? "Branch" : "Passage", focused && p.id == passage_)) pick(p.id);
    }
    out.EndFolder();
  }
  if (out.BeginFolder(ICON_LC_FOLDER, "Shapes", static_cast<int>(layout_.shapes.size()))) {
    for (const Shape& s : layout_.shapes) {
      const auto it = shapeView_.find(s.id);
      const bool opens = it != shapeView_.end() && it->second.opens;
      const char* type = s.mode == ShapeMode::Fill ? "Fill" : opens ? "Opening" : "Carve";
      if (out.Row(ICON_LC_SHAPES, s.name, type, focused && s.id == shape_, s.mode == ShapeMode::Fill)) pick(s.id);
    }
    out.EndFolder();
  }
  out.EndFolder();
}

bool CarverEditor::DetailsPanel(App& app)
{
  if (app.focusOwner != this) return false;
  if (!SelectedChamber() && !SelectedPassage() && !SelectedShape()) return false;
  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
  ImGui::PushTextWrapPos(0.0f);
  if (SelectedChamber()) ChamberSection(app);
  else if (SelectedPassage()) PassageSection(app);
  else ShapeSection(app);
  ImGui::PopTextWrapPos();
  ImGui::PopItemWidth();
  return true;
}

void CarverEditor::WorldSettings(App&)
{
  if (ImGui::CollapsingHeader("Cave Generation")) {
    ImGui::PushID("generation");
    inspect::Members(layout_.params);
    ImGui::PopID();
  }
  if (ImGui::CollapsingHeader("Cave Exterior")) ExteriorSettings();
}

void CarverEditor::FileMenuItems(App& app)
{
  const bool dirty = json(layout_).dump() != savedState_;
  if (ImGui::MenuItem(ICON_LC_SAVE "  Save cave", nullptr, false, dirty)) Save();
  ImGui::SetItemTooltip("%s", path_.c_str());
  if (ImGui::MenuItem(ICON_LC_FOLDER_OPEN "  Reload cave from file")) {
    Load(app);
    chamber_ = passage_ = 0;
    footprintPoint_ = passagePoint_ = -1;
    SelectShape(0);
  }
  ImGui::SetItemTooltip("Back to the saved cave (clears the cave's undo steps)");
  if (ImGui::MenuItem(ICON_LC_ROTATE_CCW "  Reset cave to the spike layout")) layout_ = MakeSpikeLayout();
  ImGui::SetItemTooltip("Undoable");
}

// F: the camera looks at the selection from where it is, backing off to see
// it whole but staying in open space.
void CarverEditor::FocusSelection(App& app)
{
  glm::vec3 target;
  float size = 2.0f;
  if (const Chamber* c = SelectedChamber()) {
    target = c->pos + c->up * (0.4f * c->height);
    size = std::max(c->radius, c->height);
  } else if (const Passage* p = SelectedPassage()) {
    const auto& line = PathOf(*p).line;
    if (line.empty()) return;
    const CenterlineSample& mid = line[line.size() / 2];
    target = mid.p + mid.n * (0.5f * mid.height);
    size = std::max(mid.halfWidth * 2.0f, mid.height);
  } else if (const Shape* s = SelectedShape()) {
    auto it = shapeView_.find(s->id);
    if (it == shapeView_.end() || !it->second.valid) return;
    target = it->second.frame.origin;
  } else {
    return;
  }
  glm::vec3 dir = target - app.camera.position;
  if (glm::length(dir) < 0.01f) dir = app.camera.Forward();
  dir = glm::normalize(dir);
  float back = std::clamp(size * 2.0f, 3.0f, 25.0f);
  if (const auto sdf = mesher_.LastSdf()) {
    float t = 0.0f;
    if (sdf->Raycast(target, -dir, back, t)) back = std::max(t - 0.4f, 1.0f);
  }
  app.camera.position = target - dir * back;
  app.camera.pitchDeg = glm::degrees(std::asin(std::clamp(dir.y, -1.0f, 1.0f)));
  app.camera.yawDeg = glm::degrees(std::atan2(-dir.x, -dir.z));
}

}  // namespace cave
