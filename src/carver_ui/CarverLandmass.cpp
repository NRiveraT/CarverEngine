#include "CarverEditor.h"

#include <carver/LandmassResize.h>
#include <live/LiveEditor.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace cave {
namespace {

// A corner moves in the original XZ plane. The clickable square is offset
// from the outline vertex, so preserve where within the grip the drag began.
std::optional<glm::vec3> PlaneHit(const App& app, glm::vec3 at, glm::vec3 normal)
{
  glm::vec3 eye, ray;
  app.CursorRay(eye, ray);
  const float cosine = glm::dot(ray, normal);
  if (std::abs(cosine) < .05f) return {};
  const float distance = glm::dot(at - eye, normal) / cosine;
  if (!(distance > 0 && distance < app.camera.farZ)) return {};
  return eye + ray * distance;
}

glm::vec3 Anchor(const carver::Shape& s, const carver::LandmassFootprint& box,
                 const glm::mat3& rotation, glm::ivec3 side)
{
  const auto onTop = box.center + .5f * box.size * glm::vec3(side.x, 0, side.z);
  auto world = s.pos + rotation * onTop;
  if (side.y < 0) world.y = s.pos.y - box.size.y;
  if (side.y > 0) world.y = s.pos.y;
  return world;
}

struct Grip {
  glm::ivec3 side;
  const char* label;
  int Axis() const { return side.y ? 1 : side.x ? 0 : 2; }
  bool Corner() const { return side.x && side.z; }
  ImU32 Color() const {
    if (Corner()) return IM_COL32(95,237,211,255);
    if (side.y) return IM_COL32(145,230,119,255);
    return side.x ? IM_COL32(255,126,110,255) : IM_COL32(113,187,255,255);
  }
};
constexpr Grip grips[] = {
  {{-1,0,0}, "Width X"}, {{1,0,0}, "Width X"},
  {{0,0,-1}, "Length Z"}, {{0,0,1}, "Length Z"},
  {{-1,0,-1}, "Resize X and Z"}, {{1,0,-1}, "Resize X and Z"},
  {{1,0,1}, "Resize X and Z"}, {{-1,0,1}, "Resize X and Z"},
  {{0,1,0}, "Raise or lower top"}, {{0,-1,0}, "Depth below origin"}
};
constexpr ImU32 dark = IM_COL32(10,16,20,240);
ImVec2 Screen(glm::vec2 p) { return {p.x, p.y}; }

} // namespace

void CarverEditor::LandmassFaces(App& app, carver::Shape& s)
{
  using namespace carver;
  auto& drag = face_;
  if (drag.shape != s.id || !drag.land) drag = {};
  const auto& io = ImGui::GetIO();
  const auto rotation = RotationFromEulerDeg(s.rotationDeg);
  const char* issue = nullptr;
  if (drag.land) {
    app.clickConsumed = true;
    const auto& before = *drag.land;
    const auto side = drag.sides;
    const bool corner = side.x && side.z;
    const auto original = MeasureLandmass(before);
    const auto start = Anchor(before, original, rotation, side);
    auto target = start;
    bool valid = true;
    if (corner) {
      const auto hit = PlaneHit(app, start, rotation[1]);
      if (hit) target += *hit - drag.grip;
      else valid = false; // keep the last good size when the ray goes parallel
    } else {
      target += drag.mouse.dir * drag.mouse.Travel(app);
    }
    if (valid) {
      const bool snapped = precisionEditor_ && precisionEditor_->PrecisionSnap(app, target,
                            corner ? glm::vec3(0) : drag.mouse.dir);
      auto delta = side.y ? target - start : glm::transpose(rotation) * (target - start);
      if (!snapped && app.view.snapMove > 0 && app.view.snap != io.KeyCtrl)
        delta = glm::round(delta / app.view.snapMove) * app.view.snapMove;
      auto size = original.size + glm::vec3(side) * delta * (drag.mirror ? 2.f : 1.f);
      size.y = std::clamp(size.y, TerrainField::minDepth, TerrainField::maxDepth);
      // Recompute from mouse-down, even after hitting a constraint or
      // returning to the start. No cumulative scaling of points or strokes.
      auto next = before;
      issue = ResizeLandmass(next, size, drag.mirror ? glm::ivec3(0) : side);
      if (!issue) s = std::move(next);
    } else issue = "View the outline from above or below to resize both axes.";
    if (!ImGui::IsMouseDown(0)) drag = {};
  }

  const auto box = MeasureLandmass(s);
  if (!(box.size.x > 0 && box.size.z > 0)) return;
  const auto vp = app.viewRect;
  const glm::vec2 fb(io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
  const auto mouse = app.input.mousePixels / fb;
  auto* draw = ImGui::GetBackgroundDrawList();
  draw->PushClipRect({vp.x / fb.x, vp.y / fb.y}, {(vp.x + vp.z) / fb.x, (vp.y + vp.w) / fb.y}, true);
  auto project = [&](glm::vec3 world, glm::vec2& p) {
    if (!app.WorldToPixels(world,p)) return false;
    p /= fb;
    return true;
  };
  const auto center = s.pos + rotation * box.center;
  glm::vec2 middle;
  const bool centered = project(center, middle);
  const float unit = ImGui::GetFontSize();
  // The four bounds corners can be well outside an irregular outline. Show
  // the measured rectangle separately from the gold, editable control loop.
  const auto x = rotation[0] * (.5f * box.size.x), z = rotation[2] * (.5f * box.size.z);
  auto edge = [&](glm::vec3 a, glm::vec3 b) {
    glm::vec2 p, q;
    if (!project(a, p) || !project(b, q)) return;
    draw->AddLine(Screen(p), Screen(q), IM_COL32(6,18,20,100), 2.5f);
    draw->AddLine(Screen(p), Screen(q), IM_COL32(137,247,224,185), 1.2f);
  };
  for (float sign : {-1.f, 1.f}) {
    edge(center + sign*x - z, center + sign*x + z);
    edge(center + sign*z - x, center + sign*z + x);
  }
  const bool interactive = !io.WantCaptureMouse && app.CursorInView() && !app.clickConsumed && !io.KeyCtrl;
  float best = unit * .73f;
  const Grip* hover = nullptr;
  for (const auto& grip : grips) {
    const auto side = grip.side;
    const auto at = Anchor(s, box, rotation, side);
    glm::vec2 pixel;
    if (!project(at, pixel)) continue;
    auto dir = centered ? pixel - middle : glm::vec2(side.x, side.z);
    if (side.y) {
      // Give the two handles separate screen positions even in plan view.
      dir = {0, -side.y};
      if (side.y < 0 && centered && glm::distance(pixel,middle) > unit)
        draw->AddLine(Screen(middle), Screen(pixel), IM_COL32(145,230,119,150), 1.4f);
    }
    const auto outward = dir / std::max(glm::length(dir), .01f);
    const auto handle = pixel + outward * unit * (grip.Corner() ? 1.45f : 1.15f);
    const float distance = glm::distance(handle, mouse);
    const bool hot = drag.land ? side == drag.sides : interactive && distance < best;
    if (hot && !drag.land) { hover = &grip; best = distance; }
    const auto color = hot ? IM_COL32_WHITE : grip.Color();
    const float r = unit * (hot ? .48f : .37f);
    draw->AddLine(Screen(pixel), Screen(handle), dark, 3.f);
    draw->AddLine(Screen(pixel), Screen(handle), color, 1.5f);
    if (grip.Corner()) {
      draw->AddRectFilled(Screen(handle-r-1.5f), Screen(handle+r+1.5f), dark, 2);
      draw->AddRectFilled(Screen(handle-r), Screen(handle+r), color, 1);
      draw->AddRectFilled(Screen(handle-r*.42f), Screen(handle+r*.42f), dark);
    } else if (side.y) {
      const glm::vec2 half(r,0), tip(0,-side.y*r);
      draw->AddTriangleFilled(Screen(handle+1.6f*tip),Screen(handle-tip-half*1.4f),Screen(handle-tip+half*1.4f),dark);
      draw->AddTriangleFilled(Screen(handle+1.15f*tip),Screen(handle-tip*.72f-half),Screen(handle-tip*.72f+half),color);
    } else {
      draw->AddCircleFilled(Screen(handle), r+1.5f, dark);
      draw->AddCircleFilled(Screen(handle), r, color);
    }
  }
  draw->PopClipRect();
  if (hover && ImGui::IsMouseClicked(0)) {
    const auto at = Anchor(s, box, rotation, hover->side);
    if (hover->Corner()) {
      const auto hit = PlaneHit(app, at, rotation[1]);
      if (!hit) {
        app.clickConsumed = true;
        ImGui::SetTooltip("View the outline from above or below to resize both axes.");
        return;
      }
      drag.grip = *hit;
    } else {
      const int axis = hover->Axis();
      const auto dir = axis == 1 ? glm::vec3(0,1,0) : rotation[axis];
      drag.mouse.Begin(app, at, dir * float(hover->side[axis]));
    }
    drag.shape = s.id;
    drag.axis = hover->Axis();
    drag.sides = hover->side;
    drag.mirror = !hover->side.y && io.KeyAlt;
    drag.land = std::make_unique<Shape>(s);
    app.clickConsumed = true;
  }
  if (drag.land) {
    if (issue) ImGui::SetTooltip("%s", issue);
    else if (drag.sides.y)
      ImGui::SetTooltip("Depth  %.3f m\nTop Y  %.3f m    Base Y  %.3f m", box.size.y, s.pos.y, s.pos.y-box.size.y);
    else ImGui::SetTooltip("X  %.3f m    Z  %.3f m\n%s", box.size.x, box.size.z,
                           drag.mirror ? "Center fixed" : "Opposite side fixed");
  } else if (hover)
    ImGui::SetTooltip("%s\n%s", hover->label, hover->side.y ? (hover->side.y > 0 ? "Base fixed" : "Top fixed")
                                                          : "Alt-drag to resize about the center");
}

} // namespace cave
