// Placing cave elements with the tools, the Place panel and Shift+A (the live
// editor arms App::placing; this layer owns the "cave.*" ids): a ghost follows
// the cave surface under the cursor and every click places one. The live
// editor ends it (LiveEditor::ToolKeys).
#include "CarverEditor.h"

#include <SDL3/SDL_timer.h>

#include <carver/Sdf.h>
#include <carver/LandLook.h>
#include <carver/LandStore.h>
#include <carver/LandmassResize.h>
#include <engine/scene/Picking.h>
#include <live/EditorUi.h>
#include <live/LiveEditor.h>
#include <carver/PrimitiveResize.h>
#include <carver/Terrain.h>

#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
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
  if (!mesher_.Error().empty()) return mesher_.Error();
  return landWork_.Busy() ? "Shaping the mountain..." : "";
}

std::string CarverEditor::Working(App&)
{
  if (mesher_.Busy()) return "rock";
  if (landWork_.Busy()) return "the mountain";
  if (layoutRevision_ != requestedRevision_) return "a rock change";
  if (plants_->Waiting()) return "plants";
  if (rockClusters_.Working()) return "simpler rock for the distance";
  // The light of the sky starts a moment after the last change. The finer light on surfaces can take minutes: not waited for.
  return skyJob_ || SDL_GetTicks() < std::max(settleAt_, skySettleAt_) ? "sky light" : "";
}

void CarverEditor::State(App& app, std::map<std::string, std::string>& all)
{
  all["shapes"] = std::to_string(layout_.shapes.size());
  all["chambers"] = std::to_string(layout_.chambers.size());
  all["passages"] = std::to_string(layout_.passages.size());
  all["status"] = Status(app);
  if (const auto* s = SelectedShape(); s && !s->terrain.relief.plan.empty()) {
    constexpr const char* states[] = {"done", "waiting", "running", "stopped", "broken"};
    all["mountain"] = states[landWork_.Of(s->terrain.relief).state];
    all["mountain height"] = std::to_string(int(std::lround(LandStore::For(s->terrain.relief)->highest)));
  }
  const auto* land = shape_ ? layout_.FindShape(shape_) : nullptr;
  if (land && land->terrain.kind == TerrainKind::Landmass) {
    const auto size = MeasureLandmass(*land).size;
    all["land.width"] = std::to_string(size.x);
    all["land.length"] = std::to_string(size.z);
    all["land.depth"] = std::to_string(size.y);
    all["land.top"] = std::to_string(land->pos.y);
    all["land.base"] = std::to_string(land->pos.y - size.y);
    const int shape = ChoiceOf(*land);
    all["land.shape"] = shape < 0 ? "Own lines" : LandChoices()[size_t(shape)].name;
    if (CanUseLandLook(*land)) all["land.look"]=LandLookName(*land,layout_.params.voxelSize);
  }
  all["land.nextLook"]=LandLooks()[size_t(nextLandLook_)].name;
  // What a mountain changes for the whole level
  char steps[32];
  std::snprintf(steps, sizeof(steps), "%.2f", layout_.params.voxelSize);
  all["level.voxel"] = steps;
  all["level.rock"] = app.scene.materials.rock;
  all["level.snow"] = app.scene.materials.snow.enabled ? app.scene.materials.snow.material : "off";
  std::string lands,looks;  // In level order. Undo clears selection.
  for (const auto& s : layout_.shapes) {
    if (s.terrain.kind != TerrainKind::Landmass) continue;
    const int shape = ChoiceOf(s);
    lands += (lands.empty() ? "" : ",") + std::string(shape < 0 ? "Own lines" : LandChoices()[size_t(shape)].name);
    looks += (looks.empty() ? "" : ",") + std::string(CanUseLandLook(s) ? LandLookName(s,layout_.params.voxelSize) : "Solved");
  }
  all["level.lands"] = lands;
  all["level.looks"] = looks;
  all["plants.land"] = land && land->terrain.kind == TerrainKind::Landmass ? land->terrain.plants.preset : "";
  all["plants.level"] = app.scene.render.plants.cover.preset;
  all["plants.squares"] = std::to_string(plants_->Ground()->pieces.size());
  all["plants.made"] = std::to_string(plants_->Made());
  all["plants.drawn"] = std::to_string(app.renderer.plants.stats.Drawn());
  all["rockclusters"] = rockClusters_.Working() ? "building" : "ready";
}

// Every click is there at once, so the hole can be seen while it is drawn, and Ctrl+Z takes back one click.
void CarverEditor::DrawTunnel(App& app, bool now, bool hit, glm::vec3 at)
{
  auto& points = tunnel_.points;
  if (points.size() > 1) {
    const auto* drawn = layout_.FindPassage(tunnel_.passage);
    if (!drawn) points.clear();  // taken back
    else points.resize(std::min(points.size(), drawn->points.size()));
  }
  // The floor stays level: a click on a roof or a hilltop means the way below it.
  if (!points.empty()) at.y = std::min(at.y, points.back().y);
  for (size_t i = 0; i < points.size(); ++i)
    Im3d::DrawLine(I3(points[i]), I3(i + 1 < points.size() ? points[i + 1] : at), Px(3.0f), kGhost);
  if (!hit) return;
  Im3d::DrawLine(I3(at), I3(at + glm::vec3(0, tunnel_.size.y, 0)), Px(3.0f), kGhost);
  if (!now || (!points.empty() && glm::distance(points.back(), at) < 1.f)) return;
  points.push_back(at);
  if (points.size() < 2) return;
  auto& all = layout_.passages;
  auto p = std::find_if(all.begin(), all.end(), [&](const Passage& x) { return x.id == tunnel_.passage; });
  if (p == all.end()) {
    Passage next;
    next.id = tunnel_.passage = layout_.NewId();
    next.name = "Tunnel " + std::to_string(next.id);
    next.edges = kNewEdges;
    p = all.insert(all.end(), std::move(next));
  }
  p->width = tunnel_.size.x;
  p->height = tunnel_.size.y;
  p->points.clear();
  for (const auto& q : points) p->points.push_back({q, p->width, p->height});
  // A little further than the clicks, so both mouths are open.
  const auto beyond = [](glm::vec3 end, glm::vec3 before) { return end + 1.f * glm::normalize(glm::vec3(end.x - before.x, 0, end.z - before.z) + glm::vec3(1e-6f, 0, 0)); };
  p->points.front().pos = beyond(points[0], points[1]);
  p->points.back().pos = beyond(points.back(), points[points.size() - 2]);
  SelectPassage(p->id);
  app.focusOwner = this;
}

// The tunnel that is being drawn takes the new size at once.
void CarverEditor::SizeTunnel()
{
  for (auto& p : layout_.passages) {
    if (!tunnel_.passage || p.id != tunnel_.passage) continue;
    p.width = tunnel_.size.x;
    p.height = tunnel_.size.y;
    for (auto& q : p.points) { q.width = p.width; q.height = p.height; }
  }
}

bool CarverEditor::PlaceUpdate(App& app)
{
  if (app.placing != "cave.passage") connectFrom_ = 0;
  if (app.placing != "cave.tunnel") EndTunnel();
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
  bool one = false;   // the tool ends with this one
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
      c.edges = kNewRoomEdges;
      c.name = "Chamber " + std::to_string(c.id);
      layout_.chambers.push_back(c);
      SelectShape(0);
      SelectPassage(0);
      SelectChamber(c.id);
      footprintPoint_ = -1;
      placed = true;
    }
  } else if (id == "cave.tunnel") {
    float wall = 0;
    const bool building = RaycastScene(app.scene, ro, rd, wall) && (!hit || wall < t);
    auto floor = building ? ro + rd * wall : at;
    if (hit || building) {
      // A click on a wall means the way in at its foot, not a hole halfway up. Higher than a storey it is meant as it is.
      const glm::vec3 before = floor - rd * .2f, down(0, -1, 0);
      float rock = 1e9f, solid = 1e9f;
      if (!sdf || !sdf->Raycast(before, down, 4.f, rock)) rock = 1e9f;
      if (!RaycastScene(app.scene, before, down, solid)) solid = 1e9f;
      if (const float fall = std::min(rock, solid); fall < 4.f) floor.y = std::min(floor.y, before.y - fall);
    }
    DrawTunnel(app, now, hit || building, floor);
    if (app.LevelShortcuts() && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) EndTunnel();
    keep = true;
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
  } else if (const auto* mountain = MountainFromId(id)) {
    const float size = land::LandPlan::Read(mountain->text).size;
    const auto spot = MountainSpot(app, size, hit, at);
    Im3d::BeginLineLoop();
    for (const glm::vec2 q : {glm::vec2(-.5f, -.5f), {.5f, -.5f}, {.5f, .5f}, {-.5f, .5f}}) Im3d::Vertex(I3(spot + size * glm::vec3(q.x, 0, q.y)));
    Im3d::End();
    if (now) {
      AddMountain(app, *mountain, spot);
      placed = one = true;  // now it is shaped: the bar shows its values
    }
  } else if (shape) {
    Shape s = precise ? MakeShapePreset(preset) : ShapeAtRay(app, preset, ro, rd);
    const auto* look=preset==ShapePreset::Landmass && nextLandLook_ ? &LandLooks()[size_t(nextLandLook_)] : nullptr;
    if (look) s=MakeLand(*look,precise?anchor:s.pos,layout_.params.voxelSize);
    if (precise) {
      if (!look || numeric) s.pos=anchor;
      if (numeric && preset==ShapePreset::Landmass) {
        if (const auto error=ResizeLandmass(s,precisionEditor_->precision_.dimensions)) {
          precisionEditor_->status_=error;
          Im3d::PopSize();
          Im3d::PopColor();
          precisionEditor_->precision_.numeric=false;
          app.placeNow=false;
          app.placeAtPixels=glm::vec2(-1.f);
          return true;
        }
      } else if (preset==ShapePreset::SurfacePath) {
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
      std::string reason;
      if (look) {
        // Hovering or cancelling must not install materials in the level.
        if (!layout_.CanAddBrushes(1,0)) reason="Carver layer or primitive limit reached.";
        else reason=SetLandLook(app.scene,layout_,s,*look);
      }
      if (reason.empty()) {
        AddShape(app, s);
        placed = true;
      } else Say(std::move(reason));
    }
  }
  Im3d::PopSize();
  Im3d::PopColor();

  if (!now) return true;
  if (numeric) precisionEditor_->precision_.numeric=false;
  if (click) app.clickConsumed = true;
  if (placed) app.focusOwner = this;
  if ((app.placeNow || one) && !keep) app.placing.clear();  // a drop or Shift+A was for one thing, a click leaves the tool on
  app.placeNow = false;
  app.placeAtPixels = glm::vec2(-1.0f);
  return true;
}

}  // namespace cave
