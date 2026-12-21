// Adding things, three ways (Unreal's Place Actors panel, Blender's Shift+A
// and its tool shelf): every tool layer lists its PlaceItems; picking one arms
// App::placing and the owning layer places it on the next click in the view
// (a ghost follows the cursor). Tiles can also be dragged into the view.
#include "LiveEditor.h"

#include <engine/scene/Picking.h>
#include <engine/scene/ModelUse.h>
#include <live/EditorUi.h>
#include <live/Icons.h>

#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace cave {

namespace {

constexpr const char* kCategories[] = {"Cave", "Shapes", "Lights", "Primitives", "Actors"};
constexpr const char* kPayload = "CAVE_PLACE";

const char* CategoryIcon(const std::string& c)
{
  if (c == "Cave") return ICON_LC_MOUNTAIN;
  if (c == "Shapes") return ICON_LC_SHAPES;
  if (c == "Actors") return ICON_LC_GAMEPAD_2;
  if (c == "Lights") return ICON_LC_LIGHTBULB;
  return ICON_LC_BOX;
}

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

bool Owns(const std::string& placing, const char* prefix) { return placing.rfind(prefix, 0) == 0; }

}  // namespace

void LiveEditor::PlaceItems(App& app, std::vector<PlaceItem>& items)
{
  items.push_back({"scene.playerstart","Actors","Player start",ui::kPicCapsule,"Move the player spawn point"});
  for (auto& a:app.actorAssets) if (a.kind==ActorKind::Object)
    items.push_back({"scene.actor."+a.name,"Actors",a.name,ui::kPicBox,"Place an instance of "+a.name});
  items.push_back({"scene.light.point", "Lights", "Point Light", ui::kPicPointLight, "A light shining all around"});
  items.push_back({"scene.light.spot", "Lights", "Spot Light", ui::kPicSpotLight, "A light in a cone"});
  items.push_back({"scene.box", "Primitives", "Box", ui::kPicBox, "A 1 m box"});
  items.push_back({"scene.sphere", "Primitives", "Sphere", ui::kPicSphere, "A 1 m sphere"});
  items.push_back({"scene.cylinder", "Primitives", "Cylinder", ui::kPicCylinder, "A 1 m cylinder"});
  items.push_back({"scene.plane", "Primitives", "Plane", ui::kPicPlane, "A 1 m plane"});
}

// Arms (or disarms, when it is already armed) an item.
void LiveEditor::Arm(App& app, const std::string& id)
{
  layingFootprint_ = false;
  app.placing = app.placing == id ? std::string() : id;
  app.placeNow = false;
  app.placeAtPixels = glm::vec2(-1.0f);
}

static void MeshPlacement(int& meshPlacement_)
{
  ImGui::SetNextItemWidth(-1);
  ImGui::Combo("##Mesh placement",&meshPlacement_,"Default (CSG shapes, static models)\0Static mesh\0Stationary mesh\0Movable mesh\0");
  ImGui::SetItemTooltip("Choose how new meshes move and receive lighting.");
}

void LiveEditor::PlacePanel(App& app)
{
  if (!ImGui::Begin("Place")) {
    ImGui::End();
    return;
  }
  MeshPlacement(meshPlacement_);
  std::vector<PlaceItem> items;
  app.Tools()->PlaceItems(app, items);
  const ImGuiStyle& style = ImGui::GetStyle();
  const float tile = std::clamp(ImGui::GetFontSize() * 4.2f, 56.0f, 96.0f);
  // Something armed elsewhere (palette, Shift+A) brings its tab forward.
  std::string showCategory;
  if (app.placing != placePanelArmed_) {
    for (const PlaceItem& it : items)
      if (it.id == app.placing) showCategory = it.category;
    placePanelArmed_ = app.placing;
  }
  if (!showCategory.empty()) placeCategory_ = showCategory;
  // Categories: a segmented row (names when they fit, icons alone when narrow).
  const float avail = ImGui::GetContentRegionAvail().x;
  constexpr int categoryCount=int(std::size(kCategories));
  const float segment = (avail - style.ItemSpacing.x * (categoryCount-1)) / categoryCount;
  float widest = 0.0f;
  for (const char* category : kCategories) widest = std::max(widest, ImGui::CalcTextSize(category).x);
  const bool iconsOnly = widest + ImGui::GetFontSize() * 1.8f + style.FramePadding.x * 2.0f > segment;
  for (int i = 0; i < categoryCount; ++i) {
    const char* category = kCategories[i];
    char label[64];
    if (iconsOnly) std::snprintf(label, sizeof(label), "%s##%s", CategoryIcon(category), category);
    else std::snprintf(label, sizeof(label), "%s %s", CategoryIcon(category), category);
    const bool on = placeCategory_ == category;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(ui::kAccent.x, ui::kAccent.y, ui::kAccent.z, 0.55f));
    if (i > 0) ImGui::SameLine();
    if (ImGui::Button(label, ImVec2(segment, 0.0f))) placeCategory_ = category;
    if (on) ImGui::PopStyleColor();
    if (iconsOnly) ImGui::SetItemTooltip("%s", category);
  }
  ImGui::Spacing();
  // Tiles fill the width.
  const int perRow = std::max(1, static_cast<int>((avail + style.ItemSpacing.x) / (tile + style.ItemSpacing.x)));
  const float size = std::min((avail - style.ItemSpacing.x * (perRow - 1)) / perRow, tile * 1.4f);
  int n = 0;
  for (const PlaceItem& it : items) {
    if (it.category != placeCategory_) continue;
    if (n++ % perRow != 0) ImGui::SameLine();
    if (ui::Tile(it.id.c_str(), it.pictogram, it.label.c_str(), app.placing == it.id, size)) Arm(app, it.id);
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
      ImGui::SetDragDropPayload(kPayload, it.id.c_str(), it.id.size() + 1);
      ImGui::TextUnformatted(it.label.c_str());
      ImGui::EndDragDropSource();
      app.placing = it.id;  // the ghost follows the cursor while dragging
      dragging_ = true;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s\nDrag into the viewport or click to place.", it.tooltip.c_str());
  }
  ImGui::Spacing();
  ImGui::PushTextWrapPos(0.0f);
  if (!app.placing.empty()) {
    for (const PlaceItem& it : items)
      if (it.id == app.placing) {
        ImGui::TextColored(ui::kWarning, "Placing %s", it.label.c_str());
        ImGui::TextDisabled("%s", it.tooltip.c_str());
        ImGui::TextDisabled("Shift+click keeps placing; Esc stops.");
      }
  } else {
    if (placeCategory_ == "Primitives") ImGui::TextWrapped("Drag to place an Additive brush. Set Brush Type in Details. Reorder in the Outliner.");
    ImGui::TextDisabled("Pick a tile, then click in the view, or drag a tile into the view. "
                        "Shift+A in the view opens the same list at the cursor.");
  }
  ImGui::PopTextWrapPos();
  ImGui::End();
}

// Blender's Shift+A: the place list as a menu at the cursor; what is picked
// goes where Shift+A was pressed.
void LiveEditor::AddMenu(App& app)
{
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyShift && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false) && !io.WantCaptureKeyboard && !flying_ &&
      app.CursorInView()) {
    addMenuAt_ = app.input.mousePixels;
    ImGui::OpenPopup("##addmenu");
  }
  if (app.options.carverDebug.find("addmenu") != std::string::npos && frame_ == 6) {  // automated captures
    addMenuAt_ = glm::vec2(viewRectPoints_.x + viewRectPoints_.z * 0.5f, viewRectPoints_.y + viewRectPoints_.w * 0.5f) *
                 glm::vec2(io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
    ImGui::SetNextWindowPos(ImVec2(addMenuAt_.x / io.DisplayFramebufferScale.x, addMenuAt_.y / io.DisplayFramebufferScale.y));
    ImGui::OpenPopup("##addmenu");
  }
  if (!ImGui::BeginPopup("##addmenu")) return;
  ImGui::TextDisabled("Add");
  MeshPlacement(meshPlacement_);
  ImGui::Separator();
  std::vector<PlaceItem> items;
  app.Tools()->PlaceItems(app, items);
  for (const char* category : kCategories) {
    char label[64];
    std::snprintf(label, sizeof(label), "%s  %s", CategoryIcon(category), category);
    if (!ImGui::BeginMenu(label)) continue;
    for (const PlaceItem& it : items) {
      if (it.category != category) continue;
      if (ui::PictogramMenuItem(it.pictogram, it.label.c_str())) {
        app.placing = it.id;
        app.placeNow = true;
        app.placeAtPixels = addMenuAt_;
      }
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", it.tooltip.c_str());
    }
    ImGui::EndMenu();
  }
  ImGui::EndPopup();
}

// Blender's tool shelf: a vertical strip on the view's left edge.
void LiveEditor::ToolPalette(App& app)
{
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking |
                                 ImGuiWindowFlags_NoBackground;
  ImGui::SetNextWindowPos(ImVec2(viewRectPoints_.x + 6.0f, viewRectPoints_.y + toolbarHeight_ + 10.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 3.0f));
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.08f, 0.08f, 0.08f, 0.82f));
  std::vector<PlaceItem> items;
  app.Tools()->PlaceItems(app, items);
  const float h = ImGui::GetFrameHeight() * 1.35f;
  auto pictoButton = [&](const char* id, int pic, const char* tip, bool active) {
    ImGui::PushID(id);
    if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(ui::kAccent.x, ui::kAccent.y, ui::kAccent.z, 0.85f));
    const bool pressed = ImGui::Button("##b", ImVec2(h, h));
    if (active) ImGui::PopStyleColor();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const float pad = h * 0.16f;
    ui::DrawPictogram(ImGui::GetWindowDrawList(), pic, ImVec2(a.x + pad, a.y + pad), ImVec2(b.x - pad, b.y - pad),
                      ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::SetItemTooltip("%s", tip);
    ImGui::PopID();
    return pressed;
  };
  if (ImGui::Begin("##toolpalette", nullptr, flags)) {

    // One button per cave tool; shapes, lights and primitives open a flyout of their tiles.
    for (const PlaceItem& it : items)
      if (it.category == "Cave" && pictoButton(it.id.c_str(), it.pictogram, (it.label + ": " + it.tooltip).c_str(), app.placing == it.id))
        Arm(app, it.id);
    ImGui::Separator();
    struct Flyout {
      const char* category;
      int pic;
    };
    for (const Flyout& f : {Flyout{"Shapes", ui::kPicRoom}, Flyout{"Lights", ui::kPicPointLight}, Flyout{"Primitives", ui::kPicBox}}) {
      bool armedHere = false;
      int armedPic = f.pic;
      for (const PlaceItem& it : items)
        if (it.category == f.category && it.id == app.placing) {
          armedHere = true;
          armedPic = it.pictogram;
        }
      const std::string popup = std::string("##fly") + f.category;
      if (pictoButton(f.category, armedPic, (std::string(f.category) + " (click to choose)").c_str(), armedHere)) ImGui::OpenPopup(popup.c_str());
      ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMax().x + 4.0f, ImGui::GetItemRectMin().y), ImGuiCond_Appearing);
      if (ImGui::BeginPopup(popup.c_str())) {
        ImGui::TextDisabled("%s", f.category);
        int n = 0;
        for (const PlaceItem& it : items) {
          if (it.category != f.category) continue;
          if (n++ % 4 != 0) ImGui::SameLine();
          if (ui::Tile(it.id.c_str(), it.pictogram, it.label.c_str(), app.placing == it.id, 64.0f)) {
            Arm(app, it.id);
            ImGui::CloseCurrentPopup();
          }
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", it.tooltip.c_str());
        }
        ImGui::EndPopup();
      }
    }
  }
  paletteWidth_ = ImGui::GetWindowWidth();
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
}

// Every frame: Esc stops placing; a tile dragged from the Place panel and
// released over the view places there.
void LiveEditor::PlacementInput(App& app)
{
  // Automated captures: --carver-debug placing:<id> arms an item, aimed at the view's centre
  // (with placenow: places it there).
  if (const size_t at = app.options.carverDebug.find("placing:"); at != std::string::npos && frame_ == 5) {
    const std::string& d = app.options.carverDebug;
    const size_t end = d.find(',', at);
    app.placing = d.substr(at + 8, end == std::string::npos ? std::string::npos : end - at - 8);
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    app.placeAtPixels = glm::vec2((viewRectPoints_.x + viewRectPoints_.z * 0.5f) * scale.x, (viewRectPoints_.y + viewRectPoints_.w * 0.5f) * scale.y);
  }
  // placenow: once the cave has been built, place it there (once).
  if (!debugPlaced_ && frame_ > 5 && !app.placing.empty() && app.options.carverDebug.find("placenow") != std::string::npos &&
      app.Tools()->Status(app).empty()) {
    app.placeNow = true;
    debugPlaced_ = true;
  }
  if (dragging_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    dragging_ = false;
    if (app.CursorInView() && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
      app.placeNow = true;
      app.placeAtPixels = glm::vec2(-1.0f);
    } else {
      app.placing.clear();
    }
  }
  if (!app.placing.empty() && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::GetIO().WantTextInput) {
    Arm(app, {});
  }
  if (!app.placing.empty() && !Owns(app.placing, "scene.")) return;
  if (app.placing.empty()) return;

  // Lights and primitives: a click in the view (or a drop / Shift+A pick).
  const bool click = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().WantCaptureMouse && !app.clickConsumed &&
                     app.CursorInView() && !dragging_;
  glm::vec3 ro, rd;
  app.PlacementRay(ro, rd);
  float t = 12.0f, tScene = 0.0f;
  bool hit = app.Tools()->RaycastSurface(app, ro, rd, t);
  if (RaycastScene(app.scene, ro, rd, tScene) && (!hit || tScene < t)) {
    t = tScene;
    hit = true;
  }
  const bool light = Owns(app.placing, "scene.light.");
  // Lights hang 0.5 m off the surface towards the camera; objects sit on it.
  glm::vec3 at = hit ? ro + rd * std::max(t - (light ? 0.5f : 0.0f), 0.0f) : ro + rd * 6.0f;
  const auto& io = ImGui::GetIO();

  if (app.placing=="scene.playerstart" || Owns(app.placing,"scene.actor.")) {
    Im3d::DrawSphere(I3(at),.12f,12);
    if (!click && !app.placeNow) return;
    const bool player=app.placing=="scene.playerstart";
    if (player) app.scene.playerStart=at;
    else {
      auto name=app.placing.substr(std::string("scene.actor.").size());
      auto* asset=FindActorAsset(app.actorAssets,name);
      if (!asset || asset->kind!=ActorKind::Object) importStatus_="Actor asset unavailable.";
      else if (app.scene.actors.size()>=ActorWorld::kMaxActors) importStatus_="Actor limit reached.";
      else {
        ActorInstance placed;
        placed.id=app.scene.NewId();
        placed.asset=name;
        placed.name=name+" "+std::to_string(placed.id);
        placed.transform.position=at;
        app.scene.actors.push_back(placed);
        SelectPlaced(app,placed.id);
        app.MarkCollisionDirty();
        importStatus_="Placed "+placed.name;
      }
    }
    if (player || !io.KeyShift || app.placeNow) app.placing.clear();
    app.clickConsumed=true;
    app.placeNow=false;
    app.placeAtPixels=glm::vec2(-1);
    return;
  }
  if (Owns(app.placing,"scene.model.")) {
    Im3d::DrawSphere(I3(at),.1f,8);
    if (!click && !app.placeNow) return;
    Object object;
    object.brushType=BrushType::Standalone;
    if (meshPlacement_) object.mobility=Mobility(meshPlacement_-1);
    object.name=object.model=app.placing.substr(std::string("scene.model.").size());
    object.transform.position=at;
    auto* asset=FindModel(app.scene,object.model);
    if (asset) object.modelId=asset->assetId;
    if (IsSkinned(app.scene,object.model)) object.mobility=Mobility::Movable;
    if (!asset || !asset->Geometry()) importStatus_="Missing model revision. Update the level from Project.";
    else if (!ModelPlacementsFit(app.scene,nullptr,&object)) importStatus_="Placement exceeds static geometry budget.";
    else {
      object.id=app.scene.NewId();
      app.scene.objects.push_back(object);
      selection_={Kind::Object,object.id};
      app.focusOwner=this;
      app.MarkCollisionDirty();
      importStatus_="Placed "+object.name;
    }
    if (!io.KeyShift || app.placeNow) app.placing.clear();
    app.clickConsumed=true;
    app.placeNow=false;
    app.placeAtPixels=glm::vec2(-1);
    return;
  }

  const auto shape = app.placing == "scene.sphere" ? PrimitiveShape::Sphere :
                     app.placing == "scene.cylinder" ? PrimitiveShape::Cylinder :
                     app.placing == "scene.plane" ? PrimitiveShape::Plane : PrimitiveShape::Box;
  const bool plane = shape == PrimitiveShape::Plane;
  glm::vec3 size(1);
  bool commit = click || app.placeNow;
  if (!light && !app.placeNow && (click || layingFootprint_))
    commit = DragFootprint(app, at, size, click);
  const auto pos = light || plane ? at : at + glm::vec3(0, size.y * .5f, 0);

  Im3d::PushColor(Im3d::Color(1, .85f, .3f, .9f));
  Im3d::PushSize(Px(2.0f));
  if (light) Im3d::DrawSphere(I3(pos), .25f, 16);
  else {
    Transform preview;
    preview.position = pos;
    preview.scale = size;

    const auto matrix = ToMatrix(preview);
    Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&matrix));
    if (shape == PrimitiveShape::Sphere) Im3d::DrawSphere(Im3d::Vec3(0.f), .5f, 24);
    else if (shape == PrimitiveShape::Cylinder)
      Im3d::DrawCylinder({0, -.5f, 0}, {0, .5f, 0}, .5f, 32);
    else {
      const float y = plane ? kPlaneThickness * .5f : .5f;
      Im3d::DrawAlignedBox({-.5f, -y, -.5f}, {.5f, y, .5f});
    }
    Im3d::PopMatrix();
  }
  Im3d::PopSize();
  Im3d::PopColor();
  if (!commit) return;


  if (light) {
    AddLight(app, app.placing == "scene.light.point" ? LightType::Point : LightType::Spot);
    SelectedLight(app)->position = pos;
  } else {
    AddObject(app, shape);
    auto& object = app.scene.objects.back();
    object.transform.position = pos;
    object.transform.scale = size;
    handleObjectId_ = object.id;

  }
  app.focusOwner = this;
  app.clickConsumed = true;
  const bool again = io.KeyShift && !app.placeNow;
  if (!again) app.placing.clear();
  app.placeNow = false;
  app.placeAtPixels = glm::vec2(-1.0f);
}

}  // namespace cave
