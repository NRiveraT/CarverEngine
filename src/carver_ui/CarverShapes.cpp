// Carver: free shapes and the exterior terrain. The panel section (presets,
// the shape's settings and its primitive list), the 3D overlay (a wireframe
// per primitive), picking, placement by clicking the cave, gizmos for a shape
// and for one of its primitives, and the preview light down each opening.
#include "CarverEditor.h"

#include <live/Icons.h>

#include <live/EditorUi.h>

#include <carver/Exterior.h>
#include <carver/Sdf.h>
#include <carver/Shapes.h>
#include <carver/Surface.h>
#include <live/Inspector.h>

#include <glm/gtc/matrix_transform.hpp>
#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace cave {

using namespace carver;

namespace {

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

glm::mat4 FrameMatrix(const ShapeFrame& f)
{
  glm::mat4 m(f.rot);
  m[3] = glm::vec4(f.origin, 1.0f);
  return m;
}

// The primitive's frame in world space.
ShapeFrame PrimitiveWorld(const ShapeFrame& shape, const Primitive& p)
{
  ShapeFrame f;
  f.origin = shape.ToWorld(p.pos);
  f.rot = shape.rot * RotationFromEulerDeg(p.rotationDeg);
  return f;
}

// The scale gizmo works on three numbers; map each kind's size to what its
// axes mean (a sphere's radius on all three, a cylinder's radius on x and z).
glm::vec3 GizmoSize(const Primitive& p)
{
  const glm::vec3 s = p.size;
  switch (p.kind) {
  case PrimitiveKind::Sphere: return glm::vec3(s.x);
  case PrimitiveKind::Capsule:
  case PrimitiveKind::Cylinder: return {s.x, s.y, s.x};
  case PrimitiveKind::Torus: return {s.x, s.y, s.x};
  default: return s;
  }
}

void SetFromGizmoSize(Primitive& p, const glm::vec3& before, const glm::vec3& g)
{
  const glm::vec3 changed = glm::abs(g - before);
  // The component the gizmo moved (uniform scaling moves all three).
  const int axis = changed.x >= changed.y && changed.x >= changed.z ? 0 : changed.y >= changed.z ? 1 : 2;
  const float v = std::max(g[axis], 0.05f);
  switch (p.kind) {
  case PrimitiveKind::Sphere: p.size.x = v; break;
  case PrimitiveKind::Capsule:
  case PrimitiveKind::Cylinder:
  case PrimitiveKind::Torus:
    if (axis == 1) p.size.y = v;
    else p.size.x = v;
    break;
  default: p.size = glm::max(g, glm::vec3(0.05f)); break;
  }
}

// Wireframe of a primitive in its own frame (the matrix is pushed).
void DrawPrimitive(const Primitive& p)
{
  const glm::vec3 s = glm::max(p.size, glm::vec3(0.05f));
  const Im3d::Vec3 o(0.0f), up(0.0f, 1.0f, 0.0f);
  switch (p.kind) {
  case PrimitiveKind::Sphere: Im3d::DrawSphere(o, s.x, 24); break;
  case PrimitiveKind::Box: Im3d::DrawAlignedBox(I3(-s), I3(s)); break;
  case PrimitiveKind::Capsule: Im3d::DrawCapsule(Im3d::Vec3(0, -s.y, 0), Im3d::Vec3(0, s.y, 0), s.x, 24); break;
  case PrimitiveKind::Cylinder: Im3d::DrawCylinder(Im3d::Vec3(0, -s.y, 0), Im3d::Vec3(0, s.y, 0), s.x, 24); break;
  case PrimitiveKind::Cone:
    Im3d::DrawCone2(Im3d::Vec3(0, -s.y, 0), Im3d::Vec3(0, s.y, 0), std::max(p.size.x, 0.0f), std::max(p.size.z, 0.0f), 24);
    break;
  case PrimitiveKind::Ellipsoid: {
    const glm::mat4 m = glm::scale(glm::mat4(1.0f), s);
    Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&m));
    Im3d::DrawSphere(o, 1.0f, 24);
    Im3d::PopMatrix();
    break;
  }
  case PrimitiveKind::Torus:
    Im3d::DrawCircle(o, up, s.x + s.y, 32);
    Im3d::DrawCircle(o, up, std::max(s.x - s.y, 0.0f), 32);
    Im3d::DrawCircle(Im3d::Vec3(0, s.y, 0), up, s.x, 32);
    Im3d::DrawCircle(Im3d::Vec3(0, -s.y, 0), up, s.x, 32);
    Im3d::DrawCircle(Im3d::Vec3(s.x, 0, 0), Im3d::Vec3(0, 0, 1), s.y, 16);
    Im3d::DrawCircle(Im3d::Vec3(-s.x, 0, 0), Im3d::Vec3(0, 0, 1), s.y, 16);
    Im3d::DrawCircle(Im3d::Vec3(0, 0, s.x), Im3d::Vec3(1, 0, 0), s.y, 16);
    Im3d::DrawCircle(Im3d::Vec3(0, 0, -s.x), Im3d::Vec3(1, 0, 0), s.y, 16);
    break;
  }
}

const char* KindName(PrimitiveKind k) { return boost::describe::enum_to_string(k, "?"); }

// What each size component means, per kind (null: unused).
void SizeLabels(PrimitiveKind k, const char* out[3])
{
  out[0] = out[1] = out[2] = nullptr;
  switch (k) {
  case PrimitiveKind::Sphere: out[0] = "radius"; break;
  case PrimitiveKind::Box: out[0] = "half width (x)", out[1] = "half height (y)", out[2] = "half depth (z)"; break;
  case PrimitiveKind::Capsule: out[0] = "radius", out[1] = "half length (y)"; break;
  case PrimitiveKind::Cylinder: out[0] = "radius", out[1] = "half height (y)"; break;
  case PrimitiveKind::Cone: out[0] = "bottom radius", out[1] = "half height (y)", out[2] = "top radius"; break;
  case PrimitiveKind::Ellipsoid: out[0] = "radius x", out[1] = "radius y", out[2] = "radius z"; break;
  case PrimitiveKind::Torus: out[0] = "ring radius", out[1] = "tube radius"; break;
  }
}

constexpr ShapePreset kPresets[] = {
    ShapePreset::Box, ShapePreset::Sphere, ShapePreset::Cylinder, ShapePreset::Capsule,
    ShapePreset::Cone, ShapePreset::Ellipsoid, ShapePreset::Torus, ShapePreset::Path,
    ShapePreset::Skylight, ShapePreset::Alcove, ShapePreset::Room, ShapePreset::Shaft,
    ShapePreset::Pillar, ShapePreset::Boulder, ShapePreset::Arch, ShapePreset::Empty};

// Presets that sit on a wall or ceiling; the rest stand on the floor.
bool Attaches(ShapePreset p) { return p == ShapePreset::Skylight || p == ShapePreset::Alcove || p >= ShapePreset::Box; }

}  // namespace

Shape* CarverEditor::SelectedShape() { return layout_.FindShape(shape_); }

void CarverEditor::SelectShape(uint32_t id)
{
  if (id != shape_) pathPoint_ = primitive_ = -1;
  shape_ = id;
  if (id == 0) return;
  chamber_ = passage_ = 0;
  footprintPoint_ = passagePoint_ = passageEnd_ = -1;
  wallPath_ = wallPoint_ = passageWall_ = passageWallPoint_ = -1;
  passageSize_ = 0;
}

// Once a frame, before anything reads shapeView_: shapes whose chamber or
// passage is gone become free shapes where they were; then every shape's
// frame (from the layout as it is now, so handles never lag) and whether it
// opens to the outside (from the last finished build).
void CarverEditor::RefreshShapes()
{
  for (Shape& s : layout_.shapes) {
    const bool gone = (s.attach.kind == AttachKind::Chamber && !layout_.FindChamber(s.attach.id)) ||
                      (s.attach.kind == AttachKind::Passage && !layout_.FindPassage(s.attach.id));
    if (!gone) continue;
    auto it = shapeView_.find(s.id);
    s.attach = {};
    if (it != shapeView_.end() && it->second.valid) SetShapeWorldFrame(s, ShapeFrame{}, it->second.frame);
  }
  // Unchanged layout and build: the views from last time still hold (the
  // surface frames cost a wall profile build each).
  const auto sdf = mesher_.LastSdf();
  if (layoutRevision_ != shapeViewRevision_ || sdf != shapeSdf_ || shapeView_.size() != layout_.shapes.size()) {
    shapeViewRevision_ = layoutRevision_;
    shapeSdf_ = sdf;
    shapeView_.clear();
    for (const Shape& s : layout_.shapes) {
      ShapeView& v = shapeView_[s.id];
      v.valid = ShapeAttachFrame(layout_, s, v.attach);
      if (!v.valid) continue;
      v.frame.origin = v.attach.ToWorld(s.pos);
      v.frame.rot = v.attach.rot * RotationFromEulerDeg(s.rotationDeg);
      CaveSdf::ShapeInfo info;
      if (!shapeSdf_ || !shapeSdf_->FindShape(s.id, info) || !info.opens) continue;
      v.opens = true;
      v.exit = info.exit;
    }
  }
  Shape* s = SelectedShape();
  if (!s) {
    shape_ = 0;
    primitive_ = -1;
  } else if (primitive_ >= static_cast<int>(s->primitives.size())) {
    primitive_ = -1;
  }
}

void CarverEditor::AddShape(App& app, Shape s)
{
  s.id = layout_.NewId();
  s.name += " " + std::to_string(s.id);
  layout_.shapes.push_back(s);
  SelectShape(s.id);
  pathPoint_ = -1;
  if (s.primitives.size() == 1 && !s.floorCut) primitive_ = 0;
  app.focusOwner = this;
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------
// World Settings: the ground over the cave.
void CarverEditor::ShellSection(RockShell& shell)
{
  ImGui::PushID("shell");
  inspect::Inspect("rock mode", shell.mode);
  if (shell.Exposed()) {
    auto distance = [](const char* label, float& value, float minimum, float maximum) {
      ImGui::DragFloat(ui::Label(label), &value, .05f, minimum, maximum, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
    };
    distance("wall thickness", shell.wall, .5f, 30);
    distance("ceiling thickness", shell.ceiling, .5f, 30);
    distance("floor thickness", shell.floor, .5f, 30);
    distance("variation", shell.variation, 0, 5);
    distance("rock blend", shell.blend, 0, 5);
    ImGui::TextWrapped("Finite rock. Carve through it with Shapes. Nearby buried terrain can cover this shell.");
  } else ImGui::TextDisabled("Buried under the terrain. Exposed adds a finite shell.");
  ImGui::PopID();
}

void CarverEditor::ExteriorSettings()
{
  ImGui::PushID("exterior");
  ImGui::TextDisabled("Ground over the cave, generated only around openings.");
  inspect::Members(layout_.exterior);
  layout_.exterior.rockThickness = std::max(layout_.exterior.rockThickness, 0.5f);
  layout_.exterior.meshRadius = std::max(layout_.exterior.meshRadius, 2.0f);
  layout_.exterior.noiseAmp = std::max(layout_.exterior.noiseAmp, 0.0f);
  ImGui::TextDisabled("Sky light through openings: World Settings > Ambient & Sky Light.");
  ImGui::PopID();
}

// The shape presets in the Place list (ids "cave.shape.<slug>").
namespace {
constexpr const char* kPresetSlug[] = {"skylight", "alcove", "room", "shaft", "pillar", "boulder", "arch", "empty", "box", "sphere", "cylinder", "capsule", "cone", "ellipsoid", "torus", "path"};
}

void CarverEditor::ShapePlaceItems(std::vector<PlaceItem>& items)
{
  for (ShapePreset preset : kPresets) {
    const int i = static_cast<int>(preset);
    constexpr int icons[] = {ui::kPicBox, ui::kPicSphere, ui::kPicCylinder, ui::kPicCapsule,
                             ui::kPicCone, ui::kPicEllipsoid, ui::kPicTorus, ui::kPicPath};
    const int icon = preset < ShapePreset::Box ? ui::kPicSkylight + i : icons[i - int(ShapePreset::Box)];
    items.push_back({std::string("cave.shape.") + kPresetSlug[i], "Shapes", ShapePresetName(preset), icon,
                     Attaches(preset) ? "Click a chamber's or passage's wall or ceiling: it stays on it."
                                      : "Click the cave: it stands on the floor below the click."});
  }
}

bool CarverEditor::ShapePresetFromId(const std::string& id, ShapePreset& out)
{
  for (ShapePreset preset : kPresets)
    if (id == std::string("cave.shape.") + kPresetSlug[static_cast<int>(preset)]) {
      out = preset;
      return true;
    }
  return false;
}

// Details of the selected shape.
void CarverEditor::ShapeSection(App& app)
{
  Shape* s = SelectedShape();
  if (!s) return;
  ImGui::PushID("shapes");
  const ShapeView& view = shapeView_[s->id];
  ImGui::SeparatorText((std::string(ICON_LC_SHAPES "  ") + s->name).c_str());
  if (scrollToShape_) {
    ImGui::SetScrollHereY(0.0f);
    scrollToShape_ = false;
  }
  ImGui::PushID(static_cast<int>(s->id));
  inspect::Inspect("name", s->name);
  int mode = static_cast<int>(s->mode);
  ImGui::RadioButton("Carve", &mode, 0);
  ImGui::SameLine();
  ImGui::RadioButton("Fill", &mode, 1);
  s->mode = static_cast<ShapeMode>(mode);
  ImGui::SetItemTooltip("Carve: open space. Fill: rock, wherever it is.");
  if (s->mode == ShapeMode::Carve) {
    ImGui::Checkbox(ui::Label("floor at its y = 0"), &s->floorCut);
    inspect::Reset(s->floorCut, inspect::Defaults<Shape>().floorCut);
    ImGui::SetItemTooltip("On: cut at its own y = 0 like chambers and passages (a sphere is a dome), and its floor\n"
                          "joins theirs. Off: it cuts through floors too (shafts, skylights, holes in the floor).");
  }
  ImGui::DragFloat(ui::Label("blend (m)"), &s->blend, 0.02f, 0.0f, 5.0f);
  inspect::Reset(s->blend, inspect::Defaults<Shape>().blend);
  s->blend = std::max(s->blend, 0.0f);

  Attach& a = s->attach;
  if (a.kind == AttachKind::Chamber) {
    const Chamber* c = layout_.FindChamber(a.id);
    ImGui::Text("On chamber %s", c ? c->name.c_str() : "?");
    float angle = a.s * 360.0f;
    if (ImGui::DragFloat(ui::Label("position on wall (deg)"), &angle, 0.5f)) a.s = std::fmod(std::fmod(angle, 360.0f) + 360.0f, 360.0f) / 360.0f;
    if (c && a.height >= c->height) {
      ImGui::TextDisabled("At the top of the dome");
      ImGui::SameLine();
      if (ImGui::SmallButton("Onto the wall")) a.height = 0.5f * c->height;
    } else {
      ImGui::DragFloat(ui::Label("height on wall (m)"), &a.height, 0.05f, 0.0f, c ? c->height : 100.0f);
      if (c) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Top")) a.height = 1000.0f;
      }
    }
  } else if (a.kind == AttachKind::Passage) {
    const Passage* p = layout_.FindPassage(a.id);
    ImGui::Text("On passage %s", p ? p->name.c_str() : "?");
    ImGui::DragFloat(ui::Label("distance along (m)"), &a.s, 0.1f, 0.0f, 10000.0f);
    ImGui::SliderFloat(ui::Label("around (deg)"), &s->aroundDeg, 0.0f, 180.0f, "%.0f");
    inspect::Reset(s->aroundDeg, inspect::Defaults<Shape>().aroundDeg);
    ImGui::SetItemTooltip("0 = right floor edge, 90 = ceiling, 180 = left floor edge");
  } else {
    ImGui::TextDisabled("Free (not attached to a chamber or passage)");
  }
  if (a.kind != AttachKind::None) {
    if (ImGui::Checkbox(ui::Label("y along the surface normal"), &s->alignToNormal) && view.valid) {
      ShapeFrame attach;
      if (ShapeAttachFrame(layout_, *s, attach)) SetShapeWorldFrame(*s, attach, view.frame);  // stays where it is
    }
    ImGui::SetItemTooltip("On: its y axis points out of the surface into the rock (skylights, shafts).\n"
                          "Off: y stays the chamber's or passage's up and z points into the rock (alcoves: level floor).");
    if (ImGui::SmallButton("Detach (keep it where it is)") && view.valid) {
      a = {};
      SetShapeWorldFrame(*s, ShapeFrame{}, view.frame);
    }
  }
  inspect::Inspect(a.kind == AttachKind::None ? "position" : "offset", s->pos);
  inspect::Inspect("rotation (deg)", s->rotationDeg, inspect::Defaults<Shape>().rotationDeg);

  if (!s->pathPoints.empty()) {
    ImGui::SeparatorText("Path");
    ImGui::DragFloat("Radius (m)", &s->pathRadius, .05f, .1f, 50, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("Closed loop", &s->closedPath);
    auto& points = s->pathPoints;
    if (ImGui::Button("Add point")) {
      const auto step = points.size() > 1 ? points.back() - points[points.size() - 2] : glm::vec3(0, 2, 0);
      points.push_back(points.back() + step);
      pathPoint_ = int(points.size()) - 1;
    }
    ImGui::SameLine();
    if (ImGui::Button("Whole path")) pathPoint_ = -1;
    ImGui::TextWrapped("Select a point and use W to move it in the viewport.");
    for (int i = 0; i < int(points.size()); ++i) {
      ImGui::PushID(i);
      const auto label = "Point " + std::to_string(i + 1);
      if (ImGui::Selectable(label.c_str(), pathPoint_ == i)) pathPoint_ = i;
      if (pathPoint_ == i) {
        inspect::Inspect("local position", points[i]);
        if (points.size() > 2 && ImGui::SmallButton("Remove point")) {
          points.erase(points.begin() + i);
          pathPoint_ = -1;
        }
      }
      ImGui::PopID();
    }
  } else {
  ImGui::SeparatorText("Primitives");
  ImGui::TextDisabled("Combined top to bottom; each with everything above it.");
  for (int i = 0; i < static_cast<int>(s->primitives.size()); ++i) {
    const Primitive& p = s->primitives[i];
    ImGui::PushID(i);
    const char* op = i == 0 ? "" : p.op == CombineOp::Union ? "+ " : p.op == CombineOp::Subtract ? "- " : "& ";
    const std::string label = std::string(op) + KindName(p.kind) + "##prim";
    if (ImGui::Selectable(label.c_str(), i == primitive_)) primitive_ = i == primitive_ ? -1 : i;
    ImGui::PopID();
  }
  if (ImGui::BeginCombo("##add", "Add primitive", ImGuiComboFlags_NoArrowButton)) {
    boost::mp11::mp_for_each<boost::describe::describe_enumerators<PrimitiveKind>>([&](auto D) {
      if (ImGui::Selectable(D.name)) {
        Primitive p;
        p.kind = D.value;
        p.size = D.value == PrimitiveKind::Box ? glm::vec3(1.0f) : glm::vec3(1.0f, 1.0f, 0.5f);
        if (D.value == PrimitiveKind::Torus) p.size = {2.0f, 0.5f, 0.0f};
        if (!s->primitives.empty()) p.pos = s->primitives.back().pos + glm::vec3(1.0f, 0.0f, 0.0f);
        s->primitives.push_back(p);
        primitive_ = static_cast<int>(s->primitives.size()) - 1;
      }
    });
    ImGui::EndCombo();
  }
  if (primitive_ >= 0 && primitive_ < static_cast<int>(s->primitives.size())) {
    const int i = primitive_;
    ImGui::SameLine();
    ImGui::BeginDisabled(i == 0);
    if (ImGui::ArrowButton("up", ImGuiDir_Up)) std::swap(s->primitives[i], s->primitives[i - 1]), --primitive_;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(i + 1 >= static_cast<int>(s->primitives.size()));
    if (ImGui::ArrowButton("down", ImGuiDir_Down)) std::swap(s->primitives[i], s->primitives[i + 1]), ++primitive_;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("Duplicate")) {
      Primitive copy = s->primitives[i];
      copy.pos += glm::vec3(0.5f, 0.0f, 0.0f);
      s->primitives.insert(s->primitives.begin() + i + 1, copy);
      ++primitive_;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Remove")) {
      s->primitives.erase(s->primitives.begin() + i);
      primitive_ = -1;
    }
  }
  if (primitive_ >= 0 && primitive_ < static_cast<int>(s->primitives.size())) {
    Primitive& p = s->primitives[primitive_];
    ImGui::PushID("prim");
    const Primitive& pd = inspect::Defaults<Primitive>();
    inspect::Inspect("kind", p.kind);
    if (primitive_ > 0) {
      inspect::Inspect("combine", p.op, pd.op);
      ImGui::DragFloat(ui::Label("smooth (m)"), &p.smooth, 0.02f, 0.0f, 10.0f);
      inspect::Reset(p.smooth, pd.smooth);
      p.smooth = std::max(p.smooth, 0.0f);
    }
    inspect::Inspect("position", p.pos);
    inspect::Inspect("rotation (deg)", p.rotationDeg, pd.rotationDeg);
    const char* labels[3];
    SizeLabels(p.kind, labels);
    for (int k = 0; k < 3; ++k)
      if (labels[k]) {
        ImGui::DragFloat(ui::Label(labels[k]), &p.size[k], 0.02f, 0.0f, 500.0f);
        p.size[k] = std::max(p.size[k], p.kind == PrimitiveKind::Cone && k != 1 ? 0.0f : 0.05f);
      }
    if (p.kind == PrimitiveKind::Box || p.kind == PrimitiveKind::Cylinder) {
      ImGui::DragFloat(ui::Label("edge rounding (m)"), &p.rounding, 0.01f, 0.0f, 10.0f);
      inspect::Reset(p.rounding, pd.rounding);
      p.rounding = std::max(p.rounding, 0.0f);
    }
    ImGui::PopID();
  } else {
    ImGui::TextDisabled("Select a primitive to edit it (or click its centre in the view).");
  }

  }
  ImGui::SeparatorText("Result");
  if (!view.valid) {
    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.3f, 1.0f), "Invalid: its surface point could not be found.");
  } else if (s->mode == ShapeMode::Carve) {
    if (!shapeSdf_ || (!shapeSdf_->Terrain() && !shapeSdf_->HasShells())) ImGui::TextDisabled("Exterior not built yet.");
    else if (view.opens) ImGui::Text("Opens to the outside at (%.1f, %.1f, %.1f)", view.exit.x, view.exit.y, view.exit.z);
    else ImGui::TextDisabled("Does not reach exterior air.");
  }
  if (ImGui::Button("Duplicate shape")) {
    Shape copy = *s;
    if (copy.attach.kind == AttachKind::Chamber) copy.attach.s = std::fmod(copy.attach.s + 0.05f, 1.0f);
    else if (copy.attach.kind == AttachKind::Passage) copy.attach.s += 2.0f;
    else copy.pos += glm::vec3(2.0f, 0.0f, 0.0f);
    copy.name = copy.name.substr(0, copy.name.find_last_of(' '));
    ImGui::PopID();
    ImGui::PopID();
    AddShape(app, copy);
    return;
  }
  ImGui::SameLine();
  if (ImGui::Button("Delete shape")) {
    const uint32_t id = s->id;
    std::erase_if(layout_.shapes, [&](const Shape& x) { return x.id == id; });
    shape_ = 0;
    primitive_ = -1;
  }
  ImGui::PopID();
  ImGui::PopID();
}

// Preview only (not saved, not exported): sky light coming in through each
// opening stands in for the sky the hemisphere ambient can't see through
// rock. A sky-coloured spot light where the opening meets the cave, pointing
// in, as bright as the opening is big (see RefreshShapes).
// ---------------------------------------------------------------------------
// Overlay, picking
// ---------------------------------------------------------------------------
void CarverEditor::ShapeOverlay(App& app)
{
  for (const Shape& s : layout_.shapes) {
    const ShapeView& v = shapeView_[s.id];
    if (!v.valid) continue;
    const bool selected = s.id == shape_;
    if (!selected && !app.view.show.shapes) continue;  // Show > Shapes off: only the selected shape
    const bool hovered = hover_.id == s.id && (hover_.pick == Pick::ShapeOrigin || hover_.pick == Pick::Surface);
    const float alpha = selected ? 1.0f : hovered ? 0.9f : 0.45f;
    if (!s.pathPoints.empty()) {
      Im3d::BeginPoints();
      for (int i = 0; i < int(s.pathPoints.size()); ++i)
        Im3d::Vertex(I3(v.frame.ToWorld(s.pathPoints[i])), Px(i == pathPoint_ ? 16.f : 10.f), Im3d::Color(1.f, .8f, .2f, alpha));
      Im3d::End();
    }
    const auto path = PathSegments(s);
    const auto& display = s.pathPoints.empty() ? s.primitives : path;
    for (int i = 0; i < int(display.size()); ++i) {
      const Primitive& p = display[i];
      const bool active = selected && i == primitive_;
      Im3d::Color c = p.op == CombineOp::Subtract    ? Im3d::Color(1.0f, 0.35f, 0.3f, alpha)
                      : p.op == CombineOp::Intersect ? Im3d::Color(1.0f, 0.9f, 0.3f, alpha)
                      : s.mode == ShapeMode::Fill    ? Im3d::Color(0.55f, 0.7f, 1.0f, alpha)
                                                     : Im3d::Color(0.45f, 1.0f, 0.45f, alpha);
      if (active) c = Im3d::Color(1.0f, 1.0f, 0.6f, 1.0f);
      const glm::mat4 m = FrameMatrix(PrimitiveWorld(v.frame, p));
      Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&m));
      Im3d::PushSize(Px(active ? 3.5f : selected || hovered ? 2.5f : 1.5f));
      Im3d::PushColor(c);
      DrawPrimitive(p);
      Im3d::PopColor();
      Im3d::PopSize();
      Im3d::PopMatrix();
      if (selected) {
        Im3d::BeginPoints();
        Im3d::Vertex(I3(v.frame.ToWorld(p.pos)), Px(active ? 14.0f : 10.0f), c);
        Im3d::End();
      }
    }
    // Its frame: origin point, and the floor (y = 0) when it has one.
    const Im3d::Color origin = selected ? Im3d::Color(1.0f, 0.75f, 0.2f, 1.0f) : Im3d::Color(0.9f, 0.9f, 0.9f, alpha);
    Im3d::BeginPoints();
    Im3d::Vertex(I3(v.frame.origin), Px(hovered || selected ? 16.0f : 12.0f), origin);
    Im3d::End();
    if (selected) {
      const glm::mat4 m = FrameMatrix(v.frame);
      Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&m));
      Im3d::PushSize(Px(2.0f));
      Im3d::BeginLines();
      Im3d::Vertex(Im3d::Vec3(0.0f), Im3d::Color(1, 0.3f, 0.3f, 1));
      Im3d::Vertex(Im3d::Vec3(1, 0, 0), Im3d::Color(1, 0.3f, 0.3f, 1));
      Im3d::Vertex(Im3d::Vec3(0.0f), Im3d::Color(0.3f, 1, 0.3f, 1));
      Im3d::Vertex(Im3d::Vec3(0, 1, 0), Im3d::Color(0.3f, 1, 0.3f, 1));
      Im3d::Vertex(Im3d::Vec3(0.0f), Im3d::Color(0.3f, 0.5f, 1, 1));
      Im3d::Vertex(Im3d::Vec3(0, 0, 1), Im3d::Color(0.3f, 0.5f, 1, 1));
      Im3d::End();
      if (s.mode == ShapeMode::Carve && s.floorCut) {
        Im3d::PushColor(Im3d::Color(1.0f, 0.75f, 0.2f, 0.6f));
        Im3d::DrawQuad(Im3d::Vec3(0.0f), Im3d::Vec3(0, 1, 0), Im3d::Vec2(2.0f, 2.0f));
        Im3d::PopColor();
      }
      Im3d::PopSize();
      Im3d::PopMatrix();
    }
    if (v.opens) {  // where it comes out
      Im3d::PushSize(Px(1.5f));
      Im3d::PushColor(Im3d::Color(0.4f, 0.9f, 1.0f, alpha));
      Im3d::DrawCircle(I3(v.exit), Im3d::Vec3(0, 1, 0), 1.0f, 24);
      Im3d::DrawLine(I3(v.frame.origin), I3(v.exit), Px(1.0f), Im3d::Color(0.4f, 0.9f, 1.0f, 0.5f * alpha));
      Im3d::PopColor();
      Im3d::PopSize();
    }
  }
}

// Point handles for PickAt: every shape's origin; the selected shape's primitive centres.
void CarverEditor::ShapePicks(const App& app, const std::function<void(const glm::vec3&, Pick, uint32_t, int)>& test) const
{
  for (const Shape& s : layout_.shapes) {
    auto it = shapeView_.find(s.id);
    if (it == shapeView_.end() || !it->second.valid) continue;
    if (s.id != shape_ && !app.view.show.shapes) continue;
    if (s.id == shape_)
      for (int i = 0; i < int(s.pathPoints.size()); ++i)
        test(it->second.frame.ToWorld(s.pathPoints[i]), Pick::PathPoint, s.id, i);
    test(it->second.frame.origin, Pick::ShapeOrigin, s.id, -1);
    if (s.id != shape_) continue;
    for (int i = 0; i < static_cast<int>(s.primitives.size()); ++i) test(it->second.frame.ToWorld(s.primitives[i].pos), Pick::ShapePrimitive, s.id, i);
  }
}

// A preset placed where the ray meets the cave: on the chamber or passage
// surface hit (wall presets), or on the floor below the hit (the rest); in
// front of the camera with no hit.
Shape CarverEditor::ShapeAtRay(const App& app, ShapePreset preset, const glm::vec3& ro, const glm::vec3& rd) const
{
  Shape s = MakeShapePreset(preset);
  const auto sdf = mesher_.LastSdf();
  float t = 0.0f;
  if (sdf && sdf->Raycast(ro, rd, 500.0f, t)) {
    const glm::vec3 hit = ro + rd * t;
    const uint32_t element = sdf->ElementAt(ro + rd * std::max(t - 0.15f, 0.0f));
    AttachKind kind = AttachKind::None;
    if (layout_.FindChamber(element)) kind = AttachKind::Chamber;
    else if (layout_.FindPassage(element)) kind = AttachKind::Passage;
    if (Attaches(preset) && kind != AttachKind::None) {
      s.attach = SurfaceAttach(layout_, kind, element, hit, s.aroundDeg);
      // Start a side exit just inside the cave. Sample the actual envelope:
      // an adjoining formation can be thicker than the selected wall.
      const auto& shell = kind == AttachKind::Chamber ? layout_.FindChamber(element)->shell
                                                      : layout_.FindPassage(element)->shell;
      ShapeFrame frame;
      if (shell.Exposed() && (preset == ShapePreset::Cylinder || preset == ShapePreset::Path) &&
          ShapeFrameOf(layout_, s, frame)) {
        for (float depth = .25f; depth <= 40.f; depth += .25f) {
          if (!sdf->ExteriorAir(frame.ToWorld({0, depth, 0}))) continue;
          if (preset == ShapePreset::Cylinder) {
            auto& tube = s.primitives.front();
            tube.pos.y = depth * .5f;
            tube.size.y = tube.pos.y + 1;
          } else {
            s.pathPoints[1].y = depth * .5f;
            s.pathPoints.back().y = depth + 1;
          }
          break;
        }
      }
    } else {
      if (preset >= ShapePreset::Box) {
        s.pos = hit;
        const auto up = glm::normalize(rd);
        const auto ref = std::abs(up.z) < .95f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
        const auto x = glm::normalize(glm::cross(up, ref));
        s.rotationDeg = EulerDegFromRotation(glm::mat3(x, up, glm::cross(x, up)));
        return s;
      }
      // Down to the floor below the click.
      float down = 0.0f;
      const glm::vec3 from = hit - rd * 0.3f;
      s.pos = sdf->Raycast(from, glm::vec3(0, -1, 0), 100.0f, down) ? from - glm::vec3(0, down, 0) : hit;
      if (Attaches(preset)) s.alignToNormal = true;
    }
  } else {
    s.pos = app.camera.position + app.camera.Forward() * 15.0f;
  }
  return s;
}

// The placement ghost: the shape's primitives where it would go.
void CarverEditor::DrawShapeGhost(const Shape& s) const
{
  ShapeFrame attach;
  if (!ShapeAttachFrame(layout_, s, attach)) return;
  ShapeFrame frame;
  frame.origin = attach.ToWorld(s.pos);
  frame.rot = attach.rot * RotationFromEulerDeg(s.rotationDeg);
  const auto path = PathSegments(s);
  for (const Primitive& p : (s.pathPoints.empty() ? s.primitives : path)) {
    const glm::mat4 m = FrameMatrix(PrimitiveWorld(frame, p));
    Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&m));
    Im3d::PushSize(Px(2.0f));
    Im3d::PushColor(p.op == CombineOp::Subtract ? Im3d::Color(1.0f, 0.45f, 0.35f, 0.9f) : Im3d::Color(1.0f, 0.85f, 0.3f, 0.9f));
    DrawPrimitive(p);
    Im3d::PopColor();
    Im3d::PopSize();
    Im3d::PopMatrix();
  }
  Im3d::BeginPoints();
  Im3d::Vertex(I3(frame.origin), Px(12.0f), Im3d::Color(1.0f, 0.85f, 0.3f, 1.0f));
  Im3d::End();
}

// ---------------------------------------------------------------------------
// Handles
// ---------------------------------------------------------------------------
// The selected primitive: W moves, E turns, R resizes it (in the shape's
// frame). Otherwise the shape: W moves it (an attached one slides over its
// surface), E turns it.
void CarverEditor::ShapeHandles(Shape& s)
{
  const ShapeView& v = shapeView_[s.id];
  if (!v.valid) return;
  if (pathPoint_ >= 0 && pathPoint_ < int(s.pathPoints.size()) && Im3d::GetContext().m_gizmoMode == Im3d::GizmoMode_Translation) {
    auto& point = s.pathPoints[pathPoint_];
    auto world = v.frame.ToWorld(point);
    if (Im3d::GizmoTranslation("path_point", &world.x)) point = v.frame.ToLocal(world);
    return;
  }
  if (primitive_ >= 0 && primitive_ < static_cast<int>(s.primitives.size())) {
    Primitive& p = s.primitives[primitive_];
    const ShapeFrame world = PrimitiveWorld(v.frame, p);
    glm::vec3 pos = world.origin;
    glm::mat3 rot = world.rot;
    const glm::vec3 size0 = GizmoSize(p);
    glm::vec3 size = size0;
    if (Im3d::Gizmo("carver_primitive", &pos.x, &rot[0][0], &size.x)) {
      p.pos = v.frame.ToLocal(pos);
      p.rotationDeg = EulerDegFromRotation(glm::transpose(v.frame.rot) * rot);
      if (size != size0) SetFromGizmoSize(p, size0, size);
    }
    return;
  }
  glm::vec3 pos = v.frame.origin;
  glm::mat3 rot = v.frame.rot;
  if (!Im3d::Gizmo("carver_shape", &pos.x, &rot[0][0], nullptr)) return;
  if (s.attach.kind == AttachKind::None) {
    s.pos = pos;
    s.rotationDeg = EulerDegFromRotation(rot);
  } else if (pos != v.frame.origin) {
    // Slide: the attach point under the moved frame; the offset and turn
    // stay relative to the surface.
    const glm::vec3 surface = pos - v.attach.rot * s.pos;
    const Attach moved = SurfaceAttach(layout_, s.attach.kind, s.attach.id, surface, s.aroundDeg);
    s.attach.s = moved.s;
    if (s.attach.kind == AttachKind::Chamber) {
      const Chamber* c = layout_.FindChamber(s.attach.id);
      // On top of the dome stays on top unless dragged well down the side.
      if (!(c && s.attach.height >= c->height && moved.height > c->height - 0.5f)) s.attach.height = moved.height;
    } else {
      s.attach.height = moved.height;
    }
  } else {
    s.rotationDeg = EulerDegFromRotation(glm::transpose(v.attach.rot) * rot);
  }
}

}  // namespace cave
