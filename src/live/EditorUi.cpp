#include "EditorUi.h"

#include <live/Icons.h>

#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <utility>

namespace cave::ui {

namespace {

// Reset column state: how many ResetColumns are alive, and where the last
// Label put its row's reset slot (local x; < 0: none).
int resetDepth = 0;
float resetX = -1.0f;

}  // namespace

void ApplyStyle()
{
  ImGuiStyle& s = ImGui::GetStyle();
  s.WindowPadding = ImVec2(8, 6);
  s.FramePadding = ImVec2(6, 3);
  s.CellPadding = ImVec2(6, 3);
  s.ItemSpacing = ImVec2(6, 4);
  s.ItemInnerSpacing = ImVec2(4, 4);
  s.IndentSpacing = 14;
  s.ScrollbarSize = 12;
  s.GrabMinSize = 10;
  s.WindowBorderSize = 1;
  s.ChildBorderSize = 1;
  s.PopupBorderSize = 1;
  s.FrameBorderSize = 0;
  s.TabBorderSize = 0;
  s.TabBarBorderSize = 1;
  s.TabBarOverlineSize = 2;
  s.WindowRounding = 0;
  s.ChildRounding = 5;
  s.FrameRounding = 5;
  s.PopupRounding = 6;
  s.ScrollbarRounding = 6;
  s.GrabRounding = 4;
  s.TabRounding = 5;
  s.WindowTitleAlign = ImVec2(0.0f, 0.5f);
  s.WindowMenuButtonPosition = ImGuiDir_None;  // no collapse arrow on tabs
  s.SeparatorTextBorderSize = 1;
  s.SeparatorTextPadding = ImVec2(0, 2);
  s.DockingSeparatorSize = 2;
  s.DisplaySafeAreaPadding = ImVec2(0, 0);
  s.FontSizeBase = 15.0f;

  ImVec4* c = s.Colors;
  c[ImGuiCol_Text] = kText;
  c[ImGuiCol_TextDisabled] = kTextDim;
  c[ImGuiCol_WindowBg] = kPanel;
  c[ImGuiCol_ChildBg] = Rgb(0, 0.0f);
  c[ImGuiCol_PopupBg] = Rgb(0x202327, 0.98f);
  c[ImGuiCol_Border] = kLine;
  c[ImGuiCol_BorderShadow] = Rgb(0, 0.0f);
  c[ImGuiCol_FrameBg] = kField;
  c[ImGuiCol_FrameBgHovered] = Rgb(0x30353b);
  c[ImGuiCol_FrameBgActive] = Rgb(0x363c43);
  c[ImGuiCol_TitleBg] = kPanel;
  c[ImGuiCol_TitleBgActive] = kPanel;
  c[ImGuiCol_TitleBgCollapsed] = kPanel;
  c[ImGuiCol_MenuBarBg] = kPanel;
  c[ImGuiCol_ScrollbarBg] = Rgb(0, 0.0f);
  c[ImGuiCol_ScrollbarGrab] = Rgb(0x3d434b);
  c[ImGuiCol_ScrollbarGrabHovered] = Rgb(0x4d545d);
  c[ImGuiCol_ScrollbarGrabActive] = Rgb(0x5d656f);
  c[ImGuiCol_CheckMark] = Rgb(0xf2f5f8);
  c[ImGuiCol_CheckboxSelectedBg] = kSelectedRow;
  c[ImGuiCol_SliderGrab] = Rgb(0x59616b);
  c[ImGuiCol_SliderGrabActive] = kAccent;
  c[ImGuiCol_Button] = Rgb(0x2e3339);
  c[ImGuiCol_ButtonHovered] = Rgb(0x3a4047);
  c[ImGuiCol_ButtonActive] = kSelectedRow;
  c[ImGuiCol_Header] = Rgb(0x24272c);  // collapsing headers (Details categories), selected rows
  c[ImGuiCol_HeaderHovered] = Rgb(0x2b3037);
  c[ImGuiCol_HeaderActive] = Rgb(0x343a42);
  c[ImGuiCol_Separator] = kLine;
  c[ImGuiCol_SeparatorHovered] = ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.6f);
  c[ImGuiCol_SeparatorActive] = kAccent;
  c[ImGuiCol_ResizeGrip] = Rgb(0, 0.0f);
  c[ImGuiCol_ResizeGripHovered] = ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.6f);
  c[ImGuiCol_ResizeGripActive] = kAccent;
  c[ImGuiCol_InputTextCursor] = Rgb(0xf2f5f8);
  c[ImGuiCol_Tab] = kPanel;
  c[ImGuiCol_TabHovered] = Rgb(0x2b3037);
  c[ImGuiCol_TabSelected] = kPanel;  // the selected tab joins its panel
  c[ImGuiCol_TabSelectedOverline] = kAccent;
  c[ImGuiCol_TabDimmed] = kPanel;
  c[ImGuiCol_TabDimmedSelected] = kPanel;
  c[ImGuiCol_TabDimmedSelectedOverline] = kAccent;
  c[ImGuiCol_DockingPreview] = ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.55f);
  c[ImGuiCol_DockingEmptyBg] = Rgb(0x141518);
  c[ImGuiCol_PlotLines] = kTextDim;
  c[ImGuiCol_PlotHistogram] = kAccent;
  c[ImGuiCol_TableHeaderBg] = Rgb(0x24272c);
  c[ImGuiCol_TableBorderStrong] = kLine;
  c[ImGuiCol_TableBorderLight] = Rgb(0x282c31);
  c[ImGuiCol_TableRowBg] = Rgb(0, 0.0f);
  c[ImGuiCol_TableRowBgAlt] = Rgb(0xffffff, 0.015f);
  c[ImGuiCol_TextLink] = Rgb(0x6fb6ff);
  c[ImGuiCol_TextSelectedBg] = ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.45f);
  c[ImGuiCol_NavCursor] = kAccent;
  c[ImGuiCol_ModalWindowDimBg] = Rgb(0, 0.5f);
}

bool BeginPanel(const char* name, bool* open)
{
  static int last = -1, before = -1;  // frames in which panels were drawn
  const int frame = ImGui::GetFrameCount();
  if (last != frame) before = std::exchange(last, frame);
  return ImGui::Begin(name, open, before + 1 < frame ? ImGuiWindowFlags_NoFocusOnAppearing : 0);
}

// The shadow goes to the background list: under every window, over the level.
bool BeginCard(const char* name, ImVec2 pos, ImVec2 pivot, ImGuiWindowFlags more)
{
  const float unit = ImGui::GetFontSize();
  ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(unit * 0.45f, unit * 0.45f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, unit * 0.55f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, Rgb(0x17191c, 0.94f));
  // Only while a number is typed does Tab go on to the next field. Otherwise the keys belong to the level.
  const ImGuiWindowFlags keys = ImGui::GetIO().WantTextInput ? ImGuiWindowFlags_NoNavFocus : ImGuiWindowFlags_NoNav;
  const bool open = ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | keys | more);
  if (open && ImGui::GetCurrentWindow()->HiddenFramesCanSkipItems <= 0) {
    const ImVec2 a = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    ImDrawList* under = ImGui::GetBackgroundDrawList();
    for (int i = 1; i <= 9; ++i) {
      const float grow = i * unit * 0.11f, down = unit * 0.25f;
      under->AddRectFilled(ImVec2(a.x - grow, a.y - grow + down), ImVec2(a.x + size.x + grow, a.y + size.y + grow + down),
                           IM_COL32(0, 0, 0, 6), unit * 0.55f + grow);
    }
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));  // of the menus this card opens
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 4));
  return open;
}

void EndCard()
{
  ImGui::PopStyleVar(2);
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(5);
}

namespace {
constexpr float kIconColumn = 1.75f, kBarPad = 0.6f;  // in font heights

ImVec2 KeySize(const char* key)
{
  const float unit = ImGui::GetFontSize();
  const float text = ImGui::CalcTextSize(key).x * 0.8f;
  return ImVec2(std::max(text + unit * 0.55f, unit * 1.3f), unit * 1.3f);
}
}  // namespace

float BarButtonWidth(const BarItem& item)
{
  const float unit = ImGui::GetFontSize();
  const bool picture = item.icon || item.pictogram >= 0;
  float w = unit * kBarPad * 2.0f;
  if (item.text) w += ImGui::CalcTextSize(item.text).x + (picture ? unit * (kIconColumn - 0.15f) : 0.0f);
  else if (picture) w += unit * 1.1f;
  if (item.key) w += KeySize(item.key).x + unit * 0.6f;
  return w;
}

bool BarButton(const BarItem& item)
{
  const float unit = ImGui::GetFontSize();
  const ImVec2 size(item.width > 0 ? item.width : BarButtonWidth(item), item.height > 0 ? item.height : unit * 2.0f);
  const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
  const bool pressed = ImGui::InvisibleButton(item.name, size);
  const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  const bool off = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  if (item.active) draw->AddRectFilled(a, b, ImGui::GetColorU32(hovered ? Rgb(0x58abff) : kAccent), unit * 0.35f);
  else if (hovered || held) draw->AddRectFilled(a, b, ImGui::GetColorU32(held ? Rgb(0x3a4047) : Rgb(0x2b2f35)), unit * 0.35f);
  const ImU32 color = item.active ? IM_COL32_WHITE : ImGui::GetColorU32(off || item.dim ? ImGuiCol_TextDisabled : ImGuiCol_Text, off ? 0.55f : 1.0f);
  const float middle = (a.y + b.y) * 0.5f;
  float x = a.x + unit * kBarPad;
  if (item.icon || item.pictogram >= 0) {
    const float box = item.text ? unit * 1.1f : size.x - unit * kBarPad * 2.0f;  // the icon stands in the middle of this
    const float center = x + box * 0.5f;
    if (item.pictogram >= 0) {
      const float half = unit * 0.62f;
      DrawPictogram(draw, item.pictogram, ImVec2(center - half, middle - half), ImVec2(center + half, middle + half), color);
    } else {
      const ImVec2 glyph = ImGui::CalcTextSize(item.icon);
      draw->AddText(ImVec2(std::floor(center - glyph.x * 0.5f), std::floor(middle - glyph.y * 0.5f)), color, item.icon);
    }
    x += unit * (kIconColumn - 0.15f);
  }
  if (item.text) draw->AddText(ImVec2(std::floor(x), std::floor(middle - ImGui::GetTextLineHeight() * 0.5f)), color, item.text);
  if (item.key) {
    const ImVec2 box = KeySize(item.key);
    const ImVec2 at(b.x - box.x - unit * 0.5f, std::floor(middle - box.y * 0.5f));
    draw->AddRectFilled(at, ImVec2(at.x + box.x, at.y + box.y), item.active ? IM_COL32(255, 255, 255, 60) : ImGui::GetColorU32(kField), unit * 0.25f);
    const float small = unit * 0.8f, w = ImGui::CalcTextSize(item.key).x * 0.8f;
    draw->AddText(ImGui::GetFont(), small, ImVec2(at.x + (box.x - w) * 0.5f, middle - small * 0.5f),
                  item.active ? IM_COL32_WHITE : ImGui::GetColorU32(ImGuiCol_TextDisabled), item.key);
  }
  if (item.tip && *item.tip) ImGui::SetItemTooltip("%s", item.tip);
  return pressed;
}

void BarDivider(float height)
{
  const float unit = ImGui::GetFontSize(), h = height > 0 ? height : unit * 2.0f;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(unit * 0.7f, h));
  const float x = std::floor(at.x + unit * 0.35f);
  ImGui::GetWindowDrawList()->AddLine(ImVec2(x, at.y + h * 0.18f), ImVec2(x, at.y + h * 0.82f), ImGui::GetColorU32(kLine));
}

std::string DisplayName(const char* label)
{
  const char* end = std::strstr(label, "##");
  std::string raw(label, end ? end : label + std::strlen(label));
  if (raw.empty()) return raw;
  // Degrees show in the value (see Format): rotationDeg -> "Rotation".
  if (raw.size() > 3 && raw.compare(raw.size() - 3, 3, "Deg") == 0 && raw.find(' ') == std::string::npos) raw.resize(raw.size() - 3);
  std::string out;
  const bool identifier = raw.find_first_of(" ()") == std::string::npos;
  for (size_t i = 0; i < raw.size(); ++i) {
    const char ch = raw[i];
    // camelCase -> Camel Case (identifiers only; written labels keep their words).
    if (identifier && i > 0 && std::isupper(static_cast<unsigned char>(ch)) && !std::isupper(static_cast<unsigned char>(raw[i - 1])))
      out += ' ';
    out += (i == 0 || (identifier && out.size() >= 2 && out[out.size() - 1] == ' ')) ? static_cast<char>(std::toupper(static_cast<unsigned char>(ch))) : ch;
  }
  return out;
}

const char* Format(const char* label)
{
  const size_t n = std::strlen(label);
  return n > 3 && std::strcmp(label + n - 3, "Deg") == 0 ? "%.1f\xc2\xb0" : "%.3f";
}

bool ButtonInRow(const char* label, bool first)
{
  const ImGuiStyle& style = ImGui::GetStyle();
  const float w = ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.0f;
  if (!first) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < w) ImGui::NewLine();
  }
  return ImGui::Button(label);
}

const char* Label(const char* label)
{
  static thread_local std::string id;
  const std::string name = DisplayName(label);
  const ImGuiStyle& style = ImGui::GetStyle();
  const float x0 = ImGui::GetCursorPosX();
  const float avail = ImGui::GetContentRegionAvail().x;
  const float split = std::max(avail * kLabelFraction, ImGui::GetFontSize() * 4.0f);
  // The name, cut with "..." to its column (full name in a tooltip).
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const float w = split - style.ItemSpacing.x, h = ImGui::GetFrameHeight();
  ImGui::Dummy(ImVec2(w, h));
  const ImVec2 size = ImGui::CalcTextSize(name.c_str());
  const ImVec2 textPos(pos.x, pos.y + style.FramePadding.y);
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), textPos, ImVec2(pos.x + w, pos.y + h), pos.x + w, name.c_str(), nullptr, &size);
  if (size.x > w && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name.c_str());
  ImGui::SameLine(x0 + split, 0.0f);
  const float trailing = RowTrailing();
  resetX = trailing > 0.0f ? x0 + avail - ImGui::GetFrameHeight() : -1.0f;
  ImGui::SetNextItemWidth(trailing > 0.0f ? -trailing : -FLT_MIN);
  id = "##";
  id += label;
  return id.c_str();
}

bool DragVec(const char* label, float* v, int n, float speed, const char* format)
{
  static const ImU32 kAxis[4] = {IM_COL32(200, 60, 45, 255), IM_COL32(95, 165, 45, 255), IM_COL32(45, 100, 215, 255),
                                 IM_COL32(150, 150, 150, 255)};
  const char* id = Label(label);
  ImGui::PushID(id);
  const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
  const float avail = ImGui::GetContentRegionAvail().x - RowTrailing();
  const float w = std::max((avail - spacing * (n - 1)) / n, 20.0f);
  bool changed = false;
  for (int i = 0; i < n; ++i) {
    if (i > 0) ImGui::SameLine(0.0f, spacing);
    ImGui::PushID(i);
    ImGui::SetNextItemWidth(w);
    changed |= ImGui::DragFloat("##v", &v[i], speed, 0.0f, 0.0f, format);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddRectFilled(a, ImVec2(a.x + 3.0f, b.y), kAxis[std::min(i, 3)], ImGui::GetStyle().FrameRounding,
                                              ImDrawFlags_RoundCornersLeft);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

bool ColorRow(const char* label, float* rgb)
{
  const char* id = Label(label);
  bool changed = false;
  ImGui::PushID(id);
  const ImVec4 col(rgb[0], rgb[1], rgb[2], 1.0f);
  if (ImGui::ColorButton("##swatch", col, ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_Float,
                         ImVec2(ImGui::GetContentRegionAvail().x - RowTrailing(), ImGui::GetFrameHeight())))
    ImGui::OpenPopup("picker");
  if (ImGui::BeginPopup("picker")) {
    changed = ImGui::ColorPicker3("##picker", rgb, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_DisplayRGB);
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

ResetColumn::ResetColumn() { ++resetDepth; }
ResetColumn::~ResetColumn()
{
  --resetDepth;
  resetX = -1.0f;
}

float RowTrailing() { return resetDepth > 0 ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x : 0.0f; }

bool ResetButton(bool show, const char* tooltip)
{
  const float x = resetX;
  resetX = -1.0f;  // one button per row
  if (!show || x < 0.0f) return false;
  // Keep the row's widget as the "last item", so a SetItemTooltip or
  // IsItemDeactivatedAfterEdit after the row still refers to it.
  const ImGuiLastItemData widget = GImGui->LastItemData;
  ImGui::SameLine(x, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.90f, 0.75f, 0.35f, 1.0f));
  const float h = ImGui::GetFrameHeight();
  const bool pressed = ImGui::Button(ICON_LC_UNDO_2 "##reset", ImVec2(h, h));
  ImGui::PopStyleColor(2);
  if (tooltip && *tooltip) ImGui::SetItemTooltip("%s", tooltip);
  GImGui->LastItemData = widget;
  return pressed;
}

void ValueRow(const char* label, const char* fmt, ...)
{
  Label(label);
  ImGui::AlignTextToFramePadding();
  va_list args;
  va_start(args, fmt);
  ImGui::TextDisabledV(fmt, args);
  va_end(args);
}

bool IconButton(const char* icon, const char* tooltip, bool active)
{
  const float h = ImGui::GetFrameHeight();
  const char* id = std::strstr(icon, "##");
  const size_t shown = id ? static_cast<size_t>(id - icon) : std::strlen(icon);
  const unsigned char lead = static_cast<unsigned char>(icon[0]);
  const size_t glyphBytes = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
  const bool square = shown == glyphBytes;
  if (active) {
    ImGui::PushStyleColor(ImGuiCol_Button, kSelectedRow);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccent);
  }
  const bool pressed = ImGui::Button(icon, square ? ImVec2(h, h) : ImVec2(0.0f, h));
  if (active) ImGui::PopStyleColor(2);
  if (tooltip && *tooltip) ImGui::SetItemTooltip("%s", tooltip);
  return pressed;
}

bool IconToggle(const char* icon, const char* tooltip, bool* v)
{
  if (!IconButton(icon, tooltip, *v)) return false;
  *v = !*v;
  return true;
}

namespace {

// Pictogram strokes in a unit square (0,0 top-left .. 1,1 bottom-right).
struct Pen {
  ImDrawList* dl;
  ImVec2 o;
  float s, w;
  ImU32 c;
  ImVec2 P(float x, float y) const { return ImVec2(o.x + x * s, o.y + y * s); }
  void Line(float x0, float y0, float x1, float y1) const { dl->AddLine(P(x0, y0), P(x1, y1), c, w); }
  void Circle(float x, float y, float r, int n = 0) const { dl->AddCircle(P(x, y), r * s, c, n, w); }
  void Dot(float x, float y, float r) const { dl->AddCircleFilled(P(x, y), r * s, c); }
  void Arc(float x, float y, float r, float a0, float a1) const
  {
    dl->PathArcTo(P(x, y), r * s, a0, a1, 24);
    dl->PathStroke(c, ImDrawFlags_None, w);
  }
  void Ellipse(float x, float y, float rx, float ry) const { dl->AddEllipse(P(x, y), ImVec2(rx * s, ry * s), c, 0.0f, 24, w); }
  void Poly(std::initializer_list<ImVec2> pts, bool closed) const
  {
    for (const ImVec2& p : pts) dl->PathLineTo(P(p.x, p.y));
    dl->PathStroke(c, closed ? ImDrawFlags_Closed : ImDrawFlags_None, w);
  }
  void Dashed(float x0, float y0, float x1, float y1, int n) const
  {
    for (int i = 0; i < n; i += 2)
      Line(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, x0 + (x1 - x0) * (i + 1) / n, y0 + (y1 - y0) * (i + 1) / n);
  }
};

constexpr float kPi = 3.14159265f;

}  // namespace

void DrawPictogram(ImDrawList* dl, int pic, ImVec2 min, ImVec2 max, ImU32 color)
{
  const float s = std::min(max.x - min.x, max.y - min.y);
  const ImVec2 o((min.x + max.x - s) * 0.5f, (min.y + max.y - s) * 0.5f);
  const Pen p{dl, o, s, std::max(1.4f, s / 20.0f), color};
  switch (pic) {
  case kPicChamber:  // a dome over a floor
    p.Line(0.08f, 0.78f, 0.92f, 0.78f);
    p.Arc(0.5f, 0.78f, 0.38f, kPi, 2.0f * kPi);
    p.Ellipse(0.5f, 0.78f, 0.38f, 0.07f);
    break;
  case kPicPassage:  // a bending tube with its mouth
    p.dl->AddBezierCubic(p.P(0.1f, 0.35f), p.P(0.45f, 0.2f), p.P(0.55f, 0.55f), p.P(0.9f, 0.42f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.1f, 0.65f), p.P(0.45f, 0.5f), p.P(0.55f, 0.85f), p.P(0.9f, 0.72f), color, p.w);
    p.Ellipse(0.1f, 0.5f, 0.06f, 0.15f);
    break;
  case kPicWallPath:  // a wall pushed in by a profile
    p.Line(0.25f, 0.1f, 0.25f, 0.9f);
    p.dl->AddBezierCubic(p.P(0.25f, 0.15f), p.P(0.75f, 0.3f), p.P(0.75f, 0.7f), p.P(0.25f, 0.85f), color, p.w);
    p.Dot(0.25f, 0.85f, 0.06f);
    p.Line(0.1f, 0.9f, 0.9f, 0.9f);
    break;
  case kPicPassageWall:  // a passage section with a dent
    p.Line(0.12f, 0.85f, 0.88f, 0.85f);
    p.Poly({{0.12f, 0.85f}, {0.12f, 0.5f}}, false);
    p.Arc(0.5f, 0.5f, 0.38f, kPi, 1.5f * kPi);
    p.dl->AddBezierCubic(p.P(0.5f, 0.12f), p.P(0.6f, 0.35f), p.P(0.75f, 0.45f), p.P(0.88f, 0.5f), color, p.w);
    p.Line(0.88f, 0.5f, 0.88f, 0.85f);
    break;
  case kPicSkylight:  // a shaft from the ground into a dome, sun above
    p.Line(0.05f, 0.3f, 0.38f, 0.3f);
    p.Line(0.62f, 0.3f, 0.95f, 0.3f);
    p.Line(0.38f, 0.3f, 0.4f, 0.55f);
    p.Line(0.62f, 0.3f, 0.6f, 0.55f);
    p.Arc(0.5f, 0.9f, 0.36f, kPi * 1.08f, kPi * 1.92f);
    p.Circle(0.5f, 0.1f, 0.06f);
    break;
  case kPicAlcove:  // a niche in a wall
    p.Line(0.2f, 0.1f, 0.2f, 0.35f);
    p.Line(0.2f, 0.75f, 0.2f, 0.9f);
    p.Arc(0.2f, 0.55f, 0.2f, -0.5f * kPi, 0.5f * kPi);
    p.Line(0.1f, 0.9f, 0.9f, 0.9f);
    break;
  case kPicRoom:  // three overlapping lobes
    p.Circle(0.36f, 0.58f, 0.22f);
    p.Circle(0.64f, 0.58f, 0.22f);
    p.Circle(0.5f, 0.36f, 0.22f);
    break;
  case kPicShaft:  // a tall vertical hole
    p.Line(0.1f, 0.15f, 0.36f, 0.15f);
    p.Line(0.64f, 0.15f, 0.9f, 0.15f);
    p.Line(0.36f, 0.15f, 0.36f, 0.88f);
    p.Line(0.64f, 0.15f, 0.64f, 0.88f);
    p.Ellipse(0.5f, 0.88f, 0.14f, 0.05f);
    break;
  case kPicPillar:  // a column from floor to ceiling
    p.Line(0.1f, 0.1f, 0.9f, 0.1f);
    p.Line(0.1f, 0.9f, 0.9f, 0.9f);
    p.dl->AddBezierCubic(p.P(0.38f, 0.1f), p.P(0.45f, 0.4f), p.P(0.45f, 0.6f), p.P(0.36f, 0.9f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.62f, 0.1f), p.P(0.55f, 0.4f), p.P(0.55f, 0.6f), p.P(0.64f, 0.9f), color, p.w);
    break;
  case kPicBoulder:  // a rock on the floor
    p.Poly({{0.2f, 0.85f}, {0.15f, 0.6f}, {0.3f, 0.38f}, {0.55f, 0.3f}, {0.78f, 0.42f}, {0.86f, 0.66f}, {0.8f, 0.85f}}, false);
    p.Line(0.05f, 0.85f, 0.95f, 0.85f);
    break;
  case kPicArch:  // a natural arch
    p.Line(0.05f, 0.88f, 0.95f, 0.88f);
    p.Arc(0.5f, 0.62f, 0.4f, kPi, 2.0f * kPi);
    p.Arc(0.5f, 0.88f, 0.2f, kPi, 2.0f * kPi);
    p.Line(0.1f, 0.62f, 0.1f, 0.88f);
    p.Line(0.9f, 0.62f, 0.9f, 0.88f);
    break;
  case kPicEmpty:  // a dashed square
    p.Dashed(0.15f, 0.15f, 0.85f, 0.15f, 7);
    p.Dashed(0.85f, 0.15f, 0.85f, 0.85f, 7);
    p.Dashed(0.85f, 0.85f, 0.15f, 0.85f, 7);
    p.Dashed(0.15f, 0.85f, 0.15f, 0.15f, 7);
    p.Line(0.5f, 0.38f, 0.5f, 0.62f);
    p.Line(0.38f, 0.5f, 0.62f, 0.5f);
    break;
  case kPicPointLight:  // a bulb with rays
    p.Circle(0.5f, 0.5f, 0.16f);
    for (int i = 0; i < 8; ++i) {
      const float a = i * kPi / 4.0f;
      p.Line(0.5f + std::cos(a) * 0.26f, 0.5f + std::sin(a) * 0.26f, 0.5f + std::cos(a) * 0.4f, 0.5f + std::sin(a) * 0.4f);
    }
    break;
  case kPicSpotLight:  // a lamp and its cone
    p.Circle(0.5f, 0.16f, 0.08f);
    p.Line(0.44f, 0.22f, 0.18f, 0.84f);
    p.Line(0.56f, 0.22f, 0.82f, 0.84f);
    p.Ellipse(0.5f, 0.84f, 0.32f, 0.07f);
    break;
  case kPicStairs:
    p.Poly({{0.1f, 0.88f}, {0.1f, 0.68f}, {0.36f, 0.68f}, {0.36f, 0.48f}, {0.62f, 0.48f}, {0.62f, 0.28f}, {0.9f, 0.28f}, {0.9f, 0.88f}}, true);
    break;
  case kPicBuiltRoom:  // walls seen from above, with a floor in them
    p.Poly({{0.1f, 0.4f}, {0.5f, 0.18f}, {0.9f, 0.4f}, {0.5f, 0.62f}}, true);
    p.Poly({{0.1f, 0.4f}, {0.1f, 0.68f}, {0.5f, 0.9f}, {0.9f, 0.68f}, {0.9f, 0.4f}}, false);
    p.Line(0.5f, 0.62f, 0.5f, 0.9f);
    break;
  case kPicDoor:
    p.Poly({{0.08f, 0.88f}, {0.28f, 0.88f}, {0.28f, 0.12f}, {0.72f, 0.12f}, {0.72f, 0.88f}, {0.92f, 0.88f}}, false);
    p.Dot(0.6f, 0.52f, 0.05f);
    break;
  case kPicFog:
    p.dl->AddBezierCubic(p.P(0.1f, 0.35f), p.P(0.35f, 0.15f), p.P(0.6f, 0.5f), p.P(0.9f, 0.3f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.1f, 0.55f), p.P(0.35f, 0.35f), p.P(0.6f, 0.7f), p.P(0.9f, 0.5f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.1f, 0.75f), p.P(0.35f, 0.55f), p.P(0.6f, 0.9f), p.P(0.9f, 0.7f), color, p.w);
    break;
  case kPicProbe:  // a mirror ball
    p.Circle(0.5f, 0.5f, 0.38f);
    p.Arc(0.5f, 0.5f, 0.25f, 1.05f * kPi, 1.45f * kPi);
    break;
  case kPicPlayer:
    p.Circle(0.5f, 0.24f, 0.12f);
    p.Poly({{0.28f, 0.52f}, {0.5f, 0.44f}, {0.72f, 0.52f}}, false);
    p.Line(0.5f, 0.42f, 0.5f, 0.64f);
    p.Poly({{0.34f, 0.9f}, {0.5f, 0.64f}, {0.66f, 0.9f}}, false);
    break;
  case kPicLand:
    p.Poly({{0.06f, 0.85f}, {0.34f, 0.3f}, {0.5f, 0.56f}, {0.62f, 0.4f}, {0.94f, 0.85f}}, true);
    break;
  case kPicMountain:  // a peak with snow
    p.Poly({{0.04f, 0.86f}, {0.42f, 0.14f}, {0.62f, 0.5f}, {0.72f, 0.36f}, {0.96f, 0.86f}}, true);
    p.Poly({{0.29f, 0.39f}, {0.38f, 0.48f}, {0.44f, 0.38f}, {0.54f, 0.47f}}, false);
    break;
  case kPicHills:
    p.dl->AddBezierCubic(p.P(0.04f, 0.72f), p.P(0.2f, 0.3f), p.P(0.42f, 0.3f), p.P(0.6f, 0.62f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.42f, 0.84f), p.P(0.55f, 0.5f), p.P(0.78f, 0.46f), p.P(0.96f, 0.84f), color, p.w);
    p.Line(0.04f, 0.84f, 0.96f, 0.84f);
    break;
  case kPicRoad:
    p.dl->AddBezierCubic(p.P(0.2f, 0.9f), p.P(0.25f, 0.5f), p.P(0.5f, 0.6f), p.P(0.5f, 0.12f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.7f, 0.9f), p.P(0.7f, 0.6f), p.P(0.85f, 0.55f), p.P(0.8f, 0.12f), color, p.w);
    break;
  case kPicFlag:
    p.Line(0.28f, 0.1f, 0.28f, 0.9f);
    p.Poly({{0.28f, 0.14f}, {0.84f, 0.3f}, {0.28f, 0.5f}}, false);
    p.Line(0.14f, 0.9f, 0.42f, 0.9f);
    break;
  case kPicSpring:
    p.Line(0.2f, 0.36f, 0.8f, 0.36f);
    p.Poly({{0.3f, 0.36f}, {0.7f, 0.48f}, {0.3f, 0.6f}, {0.7f, 0.72f}, {0.3f, 0.86f}}, false);
    p.Line(0.2f, 0.88f, 0.8f, 0.88f);
    p.Line(0.5f, 0.26f, 0.5f, 0.06f);
    p.Poly({{0.38f, 0.17f}, {0.5f, 0.05f}, {0.62f, 0.17f}}, false);
    break;
  case kPicGate:
    p.Line(0.2f, 0.9f, 0.2f, 0.22f);
    p.Line(0.8f, 0.9f, 0.8f, 0.22f);
    p.Line(0.08f, 0.22f, 0.92f, 0.22f);
    p.Line(0.5f, 0.38f, 0.5f, 0.78f);
    p.Line(0.33f, 0.48f, 0.67f, 0.68f);
    p.Line(0.33f, 0.68f, 0.67f, 0.48f);
    break;
  case kPicFire:
    p.dl->AddBezierCubic(p.P(0.5f, 0.08f), p.P(0.58f, 0.34f), p.P(0.82f, 0.42f), p.P(0.78f, 0.66f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.78f, 0.66f), p.P(0.74f, 0.98f), p.P(0.26f, 0.98f), p.P(0.22f, 0.66f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.22f, 0.66f), p.P(0.2f, 0.5f), p.P(0.3f, 0.44f), p.P(0.34f, 0.34f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.34f, 0.34f), p.P(0.42f, 0.5f), p.P(0.52f, 0.3f), p.P(0.5f, 0.08f), color, p.w);
    break;
  case kPicWater:  // a pond with two waves on it
    p.Ellipse(0.5f, 0.56f, 0.43f, 0.28f);
    p.dl->AddBezierCubic(p.P(0.24f, 0.5f), p.P(0.33f, 0.4f), p.P(0.42f, 0.6f), p.P(0.51f, 0.5f), color, p.w);
    p.dl->AddBezierCubic(p.P(0.46f, 0.66f), p.P(0.55f, 0.56f), p.P(0.64f, 0.76f), p.P(0.73f, 0.66f), color, p.w);
    break;
  case kPicSea:  // waves up to the horizon
    p.Line(0.06f, 0.28f, 0.94f, 0.28f);
    for (const float y : {0.52f, 0.78f}) {
      p.dl->AddBezierCubic(p.P(0.06f, y), p.P(0.2f, y - 0.17f), p.P(0.36f, y + 0.17f), p.P(0.5f, y), color, p.w);
      p.dl->AddBezierCubic(p.P(0.5f, y), p.P(0.64f, y - 0.17f), p.P(0.8f, y + 0.17f), p.P(0.94f, y), color, p.w);
    }
    break;
  case kPicSpikedBall:
    p.Circle(0.5f, 0.5f, 0.25f, 24);
    for (int k = 0; k < 8; ++k) {
      const float a = k * kPi / 4.0f, x = std::cos(a), y = std::sin(a);
      p.Line(0.5f + x * 0.25f, 0.5f + y * 0.25f, 0.5f + x * 0.42f, 0.5f + y * 0.42f);
    }
    break;
  case kPicBox:  // an isometric cube
    p.Poly({{0.5f, 0.12f}, {0.86f, 0.3f}, {0.86f, 0.7f}, {0.5f, 0.88f}, {0.14f, 0.7f}, {0.14f, 0.3f}}, true);
    p.Poly({{0.14f, 0.3f}, {0.5f, 0.48f}, {0.86f, 0.3f}}, false);
    p.Line(0.5f, 0.48f, 0.5f, 0.88f);
    break;
  case kPicSphere:
    p.Circle(0.5f, 0.5f, 0.38f, 32);
    p.Ellipse(0.5f, 0.5f, 0.38f, 0.12f);
    break;
  case kPicCylinder:
    p.Ellipse(0.5f, 0.2f, 0.3f, 0.09f);
    p.Line(0.2f, 0.2f, 0.2f, 0.8f);
    p.Line(0.8f, 0.2f, 0.8f, 0.8f);
    for (int i=0; i<=16; ++i) {
      const float a = kPi*i/16.f;
      p.dl->PathLineTo(p.P(.5f+.3f*std::cos(a),.8f+.09f*std::sin(a)));
    }
    p.dl->PathStroke(p.c,0,p.w);
    break;
  case kPicCapsule:
    p.Line(.29f, .31f, .29f, .69f);
    p.Line(.71f, .31f, .71f, .69f);
    p.Arc(.5f, .31f, .21f, kPi, 2*kPi);
    p.Arc(.5f, .69f, .21f, 0, kPi);
    break;
  case kPicCone:
    p.Line(.5f, .12f, .15f, .77f);
    p.Line(.5f, .12f, .85f, .77f);
    p.Ellipse(.5f, .77f, .35f, .10f);
    break;
  case kPicEllipsoid:
    p.Ellipse(.5f, .5f, .41f, .25f);
    p.Ellipse(.5f, .5f, .14f, .25f);
    break;
  case kPicTorus:
    p.Ellipse(.5f, .5f, .41f, .30f);
    p.Ellipse(.5f, .5f, .20f, .10f);
    break;
  case kPicPath:
    p.dl->AddBezierCubic(p.P(.13f,.78f), p.P(.2f,-.45f), p.P(.8f,1.45f), p.P(.87f,.22f), color, p.w);
    p.Dot(.13f,.78f,.055f);
    p.Dot(.5f,.5f,.055f);
    p.Dot(.87f,.22f,.055f);
    break;
  case kPicPlane:
    p.Poly({{0.1f, 0.62f}, {0.4f, 0.38f}, {0.9f, 0.38f}, {0.6f, 0.62f}}, true);
    break;
  default: break;
  }
}

bool Tile(const char* id, int pictogram, const char* label, bool active, float size)
{
  ImGui::PushID(id);
  const float textH = ImGui::GetTextLineHeight();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const ImVec2 full(size, size + textH + 6.0f);
  const bool pressed = ImGui::InvisibleButton("##tile", full);
  const bool hovered = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 bg = active    ? ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.55f))
                   : hovered ? ImGui::GetColorU32(ImGuiCol_ButtonHovered)
                             : ImGui::GetColorU32(ImGuiCol_FrameBg);
  dl->AddRectFilled(at, ImVec2(at.x + full.x, at.y + full.y), bg, 4.0f);
  if (active) dl->AddRect(at, ImVec2(at.x + full.x, at.y + full.y), ImGui::GetColorU32(kAccent), 4.0f, 0, 1.5f);
  const float pad = size * 0.18f;
  DrawPictogram(dl, pictogram, ImVec2(at.x + pad, at.y + pad * 0.8f), ImVec2(at.x + size - pad, at.y + size - pad * 1.2f),
                ImGui::GetColorU32(hovered || active ? ImGuiCol_Text : ImGuiCol_TextDisabled));
  // The label, centred; a long one is drawn smaller (down to 72%), then clipped.
  const float fontSize = ImGui::GetFontSize();
  const float tw = ImGui::CalcTextSize(label).x;
  const float fit = std::clamp((full.x - 6.0f) / std::max(tw, 1.0f), 0.72f, 1.0f);
  const ImVec2 tp(at.x + std::max(2.0f, (full.x - tw * fit) * 0.5f), at.y + size - 2.0f + textH * (1.0f - fit) * 0.5f);
  dl->PushClipRect(at, ImVec2(at.x + full.x, at.y + full.y), true);
  dl->AddText(ImGui::GetFont(), fontSize * fit, tp, ImGui::GetColorU32(ImGuiCol_Text), label);
  dl->PopClipRect();
  ImGui::PopID();
  return pressed;
}

bool PictogramMenuItem(int pictogram, const char* label, bool selected)
{
  const float h = ImGui::GetTextLineHeight();
  char padded[160];
  std::snprintf(padded, sizeof(padded), "        %s", label);  // room for the pictogram
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::MenuItem(padded, nullptr, selected);
  DrawPictogram(ImGui::GetWindowDrawList(), pictogram, ImVec2(at.x, at.y), ImVec2(at.x + h * 1.3f, at.y + h * 1.1f),
                ImGui::GetColorU32(ImGuiCol_Text));
  return clicked;
}

}  // namespace cave::ui
