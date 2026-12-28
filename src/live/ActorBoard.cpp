// The actor editor's Logic Board, the Viewport's view, Compile and the Level
// window (see PlayerEditor.h).
#include "PlayerEditor.h"
#include "ActorEdits.h"
#include "LiveEditor.h"
#include <game/Fragments.h>
#include "RootMotion.h"
#include <engine/scene/MoveLibrary.h>

#include <game/Gameplay.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/Inspector.h>  // after PlayerEditor.h, which declares Inspect(ActionRef)

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>
#include <imgui_stdlib.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <live/TagField.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace cave {

namespace {



// --- Logic board nodes: the type, then only the parameters that type uses. ----
// Which types an actor may use comes from LogicEventAllowed / LogicActionAllowed
// (game/ActorAsset.h), the same test the runtime applies; nothing is listed here.

// A combo of the enumerators `allowed` accepts. A value it rejects (from a
// file) is still shown as the current one, so it can be changed.
template <class E, class Allowed>
void AllowedCombo(const char* label, E& value, Allowed allowed)
{
  auto display = [](E v) -> const char* {
    if constexpr (std::is_same_v<E,LogicActionType>) {
      if (v == LogicActionType::SetPlayerLight) return "Set Light";
      if (v == LogicActionType::TogglePlayerLight) return "Toggle Light";
    }
    // "SetCheckpoint" reads "Set Checkpoint".
    static std::map<E,std::string> words;
    auto& text = words[v];
    if (text.empty())
      for (const char* c = boost::describe::enum_to_string(v,"?"); *c; ++c) {
        if (!text.empty() && *c >= 'A' && *c <= 'Z') text += ' ';
        text += *c;
      }
    return text.c_str();
  };
  ImGui::SetNextItemWidth(-1.f);
  if (!ImGui::BeginCombo(label,display(value))) return;
  boost::mp11::mp_for_each<boost::describe::describe_enumerators<E>>([&](auto D) {
    if (!allowed(D.value)) return;
    ImGui::PushID(static_cast<int>(D.value));
    if (ImGui::Selectable(display(D.value),value == D.value)) value = D.value;
    ImGui::PopID();
  });
  ImGui::EndCombo();
}

bool Targets(const LogicActionNode& node,const PlayerLight& lamp)
{
  return node.componentId ? node.componentId == lamp.componentId :
         node.target.empty() || node.target == lamp.name;
}

void LightTarget(LogicActionNode& node,const ActorAsset& actor)
{
  bool all = !node.componentId && node.target.empty();
  std::string label = all ? "Every light" : "Missing: "+node.target;
  for (const auto& c : actor.components)
    if (auto* lamp = std::get_if<PlayerLight>(&c); lamp && !all && Targets(node,*lamp)) label = lamp->name;
  if (ImGui::BeginCombo(ui::Label("light"),label.c_str())) {
    if (ImGui::Selectable("Every light",all)) { node.target.clear(); node.componentId = 0; }
    for (int i=0;i<int(actor.components.size());++i) {
      if (auto* lamp = std::get_if<PlayerLight>(&actor.components[i])) {
        auto item = lamp->name+"  #"+std::to_string(i+1);
        if (ImGui::Selectable(item.c_str(),!all && Targets(node,*lamp))) {
          node.target = lamp->name;
          node.componentId = lamp->componentId;
        }
      }
    }
    ImGui::EndCombo();
  }
}

void EventNode(LogicEventNode& e, ActorKind kind, bool hasKey, const App& app)
{
  AllowedCombo("##eventType", e.type, [&](LogicEventType type) { return LogicEventAllowed(kind, type); });
  if (!LogicEventAllowed(kind, e.type)) {
    ImGui::TextColored(ui::kWarning, "Not an event for this kind of actor: the rule never runs. Pick another.");
    return;
  }
  switch (e.type) {
  case LogicEventType::PlayStart: ImGui::TextDisabled("Once, when Play starts."); break;
  case LogicEventType::Timer:
    inspect::Inspect("seconds", e.seconds);
    inspect::Inspect("repeat", e.repeat);
    e.seconds = std::max(e.seconds, 0.05f);
    break;
  case LogicEventType::ActionPressed:
    ImGui::SetNextItemWidth(-1.f);
    Inspect("Input", e.action);
    ImGui::InputTextWithHint("##actionName","Input action name",&e.action.name);
    if (e.action.name.empty()) ImGui::TextColored(ui::kWarning, "Pick an action.");
    else if (!hasKey) ImGui::TextColored(ui::kWarning, "No key yet: bind one on the Input tab.");
    break;
  case LogicEventType::PlayerEnter:
  case LogicEventType::PlayerLeave:
    inspect::Inspect("radius", e.radius);
    e.radius = std::max(e.radius, 0.0f);
    ImGui::TextDisabled("Metres between the player's feet and this actor.");
    break;
  case LogicEventType::Hit:
    ImGui::TextUnformatted("By (Player, Anything or a tag)");
    TagPicker(app, "who", e.who);
    inspect::Inspect("speed", e.speed);
    e.speed = std::max(e.speed, 0.0f);
    ImGui::TextDisabled(kind == ActorKind::Player ? "The player and something met faster than this (m/s)." :
                                                    "A collision box of this actor was hit faster than this (m/s).");
    break;
  case LogicEventType::PlayerRespawned: ImGui::TextDisabled("The player came back at a checkpoint."); break;
  }
}

void ActionNode(LogicActionNode& a, const ActorAsset& actor)
{
  AllowedCombo("##actionType", a.type, [&](LogicActionType type) { return LogicActionAllowed(actor.kind, type); });
  if (!LogicActionAllowed(actor.kind, a.type)) {
    ImGui::TextColored(ui::kWarning, "Not an action for this kind of actor: it does nothing. Pick another.");
    return;
  }
  switch (a.type) {
  case LogicActionType::SetMoving: inspect::Inspect("moving", a.flag); break;
  case LogicActionType::SetVisible: inspect::Inspect("visible", a.flag); break;
  case LogicActionType::SetSpeed:
    inspect::Inspect("speed", a.number);
    a.number = std::clamp(a.number, 0.0f, 100.0f);
    break;
  case LogicActionType::Teleport: inspect::Inspect("world position", a.vector); break;
  case LogicActionType::Translate: inspect::Inspect("offset", a.vector); break;
  case LogicActionType::Log: inspect::Inspect("text", a.text); break;
  case LogicActionType::SetPlayerLight:
    inspect::Inspect("on", a.flag);
    LightTarget(a, actor);
    break;
  case LogicActionType::TogglePlayerLight: LightTarget(a, actor); break;
  case LogicActionType::ToggleMoving:
  case LogicActionType::ReverseMover:
  case LogicActionType::ToggleVisible: break;
  case LogicActionType::TeleportPlayer: inspect::Inspect("world position", a.vector); break;
  case LogicActionType::LaunchPlayer:
    inspect::Inspect("velocity", a.vector);
    ImGui::TextDisabled(actor.kind == ActorKind::Player ? "m/s: X right, Y up, -Z where the player looks." : "m/s along this actor: X right, Y up, -Z ahead.");
    break;
  case LogicActionType::SetCheckpoint:
    ImGui::TextDisabled(actor.kind == ActorKind::Player ? "Where the player stands." : "At this actor, looking where it points.");
    break;
  case LogicActionType::RespawnPlayer: ImGui::TextDisabled("Back to the last checkpoint."); break;
  case LogicActionType::DamagePlayer:
    inspect::Inspect("damage", a.number);
    ImGui::Checkbox("Times the speed of the hit", &a.flag);
    ImGui::SetItemTooltip("With the event Hit: 5 damage at 4 m/s takes 20 health.");
    break;
  case LogicActionType::RestartLevel: ImGui::TextDisabled("Everything as it was when Play began."); break;
  }
}

// --- Preview drawing: unit primitives as projected lines. ---------------------
struct PreviewView {
  ImDrawList* dl = nullptr;
  glm::mat4 viewProj{1.0f};
  ImVec2 min{}, size{};
  float weight = 1.5f;  // line thickness where none is given (raised for the selection)

  bool Project(const glm::vec3& p, ImVec2& out) const
  {
    const glm::vec4 clip = viewProj * glm::vec4(p, 1.0f);
    if (clip.w <= 0.02f) return false;
    out = ImVec2(min.x + (clip.x / clip.w * 0.5f + 0.5f) * size.x, min.y + (0.5f - clip.y / clip.w * 0.5f) * size.y);
    return true;
  }
  void Line(const glm::vec3& a, const glm::vec3& b, ImU32 color, float thickness = -1.0f) const
  {
    ImVec2 pa, pb;
    if (Project(a, pa) && Project(b, pb)) dl->AddLine(pa, pb, color, thickness < 0.0f ? weight : thickness);
  }
  // A line with a head at b.
  void Arrow(const glm::vec3& a, const glm::vec3& b, ImU32 color, float head = 0.12f) const
  {
    const glm::vec3 d = b - a;
    const float length = glm::length(d);
    if (length < 1e-4f) return;
    const glm::vec3 dir = d / length;
    const glm::vec3 side = glm::normalize(glm::cross(dir, std::abs(dir.y) > 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0)));
    Line(a, b, color);
    Line(b, b - dir * head + side * head * 0.5f, color);
    Line(b, b - dir * head - side * head * 0.5f, color);
  }
  // The axes of `rotation` at p: x red, y green, z blue.
  void Triad(const glm::vec3& p, const glm::mat3& rotation, float length, int alpha = 255) const
  {
    Line(p, p + rotation[0] * length, IM_COL32(235, 80, 80, alpha), 2.0f);
    Line(p, p + rotation[1] * length, IM_COL32(110, 220, 90, alpha), 2.0f);
    Line(p, p + rotation[2] * length, IM_COL32(90, 140, 255, alpha), 2.0f);
  }
  void Text(const glm::vec3& p, ImU32 color, const char* text, float dx = 8.0f, float dy = -8.0f) const
  {
    ImVec2 at;
    if (Project(p, at)) dl->AddText(ImVec2(at.x + dx, at.y + dy), color, text);
  }
  // A circle of radius r around c in the plane of u and v, through `model`.
  void Circle(const glm::mat4& model, const glm::vec3& c, const glm::vec3& u, const glm::vec3& v, float r, ImU32 color) const
  {
    constexpr int kSegments = 24;
    glm::vec3 previous = glm::vec3(model * glm::vec4(c + u * r, 1.0f));
    for (int i = 1; i <= kSegments; ++i) {
      const float angle = glm::two_pi<float>() * static_cast<float>(i) / kSegments;
      const glm::vec3 next = glm::vec3(model * glm::vec4(c + (u * std::cos(angle) + v * std::sin(angle)) * r, 1.0f));
      Line(previous, next, color);
      previous = next;
    }
  }
  void Shape(PrimitiveShape shape, const glm::mat4& model, ImU32 color) const
  {
    const glm::vec3 x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
    const auto at = [&](float px, float py, float pz) { return glm::vec3(model * glm::vec4(px, py, pz, 1.0f)); };
    switch (shape) {
    case PrimitiveShape::Box:
      for (int i = 0; i < 4; ++i) {  // the four edges along each axis
        const float a = i & 1 ? 0.5f : -0.5f, b = i & 2 ? 0.5f : -0.5f;
        Line(at(-0.5f, a, b), at(0.5f, a, b), color);
        Line(at(a, -0.5f, b), at(a, 0.5f, b), color);
        Line(at(a, b, -0.5f), at(a, b, 0.5f), color);
      }
      break;
    case PrimitiveShape::Sphere:
      Circle(model, glm::vec3(0), x, y, 0.5f, color);
      Circle(model, glm::vec3(0), x, z, 0.5f, color);
      Circle(model, glm::vec3(0), y, z, 0.5f, color);
      break;
    case PrimitiveShape::Cylinder:
      Circle(model, glm::vec3(0, 0.5f, 0), x, z, 0.5f, color);
      Circle(model, glm::vec3(0, -0.5f, 0), x, z, 0.5f, color);
      for (int i = 0; i < 4; ++i) {
        const float px = i == 0 ? 0.5f : i == 1 ? -0.5f : 0.0f, pz = i == 2 ? 0.5f : i == 3 ? -0.5f : 0.0f;
        Line(at(px, -0.5f, pz), at(px, 0.5f, pz), color);
      }
      break;
    case PrimitiveShape::Plane:
      Line(at(-0.5f, 0, -0.5f), at(0.5f, 0, -0.5f), color);
      Line(at(0.5f, 0, -0.5f), at(0.5f, 0, 0.5f), color);
      Line(at(0.5f, 0, 0.5f), at(-0.5f, 0, 0.5f), color);
      Line(at(-0.5f, 0, 0.5f), at(-0.5f, 0, -0.5f), color);
      Line(at(-0.5f, 0, -0.5f), at(0.5f, 0, 0.5f), color);
      break;
    }
  }
};

ImU32 LineColor(const glm::vec3& albedo, float alpha = 1.0f)
{
  const glm::vec3 c = glm::mix(glm::clamp(albedo, 0.0f, 1.0f), glm::vec3(1.0f), 0.25f);  // readable on the dark panel
  return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, alpha));
}

// Project handles through the same orbit camera as the preview. Store
// the screen tangent on press so a drag cannot switch axes mid-gesture.
void TransformHandles(const PreviewView& view, Component& component, glm::vec3 pivot,const actor_edits::HandleFrame& frame,
                      int mode, int& dragAxis, glm::vec2& direction, bool hovered, bool active)
{
  auto* mesh = std::get_if<MeshPart>(&component);
  auto* lamp = std::get_if<LightComponent>(&component);
  auto* camera = std::get_if<PlayerCamera>(&component);
  auto* mover = std::get_if<Mover>(&component);
  if (!mode || (!mesh && !lamp && !camera && !mover) ||
      (mode == 2 && !mesh && !lamp) || (mode == 3 && !mesh)) return;
  ImVec2 origin;
  if (!view.Project(pivot,origin)) return;
  auto& io = ImGui::GetIO();
  const float dpi = ImGui::GetStyle().FontScaleDpi;
  const float depth = (view.viewProj*glm::vec4(pivot,1.f)).w;
  const float pixels = 0.5f*view.size.y / (depth*std::tan(glm::radians(22.5f)));
  const float length = 72.f*dpi/pixels;
  const glm::vec2 cursor(io.MousePos.x,io.MousePos.y);
  const ImU32 colors[] = {IM_COL32(255,85,85,255), IM_COL32(95,229,123,255), IM_COL32(85,155,255,255)};
  float best = 8.f*dpi;
  int hit = -1;
  glm::vec2 tangent(0.f);
  for (int axis = 0; axis < 3; ++axis) {

    const auto color = dragAxis == axis ? IM_COL32(255,224,75,255) : colors[axis];
    const auto& basis=frame.basis;
    const int segments = mode == 2 ? 48 : 1;
    auto point = [&](int i) {
      if (mode != 2) return pivot + basis[axis]*length*(i ? 1.f : 0.16f);
      const float a = i*glm::two_pi<float>()/segments;
      return pivot + length*0.8f*(basis[(axis+1)%3]*std::cos(a)+basis[(axis+2)%3]*std::sin(a));
    };
    for (int i = 0; i < segments; ++i) {
      ImVec2 a,b;
      if (!view.Project(point(i),a) || !view.Project(point(i+1),b)) continue;
      const glm::vec2 line(b.x-a.x,b.y-a.y);
      const float squared = glm::dot(line,line);
      if (squared < 0.25f) continue;
      view.dl->AddLine(a,b,color,2.5f*dpi);
      if (mode == 3) view.dl->AddRectFilled({b.x-4,b.y-4},{b.x+4,b.y+4},color);
      if (mode == 1) {
        const auto u = glm::normalize(line)*dpi;
        const ImVec2 base(b.x-11*u.x,b.y-11*u.y);
        view.dl->AddTriangleFilled(b,{base.x-5*u.y,base.y+5*u.x},{base.x+5*u.y,base.y-5*u.x},color);
      }
      const auto delta = cursor-glm::vec2(a.x,a.y);
      const float dist = glm::length(delta-line*glm::clamp(glm::dot(delta,line)/squared,0.f,1.f));
      if (dist < best) {
        hit = axis;
        best = dist;
        const float units = mode == 2 ? 360.f/segments : length*0.84f;
        tangent = line*(units/std::max(squared,mode == 2 ? 4.f : 64.f));
      }
    }
  }
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    dragAxis = hit;
    direction = tangent;
    return;
  }
  if (!active || dragAxis < 0 || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
  const float step = glm::dot(direction,glm::vec2(io.MouseDelta.x,io.MouseDelta.y));
  if (mode == 1) {
    const auto offset=frame.Offset(dragAxis,step);
    if (mesh) mesh->offset+=offset;
    if (lamp) lamp->offset+=offset;
    if (camera) {camera->offsetX+=offset.x;camera->eyeHeight+=offset.y;camera->offsetZ+=offset.z;}
    if (mover) mover->travel[dragAxis] += step;
  } else if (mode == 2) {
    auto& angles = mesh ? mesh->rotationDeg : lamp->rotationDeg;
    angles=frame.Rotate(angles,dragAxis,step);
  } else if (mesh) {
    mesh->scale[dragAxis] = std::max(0.001f,mesh->scale[dragAxis]+step);
  }
}

// CPU shaded preview with per-part depth sorting. Bound work across all parts.
void DrawPreviewMesh(const PreviewView& view,App& app,const std::string& asset,
                     PrimitiveShape shape,const glm::mat4& matrix,ImU32 color,size_t& remaining,const JointPose& pose,float seconds)
{

  auto* model=FindModel(app.scene,asset);
  const auto* mesh=asset.empty()?&UnitMesh(shape):model ? model->Geometry() : nullptr;
  if (!mesh || !remaining) return;
  std::vector<glm::mat4> palette;
  auto sample=model?EvaluatePose(*model,pose,seconds):pose;
  bool posed=mesh->skin && mesh->skin->Pose(sample,palette,sample.cursor>=0?sample.cursor:seconds*sample.speed);
  if (posed && model) {
    auto tint=ImGui::ColorConvertU32ToFloat4(color);
    if (auto* texture=app.gpu.PosePreview(ImGui::GetFrameCount(),*model,palette,view.viewProj*matrix,
        matrix,{tint.x,tint.y,tint.z,1})) {
      view.dl->AddImage((ImTextureID)(intptr_t)texture,view.min,{view.min.x+view.size.x,view.min.y+view.size.y});
      // The CPU triangle allowance remains available for other attachments.
      return;
    }
  }
  struct Face {ImVec2 a,b,c;float depth;ImU32 tint;};
  std::vector<Face> faces;
  faces.reserve(remaining);
  auto tint=ImGui::ColorConvertU32ToFloat4(color);
  const size_t triangles=mesh->indices.size()/3;
  const size_t stride=std::max(size_t(1),(triangles+remaining-1)/remaining);
  for (size_t i=0;i<triangles && remaining;i+=stride,--remaining) {
    auto corner=[&](int k) {
      auto index=mesh->indices[3*i+k];
      Vertex v;
      auto p=posed && mesh->skin->Deform(index,palette,v) ? v.position : mesh->vertices[index].position;
      return glm::vec3(matrix*glm::vec4(p,1));
    };
    auto a=corner(0),b=corner(1),c=corner(2);
    Face f;
    if (!view.Project(a,f.a) || !view.Project(b,f.b) || !view.Project(c,f.c)) continue;
    auto n=glm::cross(b-a,c-a);
    if (glm::dot(n,n)<1e-16f) continue;
    float light=.53f+.45f*glm::dot(glm::normalize(n),glm::vec3(.36f,.8f,.47f));
    f.tint=ImGui::ColorConvertFloat4ToU32({tint.x*light,tint.y*light,tint.z*light,tint.w});
    f.depth=(view.viewProj*glm::vec4((a+b+c)/3.f,1)).w;
    faces.push_back(f);
  }
  std::sort(faces.begin(),faces.end(),[](auto& a,auto& b){return a.depth>b.depth;});
  auto flags=view.dl->Flags;
  view.dl->Flags&=~ImDrawListFlags_AntiAliasedFill;
  for (auto& f:faces) view.dl->AddTriangleFilled(f.a,f.b,f.c,f.tint);
  view.dl->Flags=flags;
}

}  // namespace

#include "GameNodes.inl"
#include "BehaviorCanvas.inl"

// --- Logic ------------------------------------------------------------------------
void PlayerEditor::LogicTab(App& app)
{
  ActorAsset& actor = Current(app);
  static bool legacy = false;
  if (ImGui::RadioButton("Canvas",!legacy)) legacy = false;
  ImGui::SameLine();
  if (ImGui::RadioButton("Rules",legacy)) legacy = true;
  if (!legacy) {
    BehaviorCanvas(actor,app);
    return;
  }
  const ActorKind kind = actor.kind;
  std::vector<LogicRule>& rules = actor.logic.rules;
  const std::vector<std::string> actions = ActionNames(actor);  // this actor's own input actions
  SetActionChoices(&actions);
  const auto newAction = [&] {
    LogicActionNode node;
    node.type = Find<LightComponent>(actor) ? LogicActionType::TogglePlayerLight :
                Find<Mover>(actor) ? LogicActionType::ToggleMoving : LogicActionType::ToggleVisible;
    return node;
  };

  ImGui::TextWrapped("Rules run in order. Each instance keeps its own timers, movement and lights. Assign keys in Input.");
  ImGui::TextDisabled("An explicit light action overrides the component shortcut for that key.");

  int removeRule = -1;
  for (int r = 0; r < static_cast<int>(rules.size()); ++r) {
    LogicRule& rule = rules[static_cast<size_t>(r)];
    ImGui::PushID(r);
    if (ImGui::BeginChild("##rule", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
      ImGui::Checkbox("##enabled", &rule.enabled);
      ImGui::SetItemTooltip("Off: the rule is kept but never runs.");
      ImGui::SameLine();
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
      ImGui::InputText("##name", &rule.name);
      ImGui::SameLine();
      if (ImGui::SmallButton(ICON_LC_TRASH_2)) removeRule = r;
      ImGui::SetItemTooltip("Remove this rule");

      if (ImGui::BeginTable("##nodes", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableNextColumn();
        ImGui::TextColored(ui::kAccent, "WHEN");
        const bool hasKey = std::any_of(actor.input.bindings.begin(), actor.input.bindings.end(), [&](const InputBinding& b) {
          return b.action == rule.event.action.name && !b.key.empty();
        });
        ImGui::PushID("event");
        EventNode(rule.event, kind, hasKey, app);
        ImGui::PopID();
        ImGui::TableNextColumn();
        ImGui::TextColored(ui::kGood, "DO");
        int removeAction = -1;
        for (int i = 0; i < static_cast<int>(rule.actions.size()); ++i) {
          ImGui::PushID(i);
          if (i > 0) ImGui::Separator();
          ActionNode(rule.actions[static_cast<size_t>(i)], actor);
          if (ImGui::SmallButton(ICON_LC_X "  Remove action")) removeAction = i;
          ImGui::PopID();
        }
        if (removeAction >= 0) rule.actions.erase(rule.actions.begin() + removeAction);
        if (ImGui::SmallButton(ICON_LC_PLUS "  Add action")) rule.actions.push_back(newAction());
        ImGui::EndTable();
      }
    }
    ImGui::EndChild();
    ImGui::PopID();
  }
  if (removeRule >= 0) rules.erase(rules.begin() + removeRule);

  if (ImGui::Button(ICON_LC_PLUS "  Add rule")) {
    LogicRule rule;
    rule.name = "Rule " + std::to_string(rules.size() + 1);
    rule.actions.push_back(newAction());
    rules.push_back(std::move(rule));
  }
  SetActionChoices(nullptr);
}

// --- Viewport ---------------------------------------------------------------------
// The current actor drawn as projected lines on the panel: no GPU pass, no
// level, nothing baked. Authored state: every part where its settings put it,
// the selection brighter with its axes and numbers. Simulate (header): the
// actor runs in a world of its own: movers, timers and rules, the player's
// lights going on and off, and its keys while the cursor is over the view.
//   drag: orbit   right or middle drag: pan   wheel: zoom   click: select
//   F: frame the selection   Home: back to the whole actor
void PlayerEditor::ViewportPanel(App& app, float dt)
{
  ActorAsset& actor = Current(app);
  auto& comps = actor.components;
  const int count = static_cast<int>(comps.size());
  const bool player = actor.kind == ActorKind::Player;
  const bool hasSelection = node_ == Node::Component && selected_ >= 0 && selected_ < count;
  const auto isSelected = [&](int i) { return hasSelection && selected_ == i; };

  if (!simulate_) {
    for (int i=0;i<4;++i) {
      if (i) ImGui::SameLine();
      const char* labels[] = {"Q Select","W Move","E Rotate","R Scale"};
      if (ImGui::RadioButton(labels[i],gizmoMode_ == i)) gizmoMode_ = i;
    }
    if (ImGui::GetContentRegionAvail().x>110.f) ImGui::SameLine();
    if (gizmoMode_==3) ImGui::TextDisabled("Local scale");
    else ImGui::Checkbox("Local axes (L)",&app.view.gizmoLocal);
  }
  auto* selectedMesh=hasSelection ? std::get_if<MeshPart>(&comps[selected_]) : nullptr;
  const auto* asset=selectedMesh ? FindModel(app.scene,selectedMesh->model) : nullptr;
  const auto* geometry=asset ? asset->Geometry() : nullptr;
  const auto* rig=geometry ? geometry->skin.get() : nullptr;
  if (rig) {
    ImGui::BeginDisabled(simulate_);
    BoardPicker(*asset,selectedMesh->pose);
    if (!selectedMesh->pose.board.empty()) {
      if (auto* movement=Find<CharacterMovement>(actor)) {
        bool bound=false;
        for (auto& g:actor.logic.behaviors) for (auto& n:g.nodes)
          if (n.op==Operation::WriteField && n.binding=="MeshPart.animSpeed" &&
              n.componentId==selectedMesh->componentId) bound=true;
        if (!bound && ImGui::Button("Bind Ground Speed in Logic Board"))
          actor.logic.behaviors.push_back(MovementBinding(movement->componentId,selectedMesh->componentId));
      }
    }
    ImGui::EndDisabled();
    auto previewPose=selectedMesh->pose;
    previewPose.travel=selectedMesh->animSpeed;
    bool board=BoardFor(*asset,selectedMesh->pose)!=nullptr;
    JointPose resolved=previewPose;
    if (board) {
      // The first state stands for the set. Everything else is tried out in its window.
      const auto still=EvaluatePose(*asset,previewPose);
      if (!still.mix.empty() && !still.mix[0].plays.empty()) {
        resolved.clip=still.mix[0].plays.back().clip;
        resolved.loop=still.mix[0].plays.back().loop;
      }
      resolved.blendClip.clear();
    }
    auto& pose=board?resolved:selectedMesh->pose;
    ImGui::BeginDisabled(board);
    auto select=[&](const char* label,std::string& name,const char* empty) {
      ImGui::SetNextItemWidth(std::max(100.f,ImGui::GetContentRegionAvail().x*.34f));
      if (ImGui::BeginCombo(label,name.empty()?empty:name.c_str())) {
        if (ImGui::Selectable(empty,name.empty())) name.clear();
        for (const auto& move:MovesOf(*rig)) if (ImGui::Selectable(move.c_str(),name==move)) name=move;
        ImGui::EndCombo();
      }
    };
    ImGui::BeginDisabled(simulate_);
    select("Clip",pose.clip,"Rest pose");
    ImGui::SameLine();
    select("Blend to",pose.blendClip,"None");
    RootMotionPicker(*rig,pose);
    if (!pose.blendClip.empty()) ImGui::SliderFloat("Blend",&pose.blend,0,1,"%.2f");
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    auto key=actor.name+"/"+std::to_string(selected_)+"/"+asset->revision+"/"+pose.clip+"/"+pose.blendClip;
    if (key!=previewClipKey_) {
      previewClipKey_=key;
      clipPlaying_=!pose.clip.empty() || !pose.blendClip.empty();
      clipTime_=0;
    }
    auto* a=rig->FindClip(pose.clip);
    auto* b=rig->FindClip(pose.blendClip);
    const float duration=std::max(a?a->duration:0.f,b?b->duration:0.f);
    if ((!pose.clip.empty() && !a) || (!pose.blendClip.empty() && !b))
      ImGui::TextWrapped("Missing animation. Select a clip from the current revision.");
    ImGui::BeginDisabled(simulate_);
    if (ImGui::Button(clipPlaying_?"Pause":"Play")) {
      if (!clipPlaying_ && clipTime_*pose.speed>=duration) clipTime_=0;
      clipPlaying_=!clipPlaying_;
    }
    ImGui::SameLine();
    if (ImGui::Button("Restart")) {clipTime_=0;clipPlaying_=true;}
    ImGui::SameLine();
    ImGui::BeginDisabled(board);
    ImGui::Checkbox("Loop",&pose.loop);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    const float previousSpeed=pose.speed;
    if (ImGui::SliderFloat("Speed",&pose.speed,.05f,4.f,"%.2fx",ImGuiSliderFlags_AlwaysClamp))
      clipTime_*=previousSpeed/pose.speed;
    ImGui::EndDisabled();
    if (duration>0 && !simulate_) {
      if (clipPlaying_) clipTime_+=dt;
      float t=clipTime_*pose.speed;
      if (pose.loop && clipPlaying_) t=std::fmod(t,duration);
      else if (t>=duration) {t=duration;clipPlaying_=false;}
      ImGui::SetNextItemWidth(std::max(70.f,ImGui::GetContentRegionAvail().x-120.f));
      if (ImGui::SliderFloat("##Clip time",&t,0,duration,"%.3f s",ImGuiSliderFlags_AlwaysClamp)) {
        clipPlaying_=false;
        if (pose.loop && t==duration) t=std::nextafter(t,0.f);
        clipTime_=t/std::max(.05f,pose.speed);
      }
      ImGui::SameLine();
      ImGui::Text("%.2f / %.2f",t,duration);
    }
    ImGui::EndDisabled();
  }
  if (simulate_ && !actor.logic.behaviors.empty())
    ImGui::Checkbox("Simulate player at actor",&previewNear_);
  ImVec2 size = ImGui::GetContentRegionAvail();
  size.x = std::max(size.x, 80.0f);
  size.y = std::max(size.y, 80.0f);
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##preview", size,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();
  const ImGuiIO& io = ImGui::GetIO();
  // A press and release without a drag selects what is under the cursor.
  const bool wasDragging = dragAxis_ >= 0;
  if (!active || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragAxis_ = -1;
  if (hovered && !simulate_ && !io.WantTextInput && !io.KeyCtrl && !active) {
    if ((app.actorEditorFocused || io.WantCaptureKeyboard) && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_L,false))
      app.view.gizmoLocal=!app.view.gizmoLocal;
    const ImGuiKey keys[] = {ImGuiKey_Q,ImGuiKey_W,ImGuiKey_E,ImGuiKey_R};
    for (int i=0;i<4;++i) if (ImGui::IsKeyPressed(keys[i],false)) gizmoMode_ = i;
  }
  const bool clicked = !wasDragging && hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                       io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < 16.0f;

  // The simulation: restarted from the authored state by any edit.
  if (simulate_) {
    const auto selected=level_.ActiveActor(app);
    const auto& placements=app.scene.actors;
    const ActorInstance* focus=nullptr;
    if (!player) for (auto& p:placements) if (p.enabled && p.asset==actor.name && (!focus || p.id==selected)) focus=&p;
    const std::string source=json(actor).dump()+json(placements).dump()+json(app.scene.playerBindings).dump()+std::to_string(selected);
    LogicContext context;
    context.scene=&app.scene;
    context.objects=&app.scene.objects;
    context.placements=&placements;
    context.classes=&app.actorAssets;
    context.playerBindings=&app.scene.playerBindings;
    context.hasPlayer=previewNear_;
    context.playerPosition=focus ? focus->transform.position : glm::vec3(0);
    if (source!=previewSource_) {
      clipTime_=0;
      previewSource_=source;
      auto roster=placements;
      if (focus) std::rotate(roster.begin(),roster.begin()+(focus-placements.data()),roster.end());
      else if (!player) {
        ActorInstance one;
        one.id=1;
        while (std::any_of(roster.begin(),roster.end(),[&](auto& p){return p.id==one.id;})) ++one.id;
        one.name=one.asset=actor.name;
        roster.insert(roster.begin(),one);
      }
      previewWorld_.Begin(roster,app.actorAssets,context);
      previewPlayer_.End();
    }
    if (!simulatePaused_) {
      clipTime_+=dt;
      context.actors=&previewWorld_.Actors();
      context.targets=&previewWorld_.RuntimeTargets();
      if (hovered) {
        context.interactPressed=ActionPressed(app,app.playerAsset.input,"Interact");
        context.interactReleased=!ActionDown(app,app.playerAsset.input,"Interact");
      }
      if (hovered)  // the actor's own keys, while the cursor is over the view
        context.pressed = [&](const ActorAsset& a, const std::string& action) {
          return ActionPressed(app,a.input,action);
        };
      previewWorld_.Step(dt, context);
      if (player) previewPlayer_.Step(actor, dt, context);
    }
  }

  // The orbit centre: the middle of what the actor covers (its height, or half
  // its travel), moved by panning and by F.
  const PlayerDims dims = PlayerDimsOf(actor);
  const CharacterMovement* movement = Find<CharacterMovement>(actor);
  const PlayerCamera* camera = Find<PlayerCamera>(actor);
  glm::vec3 middle(0.0f, player ? dims.height * 0.5f : 0.0f, 0.0f);
  for (const Component& c : comps)
    if (const Mover* mover = std::get_if<Mover>(&c)) middle += mover->travel * 0.5f;
  glm::vec3 eyePoint(player && camera?camera->offsetX:0.f, player ? (camera ? camera->eyeHeight : dims.eyeHeight) : 0.f, player && camera?camera->offsetZ:0.f);
  const ActorState* state = !simulate_ ? nullptr : player ? &previewPlayer_.State() :
                            previewWorld_.Actors().empty() ? nullptr : &previewWorld_.Actors().front();
  const auto& visibleParts = state && state->asset.components.size() == comps.size() ? state->asset.components : comps;
  Transform root = state ? state->Pose() : Transform{};
  if (state && !player) root.position-=state->base.position;
  for (int i=0;player && i<int(visibleParts.size());++i)
    if (std::holds_alternative<PlayerCamera>(visibleParts[i])) {eyePoint=glm::vec3(PartTransform(visibleParts,i)[3]);break;}
  root.position += eyePoint;
  const auto model = ToMatrix(root);

  // Where each node is (the selection's gizmo, picking, F).
  const auto componentPoint = [&](int i) -> glm::vec3 {
    const Component& c = comps[static_cast<size_t>(i)];
    if (std::holds_alternative<PlayerLight>(c) || std::holds_alternative<MeshPart>(c))
      return glm::vec3(((player && UsesBodyRoot(visibleParts,i)?glm::mat4(1):model)*PartTransform(visibleParts,i))[3]);
    if (std::holds_alternative<PlayerCamera>(c)) return glm::vec3(PartTransform(visibleParts,i)[3]);
    if (std::holds_alternative<CharacterMovement>(c)) return glm::vec3(0.0f, dims.height * 0.5f, 0.0f);

    glm::vec3 from = eyePoint;  // a mover: the middle of its own leg of the path
    for (int j = 0; j < i; ++j)
      if (const Mover* before = std::get_if<Mover>(&comps[static_cast<size_t>(j)])) from += before->travel;
    return from + std::get<Mover>(c).travel;
  };
  glm::vec3 selectionPoint(0.0f);
  if (node_ == Node::Capsule) selectionPoint = glm::vec3(0.0f, dims.height * 0.5f, 0.0f);
  else if (hasSelection) selectionPoint = componentPoint(selected_);

  if (hovered && !io.WantTextInput && !simulate_) {
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
      previewPan_ = selectionPoint - middle;
      previewDistance_ = std::clamp(previewDistance_, 1.5f, 4.0f);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) {
      previewPan_ = glm::vec3(0.0f);
      previewDistance_ = 6.0f;
    }
  }
  const float yaw = glm::radians(previewYawDeg_), pitch = glm::radians(previewPitchDeg_);
  const glm::vec3 away(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw));
  if (active && dragAxis_ < 0 && !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    const ImVec2 drag = io.MouseDelta;
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      previewYawDeg_ -= drag.x * 0.4f;
      previewPitchDeg_ = std::clamp(previewPitchDeg_ + drag.y * 0.4f, -85.0f, 85.0f);
    } else {
      const glm::vec3 right = glm::normalize(glm::cross(-away, glm::vec3(0, 1, 0)));
      const glm::vec3 up = glm::cross(right, -away);
      previewPan_ += (-right * drag.x + up * drag.y) * previewDistance_ * 0.0015f;
    }
  }
  if (hovered && ImGui::IsMouseDown(ImGuiMouseButton_Right) && !io.WantTextInput) {
    auto move=[&](ImGuiKey key){return ImGui::IsKeyDown(key)?1.f:0.f;};
    auto right=glm::normalize(glm::cross(-away,glm::vec3(0,1,0)));
    previewPan_+=(right*(move(ImGuiKey_D)-move(ImGuiKey_A))+
      away*(move(ImGuiKey_S)-move(ImGuiKey_W))+glm::vec3(0,move(ImGuiKey_E)-move(ImGuiKey_Q),0))*dt*previewDistance_;
  }
  if (hovered) previewDistance_ = std::clamp(previewDistance_ * (1.0f - 0.1f * io.MouseWheel), 0.6f, 60.0f);
  const glm::vec3 target = middle + previewPan_;
  const glm::vec3 eye = target + previewDistance_ * away;

  PreviewView view;
  view.dl = ImGui::GetWindowDrawList();
  view.min = min;
  view.size = size;
  view.viewProj = glm::perspective(glm::radians(45.0f), size.x / size.y, 0.05f, 200.0f) * glm::lookAt(eye, target, glm::vec3(0, 1, 0));
  const ImVec2 max(min.x + size.x, min.y + size.y);
  view.dl->AddRectFilled(min, max, IM_COL32(18, 18, 20, 255), 4.0f);
  view.dl->PushClipRect(min, max, true);

  // Ground: a 1 m grid, the axes brighter.
  for (int i = -5; i <= 5; ++i) {
    const float f = static_cast<float>(i);
    const ImU32 color = i == 0 ? IM_COL32(110, 110, 110, 255) : IM_COL32(52, 52, 56, 255);
    view.Line({f, 0, -5}, {f, 0, 5}, color, 1.0f);
    view.Line({-5, 0, f}, {5, 0, f}, color, 1.0f);
  }
  // The actor's origin; its axes in full while the actor itself is selected.
  const glm::mat3 unit(1.0f);
  view.Triad(glm::vec3(0.0f), unit, node_ == Node::Root ? 0.6f : 0.25f, node_ == Node::Root ? 255 : 120);
  if (node_ == Node::Root) view.Text(glm::vec3(0.0f), IM_COL32(235, 235, 235, 255), (actor.name + "  origin 0, 0, 0").c_str(), 10.0f, 6.0f);

  // What a click can select: a point on the panel for each node.
  struct Pick {
    ImVec2 at;
    Node node;
    int component;
  };
  std::vector<Pick> picks;
  const auto pick = [&](const glm::vec3& p, Node node, int component) {
    ImVec2 at;
    if (view.Project(p, at)) picks.push_back({at, node, component});
  };
  pick(glm::vec3(0.0f), Node::Root, -1);
  char text[160];
  const ImU32 white = IM_COL32(235, 235, 235, 255);
  const float lineH = ImGui::GetTextLineHeight();

  if (movement || camera) {
    const glm::vec3 x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
    const glm::mat4 id(1.0f);
    int movementIndex = -1, cameraIndex = -1;
    for (int i = 0; i < count; ++i) {
      if (movementIndex < 0 && std::holds_alternative<CharacterMovement>(comps[static_cast<size_t>(i)])) movementIndex = i;
      if (cameraIndex < 0 && std::holds_alternative<PlayerCamera>(comps[static_cast<size_t>(i)])) cameraIndex = i;
    }

    // The capsule (virtual: Character Movement's), with its round ends.
    const bool capsuleSelected = node_ == Node::Capsule || (movementIndex >= 0 && isSelected(movementIndex));
    const auto capsule = [&](float height, ImU32 color) {
      const float r = std::min(dims.radius, height * 0.5f);
      const glm::vec3 low(0, r, 0), high(0, height - r, 0);
      view.Circle(id, low, x, z, r, color);
      view.Circle(id, high, x, z, r, color);
      for (const glm::vec3& side : {x, -x, z, -z}) view.Line(side * r + low, side * r + high, color);
      constexpr int kSegments = 12;
      for (const glm::vec3& axis : {x, z})
        for (int i = 0; i < kSegments; ++i) {
          const float a0 = glm::pi<float>() * static_cast<float>(i) / kSegments, a1 = glm::pi<float>() * static_cast<float>(i + 1) / kSegments;
          const glm::vec3 p0 = axis * std::cos(a0) * r, p1 = axis * std::cos(a1) * r;
          view.Line(high + p0 + y * std::sin(a0) * r, high + p1 + y * std::sin(a1) * r, color);
          view.Line(low + p0 - y * std::sin(a0) * r, low + p1 - y * std::sin(a1) * r, color);
        }
    };
    if (movement) {
      view.weight = capsuleSelected ? 2.5f : 1.5f;
      capsule(dims.height, capsuleSelected ? IM_COL32(150, 220, 255, 255) : IM_COL32(90, 150, 195, 255));
      view.weight = 1.0f;
      if (capsuleSelected && movement->crouch.enabled) {
        capsule(movement->crouch.height, IM_COL32(150, 220, 255, 90));
        view.Text({dims.radius, movement->crouch.height, 0}, IM_COL32(150, 220, 255, 170), "crouched");
      }
      if (capsuleSelected) {  // its numbers, and the step it can climb
        view.Circle(id, {0, movement->capsule.stepHeight, 0}, x, z, dims.radius * 1.15f, IM_COL32(255, 210, 70, 160));
        view.Text({dims.radius * 1.15f, movement->capsule.stepHeight, 0}, IM_COL32(255, 210, 70, 220), "step");
        SDL_snprintf(text, sizeof text, "Capsule  radius %.2f  height %.2f m", dims.radius, dims.height);
        view.Text({0, dims.height, 0}, white, text, 10.0f, -lineH - 6.0f);
        if (node_ == Node::Capsule) view.Triad(glm::vec3(0.0f), unit, 0.6f);
      }
      view.weight = 1.5f;
      pick({0, dims.height * 0.5f, 0}, Node::Capsule, -1);
      if (movementIndex >= 0) pick({0, dims.height * 0.25f, 0}, Node::Component, movementIndex);
    }

    // Which way it faces: -Z, on the ground.
    const float reach = dims.radius + 0.7f;
    view.Arrow({0, 0.01f, -dims.radius}, {0, 0.01f, -reach}, IM_COL32(235, 235, 235, 220));
    view.Text({0, 0.01f, -reach}, IM_COL32(200, 200, 200, 220), "Forward (-Z)", 6.0f, 4.0f);
    if (movementIndex >= 0 && isSelected(movementIndex)) {
      SDL_snprintf(text, sizeof text, "walk %.1f m/s  jump %.1f m", movement->walk.speed, movement->jump.enabled ? movement->jump.height : 0.0f);
      view.Text({0, 0.01f, -reach}, white, text, 6.0f, 4.0f + lineH);
    }

    // The camera: a small frustum at the eye, looking forward.
    if (camera) {
      const glm::vec3 eyePoint=componentPoint(cameraIndex);
      const bool selected = cameraIndex >= 0 && isSelected(cameraIndex);
      const ImU32 color = selected ? IM_COL32(170, 255, 170, 255) : IM_COL32(110, 190, 110, 255);
      const float depth = selected ? 0.7f : 0.4f;
      const float halfH = std::tan(glm::radians(std::clamp(camera ? camera->fovDeg : 75.0f, 5.0f, 170.0f)) * 0.5f) * depth;
      const float halfW = halfH * 16.0f / 9.0f;
      glm::vec3 corners[4];
      for (int i = 0; i < 4; ++i)
        corners[i] = eyePoint + glm::vec3((i == 0 || i == 3) ? -halfW : halfW, i < 2 ? -halfH : halfH, -depth);
      view.weight = selected ? 2.5f : 1.5f;
      for (int i = 0; i < 4; ++i) {
        view.Line(eyePoint, corners[i], color);
        view.Line(corners[i], corners[(i + 1) % 4], color);
      }
      view.weight = 1.5f;
      ImVec2 at;
      if (view.Project(eyePoint, at)) view.dl->AddCircleFilled(at, selected ? 5.0f : 4.0f, color);
      if (camera) {
        if (selected) {
          view.Triad(eyePoint, unit, 0.35f);
          SDL_snprintf(text, sizeof text, "%s  eye %.2f m  fov %.0f deg", camera->name.c_str(), camera->eyeHeight, camera->fovDeg);
          view.Text(eyePoint, white, text, 10.0f, -lineH - 6.0f);
          view.Line(glm::vec3(0.0f), eyePoint, IM_COL32(170, 255, 170, 90), 1.0f);  // its height above the feet
        } else {
          view.Text(eyePoint, IM_COL32(140, 255, 140, 220), camera->name.c_str());
        }
        pick(eyePoint, Node::Component, cameraIndex);
      }
    }

  }
  if (!state || state->visible) {
    const glm::vec3 x(1,0,0), y(0,1,0), z(0,0,1);
    const glm::mat4 id(1.f);
    float listY = min.y + 10.0f;
    for (int i = 0; i < count; ++i) {
      const PlayerLight* light = std::get_if<PlayerLight>(&visibleParts[static_cast<size_t>(i)]);
      if (!light) continue;
      const bool selected = isSelected(i);
      const bool on = state && i < int(state->lights.size()) ? bool(state->lights[i]) : light->startEnabled;
      const auto attached = NestedLight(visibleParts,i,player && UsesBodyRoot(visibleParts,i)?Transform{}:root);
      const glm::vec3 p = attached.position;
      const glm::mat3 rotation = RotationMatrix(attached.rotationDeg);
      const glm::vec3 forward = rotation * glm::vec3(0, 0, -1);
      const ImU32 color = on ? LineColor(glm::clamp(light->color.rgb, 0.0f, 1.0f), selected ? 1.0f : 0.75f)
                             : (selected ? IM_COL32(170, 170, 170, 255) : IM_COL32(110, 110, 110, 200));
      view.Line(root.position, p, IM_COL32(150, 150, 150, 110), 1.0f);  // hangs on the camera
      view.weight = selected ? 2.2f : 1.2f;
      if (light->lightType == LightType::Spot) {
        // The cone: its outer angle, and (selected) the softer inner one and the range.
        const float length = std::min(std::max(light->range, 0.05f), selected ? 3.0f : 1.2f);
        const float half = glm::radians(std::clamp(light->spotAngleDeg, 1.0f, LightSettings::maxSpotAngle) * 0.5f);
        const float rim = std::tan(half) * length;
        const glm::vec3 end = p + forward * length;
        const glm::vec3 u = rotation[0], v = rotation[1];
        view.Circle(id, end, u, v, rim, color);
        const int spokes = selected ? 8 : 4;
        for (int s = 0; s < spokes; ++s) {
          const float a = glm::two_pi<float>() * static_cast<float>(s) / static_cast<float>(spokes);
          view.Line(p, end + (u * std::cos(a) + v * std::sin(a)) * rim, color);
        }
        if (selected) {
          const float inner = std::tan(half * (1.0f - glm::clamp(light->spotSoftness, 0.0f, 1.0f))) * length;
          view.weight = 1.0f;
          view.Circle(id, end, u, v, inner, IM_COL32(255, 255, 255, 110));
          view.Arrow(p, end, IM_COL32(255, 255, 255, 170));
          SDL_snprintf(text, sizeof text, "%.0f deg  range %.1f m%s", light->spotAngleDeg, light->range,
                       light->range > length ? "  (cone cut short here)" : "");
          view.Text(end, white, text);
        }
      } else {
        const float r = selected ? std::min(std::max(light->range, 0.05f), 1.5f) : 0.12f;
        view.Circle(id, p, x, y, r, color);
        view.Circle(id, p, x, z, r, color);
        view.Circle(id, p, y, z, r, color);
        if (selected) {
          SDL_snprintf(text, sizeof text, "point  range %.1f m", light->range);
          view.Text(p + y * r, white, text);
        }
      }
      view.weight = 1.5f;
      ImVec2 at;
      if (view.Project(p, at)) {
        view.dl->AddCircleFilled(at, selected ? 5.5f : 4.0f, color);
        if (selected) view.dl->AddCircle(at, 9.0f, white, 0, 1.5f);
      }
      if (selected) {
        // Its transform: the axes it is turned to, and the numbers.
        view.Triad(p, rotation, 0.3f);
        SDL_snprintf(text, sizeof text, "%s  offset %.2f, %.2f, %.2f  rotation %.0f, %.0f, %.0f", light->name.c_str(), light->offset.x,
                     light->offset.y, light->offset.z, light->rotationDeg.x, light->rotationDeg.y, light->rotationDeg.z);
        view.Text(p, white, text, 12.0f, 10.0f);
      } else if (!simulate_) {
        view.Text(p, IM_COL32(200, 200, 200, 200), light->name.c_str(), 8.0f, 4.0f);
      }
      pick(p, Node::Component, i);
      if (simulate_) {  // the list of lights, on or off
        view.dl->AddText(ImVec2(min.x + 10, listY), on ? IM_COL32(255, 220, 120, 255) : IM_COL32(130, 130, 130, 255),
                         (light->name + (on ? ": on" : ": off")).c_str());
        listY += lineH;
      }
    }
  }
  {
    // Where each mover goes, from where the actor is placed.
    glm::vec3 from = eyePoint;
    for (int i = 0; i < count; ++i) {
      const Mover* mover = std::get_if<Mover>(&comps[static_cast<size_t>(i)]);
      if (!mover) continue;
      const bool selected = isSelected(i);
      const glm::vec3 to = from + mover->travel;
      view.weight = selected ? 2.5f : 1.0f;
      view.Arrow(from, to, selected ? IM_COL32(255, 225, 110, 255) : IM_COL32(255, 210, 70, 170), selected ? 0.2f : 0.12f);
      view.weight = 1.5f;
      if (selected) {
        SDL_snprintf(text, sizeof text, "%s  travel %.2f, %.2f, %.2f  in %.1f s  (%s)", mover->name.c_str(), mover->travel.x, mover->travel.y,
                     mover->travel.z, mover->seconds, mover->mode == MoverMode::PingPong ? "there and back" : "loop");
        view.Text((from + to) * 0.5f, white, text, 10.0f, 8.0f);
      }
      pick(to, Node::Component, i);
      from = to;
    }
    size_t remaining=12000;
    if (simulate_) {
      std::vector<ActorDraw> draws;
      if (state && state->visible) AppendActorDraws(state->asset,model,0,draws);
      for (const ActorDraw& draw : draws) DrawPreviewMesh(view,app,draw.modelAsset,draw.shape,draw.model,LineColor(draw.albedo),remaining,draw.pose,clipTime_);
    } else {
      bool any = false;
      for (int i = 0; i < count; ++i) {
        const MeshPart* mesh = std::get_if<MeshPart>(&visibleParts[static_cast<size_t>(i)]);
        if (!mesh) continue;
        any = true;
        const bool selected = isSelected(i);
        view.weight = selected ? 2.5f : 1.5f;
        const auto nested=(player && UsesBodyRoot(visibleParts,i)?glm::mat4(1):model)*PartTransform(visibleParts,i);
        auto preview=mesh->pose;
        preview.travel=mesh->animSpeed;
        preview.aim=mesh->aimPitch;
        preview.layerWeight=mesh->layerWeight;
        preview.ikTarget=mesh->ikTarget;
        preview.ikWeight=mesh->ikWeight;
        DrawPreviewMesh(view,app,mesh->model,mesh->shape,nested,LineColor(mesh->albedo.rgb,mesh->visible ? 1.f : .3f),remaining,preview,clipTime_);
        view.weight = 1.5f;
        if (selected) {
          view.Triad(componentPoint(i), glm::mat3(nested), 0.5f);
          SDL_snprintf(text, sizeof text, "%s  offset %.2f, %.2f, %.2f  rotation %.0f, %.0f, %.0f  scale %.2f, %.2f, %.2f%s", mesh->name.c_str(),
                       mesh->offset.x, mesh->offset.y, mesh->offset.z, mesh->rotationDeg.x, mesh->rotationDeg.y, mesh->rotationDeg.z,
                       mesh->scale.x, mesh->scale.y, mesh->scale.z, mesh->visible ? "" : "  (hidden)");
          view.Text(componentPoint(i), white, text, 12.0f, 10.0f);
        }
        pick(componentPoint(i), Node::Component, i);
      }
      if (!any && !player && !Find<LightComponent>(actor)) view.dl->AddText(ImVec2(min.x + 10, min.y + 10), IM_COL32(160, 160, 160, 255), "Nothing visible: add a Mesh part.");
    }
  }

  if (!simulate_ && hasSelection)
    TransformHandles(view,comps[selected_],selectionPoint,actor_edits::Frame(comps,selected_,app.view.gizmoLocal || gizmoMode_==3),gizmoMode_,dragAxis_,dragDirection_,hovered,active);

  // A click: the nearest node within reach (the actor's origin last, so parts on it win).
  if (clicked && !simulate_) {
    const float reach = 16.0f * ImGui::GetStyle().FontScaleDpi;
    float best = reach * reach;
    const Pick* hit = nullptr;
    for (const Pick& p : picks) {
      const float dx = p.at.x - io.MousePos.x, dy = p.at.y - io.MousePos.y;
      const float d = dx * dx + dy * dy + (p.node == Node::Root ? 1.0f : 0.0f);
      if (d < best) {
        best = d;
        hit = &p;
      }
    }
    if (hit) {
      node_ = hit->node;
      if (hit->node == Node::Component) selected_ = hit->component;
      renaming_ = -1;
    }
  }

  // What the mouse does, top right; the simulation's state under it.
  const char* hint = simulate_ ? "Simulating: this actor's keys work here" : "Drag: orbit   Right-drag: pan   RMB + WASD/QE: move   Wheel: zoom   F: frame";
  view.dl->AddText(ImVec2(max.x - 10.0f - ImGui::CalcTextSize(hint).x, min.y + 8.0f), simulate_ ? IM_COL32(120, 220, 120, 255) : IM_COL32(120, 120, 120, 255),
                   hint);

  if (state && !actor.logic.behaviors.empty()) {
    float y = min.y+32;
    for (const auto& component : state->asset.components)
      if (auto* light = std::get_if<LightComponent>(&component)) {
        auto label = light->name+"  "+std::to_string(int(light->intensity))+" cd";
        view.dl->AddText({min.x+12,y},IM_COL32(245,210,131,255),label.c_str());
        y += lineH;
      }
  }
  // The last few Log lines of the simulation, newest at the bottom.
  if (simulate_) {
    const std::vector<std::string>& log = player ? previewPlayer_.Log() : previewWorld_.Log();
    const size_t shown = std::min<size_t>(log.size(), 4);
    for (size_t i = 0; i < shown; ++i)
      view.dl->AddText(ImVec2(min.x + 10, max.y - 8 - lineH * static_cast<float>(shown - i)), IM_COL32(200, 200, 200, 220),
                       log[log.size() - shown + i].c_str());
  }
  view.dl->PopClipRect();
}

// --- Compile ----------------------------------------------------------------------
// Checks the current actor and lists what would not work in Play: parts, keys
// and the logic board. It only reads the asset; Play uses it as it is either way.
void PlayerEditor::Compile(App& app)
{
  ActorAsset& actor = Current(app);
  auto& comps = actor.components;
  const bool player = actor.kind == ActorKind::Player;
  diagnostics_.clear();
  const auto error = [&](std::string text, int component = -1) { diagnostics_.push_back({true, std::move(text), component}); };
  const auto warn = [&](std::string text, int component = -1) { diagnostics_.push_back({false, std::move(text), component}); };
  const auto hasKey = [&](const std::string& action) {
    return std::any_of(actor.input.bindings.begin(), actor.input.bindings.end(),
                       [&](const InputBinding& b) { return b.action == action && !b.key.empty(); });
  };
  const auto number = [](float v) {
    char b[32];
    SDL_snprintf(b, sizeof b, "%g", v);
    return std::string(b);
  };

  for (const auto& graph : actor.logic.behaviors) {
    auto issue = CheckBehavior(graph,actor);
    if (!issue.empty()) diagnostics_.push_back({true,graph.name+" - "+issue,-1,
      int(&graph-actor.logic.behaviors.data()),std::atoi(issue.c_str())-1});
  }
  for (const auto& issue:ValidateActors(app.scene,app.actorAssets,&app.playerAsset)) {
    if (issue.asset!=actor.name) continue;
    int index=-1;
    for (int i=0;i<int(actor.logic.behaviors.size());++i)
      if (actor.logic.behaviors[i].name==issue.behavior) {index=i;break;}
    if (index>=0 && CheckBehavior(actor.logic.behaviors[index],actor)==issue.message) continue;
    diagnostics_.push_back({true,issue.Text(),-1,index,issue.node});
  }
  if (actor.name.empty()) error("The actor has no name.");

  // Parts.
  int movements = 0, cameras = 0, visibleMeshes = 0, lights = 0;
  const CharacterMovement* movement = Find<CharacterMovement>(actor);
  for (int i = 0; i < static_cast<int>(comps.size()); ++i) {
    const Component& c = comps[static_cast<size_t>(i)];
    const std::string name = ComponentName(c).empty() ? std::string("(unnamed ") + ComponentLabel(c) + ")" : ComponentName(c);
    if (ComponentName(c).empty()) warn(std::string("A ") + ComponentLabel(c) + " has no name.", i);
    if (!player && std::holds_alternative<CharacterMovement>(c))
      warn(name + " has no character controller on this instance. Movement input stays inactive.",i);
    for (int j = 0; j < i; ++j)
      if (!ComponentName(c).empty() && ComponentName(comps[static_cast<size_t>(j)]) == ComponentName(c)) {
        warn("Two parts are named \"" + name + "\": targets use component IDs.", i);
        break;
      }

    if (const CharacterMovement* m = std::get_if<CharacterMovement>(&c)) {
      ++movements;
      if (m->capsule.radius <= 0.0f) error(name + ": the capsule radius must be above 0.", i);
      else if (m->capsule.height < m->capsule.radius * 2.0f)
        error(name + ": capsule height " + number(m->capsule.height) + " m is less than twice its radius.", i);
      if (m->capsule.stepHeight < 0.0f || m->capsule.stepHeight >= m->capsule.height) warn(name + ": step height should be between 0 and the capsule height.", i);
      if (m->capsule.maxSlopeDeg <= 0.0f || m->capsule.maxSlopeDeg >= 90.0f) warn(name + ": max slope should be between 0 and 90 degrees.", i);
      if (m->walk.speed <= 0.0f) warn(name + ": walk speed is 0, the player cannot walk.", i);
      if (m->crouch.enabled) {
        if (m->crouch.height < m->capsule.radius * 2.0f) error(name + ": crouch height is less than twice the capsule radius.", i);
        if (m->crouch.height > m->capsule.height) warn(name + ": crouched is taller than standing.", i);
        if (m->crouch.eyeHeight > m->crouch.height) warn(name + ": the crouched eye is above the crouched capsule.", i);
      }
      if (m->sprint.enabled && m->sprint.speed < m->walk.speed) warn(name + ": sprinting is slower than walking.", i);
      if (m->stamina.enabled && m->stamina.max <= 0.0f) warn(name + ": stamina max is 0, sprinting never starts.", i);
      if (m->stamina.enabled && m->stamina.minToSprint > m->stamina.max) warn(name + ": Min To Sprint is above the stamina max.", i);
    } else if (const PlayerCamera* cam = std::get_if<PlayerCamera>(&c)) {
      ++cameras;
      if (!cam->parentId && cam->eyeHeight <= 0.0f) error(name + ": eye height must be above the feet.", i);
      else if (!cam->parentId && movement && cam->eyeHeight > movement->capsule.height)
        warn(name + ": the eye (" + number(cam->eyeHeight) + " m) is above the capsule (" + number(movement->capsule.height) + " m), it can pass through ceilings.", i);
      if (cam->fovDeg < 10.0f || cam->fovDeg > 170.0f) warn(name + ": field of view should be between 10 and 170 degrees.", i);
      if (cam->mouseSensitivity <= 0.0f) warn(name + ": mouse sensitivity is 0, the view cannot turn.", i);
    } else if (const PlayerLight* light = std::get_if<PlayerLight>(&c)) {
      ++lights;
      if (light->intensity <= 0.0f) warn(name + ": intensity is 0, it lights nothing.", i);
      if (light->range <= 0.0f) warn(name + ": range is 0, it lights nothing.", i);
      if (light->lightType == LightType::Spot && (light->spotAngleDeg < 1.0f || light->spotAngleDeg > LightSettings::maxSpotAngle))
        warn(name + ": Play keeps the spot angle between 1 and 175 degrees.", i);
      if (light->emitterRadius < 0.0f || light->emitterRadius > LightSettings::maxEmitterRadius)
        warn(name + ": Play keeps the emitter radius between 0 and 3 metres.", i);
      if (!light->toggleAction.name.empty() && !hasKey(light->toggleAction.name))
        warn(name + ": its Toggle Action \"" + light->toggleAction.name + "\" has no key (Input tab).", i);
      if (!light->startEnabled) {
        bool switched = !light->toggleAction.name.empty();
        for (size_t r = 0; !switched && r < actor.logic.rules.size(); ++r) {
          const LogicRule& rule = actor.logic.rules[r];
          for (size_t a = 0; rule.enabled && a < rule.actions.size(); ++a) {
            const LogicActionNode& node = rule.actions[a];
            const bool turnsOn = node.type == LogicActionType::TogglePlayerLight || (node.type == LogicActionType::SetPlayerLight && node.flag);
            switched = switched || (turnsOn && Targets(node, *light));
          }
        }
        if (!switched) warn(name + " starts off and nothing turns it on: no Toggle Action, no rule.", i);
      }
    } else if (const MeshPart* mesh = std::get_if<MeshPart>(&c)) {
      visibleMeshes += mesh->visible ? 1 : 0;
      if (mesh->scale.x == 0.0f || mesh->scale.y == 0.0f || mesh->scale.z == 0.0f) warn(name + ": a scale of 0 makes it flat.", i);
    } else if (const Mover* mover = std::get_if<Mover>(&c)) {
      if (mover->seconds <= 0.0f) error(name + ": Seconds must be above 0.", i);
      if (mover->travel == glm::vec3(0.0f) && mover->spinDegPerSecond == glm::vec3(0.0f)) warn(name + ": no travel and no spin, it moves nothing.", i);
    }
  }
  if (player) {
    if (movements == 0) error("No Character Movement: the player cannot move or collide.");
    if (cameras == 0) error("No Player Camera: there is no eye to look from.");
    if (movements > 1) error("More than one Character Movement: only the first is used.");
    if (cameras > 1) error("More than one Player Camera: only the first is used.");
  } else if (visibleMeshes == 0 && lights == 0 &&
             std::none_of(actor.components.begin(),actor.components.end(),[](const auto& c) {
               auto* m=std::get_if<MeshPart>(&c);
               return m && (m->triggerBox || m->collisionBox);
             })) {
    warn("Nothing visible: no Mesh part is shown.");
  }

  // Keys.
  for (const std::string& action : UsedActions(actor))
    if (!hasKey(action)) warn("Action \"" + action + "\" is used but has no key (Input tab).");
  for (const auto& [key, actions] : KeyConflicts(actor.input)) {
    std::string names;
    for (const std::string& a : actions) names += (names.empty() ? "" : ", ") + a;
    warn("Key " + key + " is bound to " + names + ".");
  }

  // The logic board: what never runs or does nothing.
  for (size_t r = 0; r < actor.logic.rules.size(); ++r) {
    const LogicRule& rule = actor.logic.rules[r];
    const std::string label = "Rule \"" + rule.name + "\"";
    if (!rule.enabled) continue;
    if (!LogicEventAllowed(actor.kind, rule.event.type)) error(label + ": its event is not one for this kind of actor, it never runs.");
    else if (rule.event.type == LogicEventType::ActionPressed) {
      if (rule.event.action.name.empty()) error(label + ": no action picked for its event, it never runs.");
      else if (!hasKey(rule.event.action.name)) warn(label + ": \"" + rule.event.action.name + "\" has no key (Input tab).");
    } else if (rule.event.type == LogicEventType::Timer && rule.event.seconds <= 0.0f) {
      warn(label + ": its timer has no time.");
    }
    if (rule.actions.empty()) warn(label + " has no actions.");
    for (size_t a = 0; a < rule.actions.size(); ++a) {
      const LogicActionNode& node = rule.actions[a];
      if (!LogicActionAllowed(actor.kind, node.type)) {
        error(label + ": action " + std::to_string(a + 1) + " is not one for this kind of actor, it does nothing.");
        continue;
      }
      if (node.type != LogicActionType::SetPlayerLight && node.type != LogicActionType::TogglePlayerLight) continue;
      if (lights == 0) {
        warn(label + ": action " + std::to_string(a + 1) + " switches lights, and the actor has none.");
        continue;
      }
      bool found = !node.componentId && node.target.empty();
      for (const Component& c : comps)
        if (const PlayerLight* light = std::get_if<PlayerLight>(&c)) found = found || Targets(node,*light);
      if (!found) error(label + ": no light is named \"" + node.target + "\".");
    }
  }

  int errors = 0;
  for (const Diagnostic& d : diagnostics_) errors += d.error ? 1 : 0;
  compiled_ = true;
  compiledSource_ = json(actor).dump()+json(app.scene.actors).dump()+json(app.scene.playerBindings).dump();
  showDiagnostics_ = !diagnostics_.empty();
  status_.clear();
  SDL_Log("Compile %s: %d error(s), %d warning(s)", actor.name.c_str(), errors, static_cast<int>(diagnostics_.size()) - errors);
}

// --- Level ------------------------------------------------------------------------
// The level placement tools, in a window of their own (Level, in the header;
// a placed actor's row in the Outliner).
// Show the selected instance path in the level viewport.
void PlayerEditor::InstanceGizmo(App& app)
{
  for (ActorInstance& p : app.scene.actors) {
    if (p.id != level_.ActiveActor(app)) continue;
    if (const ActorAsset* asset = FindActorAsset(app.actorAssets, p.asset)) {
      const glm::mat3 axes = RotationMatrix(p.transform.rotationDeg);
      glm::vec3 from = p.transform.position;
      Im3d::BeginLines();
      for (const Component& c : asset->components)
        if (const Mover* mover = std::get_if<Mover>(&c)) {
          const glm::vec3 to = from + axes * mover->travel;
          Im3d::Vertex(Im3d::Vec3(from.x, from.y, from.z), Px(2.0f), Im3d::Color(1.0f, 0.82f, 0.27f, 1.0f));
          Im3d::Vertex(Im3d::Vec3(to.x, to.y, to.z), Px(2.0f), Im3d::Color(1.0f, 0.82f, 0.27f, 1.0f));
          from = to;
        }
      Im3d::End();
    }
    glm::vec2 at;
    if (app.WorldToPixels(p.transform.position, at))
      ImGui::GetBackgroundDrawList()->AddText(ImVec2(at.x + 10, at.y - 10), IM_COL32(255, 210, 70, 230), p.name.c_str());
    return;
  }
}

}  // namespace cave
