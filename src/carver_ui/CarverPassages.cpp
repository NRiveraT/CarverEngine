// Carver: passage editing. Connecting (with auto-routing), the passage panel,
// the 3D overlay, and handles for attach points, control points and
// per-point width/height.
#include "CarverEditor.h"

#include <live/Icons.h>

#include <live/EditorUi.h>

#include <carver/PassageGeometry.h>
#include <carver/Route.h>
#include <carver/Sdf.h>
#include <live/Inspector.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace cave {

using namespace carver;

namespace {

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

bool ToScreen(const App& app, const glm::vec3& p, glm::vec2& out) { return app.WorldToPixels(p, out); }

std::string AttachLabel(const Layout& l, const Attach& a)
{
  if (a.kind == AttachKind::Chamber)
    if (const Chamber* c = l.FindChamber(a.id)) return "chamber " + c->name;
  if (a.kind == AttachKind::Passage)
    if (const Passage* p = l.FindPassage(a.id)) return "passage " + p->name;
  return "not attached";
}

}  // namespace

// ---------------------------------------------------------------------------
namespace {

// FNV-1a over the raw bytes of what a passage's path depends on.
struct Hasher {
  uint64_t h = 1469598103934665603ull;
  void Bytes(const void* p, size_t n)
  {
    const auto* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  }
  template <class T> void Value(const T& v) { Bytes(&v, sizeof(v)); }
  template <class T> void Values(const std::vector<T>& v)
  {
    Value(v.size());
    if (!v.empty()) Bytes(v.data(), v.size() * sizeof(T));
  }
};

void HashChamber(Hasher& k, const Chamber& c)
{
  k.Value(c.pos), k.Value(c.up), k.Value(c.yawDeg), k.Value(c.radius), k.Value(c.height);
  k.Values(c.footprint);
  for (const WallPath& w : c.wallPaths) {
    k.Value(w.s), k.Value(w.height), k.Value(w.blend);
    k.Values(w.profile);
  }
}

void HashPassage(Hasher& k, const Layout& l, const Passage& p, int depth)
{
  k.Values(p.points);
  k.Value(p.width), k.Value(p.height);
  for (const Attach* a : {&p.fromAttach, &p.toAttach}) {
    k.Value(a->kind), k.Value(a->id), k.Value(a->s), k.Value(a->height);
    if (a->kind == AttachKind::Chamber) {
      if (const Chamber* c = l.FindChamber(a->id)) HashChamber(k, *c);
    } else if (a->kind == AttachKind::Passage && depth < 4) {
      if (const Passage* host = l.FindPassage(a->id)) HashPassage(k, l, *host, depth + 1);
    }
  }
}

}  // namespace

const CarverEditor::PassageCache& CarverEditor::PathOf(const Passage& p) const
{
  Hasher k;
  HashPassage(k, layout_, p, 0);
  if (pathCache_.size() > 2 * layout_.passages.size() + 8) pathCache_.clear();  // drop deleted passages
  PassageCache& c = pathCache_[p.id];
  if (c.key == k.h && !c.path.empty()) return c;
  c.key = k.h;
  c.path = PassagePath(layout_, p);
  c.line = SampleCenterline(c.path, 0.25f);
  for (int end = 0; end < 2; ++end) {
    const Attach& a = end == 0 ? p.fromAttach : p.toAttach;
    const std::vector<PassagePoint>& path = c.path;
    const glm::vec3 towards = path.size() >= 3 ? (end == 0 ? path[2].pos : path[path.size() - 3].pos) : glm::vec3(0.0f);
    glm::vec2 section(0.0f);
    if (!path.empty()) {
      const PassagePoint& e = end == 0 ? path.front() : path.back();
      section = {e.width, e.height};
    }
    c.mouth[end] = AttachGeometry(layout_, a, towards, 0, section).mouth;
  }
  return c;
}

glm::vec3 CarverEditor::EndMouth(const Passage& p, int end) const { return PathOf(p).mouth[end & 1]; }

bool CarverEditor::PointFrame(const Passage& p, int point, glm::vec3& side, glm::vec3& up) const
{
  if (point < 0 || point >= static_cast<int>(p.points.size())) return false;
  const std::vector<CenterlineSample> S = PathOf(p).line;
  float best = 1e30f;
  for (const CenterlineSample& smp : S) {
    const float d = glm::distance(smp.p, p.points[point].pos);
    if (d < best) {
      best = d;
      side = smp.b;
      up = smp.n;
    }
  }
  return best < 1e29f;
}

void CarverEditor::Route(App& app, Passage& p)
{
  const RouteResult r = RoutePassage(layout_, p);
  if (r.ok) p.points = r.points;
  routeMessage_ = r.message;
  if (r.ok && r.maxSlopeDeg > app.Dims().maxSlopeDeg) {
    char warn[160];
    std::snprintf(warn, sizeof(warn), "  Warning: %.0f deg average slope, steeper than the player's %.0f deg.", r.maxSlopeDeg,
                  app.Dims().maxSlopeDeg);
    routeMessage_ += warn;
  }
  char ms[32];
  std::snprintf(ms, sizeof(ms), " (%.1f ms)", r.ms);
  routeMessage_ += ms;
}

// "Connect to" a chamber or a passage; the new passage is routed at once.
void CarverEditor::ConnectSection(App& app, Chamber& c)
{
  struct Target {
    AttachKind kind;
    uint32_t id;
    std::string label;
  };
  std::vector<Target> targets;
  for (const Chamber& o : layout_.chambers)
    if (o.id != c.id) targets.push_back({AttachKind::Chamber, o.id, "chamber " + o.name});
  for (const Passage& p : layout_.passages) targets.push_back({AttachKind::Passage, p.id, "passage " + p.name});
  if (targets.empty()) return;
  connectTo_ = std::clamp(connectTo_, 0, static_cast<int>(targets.size()) - 1);
  if (ImGui::BeginCombo(ui::Label("connect to"), targets[connectTo_].label.c_str())) {
    for (int i = 0; i < static_cast<int>(targets.size()); ++i)
      if (ImGui::Selectable(targets[i].label.c_str(), i == connectTo_)) connectTo_ = i;
    ImGui::EndCombo();
  }
  if (ImGui::Button("Connect")) Connect(app, c.id, targets[connectTo_].kind, targets[connectTo_].id);
}

// A new passage from a chamber to another chamber, or branching off a
// passage; routed at once and selected.
void CarverEditor::Connect(App& app, uint32_t fromChamber, AttachKind kind, uint32_t target)
{
  const Chamber* from = layout_.FindChamber(fromChamber);
  if (!from) return;
  const Chamber a = *from;
  Passage p;
  if (kind == AttachKind::Chamber) {
    const Chamber* to = layout_.FindChamber(target);
    if (!to || to->id == a.id) return;
    p = MakePassage(layout_, a, *to);
  } else {
    const Passage* hostPtr = layout_.FindPassage(target);
    if (!hostPtr) return;
    // A branch: attach to the host passage at its point closest to this chamber.
    const Passage& host = *hostPtr;
    const std::vector<CenterlineSample> S = PathOf(host).line;
    float best = 1e30f, dist = 0.0f;
    glm::vec3 at = a.pos;
    for (const CenterlineSample& smp : S)
      if (glm::distance(smp.p, a.pos) < best) {
        best = glm::distance(smp.p, a.pos);
        dist = smp.dist;
        at = smp.p;
      }
    p.id = layout_.NewId();
    p.name = a.name + " - " + host.name;
    p.edges = a.edges;
    p.from = a.id;
    p.fromAttach = {AttachKind::Chamber, a.id, FacingS(a, at), 0.0f};
    p.toAttach = {AttachKind::Passage, host.id, dist, 0.0f};
  }
  if (layout_.background==Background::Empty && a.shell.Exposed()) p.shell.mode=RockMode::Exposed;
  Route(app, p);
  layout_.passages.push_back(p);
  passage_ = p.id;
  passagePoint_ = passageEnd_ = -1;
  chamber_ = 0;
  app.focusOwner = this;
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------
void CarverEditor::SelectPassage(uint32_t id)
{
  if (id != passage_) passageWall_ = -1;
  SelectShape(0);
  passage_ = id;
  passagePoint_ = passageEnd_ = passageWallPoint_ = -1;
  chamber_ = 0;
}

// Details of the selected passage.
void CarverEditor::PassageSection(App& app)
{
  Passage* p = SelectedPassage();
  if (!p) return;
  ImGui::SeparatorText((std::string(ICON_LC_SPLINE "  ") + p->name).c_str());
  ImGui::PushID("passage");
  inspect::Inspect("name", p->name);
  const std::vector<CenterlineSample> S = PathOf(*p).line;
  ImGui::Text("Length %.1f m   walk %.1f s", S.empty() ? 0.0f : S.back().dist,
              S.empty() ? 0.0f : S.back().dist / std::max(app.Dims().walkSpeed, 0.1f));

  // The two ends.
  for (int end = 0; end < 2; ++end) {
    Attach& a = end == 0 ? p->fromAttach : p->toAttach;
    ImGui::PushID(end);
    ImGui::Text("%s: %s", end == 0 ? "From" : "To", AttachLabel(layout_, a).c_str());
    if (a.kind == AttachKind::Chamber) {
      float angle = a.s * 360.0f;
      if (ImGui::DragFloat(ui::Label("position on wall (deg)"), &angle, 0.5f)) a.s = std::fmod(std::fmod(angle, 360.0f) + 360.0f, 360.0f) / 360.0f;
    } else if (a.kind == AttachKind::Passage) {
      ImGui::DragFloat(ui::Label("distance along (m)"), &a.s, 0.1f, 0.0f, 10000.0f);
    }
    if (a.kind != AttachKind::None) {
      ImGui::DragFloat(ui::Label("height on wall (m)"), &a.height, 0.05f, 0.0f, 100.0f);
      ImGui::TextDisabled("Raise it to make a ledge or drop. Drag the cyan point on the wall.");
    }
    ImGui::PopID();
  }
  ImGui::DragFloat(ui::Label("width at ends"), &p->width, 0.05f, 0.5f, 50.0f);
  inspect::Reset(p->width, inspect::Defaults<Passage>().width);
  ImGui::DragFloat(ui::Label("height at ends"), &p->height, 0.05f, 0.5f, 50.0f);
  inspect::Reset(p->height, inspect::Defaults<Passage>().height);
  EdgesRow("Edges");
  RockSetRows();
  ShellSection(p->shell);
  if (ImGui::Button("Re-route")) Route(app, *p);
  if (!routeMessage_.empty()) ImGui::TextWrapped("%s", routeMessage_.c_str());

  ImGui::TextDisabled("Shift+click the path to add a point | Del removes | the side/top dots resize a point");
  for (int i = 0; i < static_cast<int>(p->points.size()); ++i) {
    ImGui::PushID(i);
    PassagePoint& pt = p->points[i];
    const std::string label = "point " + std::to_string(i);
    if (ImGui::TreeNodeEx(label.c_str(), i == passagePoint_ ? ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Selected : 0)) {
      inspect::Members(pt);
      pt.width = std::max(pt.width, 0.5f);
      pt.height = std::max(pt.height, 0.5f);
      const bool remove = ImGui::Button("Delete");
      ImGui::TreePop();
      if (remove) {
        p->points.erase(p->points.begin() + i);
        passagePoint_ = -1;
        ImGui::PopID();
        break;
      }
    }
    ImGui::PopID();
  }
  PassageWallSection(*p);
  if (ImGui::Button("Delete passage")) {
    const uint32_t id = p->id;
    auto onThis = [&](const Attach& a) { return a.kind == AttachKind::Passage && a.id == id; };
    std::erase_if(layout_.passages, [&](const Passage& x) { return x.id == id || onThis(x.fromAttach) || onThis(x.toAttach); });  // and its branches
    passage_ = 0;
  }
  ImGui::PopID();
}

// ---------------------------------------------------------------------------
// 3D
// ---------------------------------------------------------------------------
void CarverEditor::PassageOverlay(App& app)
{
  for (const Passage& p : layout_.passages) {
    const bool selected = p.id == passage_;
    if (!selected && !app.view.show.passages) continue;
    const bool hovered =
        hover_.id == p.id && (hover_.pick == Pick::PassageLine || hover_.pick == Pick::PassagePoint || hover_.pick == Pick::Surface);
    Im3d::PushSize(Px(selected || hovered ? 3.5f : 2.0f));
    Im3d::PushColor(selected  ? Im3d::Color(1.0f, 0.75f, 0.2f, 1.0f)
                    : hovered ? Im3d::Color(0.85f, 1.0f, 0.8f, 1.0f)
                              : Im3d::Color(0.6f, 1.0f, 0.5f, 0.8f));
    Im3d::BeginLineStrip();
    for (const CenterlineSample& smp : PathOf(p).line) Im3d::Vertex(I3(smp.p + smp.n * 0.05f));
    Im3d::End();
    Im3d::BeginPoints();
    for (int i = 0; i < static_cast<int>(p.points.size()); ++i)
      Im3d::Vertex(I3(p.points[i].pos + glm::vec3(0, 0.05f, 0)), selected && i == passagePoint_ ? Px(14.0f) : Px(10.0f), Im3d::GetColor());
    Im3d::End();
    if (selected) {
      Im3d::BeginPoints();
      for (int end = 0; end < 2; ++end)
        if ((end == 0 ? p.fromAttach : p.toAttach).kind != AttachKind::None)
          Im3d::Vertex(I3(EndMouth(p, end)), end == passageEnd_ ? Px(16.0f) : Px(13.0f), Im3d::Color(0.2f, 0.9f, 1.0f, 1.0f));
      glm::vec3 side, up;
      if (passagePoint_ >= 0 && PointFrame(p, passagePoint_, side, up)) {
        const PassagePoint& pt = p.points[passagePoint_];
        Im3d::Vertex(I3(pt.pos + side * (0.5f * pt.width)), passageSize_ == 1 ? Px(12.0f) : Px(8.0f), Im3d::Color(1.0f, 0.4f, 0.4f, 1.0f));
        Im3d::Vertex(I3(pt.pos + up * pt.height), passageSize_ == 2 ? Px(12.0f) : Px(8.0f), Im3d::Color(0.4f, 0.6f, 1.0f, 1.0f));
      }
      Im3d::End();
    }
    Im3d::PopColor();
    Im3d::PopSize();
  }
}

void CarverEditor::PassageHandles(Passage& p)
{
  if (SelectedPassageWall() && passageWallPoint_ != -1) {
    PassageWallHandles(p);
    return;
  }
  if (passageEnd_ >= 0) {
    // The mouth slides along the wall (chamber) or the host passage, and up.
    Attach& a = passageEnd_ == 0 ? p.fromAttach : p.toAttach;
    glm::vec3 w = EndMouth(p, passageEnd_);
    if (Im3d::GizmoTranslation("carver_passage_end", &w.x)) {
      const Attach moved = AttachAtPoint(layout_, a.kind, a.id, w);
      a.s = moved.s;
      a.height = moved.height;
    }
    return;
  }
  if (passagePoint_ < 0 || passagePoint_ >= static_cast<int>(p.points.size())) return;
  PassagePoint& pt = p.points[passagePoint_];
  glm::vec3 side, up;
  if (passageSize_ != 0 && PointFrame(p, passagePoint_, side, up)) {
    glm::vec3 w = passageSize_ == 1 ? pt.pos + side * (0.5f * pt.width) : pt.pos + up * pt.height;
    if (Im3d::GizmoTranslation("carver_passage_size", &w.x)) {
      if (passageSize_ == 1) pt.width = std::max(2.0f * std::abs(glm::dot(w - pt.pos, side)), 0.5f);
      else pt.height = std::max(glm::dot(w - pt.pos, up), 0.5f);
    }
    return;
  }
  Im3d::GizmoTranslation("carver_passage", &pt.pos.x);
}

// Shift+click on the selected passage's path inserts a control point there.
bool CarverEditor::InsertPassagePointAtCursor(App& app)
{
  Passage* p = SelectedPassage();
  if (!p) return false;
  const std::vector<CenterlineSample> S = PathOf(*p).line;
  const glm::vec2 mouse = app.input.mousePixels;
  float best = 12.0f * SDL_GetWindowDisplayScale(app.window);
  const CenterlineSample* hit = nullptr;
  for (const CenterlineSample& smp : S) {
    glm::vec2 s;
    if (!ToScreen(app, smp.p, s)) continue;
    const float d = glm::distance(s, mouse);
    if (d < best) {
      best = d;
      hit = &smp;
    }
  }
  if (!hit) return false;
  // Path index = control point index + 2 when the start is attached (inside, lead-in).
  const int offset = p->fromAttach.kind != AttachKind::None ? 2 : 0;
  const int at = std::clamp(hit->span + 1 - offset, 0, static_cast<int>(p->points.size()));
  PassagePoint q;
  q.pos = hit->p;
  q.width = 2.0f * hit->halfWidth;
  q.height = hit->height;
  p->points.insert(p->points.begin() + at, q);
  passagePoint_ = at;
  passageEnd_ = -1;
  passageSize_ = 0;
  return true;
}

}  // namespace cave
