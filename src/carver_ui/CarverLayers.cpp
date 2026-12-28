#include "CarverEditor.h"

#include <live/EditorUi.h>
#include <live/LevelCommands.h>
#include <imgui.h>

namespace cave {
using namespace carver;
namespace {
// Keep the original phase boundaries. A surface path needs the terrain
// envelope first, and an attached floor is part of its host's room pass.
enum class Phase { Land, Path, Room, Brush, Smooth };

Phase Stage(const Shape& s)
{
  if (s.terrain.kind == TerrainKind::Landmass) return Phase::Land;
  if (s.terrain.kind == TerrainKind::SurfacePath) return Phase::Path;
  if (s.IsSmooth()) return Phase::Smooth;
  return s.JoinsRoom() ? Phase::Room : Phase::Brush;
}

const char* StrengthHelp(const Shape& s)
{
  if (s.IsSmooth()) return "Adjust the saved smoothing without changing its radius.";
  if (Stage(s) == Phase::Land) return "Raise the top from its base to its authored height.";
  if (Stage(s) == Phase::Path)
    return s.terrain.solidPath ? "Scale tread thickness below the surface." : "Blend the grade into the ground.";
  return s.pathPoints.empty() ? "Scale the brush around its origin. Handles keep their authored size."
                              : "Scale the tunnel cross section along its path.";
}
} // namespace

void CarverEditor::LayerPanel(App& app)
{
  ImGui::SetNextWindowSize(ImVec2(390, 450), ImGuiCond_FirstUseEver);
  if (!ui::BeginPanel("Terrain Layers", &showLayers_)) {
    ImGui::End();
    return;
  }
  auto& stack = layout_.shapes;
  if (stack.empty()) ImGui::TextWrapped("Place a landmass, path or Carver brush to create a layer.");
  if (app.focusOwner == this && !multi_) {
    if (auto* shape = SelectedShape()) {
      ImGui::PushID(int(shape->id));
      ImGui::Text("%s  #%u", shape->name.c_str(), shape->id);
      ImGui::SliderFloat("Strength", &shape->layer.strength, 0.f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("%s", StrengthHelp(*shape));
      if (shape->terrain.kind == TerrainKind::SurfacePath && shape->terrain.relative && shape->layer.support) {
        const auto* support = layout_.FindShape(shape->layer.support);
        ImGui::TextWrapped("Follows %s  #%u%s", support ? support->name.c_str() : "missing landmass",
                           shape->layer.support, support && support->Active() ? "" : " (paused)");
      }
      const Phase stage = Stage(*shape);
      Shape *prev = nullptr, *next = nullptr;
      bool found = false;
      for (auto& candidate : stack) {
        if (Stage(candidate) != stage) continue;
        if (&candidate == shape) found = true;
        else if (!found) prev = &candidate;
        else { next = &candidate; break; }
      }
      const LevelKey key{LevelKind::Shape, shape->id};
      auto moveButton = [&](const char* label, Shape* target) {
        ImGui::BeginDisabled(!target || !target->Editable() || stage == Phase::Room);
        const bool clicked = ImGui::Button(label);
        ImGui::EndDisabled();
        ImGui::SameLine();
        return clicked ? target : nullptr;
      };
      auto* up = moveButton("Move up", prev);
      auto* down = moveButton("Move down", next);
      const bool duplicate = ImGui::Button("Duplicate");
      if (stage == Phase::Brush && !layout_.orderedShapes)
        ImGui::TextWrapped("Moving a brush switches this level to Outliner order. Overlaps may change.");
      if (stage == Phase::Room) ImGui::TextWrapped("Attached floors follow their room.");
      if (stage == Phase::Smooth) ImGui::TextWrapped("Smooth strokes run after the other brushes. Move them here to change their order.");
      if (auto* target = up ? up : down) {
        if (stage == Phase::Brush)
          LevelCommands{app.scene, layout_}.Reorder({key, {LevelKind::Shape, target->id}, down != nullptr, {}});
        else
          std::swap(*shape, *target);
      } else if (duplicate) {
        LevelSelection selection;
        selection.Pick(key);
        if (LevelCommands{app.scene, layout_}.Duplicate(selection)) {
          SelectShape(selection.Primary().id);
          RefreshShapes();
        } else status_ = "Cannot duplicate this layer within the level limits.";
      }
      ImGui::PopID();
    }
  }
  // A checkbox always refers to its own layer. Hidden and muted layers
  // stay in this table so they can be restored without an Outliner pick.
  if (!stack.empty() && ImGui::BeginTable("layers", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
    const float side = ImGui::GetFrameHeight() * 2.3f;
    ImGui::TableSetupColumn("Layer", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed, side);
    ImGui::TableSetupColumn("Show", ImGuiTableColumnFlags_WidthFixed, side);
    ImGui::TableSetupColumn("Lock", ImGuiTableColumnFlags_WidthFixed, side);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
    const char* names[] = {"Landmasses", "Surface paths", "Attached floors", "Brushes", "Smooth strokes"};
    for (const auto phase : {Phase::Land, Phase::Path, Phase::Room, Phase::Brush, Phase::Smooth}) {
      bool first = true;
      for (auto& s : stack) {
        if (Stage(s) != phase) continue;
        if (first) {
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::TextDisabled("%s", names[int(phase)]);
          first = false;
        }
        ImGui::PushID(int(s.id));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(!s.Editable());
        const bool selected = shape_ == s.id && app.focusOwner == this;
        if (ImGui::Selectable(s.name.c_str(), selected)) {
          ClearPoint();
          SelectShape(s.id);
          app.focusOwner = this;
        }
        ImGui::SetItemTooltip("%s  #%u", s.name.c_str(), s.id);
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(s.layer.locked);
        ImGui::Checkbox("##enabled", &s.layer.enabled);
        ImGui::SetItemTooltip("Include this layer in the terrain. Muted layers keep their handles.");
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        ImGui::Checkbox("##visible", &s.layer.visible);
        ImGui::SetItemTooltip("Show editing guides and allow selection. The terrain stays in place.");
        ImGui::TableNextColumn();
        ImGui::Checkbox("##locked", &s.layer.locked);
        ImGui::SetItemTooltip("Protect this layer from edits and selection.");
        if (!s.Editable() && shape_ == s.id) {
          ClearPoint();
          pointGesture_ = {};
          face_ = {};
          SelectShape(0);
        }
        ImGui::PopID();
      }
    }
    ImGui::EndTable();
  }
  ImGui::End();
}
} // namespace cave
