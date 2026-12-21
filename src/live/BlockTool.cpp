#include "LiveEditor.h"
#include <engine/scene/BlockResize.h>
#include <engine/scene/Picking.h>
#include <algorithm>
#include <cmath>

namespace cave {
namespace {
float Snap(const App& app, float distance)
{
  const float step = app.view.snapMove;
  if (step <= 0 || app.view.snap == ImGui::GetIO().KeyCtrl) return distance;
  return std::round(distance / step) * step;
}

ImVec2 Screen(glm::vec2 pixel)
{
  const auto scale = ImGui::GetIO().DisplayFramebufferScale;
  return {pixel.x / scale.x, pixel.y / scale.y};
}

void Outline(App& app, glm::vec3 center, glm::vec3 size, glm::mat3 axes, ImU32 color)
{
  glm::vec2 points[8];
  bool valid[8];
  for (int i = 0; i < 8; ++i) {
    auto p = center;
    for (int axis = 0; axis < 3; ++axis)
      p += axes[axis] * size[axis] * ((i & (1 << axis)) ? .5f : -.5f);
    valid[i] = app.WorldToPixels(p, points[i]);
    for (int bit : {1, 2, 4})
      if ((i & bit) && valid[i] && valid[i ^ bit])
        ImGui::GetForegroundDrawList()->AddLine(Screen(points[i]), Screen(points[i ^ bit]), color, 1.5f);
  }
}
}  // namespace

// A click keeps unit dimensions. Dragging in the view sizes the footprint.
bool LiveEditor::DragFootprint(App& app, glm::vec3& point, glm::vec3& size, bool begin)
{
  if (begin) {
    footprint_ = footprintEnd_ = point;
    layingFootprint_ = true;
  }
  app.clickConsumed = true;
  glm::vec3 origin, direction;
  app.CursorRay(origin, direction);
  const auto mouse = ImGui::GetMouseDragDelta(0);
  if (std::abs(direction.y) > .001f && (mouse.x != 0 || mouse.y != 0)) {
    const float t = (footprint_.y - origin.y) / direction.y;
    if (t > 0 && t < 500) footprintEnd_ = origin + direction * t;
  }
  const auto delta = footprintEnd_ - footprint_;
  if (glm::length(delta) > .05f) {
    const glm::vec3 span{Snap(app, delta.x), 0, Snap(app, delta.z)};
    size = glm::max(glm::abs(span), glm::vec3(.1f, 1, .1f));
    point = footprint_ + span * .5f;
  } else point = footprint_;
  layingFootprint_ = ImGui::IsMouseDown(0);
  return !layingFootprint_;
}

void LiveEditor::BlockTool(App& app)
{
  if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    drag_ = {};
    layingFootprint_ = false;

    return;
  }

  auto* object = SelectedObject(app);
  if (!object || app.focusOwner != this) {
    drag_ = {};
    return;
  }
  if (handleObjectId_ != object->id) {
    handleObjectId_ = object->id;

    drag_ = {};
  }
  const auto& tr = object->transform;
  if (glm::any(glm::lessThanEqual(tr.scale, glm::vec3(0)))) return;
  const auto axes = RotationMatrix(tr.rotationDeg);
  const glm::vec2 mouse = app.input.mousePixels;
  if (drag_.axis >= 0) {
    app.clickConsumed = true;
    const auto axis = drag_.pixelsPerMeter;
    const float travel = glm::dot(mouse - drag_.start, axis) / glm::dot(axis, axis);
    ResizeBlock(*object, drag_.axis, drag_.sign, drag_.mirrored,
                drag_.center, drag_.size, Snap(app, travel));
    if (!ImGui::IsMouseDown(0)) drag_ = {};
  }

  const auto center = tr.position;
  auto size = tr.scale;
  const bool plane = object->shape == PrimitiveShape::Plane;
  if (plane) size.y *= object->brushType == BrushType::Standalone ? 0.f : kPlaneThickness;
  const auto color = object->brushType == BrushType::Subtractive ?
      IM_COL32(255, 102, 90, 255) : IM_COL32(255, 191, 60, 255);
  Outline(app, center, size, axes, color);
  auto* list = ImGui::GetForegroundDrawList();
  for (int axis = 0; axis < 3; ++axis) {
    if (plane && axis == 1) continue;
    for (float sign : {-1.f, 1.f}) {
      const auto normal = axes[axis] * sign;
      const auto face = center + normal * (size[axis] * .5f);
      glm::vec2 pixel, tip;
      if (!app.WorldToPixels(face, pixel) || !app.WorldToPixels(face + normal * .1f, tip)) continue;
      auto projected = (tip - pixel) * 10.f;
      if (glm::length(projected) < 10.f) projected = {0, -80};
      const bool hover = app.CursorInView() && !ImGui::GetIO().WantCaptureMouse && glm::distance(pixel, mouse) < 10;
      list->AddCircleFilled(Screen(pixel), hover ? 8.f : 6.f, hover ? IM_COL32_WHITE : color);
      list->AddCircle(Screen(pixel), hover ? 8.f : 6.f, IM_COL32_BLACK);
      if (ImGui::GetIO().KeyCtrl || !hover || drag_.axis >= 0 || !ImGui::IsMouseClicked(0)) continue;
      drag_ = {axis, sign, ImGui::GetIO().KeyAlt, mouse, projected,
               center, tr.scale};
      app.clickConsumed = true;
    }
  }
}
}  // namespace cave
