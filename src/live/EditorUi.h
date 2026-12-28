#pragma once
// The editor's look: dark blue-grey panels, slightly lighter fields and one
// blue accent. Property rows have the name on the left, the value filling the
// right. The bars that float over the level are cards (BeginCard).
//
//   ImGui::DragFloat(ui::Label("radius"), &r);   // "Radius" | [ 8.000      ]
//
// Label draws the name, sets the next widget's width and returns a hidden
// ImGui label ("##radius") for the widget, so any widget becomes a row.

#include <live/Pictograms.h>

#include <glm/glm.hpp>
#include <imgui.h>

#include <string>

namespace cave::ui {

// A proportional step feels the same at pebble and mountain scale.
inline bool BrushResize(float& radius,float minimum,float maximum)
{
  const auto& io=ImGui::GetIO();
  // Focusing the sculpt panel can keep keyboard navigation enabled
  // even with the pointer back over the viewport. Respect active widgets.
  if (io.WantTextInput || ImGui::IsAnyItemActive() || io.KeyCtrl || io.KeyAlt || io.KeySuper ||
      ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) return false;
  const int direction=int(ImGui::IsKeyPressed(ImGuiKey_RightBracket,true))-
                      int(ImGui::IsKeyPressed(ImGuiKey_LeftBracket,true));
  if (!direction) return false;
  radius=glm::clamp(direction>0 ? radius*1.125f : radius/1.125f, minimum, maximum);
  return true;
}

// Colours shared by the editor panels.
inline constexpr ImVec4 Rgb(int hex, float alpha = 1.0f)
{
  return ImVec4(float((hex >> 16) & 255) / 255.0f, float((hex >> 8) & 255) / 255.0f, float(hex & 255) / 255.0f, alpha);
}
inline constexpr ImVec4 kPanel = Rgb(0x1b1d21);
inline constexpr ImVec4 kField = Rgb(0x282c31);
inline constexpr ImVec4 kLine = Rgb(0x33383f);
inline constexpr ImVec4 kText = Rgb(0xdfe3e8);
inline constexpr ImVec4 kTextDim = Rgb(0x8d949e);
inline constexpr ImVec4 kAccent = Rgb(0x3b9bff);
inline constexpr ImVec4 kSelectedRow = Rgb(0x1f5fa8);  // white text stays readable on it
inline constexpr ImVec4 kError{1.0f, 0.38f, 0.33f, 1.0f};
inline constexpr ImVec4 kWarning{1.0f, 0.72f, 0.25f, 1.0f};
inline constexpr ImVec4 kGood{0.45f, 0.85f, 0.45f, 1.0f};

void ApplyStyle();
// The same font a little heavier, for the words that matter in a line. Null: only the plain one is there.
inline ImFont* boldFont = nullptr;
// The id of the dock space all panels and the level share.
inline constexpr const char* kEditorDockName = "CaveEditorDock";

// A bar that floats over the level: rounded, with a soft shadow, as large as its content. Always followed by EndCard.
// `pivot` is the corner of the card that lies at `pos`.
bool BeginCard(const char* name, ImVec2 pos, ImVec2 pivot = ImVec2(0, 0), ImGuiWindowFlags more = 0);
void EndCard();
// A button of a card or bar: an icon, words, or both. Scripts and checks find it by `name`, which is not shown.
// `width` 0: as wide as it needs. `pictogram` (>= 0) is drawn in place of the icon.
struct BarItem {
  const char* name;
  const char* icon = nullptr;
  const char* text = nullptr;
  const char* tip = nullptr;
  bool active = false;       // filled with the accent colour
  bool dim = false;          // quieter: nothing this button stands for is on
  float width = 0, height = 0;
  const char* key = nullptr; // its shortcut, in a small box at the right end
  int pictogram = -1;
};
bool BarButton(const BarItem& item);
float BarButtonWidth(const BarItem& item);
// A thin upright line between groups of a bar.
void BarDivider(float height = 0);

// "capsuleRadius" -> "Capsule Radius", "position on wall (deg)" -> "Position on wall (deg)".
// Anything after "##" is dropped.
std::string DisplayName(const char* label);

// Value format for a field: degrees ("...Deg") as "12.5" plus a degree sign, else "%.3f".
const char* Format(const char* label);
// A button that starts a new line when it doesn't fit after the previous one.
bool ButtonInRow(const char* label, bool first = false);

// Starts a property row (see above). The returned string lives until the next call.
const char* Label(const char* label);
// A panel in the frame around the level, in place of ImGui::Begin. The tab in front is decided here: one that you open
// comes to the front, but when all of them come back at once (the start, after Play) the one that was in front stays.
bool BeginPanel(const char* name, bool* open = nullptr);

// Fraction of the row given to names.
inline constexpr float kLabelFraction = 0.40f;

// Reset-to-default column (Unreal's yellow arrow). While a ResetColumn is
// alive (Details, World Settings), every row keeps a slot at its right end;
// ResetButton, called right after the row's widget, draws the arrow there when
// `show` (the value differs from its default) and returns true when clicked.
// Use inspect::Reset (live/Inspector.h), which also compares and assigns.
struct ResetColumn {
  ResetColumn();
  ~ResetColumn();
  ResetColumn(const ResetColumn&) = delete;
  ResetColumn& operator=(const ResetColumn&) = delete;
};
bool ResetButton(bool show, const char* tooltip);
// Width the current row keeps free at its right end (0 outside a ResetColumn).
float RowTrailing();

// Vectors with a coloured bar per component (x red, y green, z blue), each
// component its own drag field. Returns true when edited.
bool DragVec(const char* label, float* v, int n, float speed, const char* format = "%.3f");
inline bool DragVec3(const char* label, glm::vec3& v, float speed) { return DragVec(label, &v.x, 3, speed, Format(label)); }
inline bool DragVec2(const char* label, glm::vec2& v, float speed) { return DragVec(label, &v.x, 2, speed, Format(label)); }

// A colour as a full-width swatch; clicking it opens a picker.
bool ColorRow(const char* label, float* rgb);

// A read-only row.
void ValueRow(const char* label, const char* fmt, ...) IM_FMTARGS(2);

// An icon button (a Lucide glyph from live/Icons.h, optionally with text):
// square when it is only an icon, highlighted while `active`, with a tooltip.
bool IconButton(const char* icon, const char* tooltip, bool active = false);
// An icon toggle: flips *v on click.
bool IconToggle(const char* icon, const char* tooltip, bool* v);

void DrawPictogram(ImDrawList* dl, int pictogram, ImVec2 min, ImVec2 max, ImU32 color);
// A Place panel tile: the pictogram over its label, highlighted while active.
// True when clicked; the tile is the last item (drag sources attach to it).
bool Tile(const char* id, int pictogram, const char* label, bool active, float size);
// A menu row with a pictogram in front (Shift+A menu).
bool PictogramMenuItem(int pictogram, const char* label, bool selected = false);

// Selected rows in lists (outliner, tables) use the accent colour.
inline void PushSelectionColors()
{
  ImGui::PushStyleColor(ImGuiCol_Header, kSelectedRow);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Rgb(0x2b3037));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, kSelectedRow);
}
inline void PopSelectionColors() { ImGui::PopStyleColor(3); }

}  // namespace cave::ui
