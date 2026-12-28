// The bar at the top middle of the level: what the active tool places, or the
// few values of the brush or the selected thing that change most. Everything
// rarer is behind "..." or in the panels.
#include "LiveEditor.h"

#include <carver/LandShape.h>
#include <carver/LandStore.h>
#include <carver/LandmassResize.h>
#include <carver/PrimitiveResize.h>
#include <carver_ui/CarverEditor.h>
#include <engine/InputScript.h>
#include "LevelCommands.h"
#include "WaterResize.h"
#include <land/LandPlan.h>
#include <live/EditorUi.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace cave {

namespace {

// Tiles of a list in rows of five, or null: nothing was chosen.
const PlaceItem* ChooseTile(const std::vector<PlaceItem>& items, const std::string& active)
{
  const PlaceItem* chosen = nullptr;
  int n = 0;
  for (const PlaceItem& it : items) {
    if (n++ % 5) ImGui::SameLine();
    if (ui::Tile(it.id.c_str(), it.pictogram, it.label.c_str(), it.id == active, ImGui::GetFontSize() * 4.8f)) chosen = &it;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", it.tip.c_str());
  }
  return chosen;
}

// A name and its widget side by side, in the middle of the bar's height. Returns the hidden label of the widget.
const char* BarField(const char* name, float width)
{
  static std::string id;
  const float unit = ImGui::GetFontSize(), top = ImGui::GetCursorPosY();
  if (*name) {
    // Drawn by hand: text after a framed widget would sit a little lower.
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float line = std::floor(at.y + unit - ImGui::GetTextLineHeight() * 0.5f);
    ImGui::GetWindowDrawList()->AddText(ImVec2(at.x, line), ImGui::GetColorU32(ui::kTextDim), name);
    ImGui::Dummy(ImVec2(ImGui::CalcTextSize(name).x, unit * 2.0f));
    ImGui::SameLine(0, unit * 0.45f);
  }
  ImGui::SetCursorPosY(top + unit - ImGui::GetFrameHeight() * 0.5f);
  ImGui::SetNextItemWidth(width);
  id = std::string("##") + name;
  return id.c_str();
}

// Goes on in the same line after a field, whose own height differs from that of the bar.
void BarNext(float top, float gap)
{
  ImGui::SameLine(0, gap);
  ImGui::SetCursorPosY(top);
}

int LandPicture(const carver::LandChoice& choice)
{
  return !choice.solved ? ui::kPicLand : std::string_view(choice.name) == "Soft hills" ? ui::kPicHills : ui::kPicMountain;
}

}  // namespace

// A number of a tool: drag it, or click it and type. It is not in the level, so Esc in a drag puts it back from here.
template <class T>
bool LiveEditor::ToolNumber(const char* name, float width, T& value, float speed, T low, T high, const char* format)
{
  const T before = value;
  constexpr auto type = std::is_same_v<T, int> ? ImGuiDataType_S32 : ImGuiDataType_Float;
  const bool changed = ImGui::DragScalar(BarField(name, width), type, &value, speed, &low, &high, format, ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemActivated()) heldSetting_ = {ImGui::GetItemID(), [&value, before] { value = before; }};
  return changed;
}

void LiveEditor::ValueBar(App& app)
{
  const EditTool tool = ActiveTool(app);
  ObjectList(app);
  if (tool == EditTool::Select || tool == EditTool::Bevel || tool == EditTool::Measure) {
    if (!MountainBar(app)) SelectionBar(app);
    return;
  }
  const float unit = ImGui::GetFontSize(), gap = unit * 0.9f;
  if (ui::BeginCard("##valuebar", BarPlace(tool), ImVec2(0.5f, 0))) {
    const float top = ImGui::GetCursorPosY();
    const auto divider = [&] {
      ImGui::SameLine(0, unit * 0.2f);
      ImGui::SetCursorPosY(top);
      ui::BarDivider();
      BarNext(top, unit * 0.2f);
    };
    // What the tool is, in the colour of the active one.
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ToolInfo& info = InfoOf(tool);
    ImFont* bold = ui::boldFont ? ui::boldFont : ImGui::GetFont();
    ImGui::Dummy(ImVec2(unit * 2.4f + bold->CalcTextSizeA(unit, FLT_MAX, 0, info.name).x, unit * 2.0f));
    const float line = std::floor(at.y + unit * 1.0f - ImGui::GetTextLineHeight() * 0.5f);
    ImGui::GetWindowDrawList()->AddText(ImVec2(at.x + unit * 0.4f, line), ImGui::GetColorU32(ui::kAccent), info.icon);
    ImGui::GetWindowDrawList()->AddText(bold, unit, ImVec2(at.x + unit * 1.9f, line), ImGui::GetColorU32(ui::Rgb(0xf2f5f8)), info.name);
    divider();

    if (tool == EditTool::Paint) {
      auto& brush = carver_.brush;
      ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, unit * 28));
      if (ImGui::BeginCombo(BarField("Material", unit * 11), brush.materialId.empty() ? "None yet" : brush.materialId.c_str())) {
        for (const auto& m : app.scene.materials.entries)
          if (ImGui::Selectable(m.name.c_str(), m.name == brush.materialId)) brush.materialId = m.name;
        if (app.scene.materials.entries.empty()) ImGui::TextDisabled("Drag a material from Assets into the level first.");
        ImGui::EndCombo();
      }
      BarNext(top, gap);
      ToolNumber("Radius", unit * 5, brush.radius, .01f, .1f, 4.f, "%.2f m");
      BarNext(top, gap);
      ToolNumber("Strength", unit * 4.4f, brush.strength, .005f, .01f, 1.f, "%.2f");
      BarNext(top, gap * 0.6f);
      if (ui::BarButton({.name = "Erase", .icon = ICON_LC_ERASER, .text = "Erase", .tip = "Take this material away instead of painting it", .active = brush.erase}))
        brush.erase = !brush.erase;
    } else if (tool == EditTool::Sculpt) {
      auto& s = carver_.sculpt_;
      ImGui::BeginDisabled(s.dragging);
      ImGui::Combo(BarField("Brush", unit * 6.5f), &s.tool, CarverEditor::kSculptBrushes, IM_ARRAYSIZE(CarverEditor::kSculptBrushes));
      ImGui::EndDisabled();
      BarNext(top, gap);
      ToolNumber("Radius", unit * 5, s.radius, .025f, .1f, 32.f, "%.2f m");
      BarNext(top, gap);
      ToolNumber("Strength", unit * 4.4f, s.Strength(s.tool), .005f, .05f, 1.f, "%.2f");
      BarNext(top, gap * 0.6f);
      if (ui::BarButton({.name = "More of the brush", .icon = ICON_LC_ELLIPSIS, .tip = "All settings of the brush", .active = s.open})) s.open = !s.open;
    } else if (tool == EditTool::Scatter) {
      auto& rules = app.scene.scatter.rules;
      const auto name = [&](int i) {
        return std::to_string(i + 1) + "  " + (i < int(rules.size()) && !rules[i].model.empty() ? rules[i].model : std::string("Stone"));
      };
      if (ImGui::BeginCombo(BarField("Puts down", unit * 9), name(carver_.scatterPaint_).c_str())) {
        for (int i = 0; i < int(rules.size()); ++i)
          if (ImGui::Selectable(name(i).c_str(), i == carver_.scatterPaint_)) carver_.scatterPaint_ = i;
        ImGui::EndCombo();
      }
      BarNext(top, gap);
      ToolNumber("Radius", unit * 5, carver_.scatterRadius_, .1f, .1f, 128.f, "%.1f m");
      BarNext(top, gap * 0.6f);
      if (ui::BarButton({.name = "Erase", .icon = ICON_LC_ERASER, .text = "Erase", .tip = "Keep these places free", .active = !carver_.scatterInclude_}))
        carver_.scatterInclude_ = !carver_.scatterInclude_;
      ImGui::SameLine();
      if (ui::BarButton({.name = "More of the scatter", .icon = ICON_LC_ELLIPSIS, .tip = "Mesh, density, size and slope, in World Settings"})) {
        carver_.openScatter_ = true;
        ImGui::SetWindowFocus("World Settings");
      }
    } else if (tool == EditTool::Object) {
      const ItemInfo* item = FindItem(app.placing);
      const std::string shown = item && item->id.back() == '.' ? app.placing.substr(item->id.size()) : item ? item->label : "Choose";
      if (ui::BarButton({.name = "Choose an object", .text = (shown + "  " ICON_LC_CHEVRON_DOWN).c_str(), .tip = "Place something else"})) chooseObject_ = true;
    } else {
      ToolItems(app, tool);
    }
    MeasureBar(tool);
  }
  ui::EndCard();
}

// What a tool can place: the common ones side by side, the rest behind a button, exact numbers behind "...".
void LiveEditor::ToolItems(App& app, EditTool tool)
{
  const float unit = ImGui::GetFontSize();
  std::vector<PlaceItem> front, rest;
  for (PlaceItem& it : PlaceItems(app))
    if (it.info->tool == tool) (it.info->rare ? rest : front).push_back(std::move(it));
  if (front.size() + rest.size() > 1)
    for (const PlaceItem& it : front) {
      if (ui::BarButton({.name = it.id.c_str(), .text = it.label.c_str(), .tip = it.tip.c_str(), .active = it.id == app.placing, .pictogram = it.pictogram}) &&
          it.id != app.placing) SetTool(app, tool, it.id);
      ImGui::SameLine(0, unit * 0.15f);
    }
  if (!rest.empty()) {
    const auto other = std::find_if(rest.begin(), rest.end(), [&](const PlaceItem& it) { return it.id == app.placing; });
    const std::string label = (other == rest.end() ? "More" : other->label) + "  " ICON_LC_CHEVRON_DOWN;
    if (ui::BarButton({.name = "More shapes", .text = label.c_str(), .tip = "Shapes of rock", .active = other != rest.end(), .pictogram = other == rest.end() ? -1 : other->pictogram}))
      ImGui::OpenPopup("##moreitems");
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + unit * 0.7f), ImGuiCond_Appearing);
    if (ImGui::BeginPopup("##moreitems")) {
      ImGui::TextDisabled("Made of rock");
      if (const PlaceItem* chosen = ChooseTile(rest, app.placing)) {
        SetTool(app, tool, chosen->id);
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
    ImGui::SameLine(0, unit * 0.15f);
  }
  if (app.placing == "scene.room") {
    const float top = ImGui::GetCursorPosY();
    BarNext(top, unit * 0.4f);
    ToolNumber("Height", unit * 4.4f, room_.size.y, .05f, 1.f, 100.f, "%.2f m");
    BarNext(top, unit * 0.9f);
    ToolNumber("Wall", unit * 4.4f, room_.wall, .01f, .05f, 5.f, "%.2f m");
    BarNext(top, unit * 0.4f);
  }
  if (app.placing == "scene.opening") {
    const float top = ImGui::GetCursorPosY();
    BarNext(top, unit * 0.4f);
    const std::pair<const char*, float*> sizes[] = {{"Width", &opening_.width}, {"Door", &opening_.door}, {"Window", &opening_.window}};
    for (const auto& [name, value] : sizes) {
      ToolNumber(name, unit * 4.4f, *value, .05f, .2f, 50.f, "%.2f m");
      if (value != &opening_.width) ImGui::SetItemTooltip("How high a %s is that you cut", value == &opening_.door ? "door" : "window");
      BarNext(top, unit * (value == &opening_.window ? 0.4f : 0.9f));
    }
  }
  if (tool == EditTool::Land) {  // one landmass: how the next one is made
    const float top = ImGui::GetCursorPosY();
    const auto& all = carver::LandChoices();
    const land::Preset* armed = CarverEditor::MountainFromId(app.placing);
    const auto now = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.solved == armed; });
    if (ImGui::BeginCombo(BarField("Shape", unit * 9), now->name)) {
      for (const auto& choice : all) {
        if (ui::PictogramMenuItem(LandPicture(choice), choice.name, &choice == &*now) && &choice != &*now)
          SetTool(app, tool, choice.solved ? CarverEditor::MountainId(*choice.solved) : std::string("cave.shape.landmass"));
        ImGui::SetItemTooltip("%s.", choice.help);
      }
      ImGui::EndCombo();
    }
    ScriptItems::Note("Shape");
    ImGui::SetItemTooltip("How the next land is made: inside an outline you draw, or as a ready mountain");
    BarNext(top, unit * 0.4f);
    if (app.placing=="cave.shape.landmass") {
      const int chosen=CarverEditor::LandLookCombo(BarField("Look",unit*8),carver_.nextLandLook_,true);
      if (chosen!=carver_.nextLandLook_) {
        carver_.nextLandLook_=chosen;
        precision_.numericItem.clear(); // ask the selected template for its exact starting size
      }
      BarNext(top,unit*.4f);
    }
  }
  if (tool == EditTool::Water) {
    const float top = ImGui::GetCursorPosY();
    BarNext(top, unit * 0.4f);
    WaterKindCombo(BarField("Kind", unit * 7), waterKind_[app.placing == "scene.water.sea"]);
    ImGui::SetItemTooltip("The waves and colour of the next one");
    BarNext(top, unit * 0.4f);
  }
  if (tool == EditTool::Stairs) {
    const float top = ImGui::GetCursorPosY();
    auto& a = arrange_;
    ImGui::Combo(BarField("Shape", unit * 6), &a.stairKind, "Straight\0Curved\0Spiral\0");
    BarNext(top, unit * 0.9f);
    ToolNumber("Steps", unit * 4.4f, a.steps, .1f, 2, 64, "%d");
    BarNext(top, unit * 0.9f);
    ToolNumber("Rise", unit * 4.4f, a.rise, .005f, .02f, 1.f, "%.2f m");
    ImGui::SetItemTooltip("Height of one step. All of them: %.2f m", a.rise * float(a.steps));
    BarNext(top, unit * 0.9f);
    ToolNumber("Width", unit * 4.4f, a.width, .05f, .2f, 20.f, "%.2f m");
    BarNext(top, unit * 0.4f);
  }
  if (app.placing == "cave.tunnel") {
    const float top = ImGui::GetCursorPosY();
    auto& size = carver_.tunnel_.size;
    BarNext(top, unit * 0.4f);
    bool changed = ToolNumber("Width", unit * 4.4f, size.x, .05f, .5f, 50.f, "%.2f m");
    BarNext(top, unit * 0.9f);
    changed |= ToolNumber("Height", unit * 4.4f, size.y, .05f, .5f, 50.f, "%.2f m");
    if (changed) carver_.SizeTunnel();
    BarNext(top, unit * 0.4f);
  }
  // Coordinates to type, and how a mesh moves. Only where there is something to set.
  if (const ItemInfo* item = FindItem(app.placing); !item || !item->exact) {
    ImGui::Dummy(ImVec2(0, 0));
    return;
  }
  if (ui::BarButton({.name = "Exact placement", .icon = ICON_LC_ELLIPSIS, .tip = "Type where it goes and how large it is"})) ImGui::OpenPopup("##exact");
  ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + unit * 0.7f), ImGuiCond_Appearing);
  ImGui::SetNextWindowSize(ImVec2(unit * 20, 0));
  if (ImGui::BeginPopup("##exact")) {
    if (tool == EditTool::Block) MeshPlacement();
    ImGui::SetNextItemOpen(true, ImGuiCond_Appearing);
    PlacementNumbers(app);
    ImGui::EndPopup();
  }
}

// The Object tool: the player start, the actors of the project and the meshes this level already uses.
void LiveEditor::ObjectList(App& app)
{
  const float unit = ImGui::GetFontSize();
  if (std::exchange(chooseObject_, false)) ImGui::OpenPopup("##objects");
  ImGui::SetNextWindowPos(ImVec2(viewRectPoints_.x + paletteWidth_ + unit * 0.6f, viewRectPoints_.y + viewRectPoints_.w * 0.35f), ImGuiCond_Appearing);
  ImGui::SetNextWindowSizeConstraints(ImVec2(unit * 18, 0), ImVec2(unit * 24, viewRectPoints_.w * 0.6f));
  if (!ImGui::BeginPopup("##objects")) return;
  static ImGuiTextFilter filter;
  if (ImGui::IsWindowAppearing()) {
    filter.Clear();
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputTextWithHint("##objectfilter", ICON_LC_SEARCH "  Find an object", filter.InputBuf, IM_ARRAYSIZE(filter.InputBuf));
  if (ImGui::IsItemEdited()) filter.Build();
  if (ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();  // one press, not two
  std::string chosen;
  const auto row = [&](const std::string& id, int pictogram, const std::string& name) {
    if (filter.PassFilter(name.c_str()) && ui::PictogramMenuItem(pictogram, name.c_str(), app.placing == id)) chosen = id;
  };
  std::string group;
  for (const PlaceItem& it : PlaceItems(app)) {
    if (it.info->tool != EditTool::Object) continue;
    if (it.group != group) ImGui::SeparatorText((group = it.group).c_str());
    row(it.id, it.pictogram, it.label);
  }
  ImGui::Separator();
  if (ImGui::MenuItem("More in Assets", "Ctrl+Space")) app.view.contentOpen = true;
  if (!chosen.empty()) {
    SetTool(app, EditTool::Object, chosen);
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

// Between the tools and the view card, over the middle of the level if it fits there. In a narrow view one row lower.
// The bar is measured out of sight once before it is shown.
ImVec2 LiveEditor::BarPlace(EditTool tool) const
{
  const float width = barWidth_[size_t(tool)];
  if (width <= 0) return ImVec2(0, -10000);
  const float unit = ImGui::GetFontSize(), edge = std::floor(unit * 0.9f);
  const glm::vec4& v = viewRectPoints_;
  const float left = v.x + paletteWidth_ + unit * 0.6f, right = v.x + v.z - cardRight_ - unit * 0.6f, half = width * 0.5f;
  if (width <= right - left) return ImVec2(std::floor(std::clamp(v.x + v.z * 0.5f, left + half, right - half)), v.y + edge);
  const float low = v.x + v.z - edge - half;
  return ImVec2(std::floor(std::max(std::min(v.x + v.z * 0.5f, low), left + half)), v.y + edge + unit * 3.5f);
}

// The five values that shape the selected mountain, by the names they have in its text file, and what is being done about them.
bool LiveEditor::MountainBar(App& app)
{
  auto* shape=selected_.keys.size()==1 && selected_.Primary().kind==LevelKind::Shape ? carver_.SelectedShape() : nullptr;
  if (!shape || shape->terrain.relief.plan.empty() || ActiveTool(app)!=EditTool::Select || flying_) return false;
  auto& r=shape->terrain.relief;
  land::LandPlan plan;
  std::string wrong;
  try { plan=land::LandPlan::Read(r.plan); }
  catch (const std::invalid_argument& e) { wrong=e.what(); }
  const auto before=plan;
  const auto state=carver_.landWork_.Of(r);
  using State=carver::LandWork::Status;
  if (ui::BeginCard("##valuebar",BarPlace(EditTool::Select),ImVec2(.5f,0))) {
    ImGui::PushID(int(shape->id));
    const float unit=ImGui::GetFontSize(), top=ImGui::GetCursorPosY();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+unit*.6f);
    if (wrong.empty()) for (const char* name : {"Rain","Crumble","Settle","Patchy","Layers"}) {
      for (const auto& v : land::LandPlan::Values()) if (v.number && ImStricmp(v.name,name)==0) {
        ImGui::SliderFloat(BarField(name,unit*3.4f),&(plan.*v.number),v.low,v.high,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("%c%s. Ctrl+click to type it.",char(ImToUpper(v.help[0])),v.help+1);
      }
      BarNext(top,unit*.6f);
    } else {
      ImGui::SetCursorPosY(top+unit-ImGui::GetTextLineHeight()*.5f);
      ImGui::TextColored(ui::kWarning,"%s",wrong.c_str());
      BarNext(top,unit*.8f);
    }
    if (state.state==State::Running || state.state==State::Waiting) {
      ImGui::SetCursorPosY(top+unit-ImGui::GetFrameHeight()*.5f);
      ImGui::ProgressBar(state.done,ImVec2(unit*8,0),state.text.c_str());
      BarNext(top,unit*.3f);
      if (ui::BarButton({.name="Stop",.text="Stop",.tip="Keep the mountain as it looks now"})) carver_.landWork_.Cancel();
    } else if (state.state==State::Stopped) {
      if (ui::BarButton({.name="Go on",.text="Go on",.tip="The rock does not follow the values yet. Shape it now"})) carver_.landWork_.Resume();
    }
    ImGui::PopID();
    ImGui::SetCursorPosY(top+unit*2);
    ImGui::Dummy(ImVec2(0,0));
    MeasureBar(EditTool::Select);
  }
  ui::EndCard();
  if (wrong.empty() && !(plan==before)) r.plan=plan.Write(r.plan);
  return true;
}

// As wide as what was drawn just now, whatever the window still is.
void LiveEditor::MeasureBar(EditTool tool)
{
  const ImGuiWindow* window = ImGui::GetCurrentWindow();
  barWidth_[size_t(tool)] = std::ceil(window->DC.CursorMaxPos.x - window->Pos.x + ImGui::GetFontSize() * 0.45f);
}

// Size, material and the like of what is selected. The dots in the level, Details and these fields write the same values.
void LiveEditor::SelectionBar(App& app)
{
  if (ActiveTool(app)!=EditTool::Select || flying_ || selected_.keys.empty() || viewRectPoints_.z<330 || viewRectPoints_.w<160) return;
  if (!ui::BeginCard("##valuebar",BarPlace(EditTool::Select),ImVec2(.5f,0))) { ui::EndCard(); return; }
  const float unit=ImGui::GetFontSize(), top=ImGui::GetCursorPosY();
  ImGui::SetCursorPosX(ImGui::GetCursorPosX()+unit*.6f);
  bool first=true;
  const auto next=[&](float gap=.9f) { if (!std::exchange(first,false)) BarNext(top,unit*gap); };
  const auto number=[&](const char* name,float& value,float speed,float low,float high,const char* format="%.2f m",const char* tip=nullptr) {
    next();
    // Equal zero limits mean free numeric entry. AlwaysClamp would force it back to zero.
    const auto flags=low<high ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
    const bool changed=ImGui::DragFloat(BarField(name,unit*4.4f),&value,speed,low,high,format,flags);
    ImGui::SetItemTooltip("%s%sDrag to change it, click to type it.",tip?tip:"",tip?"\n":"");
    return changed;
  };
  const auto size=[&](glm::vec3& v,float low,bool flat=false) {
    bool changed=false;
    next();
    for (int axis=0;axis<3;++axis) {
      if (flat && axis==1) continue;
      if (axis) BarNext(top,unit*.35f);
      BarField(axis?"":"Size (m)",unit*4.2f);
      static constexpr const char* names[]={"##Size X","##Size Y","##Size Z"};
      changed|=ImGui::DragFloat(names[axis],&v[axis],.01f,low,1000.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Along its own %c. Drag to change it, click to type it.","XYZ"[axis]);
    }
    return changed;
  };
  const auto color=[&](const char* name,glm::vec3& rgb) {
    next();
    return ImGui::ColorEdit3(BarField(name,0),&rgb.x,ImGuiColorEditFlags_NoInputs);
  };
  const auto material=[&](std::string& slot,const char* none) {
    next();
    const auto& all=app.scene.materials.entries;
    const auto now=std::find_if(all.begin(),all.end(),[&](const auto& m){return MatchesLevelMaterial(m,slot);});
    ImGui::SetNextWindowSizeConstraints(ImVec2(0,0),ImVec2(FLT_MAX,unit*28));
    if (!ImGui::BeginCombo(BarField("Material",unit*9),now!=all.end()?now->name.c_str():slot.empty()?none:slot.c_str())) return false;
    bool changed=false;
    const auto choose=[&](const char* name,const std::string& value,bool active) {
      if (!ImGui::Selectable(name,active)) return;
      slot=value;
      changed=true;
    };
    choose(none,{},slot.empty());
    for (const auto& m:all) choose(m.name.c_str(),m.name,now!=all.end() && &*now==&m);
    if (all.empty()) ImGui::TextDisabled("Drag a material from Assets into the level first.");
    ImGui::EndCombo();
    return changed;
  };
  const auto adds=[&](bool& fill) {
    next(.6f);
    const bool before=fill;
    if (ui::BarButton({.name="Adds",.text="Adds",.tip="It is solid",.active=fill})) fill=true;
    BarNext(top,unit*.15f);
    if (ui::BarButton({.name="Cuts",.text="Cuts",.tip="It takes away from what is built before it",.active=!fill})) fill=false;
    return fill!=before;
  };
  const auto edges=[&] {
    if (!carver_.HasEdges()) return;
    if (carver_.SelectedRockSet()) {
      next();
      carver_.RockSetRow(BarField("Rock set",unit*6.5f));
    }
    next();
    carver_.EdgesRow(BarField("Edges",unit*8));
  };

  const auto primary=selected_.Primary();
  ImGui::PushID(int(primary.kind));
  ImGui::PushID(int(primary.id));
  if (selected_.keys.size()>1) {
    next();
    ImGui::SetCursorPosY(top+unit-ImGui::GetTextLineHeight()*.5f);
    ImGui::Text("%d selected",int(selected_.keys.size()));
    if (selected_.SameKind() && primary.kind==Kind::Object) {
      const auto items=selected_.Resolve(Kind::Object,app.scene.objects);
      if (!items.empty()) {
        const bool same=std::all_of(items.begin(),items.end(),[&](const Object* o){return o->material==items.front()->material;});
        std::string slot=same?items.front()->material:"(Mixed)";
        if (material(slot,"Base color")) for (Object* o:items) o->material=slot;
      }
    } else if (selected_.SameKind() && primary.kind==Kind::Light) {
      const auto items=selected_.Resolve(Kind::Light,app.scene.lights);
      if (!items.empty()) {
        Light shown=*items.back();
        if (color("Colour",shown.color.rgb)) for (Light* l:items) l->color=shown.color;
        if (number("Brightness",shown.intensity,.05f,0,10000,"%.2f")) for (Light* l:items) l->intensity=shown.intensity;
      }
    }
  } else EditSelected(app,[&] {
    if (auto* o=SelectedObject(app)) {
      auto& t=o->transform;
      const bool plane=o->shape==PrimitiveShape::Plane;
      if (o->model.empty()) size(t.scale,kMinBrushSize,plane);
      else {
        // One number for a mesh. Its proportions stay as they are.
        const float was=std::max(t.scale.x,.001f);
        float scale=was;
        if (number("Scale",scale,.01f,.01f,100.f,"%.2f")) t.scale*=scale/was;
      }
      if (o->profile.shell && o->model.empty()) number("Wall",o->profile.wall,.01f,.05f,5.f);
      number("Turn",t.rotationDeg.y,.5f,-360,360,"%.1f\xc2\xb0","Around the upright axis");
      material(o->material,o->model.empty()?"Base color":"Its own");
      if (o->material.empty() && o->model.empty()) color("Colour",o->albedo.rgb);
      if (bool fill=o->brushType==BrushType::Additive; o->brushType!=BrushType::Standalone && adds(fill))
        o->brushType=fill?BrushType::Additive:BrushType::Subtractive;
    } else if (auto* l=SelectedLight(app)) {
      color("Colour",l->color.rgb);
      number("Brightness",l->intensity,.05f,0,10000,"%.2f");
      number("Range",l->range,.05f,.1f,1000);
      if (l->type==LightType::Spot) number("Angle",l->spotAngleDeg,.25f,1,89,"%.1f\xc2\xb0");
    } else if (auto* a=SelectedActor(app)) {
      number("Turn",a->transform.rotationDeg.y,.5f,-360,360,"%.1f\xc2\xb0","Around the upright axis");
      next(.6f);
      if (ui::BarButton({.name="Edit actor",.text=(a->asset+"  " ICON_LC_CHEVRON_RIGHT).c_str(),.tip="Open what it is made of and what it does"})) OpenThing(app,primary);
    } else if (auto* z=SelectedFog(app)) {
      size(z->transform.scale,.1f);
      number("Density",z->density,.005f,.001f,10,"%.3f");
      color("Colour",z->tint.rgb);
    } else if (auto* probe=SelectedReflection(app)) {
      size(probe->transform.scale,.1f);
    } else if (auto* water=SelectedWater(app)) {
      const bool compact=viewRectPoints_.z-paletteWidth_<unit*31.f;
      number(compact?"Y":"Level",water->position.y,.02f,0,0,"%.3f m","Surface elevation at rest");
      if (!water->Endless()) {
        number(compact?"X":"Width X",water->size.x,.05f,minWaterSpan,maxWaterSpan,"%.3f m","Local width, centered");
        number(compact?"Z":"Length Z",water->size.y,.05f,minWaterSpan,maxWaterSpan,"%.3f m","Local length, centered");
      }
      // Leave space for All settings and the gap to the Outliner. The full
      // set of water properties is always available in Details.
      const auto fits=[&](const char* label,float width) {
        const float used=ImGui::GetItemRectMax().x-ImGui::GetWindowPos().x;
        return used+ImGui::CalcTextSize(label).x+unit*(width+6.5f)<=viewRectPoints_.z-paletteWidth_;
      };
      if (fits("Kind",6.5f)) {
        next();
        WaterKindCombo(BarField("Kind",unit*6.5f),*water);
        if (fits("Waves",4.4f)) {
          number("Waves",water->waveHeight,.005f,0,12,"%.2f m","From trough to crest");
          if (fits("Clear for",4.4f))
            number("Clear for",water->clarity,.05f,.05f,60,"%.1f m","How far one can look into it");
        }
      }
    } else if (auto* room=primary.kind==Kind::Chamber?carver_.SelectedChamber():nullptr) {
      float radius=room->radius,height=room->height;
      const bool wider=number("Radius",radius,.05f,.5f,500), higher=number("Height",height,.05f,.5f,500);
      if (wider || higher) CarverEditor::SizeChamber(*room,radius,height);
      edges();
    } else if (auto* tunnel=primary.kind==Kind::Passage?carver_.SelectedPassage():nullptr) {
      const int i=carver_.passagePoint_;
      auto* point=i>=0 && i<int(tunnel->points.size())?&tunnel->points[size_t(i)]:nullptr;
      const char* tip=point?"At the selected point":"Of the whole tunnel. Select a point to change it only there";
      if (number("Width",point?point->width:tunnel->width,.05f,.5f,50,"%.2f m",tip) && !point)
        for (auto& q:tunnel->points) q.width=tunnel->width;
      if (number("Height",point?point->height:tunnel->height,.05f,.5f,50,"%.2f m",tip) && !point)
        for (auto& q:tunnel->points) q.height=tunnel->height;
      edges();
    } else if (auto* shape=primary.kind==Kind::Shape?carver_.SelectedShape():nullptr; shape && shape->Editable()) {
      auto& ground=shape->terrain;
      if (shape->IsTerrain()) {
        const bool land=ground.kind==carver::TerrainKind::Landmass;
        if (land) {
          auto dimensions=carver::MeasureLandmass(*shape).size;
          bool changed=number("Width X",dimensions.x,.05f,0,0,"%.3f m","Local outline width, centered");
          changed|=number("Length Z",dimensions.z,.05f,0,0,"%.3f m","Local outline length, centered");
          changed|=number("Depth",dimensions.y,.05f,0,0,"%.3f m","How far it goes down below its origin");
          if (changed)
            if (const auto error=carver::ResizeLandmass(*shape,dimensions)) status_=error;
        } else {
          number("Width",ground.profile.width,.05f,.2f,64);
          if (ground.solidPath) number("Depth",ground.depth,.05f,.25f,256);
          else number("Reach",ground.reach,.05f,.1f,64,"%.2f m","How far it may raise or lower the land");
        }
        // The second row starts just after the tool palette. Keep secondary
        // controls in Details when they would otherwise cover the Outliner.
        const float used=ImGui::GetItemRectMax().x-ImGui::GetWindowPos().x;
        const float remaining=viewRectPoints_.z-paletteWidth_-used-unit*5.f;
        if (!land || remaining>unit*24.f) {
          edges();
          if (!land || remaining>unit*39.f) material(ground.material,"Inherit");
        }
      } else {
        const int i=shape->primitives.size()==1?0:carver_.primitive_;
        if (!shape->pathPoints.empty()) number("Radius",shape->pathRadius,.02f,.1f,50);
        else if (i>=0 && size_t(i)<shape->primitives.size()) {
          auto& part=shape->primitives[size_t(i)];
          auto extent=2.f*carver::PrimitiveExtent(part);
          if (size(extent,.1f)) carver::ResizePrimitive(*shape,part,extent*.5f);
        }
        if (bool fill=shape->mode==carver::ShapeMode::Fill; adds(fill)) shape->mode=fill?carver::ShapeMode::Fill:carver::ShapeMode::Carve;
      }
    }
  });
  ImGui::PopID();
  ImGui::PopID();
  next(.6f);
  if (ui::BarButton({.name="All settings",.icon=ICON_LC_ELLIPSIS,.tip="Everything about it, in Details"})) ImGui::SetWindowFocus("Details");
  ImGui::SetCursorPosY(top+unit*2);
  ImGui::Dummy(ImVec2(0,0));
  MeasureBar(EditTool::Select);
  ui::EndCard();
}

}  // namespace cave
