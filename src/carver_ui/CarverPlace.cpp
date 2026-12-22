// Placing cave elements from the Place panel, Shift+A and the tool palette
// (live/PlacePanel.cpp arms App::placing; this layer owns the "cave.*" ids):
// a ghost follows the cave surface under the cursor, a click places it, Shift
// keeps placing, Esc stops (the live editor clears App::placing).
#include "CarverEditor.h"

#include <carver/Sdf.h>
#include <live/EditorUi.h>
#include <live/LiveEditor.h>
#include <carver/PrimitiveResize.h>
#include <carver/Terrain.h>

#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace cave {

using namespace carver;

namespace {

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

const Im3d::Color kGhost(1.0f, 0.85f, 0.3f, 0.9f);
const Im3d::Color kNoTarget(1.0f, 0.3f, 0.25f, 1.0f);

// Under the cursor is nothing this tool can go on.
void NoTarget(bool hit, const glm::vec3& at)
{
  if (!hit) return;
  Im3d::BeginPoints();
  Im3d::Vertex(I3(at), Px(10.0f), kNoTarget);
  Im3d::End();
}

// A closed outline on a chamber's floor plane.
void DrawOutline(const Chamber& c, const std::vector<glm::vec2>& outline)
{
  if (outline.size() < 2) return;
  Im3d::BeginLineLoop();
  for (const glm::vec2& q : outline) Im3d::Vertex(I3(FootprintToWorld(c, q)));
  Im3d::End();
}

}  // namespace

void CarverEditor::PlaceItems(App&, std::vector<PlaceItem>& items)
{
  items.push_back({"cave.chamber", "Cave", "Chamber", ui::kPicChamber, "Click a floor, or place inside a landmass with two metres of cover."});
  items.push_back({"cave.passage", "Cave", "Passage", ui::kPicPassage,
                   "Connect two chambers or branch from a passage."});
  items.push_back({"cave.wallpath", "Cave", "Wall Path", ui::kPicWallPath,
                   "Click a chamber wall to add a path."});
  items.push_back({"cave.passagewall", "Cave", "Passage Wall", ui::kPicPassageWall,
                   "Click a passage wall or ceiling to add a path."});
  ShapePlaceItems(items);
}

bool CarverEditor::RaycastSurface(App& app, const glm::vec3& ro, const glm::vec3& rd, float& t)
{
  const auto sdf = mesher_.LastSdf();
  return !app.EditorRockHidden() && sdf && sdf->Raycast(ro, rd, app.camera.Orthographic()?app.camera.farZ:500.f, t);
}

std::string CarverEditor::Status(App& app)
{
  if (!app.scene.geometryError.empty()) return app.scene.geometryError;
  if (!levelMessage_.empty()) return levelMessage_;
  if (mesher_.Busy() || layoutRevision_ != requestedRevision_) return "Regenerating cave...";
  return mesher_.Error();
}

bool CarverEditor::PlaceUpdate(App& app)
{
  if (app.placing != "cave.passage") connectFrom_ = 0;
  if (app.placing.rfind("cave.", 0) != 0) return !app.placing.empty();

  const ImGuiIO& io = ImGui::GetIO();
  const bool click = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.WantCaptureMouse && !app.clickConsumed && app.CursorInView();
  const bool now = click || app.placeNow;
  glm::vec3 ro, rd;
  app.PlacementRay(ro, rd);
  const auto sdf = mesher_.LastSdf();
  float t = 0.0f;
  const bool hit = !app.EditorRockHidden() && sdf && sdf->Raycast(ro, rd, app.camera.Orthographic()?app.camera.farZ:500.f, t);
  const glm::vec3 at = hit ? ro + rd * t : ro + rd * 20.0f;
  const std::string id = app.placing;
  ShapePreset preset = ShapePreset::Empty;
  const bool shape=ShapePresetFromId(id,preset);
  // Attached openings, passages and wall paths still require a host.
  const bool free=precisionEditor_ && (id=="cave.chamber" || (shape && preset>=ShapePreset::Box));
  const bool numeric=free && app.placeNow && precisionEditor_->precision_.numeric &&
                       precisionEditor_->precision_.numericItem==id;
  glm::vec3 anchor;
  const bool precise=free && precisionEditor_->PrecisionPlacement(app,ro,rd,anchor);
  if (free && !precise && (precisionEditor_->precision_.plane || app.camera.Orthographic())) {
    if (now) status_="The workplane is outside the view or edge-on.";
    app.placeNow=false;
    app.placeAtPixels=glm::vec2(-1.f);
    return true;
  }
  const glm::vec3 mark = at - rd * 0.2f;  // points just off the surface (not lost in it)
  // The element whose space the hit is in (a step back towards the camera, off the surface).
  const uint32_t element = hit ? sdf->ElementAt(ro + rd * std::max(t - 0.15f, 0.0f)) : 0;
  Chamber* overChamber = layout_.FindChamber(element);
  const Passage* overPassage = layout_.FindPassage(element);

  bool placed = false;
  bool keep = false;  // a step of a multi-click tool (the passage's first chamber)
  Im3d::PushColor(kGhost);
  Im3d::PushSize(Px(2.0f));
  if (id == "cave.chamber") {
    Chamber c;
    if ((!hit || precise) && layout_.background==Background::Empty) c.shell.mode=RockMode::Exposed;
    if (precise) {
      c.pos=anchor;
      if (precisionEditor_->precision_.plane) c.up=precisionEditor_->WorkAxes(app)[1];
    } else if (hit) {
      float down = 0.0f;
      const glm::vec3 from = at - rd * 0.3f;
      c.pos = sdf->Raycast(from, glm::vec3(0, -1, 0), 100.0f, down) ? from - glm::vec3(0, down, 0) : at;
      if (const auto* support=layout_.FindShape(element); support && support->IsTerrain())
        c.pos=at-glm::vec3(0,c.height+2.f,0);
    } else {
      c.pos = at;
      c.pos.y = std::floor(app.camera.position.y - app.Dims().eyeHeight);
    }
    DrawOutline(c, ChamberOutline(c));
    Im3d::DrawLine(I3(c.pos), I3(c.pos + glm::normalize(c.up) * c.height), Px(2.0f), kGhost);
    if (now) {
      c.id = layout_.NewId();
      c.name = "Chamber " + std::to_string(c.id);
      layout_.chambers.push_back(c);
      SelectShape(0);
      SelectPassage(0);
      SelectChamber(c.id);
      footprintPoint_ = -1;
      placed = true;
    }
  } else if (id == "cave.passage") {
    const Chamber* from = layout_.FindChamber(connectFrom_);
    if (!from) connectFrom_ = 0;
    // The chamber or passage under the cursor is the candidate end.
    if (overChamber && (!from || overChamber->id != from->id)) DrawOutline(*overChamber, ChamberOutline(*overChamber));
    else if (!(from && overPassage)) NoTarget(hit, mark);
    if (from) {
      Im3d::PushColor(Im3d::Color(0.4f, 1.0f, 0.5f, 1.0f));
      DrawOutline(*from, ChamberOutline(*from));
      Im3d::PopColor();
      const glm::vec3 lift = glm::normalize(from->up) * 1.0f;
      Im3d::DrawLine(I3(from->pos + lift), I3(at), Px(3.0f), kGhost);
    }
    if (now) {
      if (!from) {
        if (overChamber) {
          connectFrom_ = overChamber->id;
          SelectPassage(0);
          SelectChamber(overChamber->id);
        }
        keep = true;
      } else if (overChamber && overChamber->id != from->id) {
        Connect(app, from->id, AttachKind::Chamber, overChamber->id);
        placed = true;
      } else if (overPassage) {
        Connect(app, from->id, AttachKind::Passage, overPassage->id);
        placed = true;
      } else {
        keep = true;  // missed: still waiting for the second end
      }
      if (placed) connectFrom_ = 0;
    }
  } else if (id == "cave.wallpath") {
    if (overChamber) {
      const std::vector<glm::vec2> outline = ChamberOutline(*overChamber);
      const float s = OutlineParam(outline, WorldToFootprint(*overChamber, at));
      glm::vec2 q, outward;
      OutlineAt(outline, s, q, outward);
      const glm::vec3 base = FootprintToWorld(*overChamber, q);
      Im3d::DrawLine(I3(base), I3(base + glm::normalize(overChamber->up) * overChamber->height), Px(3.0f), kGhost);
      if (now) {
        SelectShape(0);
        SelectPassage(0);
        SelectChamber(overChamber->id);
        AddWallPathAt(*overChamber, s);
        placed = true;
      }
    } else {
      NoTarget(hit, mark);
      keep = now;  // only on a chamber
    }
  } else if (id == "cave.passagewall") {
    if (overPassage) {
      Im3d::BeginPoints();
      Im3d::Vertex(I3(mark), Px(14.0f), kGhost);
      Im3d::End();
      if (now) {
        SelectPassage(overPassage->id);
        glm::vec2 px;
        if (!app.WorldToPixels(at, px)) px = app.input.mousePixels;
        placed = AddPassageWallAtCursor(app, px);
        keep = !placed;
      }
    } else {
      NoTarget(hit, mark);
      keep = now;  // only on a passage
    }
  } else if (shape) {
    Shape s = precise ? MakeShapePreset(preset) : ShapeAtRay(app, preset, ro, rd);
    if (precise) {
      s.pos=anchor;
      if (preset==ShapePreset::SurfacePath) {
        s=SurfacePathAt(anchor,sdf?sdf->Land():nullptr,true,layout_.params.voxelSize);
        s.pos=anchor;
      } else if (!s.IsTerrain()) {
        const auto axes=precisionEditor_->WorkAxes(app);
        s.rotationDeg=EulerDegFromRotation(axes);
        if (layout_.background==Background::Empty &&
            (numeric || precisionEditor_->precision_.plane || app.camera.Orthographic() || !hit)) s.mode=ShapeMode::Fill;
        if (s.primitives.size()==1) {
          auto& p=s.primitives.front();
          if (numeric) SetPrimitiveExtents(p,.5f*precisionEditor_->precision_.dimensions);
          // Presets can offset their own primitive, e.g. the cylinder.
          s.pos-=axes*p.pos;
        }
      }
    }
    DrawShapeGhost(s);
    if (now) {
      AddShape(app, s);
      placed = true;
    }
  }
  Im3d::PopSize();
  Im3d::PopColor();

  if (!now) return true;
  if (numeric) precisionEditor_->precision_.numeric=false;
  if (click) app.clickConsumed = true;
  if (placed) {
    app.focusOwner = this;
    if (!(click && io.KeyShift)) app.placing.clear();
  } else if (!keep) {
    app.placing.clear();
  }
  app.placeNow = false;
  app.placeAtPixels = glm::vec2(-1.0f);
  return true;
}

}  // namespace cave
