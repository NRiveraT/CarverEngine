// Carver: wall path editing (panel section, 2D profile canvas, 3D overlay and
// handles). A wall path is a profile curve in the wall's vertical plane at a
// position s along the chamber's footprint outline.
#include "CarverEditor.h"

#include <live/EditorUi.h>

#include <carver/Profile.h>
#include <carver/Sdf.h>
#include <live/Inspector.h>

#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace cave {

using namespace carver;

namespace {

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

// Where a wall path stands: its base on the floor outline, the inward
// horizontal direction (positive offsets) and up. Profile point (h, o) is
// base + inward * o + up * h.
struct WallFrame {
  glm::vec3 base, inward, up;
  glm::vec3 At(float h, float o) const { return base + inward * o + up * h; }
};

WallFrame FrameAt(const Chamber& c, float s)
{
  const std::vector<glm::vec2> outline = ChamberOutline(c);
  glm::vec2 p, outward;
  OutlineAt(outline, s, p, outward);
  glm::vec3 x, z;
  ChamberBasis(c, x, z);
  WallFrame f;
  f.base = FootprintToWorld(c, p);
  f.inward = -glm::normalize(x * outward.x + z * outward.y);
  f.up = glm::normalize(c.up);
  return f;
}

void SortProfile(WallPath& wp)
{
  std::sort(wp.profile.begin(), wp.profile.end(), [](const glm::vec2& a, const glm::vec2& b) { return a.x < b.x; });
}

}  // namespace

WallPath* CarverEditor::SelectedWallPath()
{
  Chamber* c = SelectedChamber();
  if (!c || wallPath_ < 0 || wallPath_ >= static_cast<int>(c->wallPaths.size())) return nullptr;
  return &c->wallPaths[wallPath_];
}

void CarverEditor::SelectChamber(uint32_t id)
{
  if (id != chamber_) {
    wallPath_ = -1;
    wallPoint_ = -1;
  }
  chamber_ = id;
  if (id != 0) SelectShape(0);  // (SelectShape(0) leaves chambers alone)
  if (const Chamber* c = SelectedChamber()) lastChamber_ = *c;
}

float CarverEditor::ChamberInradius(const Chamber& c) const
{
  if (auto sdf = mesher_.LastSdf()) {
    CaveSdf::ChamberInfo info;
    if (sdf->FindChamber(c.id, info)) return info.inradius;
  }
  return c.radius;  // not built yet
}

// A new wall path starts as a copy of the wall as it is there, so adding one
// changes nothing until it is edited.
void CarverEditor::AddWallPathAt(Chamber& c, float s)
{
  const float W = ChamberInradius(c);
  const float ds = EffectiveDomeStart(layout_, c);
  ChamberProfiles current;
  current.Build(c, ds, W, OutlineLength(ChamberOutline(c)));
  WallPath wp;
  wp.id = layout_.NewId();
  wp.s = s - std::floor(s);
  const float top = std::max(ds, 2.0f);
  for (float h : {0.0f, 0.5f * top, top}) wp.profile.push_back({h, current.Offset(wp.s, h)});
  c.wallPaths.push_back(wp);
  wallPath_ = static_cast<int>(c.wallPaths.size()) - 1;
  wallPoint_ = -1;
  scrollToWallPath_ = true;
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------
void CarverEditor::WallPathSection(Chamber& c)
{
  ImGui::SeparatorText("Wall paths");
  ImGui::TextDisabled(c.wallPaths.empty() ? "None: default walls. Alt+click the outline to add one (it shapes the whole chamber)."
                                          : "Alt+click the outline to add another; click a base or point to edit in 3D");
  for (int i = 0; i < static_cast<int>(c.wallPaths.size()); ++i) {
    ImGui::PushID(i);
    char label[64];
    std::snprintf(label, sizeof(label), "Wall path %d  (s %.2f, %zu points)", i + 1, c.wallPaths[i].s, c.wallPaths[i].profile.size());
    if (ImGui::Selectable(label, i == wallPath_)) {
      wallPath_ = i;
      wallPoint_ = -1;
    }
    ImGui::PopID();
  }
  if (ImGui::Button("Add wall path")) {
    // At the selected footprint point, or at s = 0.
    float s = 0.0f;
    if (footprintPoint_ >= 0 && footprintPoint_ < static_cast<int>(c.footprint.size()))
      s = OutlineParam(ChamberOutline(c), c.footprint[footprintPoint_]);
    AddWallPathAt(c, s);
  }
  WallPath* wp = SelectedWallPath();
  if (!wp) return;
  if (scrollToWallPath_) {
    ImGui::SetScrollHereY(0.0f);
    scrollToWallPath_ = false;
  }
  ImGui::PushID("wallpath");
  ImGui::SliderFloat(ui::Label("position s"), &wp->s, 0.0f, 1.0f);
  ImGui::DragFloat(ui::Label("local height"), &wp->height, 0.05f, 0.0f, 100.0f, wp->height > 0.0f ? "%.2f m" : "chamber's");
  ImGui::DragFloat(ui::Label("blend width (m)"), &wp->blend, 0.05f, 0.01f, 100.0f);
  if (c.wallPaths.size() == 1) ImGui::TextDisabled("Only wall path: it is the profile of the whole chamber.");
  else ImGui::TextDisabled("Blends with its neighbours halfway between them.");
  ImGui::TextDisabled("Profile: drag points | double-click adds | right-click removes");
  if (ProfileCanvas(*wp, c)) SortProfile(*wp);
  if (ImGui::Button("Delete wall path")) {
    c.wallPaths.erase(c.wallPaths.begin() + wallPath_);
    wallPath_ = -1;
    wallPoint_ = -1;
  }
  ImGui::PopID();
}

// The profile as a cross-section: room to the right (inward offsets),
// rock to the left, height up. Grey: the default profile; yellow: this one.
bool CarverEditor::ProfileCanvas(WallPath& wp, const Chamber& c)
{
  const float W = ChamberInradius(c);
  const float ds = EffectiveDomeStart(layout_, c);
  const WallProfile own = WallProfile::FromPath(wp, W, c.height);
  const WallProfile def = WallProfile::Default(ds, W, c.height);

  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 size(width, width * 0.8f);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("profile", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hovered = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();

  // View: offset -3 .. W, height 0 .. top + 1.
  const float oMin = -3.0f, oMax = std::max(W, 4.0f);
  const float hMax = std::max(own.H, def.H) + 1.0f;
  const float scale = std::min(size.x / (oMax - oMin), size.y / hMax);
  auto toScreen = [&](float h, float o) { return ImVec2(origin.x + (o - oMin) * scale, origin.y + size.y - h * scale); };
  auto fromScreen = [&](ImVec2 p) { return glm::vec2((origin.y + size.y - p.y) / scale, (p.x - origin.x) / scale + oMin); };

  dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(25, 25, 28, 255));
  for (int m = static_cast<int>(std::ceil(oMin)); m <= static_cast<int>(oMax); ++m)
    dl->AddLine(toScreen(0, static_cast<float>(m)), toScreen(hMax, static_cast<float>(m)), m == 0 ? IM_COL32(120, 120, 120, 255) : IM_COL32(50, 50, 55, 255));
  for (int m = 0; m <= static_cast<int>(hMax); ++m)
    dl->AddLine(toScreen(static_cast<float>(m), oMin), toScreen(static_cast<float>(m), oMax), IM_COL32(50, 50, 55, 255));
  dl->AddText(toScreen(hMax - 0.2f, oMin + 0.1f), IM_COL32(150, 150, 150, 255), "rock");
  dl->AddText(toScreen(hMax - 0.2f, oMax - 1.5f), IM_COL32(150, 150, 150, 255), "room");

  auto drawProfile = [&](const WallProfile& p, ImU32 color, float thickness) {
    ImVec2 prev = toScreen(0, p.Offset(0));
    for (float h = 0.05f; h <= p.H; h += 0.05f) {
      const float o = p.Offset(h);
      if (o > W) break;
      const ImVec2 cur = toScreen(h, o);
      dl->AddLine(prev, cur, color, thickness);
      prev = cur;
    }
  };
  drawProfile(def, IM_COL32(130, 130, 130, 200), 1.5f);
  drawProfile(own, IM_COL32(255, 200, 60, 255), 2.5f);

  // Points: drag, add (double-click), remove (right-click).
  bool changed = false;
  int& dragging = canvasDrag_;
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  int hoveredPoint = -1;
  for (int i = 0; i < static_cast<int>(wp.profile.size()); ++i) {
    const ImVec2 p = toScreen(wp.profile[i].x, wp.profile[i].y);
    const bool near = std::hypot(p.x - mouse.x, p.y - mouse.y) < 8.0f;
    if (near) hoveredPoint = i;
    dl->AddCircleFilled(p, near || i == dragging ? 6.0f : 4.5f, i == wallPoint_ ? IM_COL32(255, 255, 0, 255) : IM_COL32(255, 255, 255, 255));
  }
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoveredPoint >= 0) {
    dragging = hoveredPoint;
    wallPoint_ = hoveredPoint;
  }
  if (dragging >= 0 && dragging < static_cast<int>(wp.profile.size())) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      glm::vec2 q = fromScreen(mouse);
      q.x = std::max(q.x, 0.0f);
      q.y = glm::clamp(q.y, oMin, W);
      if (q != wp.profile[dragging]) {
        wp.profile[dragging] = q;
        changed = true;
      }
    } else {
      dragging = -1;
    }
  }
  if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hoveredPoint < 0) {
    glm::vec2 q = fromScreen(mouse);
    q.x = std::max(q.x, 0.0f);
    wp.profile.push_back(q);
    changed = true;
  }
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hoveredPoint >= 0 && wp.profile.size() > 2) {
    wp.profile.erase(wp.profile.begin() + hoveredPoint);
    wallPoint_ = -1;
    changed = true;
  }
  return changed;
}

// ---------------------------------------------------------------------------
// 3D
// ---------------------------------------------------------------------------
void CarverEditor::WallPathOverlay(App& app)
{
  const Chamber* c = layout_.FindChamber(chamber_);
  if (!c) return;
  const bool all = app.view.show.wallPaths;  // else only the selected wall path
  const float W = ChamberInradius(*c);
  for (int i = 0; i < static_cast<int>(c->wallPaths.size()); ++i) {
    const WallPath& wp = c->wallPaths[i];
    const bool selected = i == wallPath_;
    if (!selected && !all) continue;
    const WallFrame f = FrameAt(*c, wp.s);
    const WallProfile prof = WallProfile::FromPath(wp, W, c->height);
    Im3d::PushColor(selected ? Im3d::Color(1.0f, 0.8f, 0.25f, 1.0f) : Im3d::Color(0.4f, 0.9f, 1.0f, 0.8f));
    Im3d::PushSize(Px(selected ? 3.0f : 2.0f));
    Im3d::BeginLineStrip();
    for (float h = 0.0f; h <= prof.H; h += 0.1f) {
      const float o = prof.Offset(h);
      if (o > W) break;
      Im3d::Vertex(I3(f.At(h, o)));
    }
    Im3d::End();
    Im3d::PopSize();
    Im3d::BeginPoints();
    Im3d::Vertex(I3(f.base), selected && wallPoint_ == kWallBase ? Px(16.0f) : Px(12.0f), Im3d::GetColor());  // base handle
    if (selected)
      for (int k = 0; k < static_cast<int>(wp.profile.size()); ++k)
        Im3d::Vertex(I3(f.At(wp.profile[k].x, wp.profile[k].y)), k == wallPoint_ ? Px(13.0f) : Px(9.0f),
                     k == wallPoint_ ? Im3d::Color(1, 1, 0, 1) : Im3d::Color(1, 1, 1, 1));
    Im3d::End();
    Im3d::PopColor();
  }
}

// Gizmo on the selected wall path: a profile point moves within the wall's
// vertical plane; the base slides along the outline.
void CarverEditor::WallPathHandles(Chamber& c)
{
  WallPath* wp = SelectedWallPath();
  if (!wp) return;
  const WallFrame f = FrameAt(c, wp->s);
  if (wallPoint_ == kWallBase) {
    glm::vec3 w = f.base;
    if (Im3d::GizmoTranslation("carver_wall_base", &w.x)) wp->s = OutlineParam(ChamberOutline(c), WorldToFootprint(c, w));
  } else if (wallPoint_ >= 0 && wallPoint_ < static_cast<int>(wp->profile.size())) {
    glm::vec3 w = f.At(wp->profile[wallPoint_].x, wp->profile[wallPoint_].y);
    if (Im3d::GizmoTranslation("carver_wall_point", &w.x)) {
      const glm::vec3 d = w - f.base;
      wp->profile[wallPoint_] = {std::max(glm::dot(d, f.up), 0.0f), glm::dot(d, f.inward)};
      const glm::vec2 moved = wp->profile[wallPoint_];
      SortProfile(*wp);
      wallPoint_ = static_cast<int>(std::find(wp->profile.begin(), wp->profile.end(), moved) - wp->profile.begin());
    }
  }
}

}  // namespace cave
