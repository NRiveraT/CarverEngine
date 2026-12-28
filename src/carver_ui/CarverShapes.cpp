// Carver: free shapes and the exterior terrain. The panel section (presets,
// the shape's settings and its primitive list), the 3D overlay (a wireframe
// per primitive), picking, placement by clicking the cave, gizmos for a shape
// and for one of its primitives, and the preview light down each opening.
#include "CarverEditor.h"

#include <live/Icons.h>
#include <live/LiveEditor.h>

#include <live/EditorUi.h>

#include <carver/Exterior.h>
#include <carver/Sdf.h>
#include <carver/Shapes.h>
#include <carver/PrimitiveResize.h>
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


glm::mat4 PrimitiveMatrix(const ShapeFrame& frame, const Primitive& p)
{
  const auto scale = p.kind == PrimitiveKind::Ellipsoid ? PrimitiveExtent(p) : PrimitiveStretch(p);
  return glm::scale(FrameMatrix(PrimitiveWorld(frame, p)), scale);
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
  case PrimitiveKind::Ellipsoid: Im3d::DrawSphere(o, 1.0f, 24); break;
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

void PrimitiveDimensions(Primitive& p)
{
  auto half = PrimitiveExtent(p);
  if (ui::DragVec3("half extents (m)", half, .02f)) SetPrimitiveExtents(p, half);
  ImGui::SetItemTooltip("Distance from the center to each face along local X, Y and Z.");
  if (p.kind == PrimitiveKind::Box || p.kind == PrimitiveKind::Ellipsoid) return;

  ImGui::TextDisabled("Base shape before scaling");
  const char* labels[3];
  SizeLabels(p.kind, labels);
  for (int i = 0; i < 3; ++i)
    if (labels[i]) {
      const float min = p.kind == PrimitiveKind::Cone && i != 1 ? 0.f : .05f;
      ImGui::DragFloat(ui::Label(labels[i]), &p.size[i], .02f, min, 500.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    }
}

constexpr ShapePreset kPresets[] = {
    ShapePreset::Landmass, ShapePreset::SurfacePath,
    ShapePreset::Box, ShapePreset::Sphere, ShapePreset::Cylinder, ShapePreset::Capsule,
    ShapePreset::Cone, ShapePreset::Ellipsoid, ShapePreset::Torus, ShapePreset::Path,
    ShapePreset::Skylight, ShapePreset::Alcove, ShapePreset::Room, ShapePreset::Shaft,
    ShapePreset::Pillar, ShapePreset::Boulder, ShapePreset::Arch, ShapePreset::Empty};

// Presets that sit on a wall or ceiling; the rest stand on the floor.
bool Attaches(ShapePreset p) { return p == ShapePreset::Skylight || p == ShapePreset::Alcove || p >= ShapePreset::Box; }

}  // namespace

Shape* CarverEditor::SelectedShape()
{
  auto* s = layout_.FindShape(shape_);
  return s && s->Editable() ? s : nullptr;
}

void CarverEditor::SelectShape(uint32_t id)
{
  if (const auto* s = layout_.FindShape(id); s && !s->Editable()) id = 0;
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
    pathPoint_ = primitive_ = -1;
  } else {
    if (primitive_ >= int(s->primitives.size())) primitive_ = -1;
    if (pathPoint_ >= int(s->pathPoints.size())) pathPoint_ = -1;
  }
}

void CarverEditor::AddShape(App& app, Shape s)
{
  if (layout_.SculptBlockCount()+s.sculpt.blocks.size()>SculptLayer::limit) {
    status_="The copy would exceed the level sculpt memory budget.";
    return;
  }
  if (!layout_.CanAddBrushes(1,s.primitives.size())) {status_="Carver layer or primitive limit reached.";return;}
  s.id = layout_.NewId();
  s.name += " " + std::to_string(s.id);
  layout_.shapes.push_back(s);
  SelectShape(s.id);
  pathPoint_ = -1;
  app.focusOwner = this;
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------
bool CarverEditor::HasEdges()
{
  const auto* s = SelectedShape();
  return s ? s->IsTerrain() && (s->terrain.kind == TerrainKind::Landmass || s->terrain.solidPath) : SelectedChamber() || SelectedPassage();
}

void CarverEditor::EdgesRow(const char* label)
{
  auto* s = SelectedShape();
  auto* c = s ? nullptr : SelectedChamber();
  auto* p = s || c ? nullptr : SelectedPassage();
  if (!HasEdges()) return;
  float radius = 0, most = 0;
  bool exact = false;
  const auto room = [&](float edges, float before, float size) {
    exact = edges >= 0;
    radius = exact ? edges : before;
    most = .5f * size;
  };
  if (c) room(c->edges, layout_.params.floorFillet, std::min(c->radius, c->height));
  else if (p) room(p->edges, layout_.params.blend, std::min(p->width, p->height));
  else {
    exact = s->exact;
    radius = s->blend;
    most = .45f * s->terrain.depth;
    if (s->terrain.kind == TerrainKind::Landmass) {
      const auto field = mesher_.LastSdf();
      const auto* form = field && field->Land() ? field->Land()->Find(s->id) : nullptr;
      most = form && form->most > 0 ? std::max(.05f, std::min(form->most, .45f * (form->bounds.max.y - form->bounds.min.y))) : 16.f;
    }
  }
  exact |= layout_.params.mesher == MesherKind::DualContouring;
  if (!exact) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  const bool changed = ImGui::SliderFloat(label, &radius, 0, std::max(most, .1f),
      !exact ? "soft, as in older levels" : radius < .0005f ? "razor sharp" : "%.2f m", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
  if (!exact) ImGui::PopStyleColor();
  ImGui::SetItemTooltip("%s", exact ? "The radius of every edge of this rock. Left is razor sharp, 0.6 m looks weathered. Ctrl+click to type metres."
                                    : "This rock comes from an older level and looks as it did there. Move the slider to give it exact edges.");
  if (!changed) return;
  if (c) c->edges = radius;
  else if (p) p->edges = radius;
  else s->blend = radius, s->exact = true;
}

RockSet* CarverEditor::SelectedRockSet()
{
  if (auto* s = SelectedShape()) return s->terrain.kind == TerrainKind::Landmass ? &s->terrain.set : nullptr;
  if (auto* c = SelectedChamber()) return &c->set;
  if (auto* p = SelectedPassage()) return &p->set;
  return nullptr;
}

void CarverEditor::RockSetRow(const char* label)
{
  auto* set = SelectedRockSet();
  if (!set) return;
  static constexpr const char* names[] = {"None", "Blocks", "Ledges", "Columns", "Boulders"};
  int chosen = int(set->pattern);
  if (ImGui::Combo(label, &chosen, names, IM_ARRAYSIZE(names))) {
    set->pattern = RockPattern(chosen);
    // The edges of the blocks are true edges, so rock from an older level gets them too.
    if (chosen) {
      if (auto* s = SelectedShape()) s->exact = true;
      else if (auto* c = SelectedChamber()) c->edges = std::max(c->edges, 0.f);
      else if (auto* p = SelectedPassage()) p->edges = std::max(p->edges, 0.f);
    }
  }
  ImGui::SetItemTooltip("Breaks the walls of this rock into blocks. They are part of the solid: you can stand on them, cut and sculpt them.\nEdges rounds them.");
}

void CarverEditor::RockSetRows()
{
  auto* set = SelectedRockSet();
  if (!set) return;
  ImGui::PushID("rock set");
  RockSetRow("Rock set");
  if (set->pattern != RockPattern::None) {
    constexpr auto flags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic;
    ImGui::SliderFloat("Depth", &set->depth, .1f, 6, "%.2f m", flags);
    ImGui::SetItemTooltip("How far a block may stand back. Rock is only taken away, so nothing grows out of the drawn wall.");
    ImGui::SliderFloat("Size", &set->size, .5f, 20, "%.2f m", flags);
    ImGui::SetItemTooltip("Metres across one block.");
    ImGui::SliderFloat("Tilt", &set->tilt, 0, 80, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("How much the beds of the rock lean.");
    const float cells = set->size / layout_.params.voxelSize;
    if (cells < 6) ImGui::TextColored(ui::kWarning, "Blocks of this size are only %.0f voxels wide and look ragged. Make them larger, or raise the density in World Settings.", cells);
    if (const auto* s = SelectedShape()) {
      const auto field = mesher_.LastSdf();
      const auto* form = field && field->Land() ? field->Land()->Find(s->id) : nullptr;
      if (form && form->settings.set == *set && form->blocks.Depth() < .99f * set->depth)
        ImGui::TextDisabled("The blocks go %.2f m deep at most: deeper needs thicker rock or larger blocks.", form->blocks.Depth());
    }
  }
  ImGui::PopID();
}

void CarverEditor::ShellSection(RockShell& shell)
{
  ImGui::PushID("shell");
  inspect::Inspect("rock mode", shell.mode);
  if (layout_.background==Background::Rock) {
    ImGui::TextDisabled("Switch the world background to Empty for a visible outside shell.");
  } else if (shell.Exposed()) {
    auto distance = [](const char* label, float& value, float minimum, float maximum) {
      ImGui::DragFloat(ui::Label(label), &value, .05f, minimum, maximum, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
    };
    distance("wall thickness", shell.wall, .5f, 30);
    distance("ceiling thickness", shell.ceiling, .5f, 30);
    distance("floor thickness", shell.floor, .5f, 30);
    distance("variation", shell.variation, 0, 5);
    distance("rock blend", shell.blend, 0, 5);
    ImGui::TextWrapped("Finite rock. Subtractive shapes create openings. Nearby buried terrain can cover this shell.");
  } else ImGui::TextDisabled("Buried under the terrain. Exposed adds a finite shell.");
  ImGui::PopID();
}

// World Settings: the ground over the cave.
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

// The shape presets by their ids in the list of placeable things (live/EditTool.h): "cave.shape.<slug>".
namespace {
constexpr const char* kPresetSlug[] = {"skylight", "alcove", "room", "shaft", "pillar", "boulder", "arch", "empty", "box", "sphere", "cylinder", "capsule", "cone", "ellipsoid", "torus", "path","landmass","surfacepath"};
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
  if (ImGui::SmallButton("Terrain Layers")) showLayers_ = true;
  if (!s->Active()) { ImGui::SameLine(); ImGui::TextDisabled("Muted"); }
  if (scrollToShape_) {
    ImGui::SetScrollHereY(0.0f);
    scrollToShape_ = false;
  }
  ImGui::PushID(static_cast<int>(s->id));
  inspect::Inspect("name", s->name);
  if (s->IsTerrain())
    TerrainSection(app, *s);
  else if (s->IsSmooth()) {
    ImGui::SeparatorText("Smooth stroke");
    ImGui::Text("%zu samples", s->primitives.size());
    ImGui::SliderFloat("Strength", &s->layer.strength, 0.f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Fade the saved smoothing without changing its radius.");
    inspect::Inspect("position", s->pos);
    inspect::Inspect("rotation (deg)", s->rotationDeg);
    ImGui::TextWrapped("Smooth strokes run last. Reorder them in Terrain Layers.");
    ImGui::TextWrapped("Shift-drag while sculpting to smooth. Use [ and ] to resize the brush.");
  } else {
    const char* operations[] = {"Additive", "Subtractive"};
    int operation = s->mode == ShapeMode::Fill ? 0 : 1;
    if (ImGui::Combo("Brush Type", &operation, operations, 2))
      s->mode = operation == 0 ? ShapeMode::Fill : ShapeMode::Carve;
    ImGui::SetItemTooltip("Add or remove rock. The Outliner sets the order.");
    if (s->mode == ShapeMode::Carve) {
      ImGui::Checkbox(ui::Label("floor at its y = 0"), &s->floorCut);
      inspect::Reset(s->floorCut, inspect::Defaults<Shape>().floorCut);
      ImGui::SetItemTooltip("Clip the shape at local Y = 0. Attached floors join their host's floor.");
    }
    if (s->JoinsRoom())
      ImGui::TextWrapped("Shares its host's floor. Disable the floor or detach to reorder this shape.");
    else if (!layout_.orderedShapes)
      ImGui::TextWrapped("Legacy rules. Move a brush in the Outliner to enable ordered operations.");
    else if (layout_.background == Background::Empty)
      ImGui::TextWrapped("Brushes run in Outliner order. Rooms and passages hollow the result.");
    ImGui::DragFloat(ui::Label("blend (m)"), &s->blend, 0.02f, 0.0f, 5.0f);
    inspect::Reset(s->blend, inspect::Defaults<Shape>().blend);
    s->blend = std::max(s->blend, 0.0f);
    ImGui::Checkbox("Exact edges", &s->exact);
    ImGui::SetItemTooltip("The mesh follows every edge of this shape. \"Round all edges\" of a part wears them off. Off: averaged, as in older levels.");

    Attach& a = s->attach;
    if (a.kind == AttachKind::Chamber) {
      const Chamber* c = layout_.FindChamber(a.id);
      ImGui::Text("On chamber %s", c ? c->name.c_str() : "?");
      float angle = a.s * 360.0f;
      if (ImGui::DragFloat(ui::Label("position on wall (deg)"), &angle, 0.5f))
        a.s = std::fmod(std::fmod(angle, 360.0f) + 360.0f, 360.0f) / 360.0f;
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
        if (ShapeAttachFrame(layout_, *s, attach)) SetShapeWorldFrame(*s, attach, view.frame); // stays where it is
      }
      ImGui::SetItemTooltip("Point the Y axis into the surface. Turn off to keep it upright.");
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
      if (s->pathPoints.size()>=3) ImGui::Checkbox("Closed loop", &s->closedPath);
      SplineSection(*s);
      auto& points = s->pathPoints;
      if (ImGui::Button("Add point") && points.size() < TerrainField::maxPoints) {
        const auto step = points.size() > 1 ? points.back() - points[points.size() - 2] : glm::vec3(0, 2, 0);
        points.push_back(points.back() + step);
        pathPoint_ = int(points.size()) - 1;
      }
      ImGui::SameLine();
      if (ImGui::Button("Whole path")) pathPoint_ = -1;
      ImGui::TextWrapped("Drag a point, Alt-drag to copy, or use W for axis movement.");
      for (int i = 0; i < int(points.size()); ++i) {
        ImGui::PushID(i);
        const auto label = "Point " + std::to_string(i + 1);
        if (ImGui::Selectable(label.c_str(), pathPoint_ == i)) pathPoint_ = i;
        if (pathPoint_ == i) {
          inspect::Inspect("local position", points[i]);
          SplineControlSection(*s,i);
          if (points.size()>size_t(s->closedPath?3:2) && ImGui::SmallButton("Remove point")) RemoveTerrainPoint(*s);
        }
        ImGui::PopID();
      }
    } else {
      const bool single = s->primitives.size() == 1;
      if (single) {
        auto& p = s->primitives.front();
        ImGui::SeparatorText(KindName(p.kind));
        const auto before=p;
        PrimitiveDimensions(p);
        FollowPrimitive(*s,before,p);
        ImGui::TextDisabled("Q faces    W move    E rotate    R scale");
        ImGui::SetItemTooltip("Alt resizes around the center. Escape cancels a face drag.");
        if (p.kind == PrimitiveKind::Box || p.kind == PrimitiveKind::Cylinder)
          ImGui::DragFloat("Round all edges", &p.rounding, .01f, 0, 10, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
      }
      if (!single || ImGui::CollapsingHeader("Compound shape")) {
        if (!single) ImGui::SeparatorText("Primitives");
        ImGui::TextDisabled("Select a part to edit its faces. Deselect to scale together.");
        for (int i = 0; i < static_cast<int>(s->primitives.size()); ++i) {
          const Primitive& p = s->primitives[i];
          ImGui::PushID(i);
          const char* op = i == 0 ? "" : p.op == CombineOp::Union ? "+ " : p.op == CombineOp::Subtract ? "- " : "& ";
          const std::string label = std::string(op) + KindName(p.kind) + "##prim";
          if (ImGui::Selectable(label.c_str(), i == primitive_)) primitive_ = i == primitive_ ? -1 : i;
          ImGui::PopID();
        }
        if (s->primitives.size() < 128 && layout_.CanAddBrushes(0,1) && ImGui::BeginCombo("##add", "Add primitive", ImGuiComboFlags_NoArrowButton)) {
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
          if (ImGui::SmallButton("Duplicate") && s->primitives.size() < 128) {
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
          const auto before=p;
          const auto previousKind = p.kind;
          if (inspect::Inspect("kind", p.kind) && p.kind != previousKind) p.stretch = glm::vec3(1.f);
          if (primitive_ > 0) {
            inspect::Inspect("combine", p.op, pd.op);
            ImGui::DragFloat(ui::Label("smooth (m)"), &p.smooth, 0.02f, 0.0f, 10.0f);
            inspect::Reset(p.smooth, pd.smooth);
            p.smooth = std::max(p.smooth, 0.0f);
          }
          inspect::Inspect("position", p.pos);
          inspect::Inspect("rotation (deg)", p.rotationDeg, pd.rotationDeg);
          if (!single) PrimitiveDimensions(p);
          else FollowPrimitive(*s,before,p);
          if (p.kind == PrimitiveKind::Box || p.kind == PrimitiveKind::Cylinder) {
            ImGui::DragFloat(ui::Label("round all edges (m)"), &p.rounding, 0.01f, 0.0f, 10.0f);
            inspect::Reset(p.rounding, pd.rounding);
            p.rounding = std::max(p.rounding, 0.0f);
          }
          ImGui::PopID();
        } else {
          if (!single) ImGui::TextDisabled("Click a part center in the viewport to edit it.");
        }
      }
    }
    ImGui::SeparatorText("Result");
    if (!view.valid) {
      ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.3f, 1.0f), "Invalid: its surface point could not be found.");
    } else if (layout_.background==Background::Empty) {
      ImGui::TextDisabled("%s",s->mode==ShapeMode::Fill ? "Builds finite rock." : "Cuts existing rock.");
    } else if (layout_.background==Background::Rock) {
      ImGui::TextDisabled("Solid background. Subtractive shapes open space in the rock.");
    } else if (shapeSdf_ && shapeSdf_->StandaloneSolids()) {
      ImGui::TextDisabled("%s", s->mode == ShapeMode::Fill ? "Adds solid rock." : "Cuts earlier solids.");
    } else if (shapeSdf_ && !shapeSdf_->HasLandmass() && layout_.chambers.empty() && layout_.passages.empty()) {
      ImGui::TextWrapped("Solid background. Switch to Empty in Carver world for freestanding solids.");
    } else if (s->mode == ShapeMode::Carve) {
      if (!shapeSdf_ || (!shapeSdf_->Terrain() && !shapeSdf_->HasShells()))
        ImGui::TextDisabled("Exterior not built yet.");
      else if (view.opens)
        ImGui::Text("Opens to the outside at (%.1f, %.1f, %.1f)", view.exit.x, view.exit.y, view.exit.z);
      else
        ImGui::TextDisabled("Does not reach exterior air.");
    }
  }
  if (ImGui::Button("Duplicate shape")) {
    Shape copy = *s;
    if (!copy.sculpt.blocks.empty()) copy.terrain.LockDomain(copy.pos,copy.rotationDeg);
    if (copy.attach.kind == AttachKind::Chamber)
      copy.attach.s = std::fmod(copy.attach.s + 0.05f, 1.0f);
    else if (copy.attach.kind == AttachKind::Passage)
      copy.attach.s += 2.0f;
    else
      copy.pos += glm::vec3(2.0f, 0.0f, 0.0f);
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
    if (!s.layer.visible) continue;
    const ShapeView& v = shapeView_[s.id];
    if (!v.valid) continue;
    const bool selected = s.id == shape_;
    if (!selected && !app.view.show.shapes) continue;  // Show > Shapes off: only the selected shape
    const bool hovered = hover_.id == s.id && (hover_.pick == Pick::ShapeOrigin || hover_.pick == Pick::Surface);
    const float alpha = selected ? 1.0f : hovered ? 0.9f : 0.45f;
    if (!s.pathPoints.empty()) {
      Im3d::BeginPoints();
      for (int i = 0; i < int(s.pathPoints.size()); ++i)
        Im3d::Vertex(I3(PointWorld(s,v.frame,i)), Px(selected && i == pathPoint_ ? 16.f : 10.f), Im3d::Color(1.f, .8f, .2f, alpha));
      Im3d::End();
    }
    if (s.IsTerrain()) TerrainOutline(s,v.frame,selected);
    const auto path = PathSegments(s);
    const auto& display = s.pathPoints.empty() ? s.primitives : path;
    for (int i = 0; i < int(display.size()); ++i) {
      if (s.IsSmooth() && !selected && !hovered) break;
      const Primitive& p = display[i];
      const bool active = selected && i == primitive_;
      Im3d::Color c = p.op == CombineOp::Subtract    ? Im3d::Color(1.0f, 0.35f, 0.3f, alpha)
                      : p.op == CombineOp::Intersect ? Im3d::Color(1.0f, 0.9f, 0.3f, alpha)
                      : s.mode == ShapeMode::Fill    ? Im3d::Color(0.55f, 0.7f, 1.0f, alpha)
                                                     : Im3d::Color(0.45f, 1.0f, 0.45f, alpha);
      if (active) c = Im3d::Color(1.0f, 1.0f, 0.6f, 1.0f);
      const glm::mat4 m = PrimitiveMatrix(v.frame, p);
      Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&m));
      Im3d::PushSize(Px(active ? 3.5f : selected || hovered ? 2.5f : 1.5f));
      Im3d::PushColor(c);
      if (s.IsSmooth()) Im3d::DrawCircle(Im3d::Vec3(0.f), Im3d::Vec3(0,1,0), p.size.x, 24);
      else DrawPrimitive(p);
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
      if (!s.IsTerrain() && s.mode == ShapeMode::Carve && s.floorCut) {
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
    if (!s.Editable()) continue;
    auto it = shapeView_.find(s.id);
    if (it == shapeView_.end() || !it->second.valid) continue;
    if (s.id != shape_ && !app.view.show.shapes) continue;
    if (s.id == shape_)
      for (int i = 0; i < int(s.pathPoints.size()); ++i)
        test(PointWorld(s,it->second.frame,i), Pick::PathPoint, s.id, i);
    test(it->second.frame.origin, Pick::ShapeOrigin, s.id, -1);
    if (s.id != shape_ || s.primitives.size()==1) continue;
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
  if (sdf && sdf->Raycast(ro, rd, app.camera.Orthographic()?app.camera.farZ:500.f, t)) {
    const glm::vec3 hit = ro + rd * t;
    if (preset == ShapePreset::SurfacePath) return SurfacePathAt(hit, sdf->Land(), true, layout_.params.voxelSize);
    if (s.IsTerrain()) { s.pos=hit; return s; }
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
    if (s.IsTerrain()) {
      const float ground=std::abs(rd.y)>.0001f ? -ro.y/rd.y : -1;
      s.pos=ro+rd*(ground>0 && ground<(app.camera.Orthographic()?app.camera.farZ:500.f) ? ground:15.f);
      if (preset == ShapePreset::SurfacePath) return SurfacePathAt(s.pos, nullptr, false, layout_.params.voxelSize);
    } else {
      s.pos = app.camera.Orthographic()?ro+rd*glm::dot(app.camera.orthoCenter-ro,rd):ro+rd*15.f;
      if (layout_.background==Background::Empty && preset>=ShapePreset::Box) s.mode=ShapeMode::Fill;
    }
  }
  return s;
}

// Placement and read-only previews. A single piece uses the same world
// transform as the complete brush, including any surface attachment.
void CarverEditor::DrawShapeGhost(const Shape& s, int onlyPrimitive) const
{
  ShapeFrame attach;
  if (!ShapeAttachFrame(layout_, s, attach)) return;
  ShapeFrame frame;
  frame.origin = attach.ToWorld(s.pos);
  frame.rot = attach.rot * RotationFromEulerDeg(s.rotationDeg);
  if (s.IsTerrain()) TerrainOutline(s,frame,true);
  const auto path = PathSegments(s);
  const auto& parts = s.pathPoints.empty() ? s.primitives : path;
  const bool solo = onlyPrimitive >= 0 && onlyPrimitive < int(parts.size());
  for (int i = 0; i < int(parts.size()); ++i) {
    if (solo && i != onlyPrimitive) continue;
    const Primitive& p = parts[i];
    const glm::mat4 m = PrimitiveMatrix(frame, p);
    Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&m));
    Im3d::PushSize(Px(2.0f));
    Im3d::PushColor(p.op == CombineOp::Subtract ? Im3d::Color(1.0f, 0.45f, 0.35f, 0.9f) : Im3d::Color(1.0f, 0.85f, 0.3f, 0.9f));
    DrawPrimitive(p);
    Im3d::PopColor();
    Im3d::PopSize();
    Im3d::PopMatrix();
  }
  Im3d::BeginPoints();
  const auto origin = solo ? frame.ToWorld(parts[onlyPrimitive].pos) : frame.origin;
  Im3d::Vertex(I3(origin), Px(12.0f), Im3d::Color(1.0f, 0.85f, 0.3f, 1.0f));
  Im3d::End();
}

// ---------------------------------------------------------------------------
// Handles
// ---------------------------------------------------------------------------
// Q uses the same axis projection and snapping as BlockTool. A face drag is
// always evaluated against its initial primitive, even at a size constraint.
void CarverEditor::ShapeFaces(App& app)
{
  auto* s = SelectedShape();
  if (!app.pointerMode || app.focusOwner != this || !s || !s->Editable() ||
      !app.placing.empty() || painting || app.actorEditorFocused ||
      app.editorLocked.contains({LevelKind::Shape,s->id})) {
    face_ = {};
    return;
  }
  if (s->terrain.kind == TerrainKind::Landmass && !HasPoint() && !pointGesture_.Active()) {
    LandmassFaces(app, *s);
    return;
  }
  if (s->IsTerrain() || !s->pathPoints.empty()) {
    face_ = {};
    return;
  }
  const int i = s->primitives.size() == 1 ? 0 : primitive_;
  if (face_.shape != s->id || face_.index != i) face_ = {};
  if (i < 0 || i >= int(s->primitives.size())) return;
  const auto& view = shapeView_[s->id];
  if (!view.valid) return;
  auto& p = s->primitives[i];
  const auto& io = ImGui::GetIO();
  const glm::vec2 mouse = app.input.mousePixels;
  if (face_.axis >= 0) {
    app.clickConsumed = true;
    float travel = face_.mouse.Travel(app);
    const auto before=PrimitiveWorld(view.frame,face_.before);
    const auto normal=before.rot[face_.axis]*face_.sign;
    const auto start=before.origin+normal*PrimitiveExtent(face_.before)[face_.axis];
    auto target=start+normal*travel;
    if (precisionEditor_ && precisionEditor_->PrecisionSnap(app,target,normal))
      travel=glm::dot(target-start,normal);
    else if (app.view.snapMove > 0 && app.view.snap != io.KeyCtrl)
      travel=std::round(travel / app.view.snapMove) * app.view.snapMove;
    p = DragPrimitiveFace(face_.before, face_.axis, face_.sign, travel, face_.mirror);
    if (s->primitives.size()==1) {
      s->sculpt=face_.sculpt;
      FollowPrimitive(*s,face_.before,p);
    }
    if (!ImGui::IsMouseDown(0)) face_ = {};
  }
  if (!app.CursorInView() && face_.axis < 0) return;
  const auto frame = PrimitiveWorld(view.frame, p);
  const auto half = PrimitiveExtent(p);
  float closest = 1e30f;
  auto* draw = ImGui::GetBackgroundDrawList();
  const auto vp = app.viewRect;
  const auto fb = io.DisplayFramebufferScale;
  draw->PushClipRect({vp.x / fb.x, vp.y / fb.y}, {(vp.x + vp.z) / fb.x, (vp.y + vp.w) / fb.y}, true);
  for (int axis = 0; axis < 3; ++axis)
    for (float sign : {-1.f, 1.f}) {
      auto normal = frame.rot[axis] * sign;
      auto anchor = frame.origin + normal * half[axis];
      glm::vec2 pixel;
      if (!app.WorldToPixels(anchor, pixel)) continue;
      const bool hover = !io.WantCaptureMouse && glm::distance(pixel, mouse) < 10;
      const ImVec2 screen(pixel.x / io.DisplayFramebufferScale.x, pixel.y / io.DisplayFramebufferScale.y);
      const auto color = s->mode == ShapeMode::Carve ? IM_COL32(255, 102, 90, 255) : IM_COL32(255, 191, 60, 255);
      draw->AddCircleFilled(screen, hover ? 8.f : 6.f, hover ? IM_COL32_WHITE : color);
      draw->AddCircle(screen, hover ? 8.f : 6.f, IM_COL32_BLACK);
      const float distance = glm::distance(anchor, app.camera.Eye());
      if (!hover || !ImGui::IsMouseClicked(0) || io.KeyCtrl || distance >= closest || (app.clickConsumed && closest == 1e30f))
        continue;
      closest = distance;
      face_ = {s->id, i, axis, sign, io.KeyAlt, {}, p, {}};
      face_.mouse.Begin(app, anchor, normal);
      if (s->primitives.size()==1) face_.sculpt=s->sculpt;
      app.clickConsumed = true;
    }
  draw->PopClipRect();
}

// The selected primitive: W moves, E turns, R resizes it (in the shape's
// frame). Otherwise the shape: W moves it (an attached one slides over its
// surface), E turns it.
void CarverEditor::ShapeHandles(App& app, Shape& s)
{
  const ShapeView& v = shapeView_[s.id];
  if (!v.valid) return;
  if (pathPoint_ >= 0 && pathPoint_ < int(s.pathPoints.size()) && Im3d::GetContext().m_gizmoMode == Im3d::GizmoMode_Translation) {
    auto world = PointWorld(s, v.frame, pathPoint_);
    auto& drag=tangentDrag_;
    if (!ImGui::IsMouseDown(0) || drag.id!=s.id || drag.index!=pathPoint_) drag={};
    if (pathPoint_<int(s.terrain.overrides.size()) && s.terrain.overrides[pathPoint_].bezier) {
      auto& control=s.terrain.overrides[pathPoint_];
      for (int side:{-1,1}) {
        if (!s.closedPath && (pathPoint_+side<0 || pathPoint_+side>=int(s.pathPoints.size()))) continue;
        auto& offset=side<0?control.incoming:control.outgoing;
        auto handle=world+v.frame.rot*offset;
        Im3d::DrawLine(I3(world),I3(handle),Px(1.5f),Im3d::Color(1,.8f,.3f,1));
        const auto previous=Im3d::GetActiveId();
        const bool changed=Im3d::GizmoTranslation(side<0?"spline_in":"spline_out",&handle.x);
        if (previous==Im3d::Id_Invalid && Im3d::GetActiveId()!=Im3d::Id_Invalid)
          drag={s.id,pathPoint_,side};
        if (drag.side!=side) continue;
        if (changed) {
          if (precisionEditor_) precisionEditor_->PrecisionSnap(app,handle);
          offset=glm::clamp(glm::transpose(v.frame.rot)*(handle-world),glm::vec3(-512.f),glm::vec3(512.f));
        }
      }
      if (drag.id) return;
    }
    const auto previous = Im3d::GetActiveId();
    const bool changed = Im3d::GizmoTranslation("path_point", &world.x);
    auto& g = pointGesture_;
    if (!g.Active() &&
        previous == Im3d::Id_Invalid && Im3d::GetActiveId() != Im3d::Id_Invalid)
      StartPointDrag(s, pathPoint_, ImGui::GetIO().KeyAlt);
    if (g.cancelled || !changed) return;
    if (precisionEditor_) precisionEditor_->PrecisionSnap(app,world);
    if (g.drag.shape) {
      if (ImGui::IsMouseDragging(0, 1.f))
        pathPoint_ = g.drag.Move(s, v.frame, PointLocal(s, v.frame, world));
    } else {
      s.pathPoints[pathPoint_] = PointLocal(s, v.frame, world);
    }
    return;
  }
  const bool scaling = Im3d::GetContext().m_gizmoMode == Im3d::GizmoMode_Scale;
  const int index = scaling && s.primitives.size() == 1 && s.pathPoints.empty() ? 0 : primitive_;
  if (index >= 0 && index < static_cast<int>(s.primitives.size())) {
    Primitive& p = s.primitives[index];
    const ShapeFrame world = PrimitiveWorld(v.frame, p);
    glm::vec3 pos = world.origin;
    glm::mat3 rot = world.rot;
    const glm::vec3 size0 = PrimitiveExtent(p);
    glm::vec3 size = size0;
    if (Im3d::Gizmo("carver_primitive", &pos.x, &rot[0][0], &size.x)) {
      if (!scaling) {
        const auto before=p;
        p.pos = v.frame.ToLocal(pos);
        p.rotationDeg = EulerDegFromRotation(glm::transpose(v.frame.rot) * rot);
        FollowPrimitive(s,before,p);
      } else if (size != size0) {
        ResizePrimitive(s,p,size);
      }
    }
    return;
  }
  glm::vec3 pos = v.frame.origin;
  glm::mat3 rot = v.frame.rot;
  // Following a one-sided resize, keep W and E at the visible center.
  // Attached and floor-cut presets keep their authored attachment pivot.
  const bool centered = s.primitives.size() == 1 && s.pathPoints.empty() && s.attach.kind == AttachKind::None && !s.floorCut;
  if (centered) pos = v.frame.ToWorld(s.primitives.front().pos);
  if (scaling && s.primitives.size() > 1 && s.pathPoints.empty()) {
    glm::vec3 half(.05f);
    for (const auto& p : s.primitives)
      half = glm::max(half, glm::abs(p.pos) + PrimitiveExtent(p));
    glm::vec3 scale = half;
    if (Im3d::Gizmo("carver_compound", &pos.x, &rot[0][0], &scale.x))
      ResizeCompound(s, glm::clamp(scale, glm::vec3(.05f), glm::max(half, glm::vec3(500.f))) / half);
    return;
  }
  if (!Im3d::Gizmo("carver_shape", &pos.x, &rot[0][0], nullptr)) return;
  if (s.attach.kind == AttachKind::None) {
    if (!s.sculpt.blocks.empty()) s.terrain.LockDomain(s.pos,s.rotationDeg);
    s.pos = centered ? pos - rot * s.primitives.front().pos : pos;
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
