// Carver: wall paths on passages. A wall path reshapes one side of the
// passage's cross-section (left wall, right wall, ceiling) at a distance
// along it, fading back to the normal section over its falloff.
#include "CarverEditor.h"

#include <live/EditorUi.h>

#include <carver/PassageGeometry.h>
#include <carver/PassageSection.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace cave {

using namespace carver;

namespace {

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

bool ToScreen(const App& app, const glm::vec3& p, glm::vec2& out) { return app.WorldToPixels(p, out); }

glm::vec3 SectionToWorld(const CenterlineSample& c, glm::vec2 local) { return c.p + c.b * local.x + c.n * local.y; }

void SortByAcross(PassageWallPath& wp)
{
  std::sort(wp.profile.begin(), wp.profile.end(), [](const glm::vec2& a, const glm::vec2& b) { return a.x < b.x; });
}

}  // namespace

PassageWallPath* CarverEditor::SelectedPassageWall()
{
  Passage* p = SelectedPassage();
  if (!p || passageWall_ < 0 || passageWall_ >= static_cast<int>(p->wallPaths.size())) return nullptr;
  return &p->wallPaths[passageWall_];
}

glm::vec3 CarverEditor::PassageWallPointWorld(const Passage& p, const PassageWallPath& wp, glm::vec2 point) const
{
  const CenterlineSample c = CenterlineAt(PathOf(p).line, wp.dist);
  const float theta = SideTheta(wp.side, point.x);
  const glm::vec2 local = EllipsePoint(c.halfWidth, c.height, theta) + EllipseInwardNormal(c.halfWidth, c.height, theta) * point.y;
  return SectionToWorld(c, local);
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------
void CarverEditor::PassageWallSection(Passage& p)
{
  ImGui::SeparatorText("Wall paths");
  ImGui::TextDisabled("Alt+click a wall or the ceiling of this passage to add one.");
  for (int i = 0; i < static_cast<int>(p.wallPaths.size()); ++i) {
    ImGui::PushID(i);
    char label[96];
    std::snprintf(label, sizeof(label), "%s at %.1f m", boost::describe::enum_to_string(p.wallPaths[i].side, "?"), p.wallPaths[i].dist);
    if (ImGui::Selectable(label, i == passageWall_)) {
      passageWall_ = i;
      passageWallPoint_ = -1;
    }
    ImGui::PopID();
  }
  PassageWallPath* wp = SelectedPassageWall();
  if (!wp) return;
  ImGui::PushID("pwall");
  const std::vector<CenterlineSample> S = PathOf(p).line;
  ImGui::SliderFloat(ui::Label("distance along (m)"), &wp->dist, 0.0f, S.empty() ? 1.0f : S.back().dist);
  int side = static_cast<int>(wp->side);
  if (ImGui::Combo(ui::Label("side"), &side, "Left wall\0Right wall\0Ceiling\0")) wp->side = static_cast<PassageSide>(side);
  ImGui::DragFloat(ui::Label("falloff (m)"), &wp->falloff, 0.05f, 0.1f, 50.0f);
  ImGui::TextDisabled("Profile across the side: drag | double-click adds | right-click removes");
  if (PassageWallCanvas(*wp)) SortByAcross(*wp);
  if (ImGui::Button("Delete wall path")) {
    p.wallPaths.erase(p.wallPaths.begin() + passageWall_);
    passageWall_ = passageWallPoint_ = -1;
  }
  ImGui::PopID();
}

// Across the side (0 = floor edge, or right shoulder for the ceiling) to the
// right; inward offset up (push in) or down (carve out).
bool CarverEditor::PassageWallCanvas(PassageWallPath& wp)
{
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 size(width, width * 0.55f);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("pwcanvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hovered = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float oMin = -2.5f, oMax = 2.0f;
  auto toScreen = [&](glm::vec2 q) {
    return ImVec2(origin.x + q.x * size.x, origin.y + size.y - (q.y - oMin) / (oMax - oMin) * size.y);
  };
  auto fromScreen = [&](ImVec2 s) {
    return glm::vec2(glm::clamp((s.x - origin.x) / size.x, 0.0f, 1.0f), oMin + (origin.y + size.y - s.y) / size.y * (oMax - oMin));
  };
  dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(25, 25, 28, 255));
  for (int m = static_cast<int>(oMin); m <= static_cast<int>(oMax); ++m)
    dl->AddLine(toScreen({0, static_cast<float>(m)}), toScreen({1, static_cast<float>(m)}),
                m == 0 ? IM_COL32(130, 130, 130, 255) : IM_COL32(50, 50, 55, 255));
  dl->AddText(toScreen({0.01f, oMax - 0.05f}), IM_COL32(150, 150, 150, 255), "pushes in");
  dl->AddText(toScreen({0.01f, oMin + 0.45f}), IM_COL32(150, 150, 150, 255), "carved out");

  MonotoneCubic curve;
  curve.Build(wp.profile);
  ImVec2 prev = toScreen({0, curve.Eval(0)});
  for (float a = 0.02f; a <= 1.0f; a += 0.02f) {
    const ImVec2 cur = toScreen({a, curve.Eval(a)});
    dl->AddLine(prev, cur, IM_COL32(255, 200, 60, 255), 2.5f);
    prev = cur;
  }
  bool changed = false;
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  int near = -1;
  for (int i = 0; i < static_cast<int>(wp.profile.size()); ++i) {
    const ImVec2 s = toScreen(wp.profile[i]);
    if (std::hypot(s.x - mouse.x, s.y - mouse.y) < 8.0f) near = i;
    dl->AddCircleFilled(s, i == passageWallPoint_ ? 6.0f : 4.5f, i == passageWallPoint_ ? IM_COL32(255, 255, 0, 255) : IM_COL32(255, 255, 255, 255));
  }
  int& dragging = canvasDrag_;
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && near >= 0) {
    dragging = near;
    passageWallPoint_ = near;
  }
  if (dragging >= 0 && dragging < static_cast<int>(wp.profile.size())) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      const glm::vec2 q = fromScreen(mouse);
      if (q != wp.profile[dragging]) {
        wp.profile[dragging] = q;
        changed = true;
      }
    } else {
      dragging = -1;
    }
  }
  if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && near < 0) {
    wp.profile.push_back(fromScreen(mouse));
    changed = true;
  }
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && near >= 0 && wp.profile.size() > 2) {
    wp.profile.erase(wp.profile.begin() + near);
    passageWallPoint_ = -1;
    changed = true;
  }
  return changed;
}

// ---------------------------------------------------------------------------
// 3D
// ---------------------------------------------------------------------------
void CarverEditor::PassageWallOverlay(App& app)
{
  const Passage* p = SelectedPassage();
  if (!p || p->wallPaths.empty()) return;
  const bool all = app.view.show.passageWalls;  // else only the selected wall path
  const std::vector<CenterlineSample> S = PathOf(*p).line;
  PassageWallOffsets offsets;
  offsets.Build(*p);
  for (int i = 0; i < static_cast<int>(p->wallPaths.size()); ++i) {
    const PassageWallPath& wp = p->wallPaths[i];
    const bool selected = i == passageWall_;
    if (!selected && !all) continue;
    const CenterlineSample c = CenterlineAt(S, wp.dist);
    // The section as it will be there (all wall paths combined), upper half.
    const std::vector<glm::vec2> curve = SectionCurve(offsets, wp.dist, c.halfWidth, c.height, 96);
    Im3d::PushColor(selected ? Im3d::Color(1.0f, 0.8f, 0.25f, 1.0f) : Im3d::Color(0.4f, 0.9f, 1.0f, 0.8f));
    Im3d::PushSize(Px(selected ? 3.0f : 2.0f));
    Im3d::BeginLineStrip();
    for (int k = 0; k <= 48; ++k) Im3d::Vertex(I3(SectionToWorld(c, curve[k])));
    Im3d::End();
    Im3d::PopSize();
    Im3d::BeginPoints();
    Im3d::Vertex(I3(PassageWallPointWorld(*p, wp, {0.5f, 0.0f})), selected && passageWallPoint_ == kWallBase ? Px(16.0f) : Px(12.0f), Im3d::GetColor());
    if (selected)
      for (int k = 0; k < static_cast<int>(wp.profile.size()); ++k)
        Im3d::Vertex(I3(PassageWallPointWorld(*p, wp, wp.profile[k])), k == passageWallPoint_ ? Px(13.0f) : Px(9.0f),
                     k == passageWallPoint_ ? Im3d::Color(1, 1, 0, 1) : Im3d::Color(1, 1, 1, 1));
    Im3d::End();
    Im3d::PopColor();
  }
}

// A profile point moves within the cross-section plane: its angle gives
// `across`, its distance from the plain wall gives the offset. The base slides
// the wall path along the passage.
void CarverEditor::PassageWallHandles(Passage& p)
{
  PassageWallPath* wp = SelectedPassageWall();
  if (!wp) return;
  const std::vector<CenterlineSample> S = PathOf(p).line;
  if (passageWallPoint_ == kWallBase) {
    glm::vec3 w = PassageWallPointWorld(p, *wp, {0.5f, 0.0f});
    if (Im3d::GizmoTranslation("carver_pwall_base", &w.x)) {
      float best = 1e30f;
      for (const CenterlineSample& smp : S)
        if (glm::distance(smp.p, w) < best) {
          best = glm::distance(smp.p, w);
          wp->dist = smp.dist;
        }
    }
    return;
  }
  if (passageWallPoint_ < 0 || passageWallPoint_ >= static_cast<int>(wp->profile.size())) return;
  glm::vec3 w = PassageWallPointWorld(p, *wp, wp->profile[passageWallPoint_]);
  if (!Im3d::GizmoTranslation("carver_pwall_point", &w.x)) return;
  const CenterlineSample c = CenterlineAt(S, wp->dist);
  const glm::vec2 local(glm::dot(w - c.p, c.b), glm::dot(w - c.p, c.n));
  // Nearest point of the plain section on this side.
  float bestAcross = 0.0f, best = 1e30f;
  for (int k = 0; k <= 64; ++k) {
    const float across = k / 64.0f;
    const float d = glm::distance(local, EllipsePoint(c.halfWidth, c.height, SideTheta(wp->side, across)));
    if (d < best) {
      best = d;
      bestAcross = across;
    }
  }
  const float theta = SideTheta(wp->side, bestAcross);
  const float offset = glm::dot(local - EllipsePoint(c.halfWidth, c.height, theta), EllipseInwardNormal(c.halfWidth, c.height, theta));
  const glm::vec2 moved(bestAcross, offset);
  wp->profile[passageWallPoint_] = moved;
  SortByAcross(*wp);
  passageWallPoint_ = static_cast<int>(std::find(wp->profile.begin(), wp->profile.end(), moved) - wp->profile.begin());
}

// Alt+click near the selected passage: a wall path on the side nearest the
// cursor, at that distance, flat (nothing changes until it is edited).
bool CarverEditor::AddPassageWallAtCursor(App& app, const glm::vec2& mouse)
{
  Passage* p = SelectedPassage();
  if (!p) return false;
  const std::vector<CenterlineSample> S = PathOf(*p).line;
  float best = 60.0f * SDL_GetWindowDisplayScale(app.window);
  const CenterlineSample* at = nullptr;
  PassageSide side = PassageSide::Left;
  for (const CenterlineSample& smp : S)
    for (PassageSide sd : {PassageSide::Left, PassageSide::Right, PassageSide::Ceiling}) {
      const float theta = SideTheta(sd, 0.5f);
      glm::vec2 s;
      if (!ToScreen(app, SectionToWorld(smp, EllipsePoint(smp.halfWidth, smp.height, theta)), s)) continue;
      const float d = glm::distance(s, mouse);
      if (d < best) {
        best = d;
        at = &smp;
        side = sd;
      }
    }
  if (!at) return false;
  PassageWallPath wp;
  wp.id = layout_.NewId();
  wp.dist = at->dist;
  wp.side = side;
  wp.profile = {{0.0f, 0.0f}, {0.5f, 0.0f}, {1.0f, 0.0f}};
  p->wallPaths.push_back(wp);
  passageWall_ = static_cast<int>(p->wallPaths.size()) - 1;
  passageWallPoint_ = 1;
  return true;
}

}  // namespace cave
