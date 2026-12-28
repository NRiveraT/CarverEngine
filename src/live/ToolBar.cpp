// The tool card at the left edge of the level, the hint line at its bottom, the
// keys of the tools and their mouse pointer. What the tools are is said in
// EditTool.h, what they do in the files of the tools themselves.
#include "LiveEditor.h"

#include <carver_ui/CarverEditor.h>
#include <live/EscSteps.h>
#include <live/EditorUi.h>

#include <SDL3/SDL_mouse.h>
#include <im3d.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <tuple>
#include <utility>

namespace cave {

EditTool LiveEditor::ActiveTool(const App& app) const
{
  return ToolOf({.placing = app.placing, .measure = precision_.tool != PrecisionState::None, .sculpt = carver_.sculpt_.active,
                 .scatter = carver_.scatterPaint_ >= 0, .paint = carver_.painting, .bevel = carver_.bevelMode_});
}

// Everything that belongs to another tool ends first, then the wanted one starts. `item` is what it shall place, left
// out: what it placed last.
void LiveEditor::SetTool(App& app, EditTool tool, const std::string& item)
{
  Arm(app, {});  // placing, a box being drawn, measuring
  afterPlacing_.clear();
  if (carver_.sculpt_.dragging) carver_.CancelSculpt();
  carver_.sculpt_.active = tool == EditTool::Sculpt;
  carver_.painting = tool == EditTool::Paint;
  carver_.scatterPaint_ = -1;
  carver_.connectFrom_ = 0;
  carver_.bevelMode_ = false;
  bevel_ = {};
  marquee_ = false;
  std::string& last = lastItem_[size_t(tool)];
  if (!item.empty()) last = item;
  if (last.empty()) last = InfoOf(tool).firstItem;
  if (!last.empty()) Arm(app, last);
  switch (tool) {
  case EditTool::Block:
  case EditTool::Water: app.pointerMode = true; break;  // what was made shows its dots
  case EditTool::Sculpt:
    carver_.ClearPoint();
    carver_.face_ = {};
    break;
  case EditTool::Paint:
    if (auto& brush = carver_.brush; brush.materialId.empty() && !app.scene.materials.entries.empty())
      brush.materialId = app.scene.materials.entries.front().name;
    break;
  case EditTool::Scatter: carver_.StartScatter(app); break;
  case EditTool::Object: chooseObject_ = last.empty(); break;  // it needs to know what to place
  case EditTool::Bevel: ToggleBevel(app); break;
  default: break;
  }
}

void LiveEditor::ToolKeys(App& app)
{
  // After a drop or Shift+A the tool from before goes on.
  if (!afterPlacing_.empty() && app.placing.empty() && !dragging_) app.placing = std::exchange(afterPlacing_, {});
  EscKey(app);
  heldItem_ = ImGui::IsMouseDown(0) ? ImGui::GetActiveID() : 0;
  if (app.gameView || viewCovered_ || !app.LevelShortcuts() || fileAction_ != FileAction::None) return;
  const ImGuiIO& io = ImGui::GetIO();
  if (flying_ || io.KeyCtrl || io.KeyShift || io.KeyAlt || io.KeySuper || ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1)) return;
  for (const ToolInfo& info : kTools) {  // by the place of the key: the same on every keyboard
    if (!info.key || !app.input.Pressed(info.key == '0' ? SDL_SCANCODE_0 : SDL_Scancode(SDL_SCANCODE_1 + (info.key - '1')))) continue;
    if (ActiveTool(app) != info.tool) SetTool(app, info.tool);
    return;
  }
}

bool LiveEditor::Dragging(const App& app) const
{
  if (cancelled_ || !ImGui::IsMouseDown(0)) return false;
  if (EditingLevel() || layingFootprint_ || dragging_ || marquee_) return true;
  return heldItem_ && (heldItem_ == heldSetting_.item || !inspect::Same(app.scene, recordedScene_) || !inspect::Same(carver_.layout_, recordedLayout_));
}

void LiveEditor::EscKey(App& app)
{
  if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return;
  const EscStep step = NextEsc({
    .taken = !app.LevelShortcuts() || popupOpen_ || viewCovered_ || flying_ || fileAction_ != FileAction::None,
    .drag = Dragging(app),
    .shape = carver_.connectFrom_ || carver_.tunnel_.Started() || precision_.count || DrawingOutline(),
    .gameView = app.gameView,
    .tool = ActiveTool(app) != EditTool::Select,
    .point = carver_.HasPoint(),
    .selection = !selected_.keys.empty() || bool(inspecting_),
  });
  switch (step) {
  case EscStep::Nothing: return;
  case EscStep::Drag: CancelDrag(app); break;
  case EscStep::Shape:
    if (DrawingOutline()) DropOutline();
    else if (carver_.connectFrom_) carver_.connectFrom_ = 0;
    else if (carver_.tunnel_.Started()) carver_.EndTunnel();  // it stays as it is drawn
    else precision_.count = 0;
    break;
  case EscStep::GameView: app.gameView = false; break;
  case EscStep::Tool: SetTool(app, EditTool::Select); break;
  case EscStep::Point: carver_.ClearPoint(); break;
  case EscStep::Selection: SelectLevel(app, {}); break;
  }
  ImGui::SetKeyOwner(ImGuiKey_Escape, ImGuiKeyOwner_Any, ImGuiInputFlags_LockUntilRelease);  // one press, one step
}

void LiveEditor::CancelDrag(App& app)
{
  if (heldItem_ && heldItem_ == heldSetting_.item) heldSetting_.undo();
  auto& c = carver_;
  // A point that was dragged stays the selected one. A copy made with Alt goes, and with it its number.
  if (auto& g = c.pointGesture_; g.drag.shape)
    if (auto* s = c.layout_.FindShape(g.drag.shape)) c.pathPoint_ = g.drag.Restore(*s);
  auto part = std::tie(c.primitive_, c.pathPoint_, c.footprintPoint_, c.passagePoint_, c.passageEnd_, c.passageSize_, c.wallPath_, c.wallPoint_, c.passageWall_, c.passageWallPoint_);
  const std::tuple<int, int, int, int, int, int, int, int, int, int> kept = part;
  const auto dragged = selected_.Primary();

  app.scene = recordedScene_;  // strokes of paint and scatter, too
  c.TakeLayout(recordedLayout_);
  customPivot_ = dragPivot_;
  if (dragSelection_.keys.empty()) SelectLevel(app, {});
  else RestoreSelection(app, dragSelection_);
  if (dragged && dragged == selected_.Primary()) part = kept;

  drag_ = {};
  levelDrag_ = {};
  layingFootprint_ = marquee_ = false;
  if (dragging_) Arm(app, {});  // a tile from the Place panel or a file from Assets
  dragging_ = false;
  Im3d::GetContext().resetId();
  ImGui::ClearActiveID();
  pickDirty_ = true;
  app.MarkCollisionDirty();
  cancelled_ = true;
}

void LiveEditor::ToolCard(App& app)
{
  const float unit = ImGui::GetFontSize(), edge = std::floor(unit * 0.9f);
  const glm::vec4& view = viewRectPoints_;
  const EditTool active = ActiveTool(app);

  std::vector<const ToolInfo*> rows;
  int headings = 0;
  for (const ToolInfo& info : kTools) {
    if ((info.tool == EditTool::Measure || info.tool == EditTool::Bevel) && active != info.tool) continue;
    rows.push_back(&info);
    headings += info.group != nullptr;
  }
  // The card gives way to a small view in three steps: lower rows, no headings, icons without names.
  const float room = view.w - 2 * edge - unit * 0.9f, title = std::floor(unit * 1.75f);
  const float most = std::floor(unit * 2.3f), least = std::floor(unit * 1.55f);
  const int count = int(rows.size()) + 1;  // and the row of handles
  float row = std::floor((room - headings * title) / count);
  const bool titles = row >= unit * 1.8f;
  if (!titles) row = std::floor((room - headings * unit * 0.6f) / count);
  row = std::clamp(row, least, most);
  const bool names = view.z >= unit * 48.0f;
  const float width = names ? std::floor(unit * 10.0f) : row;

  if (ui::BeginCard("##toolpalette", ImVec2(view.x + edge, view.y + edge))) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    for (const ToolInfo* info : rows) {
      if (info->group) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float height = titles ? title : unit * 0.6f;
        ImGui::Dummy(ImVec2(width, height));
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (titles && names)
          draw->AddText(ImGui::GetFont(), unit * 0.8f, ImVec2(at.x + unit * 0.6f, at.y + height * 0.55f - unit * 0.25f), ImGui::GetColorU32(ui::kTextDim), info->group);
        else draw->AddLine(ImVec2(at.x + unit * 0.5f, at.y + height * 0.5f), ImVec2(at.x + width - unit * 0.5f, at.y + height * 0.5f), ImGui::GetColorU32(ui::kLine));
      }
      const char key[2] = {info->key, 0};
      std::string tip = info->tip;
      if (info->key) tip = std::string(info->name) + " (" + key + ")\n" + tip;
      if (ui::BarButton({.name = info->name, .icon = info->icon, .text = names ? info->name : nullptr, .tip = tip.c_str(), .active = active == info->tool,
                         .width = width, .height = row, .key = !names ? nullptr : info->tool == EditTool::Select ? "Esc" : info->key ? key : nullptr}))
        SetTool(app, info->tool);
      if (info->tool != EditTool::Select) continue;

      // The handles of Select, one row. They belong to it: choosing one ends the tool that is on.
      Im3d::GizmoMode& mode = Im3d::GetContext().m_gizmoMode;
      const auto handle = [&](const char* name, const char* icon, const char* what, bool on, float w) {
        const bool pressed = ui::BarButton({.name = name, .icon = icon, .tip = what, .dim = true, .width = w, .height = row});
        if (on) {
          const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(), glyph = ImGui::CalcTextSize(icon);
          ImGui::GetWindowDrawList()->AddText(ImVec2(std::floor((a.x + b.x - glyph.x) * 0.5f), std::floor((a.y + b.y - glyph.y) * 0.5f)),
                                              ImGui::GetColorU32(ui::kAccent), icon);
        }
        return pressed;
      };
      const auto transform = [&](const char* name, const char* icon, const char* what, Im3d::GizmoMode wanted, float w) {
        ImGui::SameLine();
        if (!handle(name, icon, what, active == EditTool::Select && !app.pointerMode && mode == wanted, w)) return;
        SetTool(app, EditTool::Select);
        app.pointerMode = false;
        mode = wanted;
      };
      if (!names) continue;  // Q, W, E and R still work
      const float w = std::floor(width / 5);
      if (handle("Resize", ICON_LC_SCALING, "Drag the dots of the selected thing to resize it (Q)", active == EditTool::Select && app.pointerMode, w)) {
        SetTool(app, EditTool::Select);
        app.pointerMode = true;
      }
      transform("Move", ICON_LC_MOVE, "Move (W)", Im3d::GizmoMode_Translation, w);
      transform("Turn", ICON_LC_ROTATE_CW, "Turn (E)", Im3d::GizmoMode_Rotation, w);
      transform("Scale", ICON_LC_SCALE_3D, "Scale (R)", Im3d::GizmoMode_Scale, w);
      ImGui::SameLine();
      const bool bevels = CanBevel(app);
      ImGui::BeginDisabled(!bevels);
      if (handle("Bevel edges", ICON_LC_SQUARE_ROUND_CORNER,
                 app.view.bevelShortcut == 0 ? "Round or cut the edges of the selected block (Ctrl+B)" : app.view.bevelShortcut == 1 ? "Round or cut the edges of the selected block (V)" : "Round or cut the edges of the selected block",
                 false, w))
        ToggleBevel(app);
      ImGui::EndDisabled();
    }
    ImGui::PopStyleVar();
    paletteWidth_ = ImGui::GetWindowWidth() + edge;
  }
  ui::EndCard();
}

// One line that says what the mouse does now. The words before a colon are what you do, the rest is what happens.
void LiveEditor::HintLine(App& app)
{
  const glm::vec4& view = viewRectPoints_;
  HintState state;
  state.tool = ActiveTool(app);
  state.placing = app.placing;
  state.selected = !selected_.keys.empty();
  state.handles = app.pointerMode && selected_.keys.size() == 1;
  state.flying = flying_;
  state.dragging = Dragging(app);
  state.second = carver_.connectFrom_ || carver_.tunnel_.Started() || precision_.count > 0;
  std::string_view hint = HintFor(state);
  if (precision_.tool == PrecisionState::PickPlane) hint = "Click a face: lay the grid on it|Esc: back";
  if (state.tool == EditTool::Select && state.handles && !state.flying && !state.dragging)
    if (const auto* water=SelectedWater(app))
      hint = water->Endless() ? "Arrow: water level|Ctrl+D: copy|Del: remove"
          : "Center: move|Edge: resize|Corner: resize X and Z|Arrow: water level|Alt: keep center|E: turn";

  struct Part { std::string_view does, happens; };
  std::vector<Part> parts;
  while (!hint.empty()) {
    const size_t end = hint.find('|');
    const std::string_view one = hint.substr(0, end);
    const size_t colon = one.find(": ");
    parts.push_back({one.substr(0, colon), one.substr(colon + 2)});
    hint = end == std::string_view::npos ? std::string_view() : hint.substr(end + 1);
  }
  const float unit = ImGui::GetFontSize();
  ImFont* bold = ui::boldFont ? ui::boldFont : ImGui::GetFont();
  const auto wide = [&](ImFont* font, std::string_view s) { return font->CalcTextSizeA(unit, FLT_MAX, 0, s.data(), s.data() + s.size()).x; };
  const float space = unit * 0.3f, gap = unit * 1.2f, pad = unit * 1.1f;
  const auto widthOf = [&] {
    float w = pad * 2;
    for (const Part& p : parts) w += wide(bold, p.does) + space + wide(ImGui::GetFont(), p.happens);
    return w + gap * float(parts.size() - 1);
  };
  // In a narrow view the last ones go, but the way out of the tool stays.
  const float room = view.z - unit * 2;
  while (parts.size() > 2 && widthOf() > room) parts.erase(parts.end() - (state.tool == EditTool::Select ? 1 : 2));
  const float width = widthOf(), height = std::floor(unit * 2.4f);
  if (width > room || view.w < unit * 20) return;
  // In the middle of the level, but clear of the tools when their card reaches down here.
  const float x = std::floor(std::max(view.x + (view.z - width) * 0.5f, std::min(view.x + paletteWidth_ + unit * 0.6f, view.x + view.z - width - unit)));
  const float y = std::floor(view.y + view.w - height - unit * 0.9f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  if (ui::BeginCard("##hints", ImVec2(x, y), ImVec2(0, 0), ImGuiWindowFlags_NoInputs)) {
    ImGui::SetCursorPos(ImVec2(0, 0));
    ImGui::Dummy(ImVec2(width - unit * 0.45f, height - unit * 0.45f));
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float line = std::floor(y + (height - ImGui::GetTextLineHeight()) * 0.5f);
    float at = x + pad;
    for (size_t i = 0; i < parts.size(); ++i) {
      if (i) {
        const float mid = std::floor(at - gap * 0.5f);
        draw->AddLine(ImVec2(mid, line + 2), ImVec2(mid, line + unit), ImGui::GetColorU32(ui::Rgb(0x454b53)));
      }
      const Part& p = parts[i];
      draw->AddText(bold, unit, ImVec2(std::floor(at), line), ImGui::GetColorU32(ui::Rgb(0xf2f5f8)), p.does.data(), p.does.data() + p.does.size());
      at += wide(bold, p.does) + space;
      draw->AddText(ImGui::GetFont(), unit, ImVec2(std::floor(at), line), ImGui::GetColorU32(ui::Rgb(0xa4abb5)), p.happens.data(), p.happens.data() + p.happens.size());
      at += wide(ImGui::GetFont(), p.happens) + gap;
    }
  }
  ui::EndCard();
  ImGui::PopStyleVar();
}

// Over the level a tool shows a cross and its icon beside it, so the eyes need not go to the card.
void LiveEditor::ToolCursor(App& app)
{
  const EditTool tool = ActiveTool(app);
  const ImGuiIO& io = ImGui::GetIO();
  const bool cross = tool != EditTool::Select && !flying_ && app.CursorInView() && !io.WantCaptureMouse;
  if (cross) {
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const ImVec2 at(std::floor(io.MousePos.x) + 0.5f, std::floor(io.MousePos.y) + 0.5f);
    const float unit = ImGui::GetFontSize();
    if (io.MouseDrawCursor) {  // pictures of automated runs, there is no system pointer in them
      ImGui::SetMouseCursor(ImGuiMouseCursor_None);
      for (const auto& [color, thick] : {std::pair(IM_COL32(0, 0, 0, 200), 4.0f), std::pair(IM_COL32_WHITE, 2.0f)})
        for (const ImVec2 way : {ImVec2(1, 0), ImVec2(-1, 0), ImVec2(0, 1), ImVec2(0, -1)})
          draw->AddLine(ImVec2(at.x + way.x * 3, at.y + way.y * 3), ImVec2(at.x + way.x * unit * 0.7f, at.y + way.y * unit * 0.7f), color, thick);
    }
    const float size = unit * 1.6f;
    const ImVec2 a(at.x + unit * 0.9f, at.y + unit * 0.9f);
    draw->AddRectFilled(a, ImVec2(a.x + size, a.y + size), ImGui::GetColorU32(ui::Rgb(0x17191c, 0.9f)), unit * 0.35f);
    const char* icon = InfoOf(tool).icon;
    const ImVec2 glyph = ImGui::CalcTextSize(icon);
    draw->AddText(ImVec2(std::floor(a.x + (size - glyph.x) * 0.5f), std::floor(a.y + (size - glyph.y) * 0.5f)), ImGui::GetColorU32(ui::Rgb(0x7fbcff)), icon);
    const auto& ground = carver_.scatterCache_;  // one frame behind a rule that the stroke just made
    const int rule = carver_.scatterPaint_;
    const std::string& note = tool == EditTool::Sculpt ? carver_.sculpt_.message
                              : tool == EditTool::Scatter && rule < int(ground.size()) ? ground[rule].error : cursorNote_;
    if (!note.empty()) {
      const float left = a.x + size + unit * 0.3f, width = ImGui::CalcTextSize(note.c_str()).x + unit;
      draw->AddRectFilled(ImVec2(left, a.y), ImVec2(left + width, a.y + size), ImGui::GetColorU32(ui::Rgb(0x17191c, 0.9f)), unit * 0.35f);
      draw->AddText(ImVec2(left + unit * 0.5f, std::floor(a.y + (size - ImGui::GetTextLineHeight()) * 0.5f)), ImGui::GetColorU32(ui::kWarning), note.c_str());
    }
  }
  // The system's own pointer follows the hand without delay. Dear ImGui changes it only when it wants another one, so
  // the arrow has to come back from here.
  if (cross == crosshair_ || io.MouseDrawCursor) return;
  crosshair_ = cross;
  static SDL_Cursor* pointer = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
  SDL_SetCursor(cross && pointer ? pointer : SDL_GetDefaultCursor());
}

}  // namespace cave
