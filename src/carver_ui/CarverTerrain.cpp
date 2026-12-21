#include "CarverEditor.h"

#include <live/LiveEditor.h>
#include <live/Inspector.h>
#include <im3d.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace cave {
using namespace carver;
namespace {
void Distance(const char* label, float& value, float lo, float hi)
{
  ImGui::DragFloat(label, &value, .05f, lo, hi, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
}

void Profile(TrailProfile& p)
{
  Distance("Tread width", p.width, .2f, 64.f);
  Distance("Left shoulder", p.left, 0, 32);
  Distance("Right shoulder", p.right, 0, 32);
  ImGui::DragFloat("Bank", &p.bankDeg, .25f, -45, 45, "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
}

void Insert(Shape& s, int at, glm::vec3 local)
{
  if (!s.terrain.overrides.empty()) {
    s.terrain.overrides.resize(s.pathPoints.size());
    TrailOverride inserted;
    // Splitting a selected rim creates two pieces of the same bevel.
    if (s.terrain.kind == TerrainKind::Landmass && at > 0) {
      inserted.rim = s.terrain.overrides[at-1].rim;
      inserted.rimSegments = s.terrain.overrides[at-1].rimSegments;
    }
    s.terrain.overrides.insert(s.terrain.overrides.begin() + at, inserted);
  }
  s.pathPoints.insert(s.pathPoints.begin() + at, local);
}

float Reference(const TerrainField* land, glm::vec3 pos)
{
  pos.y = 0;
  return land ? land->ReferenceHeight(pos) : 0;
}
} // namespace

glm::vec3 CarverEditor::PointWorld(const Shape& s, const ShapeFrame& frame, int i) const
{
  auto p = frame.ToWorld(s.pathPoints[i]);
  if (s.terrain.kind == TerrainKind::SurfacePath && s.terrain.relative && shapeSdf_) p.y += Reference(shapeSdf_->Land(), p);
  return p;
}

glm::vec3 CarverEditor::PointLocal(const Shape& s, const ShapeFrame& frame, glm::vec3 p) const
{
  if (s.terrain.kind == TerrainKind::SurfacePath && s.terrain.relative && shapeSdf_) p.y -= Reference(shapeSdf_->Land(), p);
  return frame.ToLocal(p);
}

namespace {
bool OnPointPlane(App& app, float y, glm::vec3& hit)
{
  glm::vec3 ro, rd;
  app.CursorRay(ro, rd);
  if (std::abs(rd.y) < .0001f) return false;
  const float t = (y - ro.y) / rd.y;
  if (t < 0 || t > 500) return false;
  hit = ro + t * rd;
  return true;
}
} // namespace

bool CarverEditor::StartPointDrag(Shape& s, int index, bool duplicate)
{
  if (pointGesture_.drag.Begin(layout_, s, index, duplicate)) return true;
  status_ = "Path point limit reached";
  pointGesture_.cancelled = true;
  return false;
}

bool CarverEditor::PickPathPoint(App& app)
{
  auto* s = SelectedShape();
  if (!s || s->pathPoints.empty() || !app.CursorInView()) return false;
  const auto hit = PickAt(app,true);
  if (hit.pick != Pick::PathPoint || hit.id != s->id) return false;
  app.clickConsumed = true;
  app.focusOwner = this;
  primitive_ = -1;
  pathPoint_ = hit.index;
  auto& g = pointGesture_;
  g.origin = PointWorld(*s, shapeView_.at(s->id).frame, pathPoint_);
  if (!OnPointPlane(app, g.origin.y, g.press)) {
    status_ = "Look down at the path or drag a W axis to extend it";
    return true;
  }
  if (StartPointDrag(*s, pathPoint_, ImGui::GetIO().KeyAlt)) g.direct = true;
  return true;
}

void CarverEditor::UpdatePointDrag(App& app)
{
  auto& g = pointGesture_;
  if (!g.Active()) return;
  if (!ImGui::IsMouseDown(0)) { g = {}; return; }
  app.clickConsumed = true;
  if (g.cancelled) return;
  auto* s = SelectedShape();
  if (!s || s->id != g.drag.shape || pathPoint_ < 0 || multi_ || bevelMode_ || app.gameView || viewportCovered_ ||
      app.CurrentMode() != Mode::Edit || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    if (auto* original = layout_.FindShape(g.drag.shape)) {
      const int restored = g.drag.Restore(*original);
      if (s == original) pathPoint_ = restored;
    }
    g.cancelled = true;
    return;
  }
  glm::vec3 hit;
  if (!g.direct || !ImGui::IsMouseDragging(0, 1.f) || !OnPointPlane(app, g.origin.y, hit)) return;
  auto delta = hit - g.press;
  delta.y = 0;
  const float step = app.view.snapMove;
  if (step > 0 && app.view.snap != ImGui::GetIO().KeyCtrl) delta = glm::round(delta / step) * step;
  const auto view = shapeView_.find(s->id);
  if (view == shapeView_.end() || !view->second.valid) return;
  const auto& frame = view->second.frame;
  pathPoint_ = g.drag.Move(*s, frame, PointLocal(*s, frame, g.origin + delta));
}

void CarverEditor::RemoveTerrainPoint(Shape& s)
{
  if (pathPoint_ < 0 || pathPoint_ >= int(s.pathPoints.size()) ||
      s.pathPoints.size() <= ((s.closedPath || s.terrain.kind == TerrainKind::Landmass) ? 3u : 2u))
    return;
  s.pathPoints.erase(s.pathPoints.begin() + pathPoint_);
  auto& overrides = s.terrain.overrides;
  if (pathPoint_ < int(overrides.size())) overrides.erase(overrides.begin() + pathPoint_);
  pathPoint_ = -1;
}

void CarverEditor::InsertTerrainPoint(App& app, Shape& s)
{
  if (s.pathPoints.size()<2 || s.pathPoints.size()>=TerrainField::maxPoints ||
      (s.IsTerrain() && !CanAddTerrainPoint(layout_,s))) return;
  auto frame = shapeView_[s.id].frame;
  glm::vec3 origin, dir;
  app.CursorRay(origin, dir);
  float t;
  const bool boundary = s.terrain.kind == TerrainKind::Landmass;
  if (boundary || !shapeSdf_ || !shapeSdf_->Raycast(origin, dir, 500, t)) {
    if (std::abs(dir.y) < .0001f) return;
    t = (frame.origin.y - origin.y) / dir.y;
    if (t < 0 || t > 500) return;
  }
  auto q = PointLocal(s, frame, origin + t * dir);
  int at = pathPoint_==0 ? 0 : int(s.pathPoints.size());
  if (boundary || s.closedPath) {
    float best = 1e30f;
    for (int i = 0; i < int(s.pathPoints.size()); ++i) {
      auto a = s.pathPoints[i], b = s.pathPoints[(i + 1) % s.pathPoints.size()];
      const glm::vec2 v(b.x - a.x, b.z - a.z), w(q.x - a.x, q.z - a.z);
      const float u = glm::clamp(glm::dot(v, w) / std::max(1e-6f, glm::dot(v, v)), 0.f, 1.f);
      const float distance = glm::length(w - u * v);
      if (distance < best) {
        best = distance;
        at = i + 1;
        if (boundary) q.y = glm::mix(a.y, b.y, u);
      }
    }
  }
  Insert(s, at, q);
  pathPoint_ = at;
}

void CarverEditor::TerrainSection(App& app, Shape& s)
{
  auto& cfg = s.terrain;
  auto& points = s.pathPoints;
  const bool land = cfg.kind == TerrainKind::Landmass;
  inspect::Inspect("position", s.pos);
  inspect::Inspect("rotation (deg)", s.rotationDeg);
  ImGui::SeparatorText(land ? "Landmass" : "Surface Path");
  if (!mesher_.Error().empty()) ImGui::TextWrapped("%s", mesher_.Error().c_str());
  if (land) {
    Distance("Depth below origin", cfg.depth, .25f, 256);
    Distance("Base expansion", cfg.skirt, -64, 64);
    ImGui::SetItemTooltip("Positive values widen the base. Negative values create an overhang.");
    Distance("Rim rounding", s.blend, 0, 16);
    Distance("Surface noise", cfg.noise, 0, 16);
    if (cfg.noise > 0)
      ImGui::DragFloat("Noise frequency", &cfg.frequency, .005f, .001f, 4.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
  } else {
    const bool hasLand = shapeSdf_ && shapeSdf_->HasLandmass();
    ImGui::Checkbox("Build solid tread", &cfg.solidPath);
    ImGui::SetItemTooltip("Build a closed trail with its own underside. Turn off to reshape a landmass.");
    if (cfg.solidPath) {
      Distance("Tread depth", cfg.depth, .25f, 256);
      if (cfg.depth < 2.f * layout_.params.voxelSize)
        ImGui::TextWrapped("For a continuous surface, use a depth of at least %.2f m.", 2.f * layout_.params.voxelSize);
    } else {
      if (!hasLand) ImGui::TextWrapped("No landmass to grade. Enable Build solid tread to create geometry here.");
      else ImGui::TextWrapped("Move the centerline above or below the land to raise or cut the trail.");
      const char* modes[] = {"Both", "Subtractive", "Additive"};
      int mode = int(cfg.grading);
      if (ImGui::Combo("Grading", &mode, modes, 3)) cfg.grading = Grading(mode);
      ImGui::SetItemTooltip("Subtractive only lowers ground. Additive only raises it.");
      inspect::Reset(cfg.grading, Grading::Both);
      Distance("Vertical reach", cfg.reach, .1f, 64);
      ImGui::SetItemTooltip(
          "Limit changes above and below the tread. Keep reach smaller than the separation between stacked trails.");
    }
    bool relative = cfg.relative;
    ImGui::BeginDisabled(!hasLand && !relative);
    if (ImGui::Checkbox("Follow land at control points", &relative)) {
      const auto frame = shapeView_[s.id].frame;
      for (size_t i = 0; i < points.size(); ++i) {
        auto q = frame.ToWorld(points[i]);
        q.y += (relative ? -1.f : 1.f) * Reference(shapeSdf_ ? shapeSdf_->Land() : nullptr, q);
        points[i] = frame.ToLocal(q);
      }
      cfg.relative = relative;
    }
    ImGui::EndDisabled();
    if (points.size() >= 3) ImGui::Checkbox("Closed loop", &s.closedPath);
    if (!s.closedPath && points.size() > 2 && ImGui::Button("Even grade between ends")) {
      const auto frame = shapeView_[s.id].frame;
      std::vector<float> distance(points.size());
      const auto first = PointWorld(s, frame, 0), last = PointWorld(s, frame, int(points.size()) - 1);
      for (size_t i = 1; i < points.size(); ++i) {
        const auto delta = frame.rot * (points[i] - points[i - 1]);
        distance[i] = distance[i - 1] + glm::length(glm::vec2(delta.x, delta.z));
      }
      if (distance.back() > .01f)
        for (int i = 1; i + 1 < int(points.size()); ++i) {
          auto p = PointWorld(s, frame, i);
          p.y = glm::mix(first.y, last.y, distance[i] / distance.back());
          points[i] = PointLocal(s, frame, p);
        }
    }
    Profile(cfg.profile);
  }
  MaterialPicker(land ? "Surface material" : "Trail material", cfg.material, app.scene.materials, true);
  ImGui::SeparatorText(land ? "Boundary" : "Centerline");
  ImGui::TextWrapped(land ? "Drag a point or use W for axes. Alt-drag copies it. Shift-click near an edge to insert."
                          : "Drag a point or use W for axes. Alt-drag copies it. Shift-click with an end selected to extend it.");
  if (ImGui::Button("Whole shape")) pathPoint_ = -1;
  ImGui::SameLine();
  ImGui::BeginDisabled(points.size() < 2 || !CanAddTerrainPoint(layout_, s));
  if (ImGui::Button("Add point")) {
    const int n = int(points.size());
    const int at = pathPoint_ >= 0 && pathPoint_ < n ? pathPoint_ + 1 : n;
    const auto p = at < n || land || s.closedPath ? (points[at - 1] + points[at % n]) * .5f : 2.f * points.back() - points[n - 2];
    Insert(s, at, p);
    pathPoint_ = at;
  }
  ImGui::EndDisabled();
  for (int i = 0; i < int(points.size()); ++i) {
    ImGui::PushID(i);
    const auto name = "Point " + std::to_string(i + 1);
    if (ImGui::Selectable(name.c_str(), pathPoint_ == i)) {
      pathPoint_ = i;
      bevelMode_ = false;
    }
    if (pathPoint_ == i) {
      inspect::Inspect("local position", points[i]);
      if (!land) {
        bool enabled = i < int(cfg.overrides.size()) && cfg.overrides[i].enabled;
        if (ImGui::Checkbox("Override cross-section", &enabled)) {
          cfg.overrides.resize(points.size());
          cfg.overrides[i].enabled = enabled;
          cfg.overrides[i].profile = cfg.profile;
        }
        if (enabled) Profile(cfg.overrides[i].profile);
      }
      if (points.size() > ((land || s.closedPath) ? 3u : 2u) && ImGui::SmallButton("Remove point")) RemoveTerrainPoint(s);
    }
    ImGui::PopID();
  }
}

void CarverEditor::TerrainOutline(const Shape& s, const ShapeFrame& frame, bool selected) const
{
  const bool land = s.terrain.kind == TerrainKind::Landmass;
  const auto* compiled = shapeSdf_ && shapeSdf_->Land() ? shapeSdf_->Land()->Find(s.id) : nullptr;
  const Im3d::Color edge(.26f, .9f, .77f, selected ? 1.f : .5f), guide(1.f, .73f, .25f, .85f);
  Im3d::BeginLines();
  auto line = [&](glm::vec3 a, glm::vec3 b, Im3d::Color c) {
    for (auto p : {a, b}) Im3d::Vertex({p.x, p.y, p.z}, selected ? 2.f : 1.f, c);
  };
  const int n = int(s.pathPoints.size());
  for (int i = 0; i < n; ++i) {
    auto p = PointWorld(s, frame, i);
    if (i + 1 < n || land || s.closedPath) line(p, PointWorld(s, frame, (i + 1) % n), edge);
    if (land && selected) line(p, {p.x, frame.origin.y - s.terrain.depth, p.z}, guide);
  }
  if (selected && !land) {
    auto outlineSpan = [&](glm::vec3 a, glm::vec3 b, const TrailProfile& start, const TrailProfile& end) {
      const auto d = b - a;
      if (d.x * d.x + d.z * d.z < 1e-8f) return;
      const auto side = glm::normalize(glm::vec3(-d.z, 0, d.x));
      auto rim = [&](glm::vec3 p, const TrailProfile& profile, float sign) {
        return p + (side + glm::vec3(0, std::tan(glm::radians(profile.bankDeg)), 0)) * (sign * .5f * profile.width);
      };
      for (float sign : {-1.f, 1.f}) {
        const auto topA = rim(a, start, sign), topB = rim(b, end, sign);
        line(topA, topB, guide);
        if (s.terrain.solidPath) {
          const auto down = glm::vec3(0, s.terrain.depth, 0);
          const auto baseA = topA + side * (sign < 0 ? -start.left : start.right) - down;
          const auto baseB = topB + side * (sign < 0 ? -end.left : end.right) - down;
          line(baseA, baseB, edge);
          line(topA, baseA, edge);
          line(topB, baseB, edge);
        }
      }
    };
    if (compiled) {
      for (const auto& span : compiled->spans) outlineSpan(span.a, span.b, span.start, span.end);
    } else {
      // The placement ghost has no compiled field yet.
      for (int i = 1; i < n; ++i)
        outlineSpan(PointWorld(s, frame, i - 1), PointWorld(s, frame, i), s.terrain.profile, s.terrain.profile);
    }
  }
  Im3d::End();
}
} // namespace cave
