// Adding things, three ways: a tool of the card (ToolBar.cpp), Shift+A, or a
// tile of the Place panel. What there is to place stands in EditTool.h; picking one
// arms App::placing and the owning layer places it on every click in the view
// (a ghost follows the cursor). Tiles can also be dragged into the view.
#include "LiveEditor.h"

#include <engine/scene/Picking.h>
#include <carver/LandmassResize.h>
#include <carver/LandLook.h>
#include <carver_ui/CarverEditor.h>
#include <engine/scene/ModelUse.h>
#include <live/EditorUi.h>
#include <live/Icons.h>

#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <map>

namespace cave {

namespace {

constexpr const char* kPayload = "CAVE_PLACE";
constexpr float kRoomSink = 0.2f;  // a room's floor lies a little above the ground

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

void DrawBox(const glm::vec3& center, const glm::vec3& size, const glm::mat3& axes)
{
  const glm::mat4 place = glm::translate(glm::mat4(1), center) * glm::mat4(axes);
  Im3d::PushColor(Im3d::Color(1, .85f, .3f, .9f));
  Im3d::PushSize(Px(2.0f));
  Im3d::PushMatrix(*reinterpret_cast<const Im3d::Mat4*>(&place));
  Im3d::DrawAlignedBox(I3(size * -0.5f), I3(size * 0.5f));
  Im3d::PopMatrix();
  Im3d::PopSize();
  Im3d::PopColor();
}

bool Owns(const std::string& placing, const char* prefix) { return placing.rfind(prefix, 0) == 0; }

bool PlacementSurface(const App& app,glm::vec3 ro,glm::vec3 rd,float& t)
{
  if (app.editorHidden.empty()) return RaycastScene(app.scene,ro,rd,t);
  t=1e30f;
  float distance=0;
  for (const auto& light:app.scene.lights)
    if (!app.EditorHidden({LevelKind::Light,light.id}) &&
        RayHitsSphere(light.position,kLightPickRadius,ro,rd,distance)) t=std::min(t,distance);
  uint32_t id=0;
  std::vector<ObjectHit> hits;
  RaycastObjects(app.scene,ro,rd,distance,id,nullptr,&hits);
  for (const auto& hit:hits)
    if (!app.EditorHidden({LevelKind::Object,hit.solid})) t=std::min(t,hit.t);
  return t<1e30f;
}

int ActorPicture(const ActorAsset& actor)
{
  constexpr std::pair<const char*, int> pictures[] = {
    {"Checkpoint", ui::kPicFlag}, {"Spring", ui::kPicSpring}, {"Goal", ui::kPicGate}, {"Danger", ui::kPicFire}, {"Enemy", ui::kPicSpikedBall}};
  for (const auto& tag : actor.tags)
    for (auto [name, picture] : pictures) if (tag == name) return picture;
  return ui::kPicBox;
}

}  // namespace

// Everything of the table (EditTool.h) that is listed by itself, with the actors and meshes this project has.
std::vector<PlaceItem> LiveEditor::PlaceItems(const App& app)
{
  std::vector<PlaceItem> items;
  for (const ItemInfo& item : kItems) {
    if (item.choiceOf) continue;
    if (item.id == "scene.actor.") {
      std::map<std::string, std::vector<const ActorAsset*>> groups;  // what comes with Carver before what was made here
      for (const auto& a : app.actorAssets)
        if (a.kind == ActorKind::Object) groups[a.category.empty() ? "\x7f" : a.category].push_back(&a);
      for (const auto& [name, actors] : groups)
        for (const auto* a : actors)
          items.push_back({"scene.actor." + a->name, a->name, &item, item.tip, ActorPicture(*a), name == "\x7f" ? "Actors" : name});
    } else if (item.id == "scene.model.") {
      for (const auto& m : app.scene.models)
        if (m.Geometry()) items.push_back({"scene.model." + m.name, m.name, &item, item.tip, item.pictogram, "Meshes in this level"});
    } else items.push_back({std::string(item.id), item.label, &item});
  }
  return items;
}

// Whether the pointer says where the next thing goes. Over a card, or while a number is typed, it does not, and the
// preview would stand at an odd place.
bool LiveEditor::Aiming(const App& app) const
{
  if (app.placeNow || app.placeAtPixels.x >= 0 || layingFootprint_) return true;
  if (dragging_) return app.CursorInView() && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  const ImGuiIO& io = ImGui::GetIO();
  return app.CursorInView() && !io.WantCaptureMouse && !io.WantTextInput;
}

// Arms (or disarms, when it is already armed) an item.
void LiveEditor::Arm(App& app, const std::string& id)
{
  layingFootprint_ = false;
  if (precision_.tool!=PrecisionState::None) precision_.count=0;
  precision_.tool=PrecisionState::None;
  precision_.numeric=false;
  if (!id.empty()) {
    carver_.bevelMode_=false;
    carver_.painting=false;
    carver_.sculpt_.active=false;
    carver_.scatterPaint_=-1;
  }
  app.placing = app.placing == id ? std::string() : id;
  app.placeNow = false;
  app.placeAtPixels = glm::vec2(-1.0f);
}

void LiveEditor::MeshPlacement()
{
  ImGui::SetNextItemWidth(-1);
  ImGui::Combo("##Mesh placement",&meshPlacement_,"Default (CSG shapes, static models)\0Static mesh\0Stationary mesh\0Movable mesh\0");
  ImGui::SetItemTooltip("Choose how new meshes move and receive lighting.");
}

void LiveEditor::PlacementNumbers(App& app)
{
  auto& p=precision_;
  using Preset=carver::ShapePreset;
  Preset preset=Preset::Empty;
  const bool carverShape=carver_.ShapePresetFromId(app.placing,preset) && preset>=Preset::Box;
  const bool scene=Owns(app.placing,"scene.");
  if (!scene && !carverShape && app.placing!="cave.chamber") return;
  const bool room=app.placing=="scene.room";
  const bool primitive=room || app.placing=="scene.box" || app.placing=="scene.sphere" ||
                       app.placing=="scene.cylinder" || app.placing=="scene.plane";
  const bool land=carverShape && preset==Preset::Landmass;
  const bool dimensions=primitive || land || (carverShape && preset<Preset::Path);
  const auto previewShape=[&] {
    if (land) return carver::MakeLand(carver::LandLooks()[size_t(carver_.nextLandLook_)],{},carver_.layout_.params.voxelSize);
    return carver::MakeShapePreset(preset);
  };
  if (p.numericItem!=app.placing) {
    p.numericItem=app.placing;
    p.numeric=false;
    p.dimensions=room?room_.size:glm::vec3(1.f);
    if (carverShape && dimensions) {
      const auto shape=previewShape();
      if (land) p.dimensions=carver::MeasureLandmass(shape).size;
      else if (!shape.primitives.empty()) p.dimensions=2.f*carver::PrimitiveExtent(shape.primitives.front());
    }
  }
  if (!ImGui::CollapsingHeader("Exact placement")) return;
  ImGui::TextDisabled("%s",land?"Top center in world (m)":dimensions?"World center (m)":"World origin (m)");
  ImGui::SetNextItemWidth(-1);
  ImGui::InputFloat3("##place-position",&p.position.x,"%.3f");
  if (p.plane && ImGui::SmallButton("Use workplane origin")) p.position=p.origin;
  if (dimensions) {
    ImGui::TextDisabled("%s",land?"Width X, depth Y, length Z (m)":"Local size X, Y, Z (m)");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputFloat3("##place-size",&p.dimensions.x,"%.3f");
    if (app.placing=="scene.plane") ImGui::SetItemTooltip("Y scales the thickness of a solid plane.");
  }
  const char* landError=nullptr;
  if (land) {
    auto preview=previewShape();
    preview.pos=p.position;
    landError=carver::ResizeLandmass(preview,p.dimensions);
  }
  const bool valid=land ? !landError : glm::all(glm::lessThanEqual(glm::abs(p.position),glm::vec3(100000.f))) &&
    (!dimensions || (glm::all(glm::greaterThanEqual(p.dimensions,glm::vec3(carverShape?.1f:.01f))) &&
                     glm::all(glm::lessThanEqual(p.dimensions,glm::vec3(1000.f)))));
  ImGui::BeginDisabled(!valid || dragging_ || app.gameView || viewCovered_);
  if (ImGui::Button("Place at coordinates",ImVec2(-1,0))) {
    layingFootprint_=false;
    p.numeric=true;
    afterPlacing_=app.placing;  // the tool stays on
    app.placeNow=true;
    app.placeAtPixels=glm::vec2(-1.f);
  }
  ImGui::EndDisabled();
  if (landError) ImGui::TextWrapped("%s",landError);
  else if (!valid) ImGui::TextWrapped("Use positions within 100,000 m and sizes from %g to 1,000 m.",carverShape?.1:.01);
}

void LiveEditor::PlacePanel(App& app)
{
  if (!app.view.placeOpen) return;
  if (!ui::BeginPanel("Place", &app.view.placeOpen)) {
    ImGui::End();
    return;
  }
  MeshPlacement();
  if (!app.placing.empty()) PlacementNumbers(app);
  const std::vector<PlaceItem> items = PlaceItems(app);
  const ImGuiStyle& style = ImGui::GetStyle();
  const float tile = std::clamp(ImGui::GetFontSize() * 4.2f, 56.0f, 96.0f);
  // Something armed elsewhere (tool card, Shift+A) brings its tab forward.
  if (app.placing != placePanelArmed_) {
    if (!app.placing.empty()) placeTab_ = ToolForItem(app.placing);
    placePanelArmed_ = app.placing;
  }
  // The tools that place something, by their icons.
  const float avail = ImGui::GetContentRegionAvail().x;
  float x = 0;
  for (const ToolInfo& info : kTools) {
    if (!Places(info.tool)) continue;
    const float width = ui::BarButtonWidth({.name = info.name, .icon = info.icon});
    if (x > 0 && x + width <= avail) ImGui::SameLine(0, 0);
    else x = 0;
    x += width;
    if (ui::BarButton({.name = info.name, .icon = info.icon, .tip = info.name, .active = placeTab_ == info.tool})) placeTab_ = info.tool;
  }
  ImGui::Spacing();
  // Tiles fill the width.
  const int perRow = std::max(1, static_cast<int>((avail + style.ItemSpacing.x) / (tile + style.ItemSpacing.x)));
  const float size = std::min((avail - style.ItemSpacing.x * (perRow - 1)) / perRow, tile * 1.4f);
  const std::string armed(ListedAs(app.placing));  // a mountain is armed as a Shape of the Landmass. A copy: a click arms another
  int n = 0;
  for (const PlaceItem& it : items) {
    if (it.info->tool != placeTab_) continue;
    if (n++ % perRow != 0) ImGui::SameLine();
    if (ui::Tile(it.id.c_str(), it.pictogram, it.label.c_str(), armed == it.id, size)) {
      if (armed == it.id) SetTool(app, EditTool::Select);
      else SetTool(app, it.info->tool, it.id);
    }
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
      ImGui::SetDragDropPayload(kPayload, it.id.c_str(), it.id.size() + 1);
      ImGui::TextUnformatted(it.label.c_str());
      ImGui::EndDragDropSource();
      if (!dragging_) afterPlacing_ = app.placing;
      carver_.bevelMode_=false;
      precision_.numeric=false;
      app.placing = it.id;  // the ghost follows the cursor while dragging
      dragging_ = true;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s\nDrag into the viewport or click to place.", it.tip.c_str());
  }
  ImGui::Spacing();
  ImGui::PushTextWrapPos(0.0f);
  if (!app.placing.empty()) {
    for (const PlaceItem& it : items)
      if (it.id == armed) {
        ImGui::TextColored(ui::kWarning, "Placing %s", it.label.c_str());
        ImGui::TextDisabled("%s", it.tip.c_str());
        ImGui::TextDisabled("Every click places one. Esc ends it.");
      }
  } else {
    if (placeTab_ == EditTool::Block) ImGui::TextWrapped("Drag to place an Additive brush. Set Brush Type in Details. Reorder in the Outliner.");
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
  if (io.KeyShift && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false) && app.LevelShortcuts() && !flying_ &&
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
  MeshPlacement();
  ImGui::Separator();
  // The tools of the card, and what each of them can place.
  const std::vector<PlaceItem> items = PlaceItems(app);
  for (const ToolInfo& info : kTools) {
    if (!Places(info.tool)) continue;
    char label[64];
    std::snprintf(label, sizeof(label), "%s  %s", info.icon, info.name);
    if (!ImGui::BeginMenu(label)) continue;
    std::string group;
    for (const PlaceItem& it : items) {
      if (it.info->tool != info.tool) continue;
      if (it.group != group) ImGui::SeparatorText((group = it.group).c_str());
      ImGui::PushID(it.id.c_str());
      if (ui::PictogramMenuItem(it.pictogram, it.label.c_str())) {
        carver_.bevelMode_=false;
        precision_.numeric=false;
        afterPlacing_ = app.placing;
        app.placing = it.id;
        app.placeNow = true;
        app.placeAtPixels = addMenuAt_;
      }
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", it.tip.c_str());
      ImGui::PopID();
    }
    ImGui::EndMenu();
  }
  ImGui::EndPopup();
}

// After a click the tool stays on for the next one. What a drop, Shift+A or typed coordinates placed was one thing only.
void LiveEditor::FinishPlacing(App& app)
{
  if (app.placeNow) app.placing.clear();
  app.clickConsumed = true;
  app.placeNow = false;
  app.placeAtPixels = glm::vec2(-1.0f);
}

// Where an opening goes that is cut by a click on this ray: through the wall it meets, standing on the floor in front
// of it, or as a window where the click is higher than a door.
LiveEditor::OpeningSpot LiveEditor::OpeningAt(App& app, glm::vec3 ro, glm::vec3 rd)
{
  OpeningSpot spot;
  float t = 0, rock = 0;
  uint32_t id = 0;
  const bool hit = RaycastObjects(app.scene, ro, rd, t, id);
  if (app.Tools()->RaycastSurface(app, ro, rd, rock) && (!hit || rock < t)) {
    spot.problem = "This is rock. Use Skylight or Alcove here.";
    return spot;
  }
  const auto wall = std::find_if(app.scene.objects.begin(), app.scene.objects.end(), [&](const Object& o) { return o.id == id; });
  if (!hit || wall == app.scene.objects.end()) {
    spot.problem = "Point at a wall";
    return spot;
  }
  if (!LevelItems::IsBrush(*wall)) {
    spot.problem = "A finished mesh cannot be cut";
    return spot;
  }
  glm::vec3 at{}, n{}, back{}, unused{};
  if (!PrecisionTarget(app, ro, rd, at, n, false) || std::abs(n.y) > 0.3f) {
    spot.problem = "Point at an upright wall";
    return spot;
  }
  at = ro + rd * t;
  n = glm::normalize(glm::vec3(n.x, 0, n.z));
  if (glm::dot(n, rd) > 0) n = -n;
  float through = 0;
  if (!RaycastObjects(app.scene, at - n * 0.01f, -n, through, id)) {
    spot.problem = "This has no far side to open";
    return spot;
  }
  float drop = 0, ground = 0;
  const glm::vec3 front = at + n * 0.3f;
  bool floor = RaycastObjects(app.scene, front, glm::vec3(0, -1, 0), drop, id);
  if (app.Tools()->RaycastSurface(app, front, glm::vec3(0, -1, 0), ground) && (!floor || ground < drop)) {
    floor = true;
    drop = ground;
  }
  const auto& [width, door, window] = opening_;
  const bool standing = floor && drop <= door;
  spot.size = glm::vec3(width, standing ? door : window, through + 0.1f);
  spot.position = at - n * (through * 0.5f);
  if (standing) spot.position.y = at.y - drop + door * 0.5f;
  spot.rotationDeg = glm::vec3(0, glm::degrees(std::atan2(n.x, n.z)), 0);
  spot.scope = wall->booleanScope;
  return spot;
}

void LiveEditor::PlacePerson(App& app, const std::string& asset, const std::string& name)
{
  const auto surface=[&](glm::vec3 from,glm::vec3 way,float t) {
    float other=0;
    if (float hit=0;app.Tools()->RaycastSurface(app,from,way,hit)) t=std::min(t,hit);
    return PlacementSurface(app,from,way,other) ? std::min(t,other) : t;
  };
  const float yaw=glm::radians(app.camera.yawDeg);
  const glm::vec3 ahead(-std::sin(yaw),0,-std::cos(yaw)),eye=app.camera.position,down(0,-1,0);
  const auto at=eye+ahead*std::max(surface(eye,ahead,4.f)-.5f,.6f);
  constexpr float deep=1e4f;
  const float drop=surface(at,down,deep);
  ActorInstance placed;
  placed.id=app.scene.NewId();
  placed.asset=asset;
  placed.name=name;
  placed.transform.position=at+down*(drop<deep ? drop : app.Dims().eyeHeight);
  placed.transform.rotationDeg.y=std::remainder(app.camera.yawDeg+180.f,360.f);  // an actor looks along -Z, as the camera does
  for (int n=2;std::any_of(app.scene.actors.begin(),app.scene.actors.end(),[&](const auto& a){return a.name==placed.name;});++n)
    placed.name=name+" "+std::to_string(n);
  app.scene.actors.push_back(placed);
  SelectPlaced(app,placed.id);
  app.MarkCollisionDirty();
  status_=name+" stands in front of the camera.";
}

// Every frame. A tile dragged from the Place panel and released over the view
// places there.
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
  cursorNote_.clear();
  if (!Owns(app.placing, "scene.") || !Aiming(app)) return;

  // A click in the view, or a drop / Shift+A pick.
  const bool click = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().WantCaptureMouse && !app.clickConsumed &&
                     app.CursorInView() && !dragging_;
  glm::vec3 ro, rd;
  app.PlacementRay(ro, rd);
  const bool over = app.CursorInView() && !ImGui::GetIO().WantCaptureMouse;
  if (app.placing == "scene.opening") {
    const OpeningSpot spot = OpeningAt(app, ro, rd);
    if (spot.problem.empty()) DrawBox(spot.position, spot.size, RotationMatrix(spot.rotationDeg));
    else if (over) cursorNote_ = spot.problem;
    if (!click && !app.placeNow) return;
    if (!spot.problem.empty()) status_ = spot.problem;
    else {
      AddObject(app, PrimitiveShape::Box);
      Object& cut = app.scene.objects.back();
      cut.name = "Opening " + std::to_string(cut.id);
      cut.brushType = BrushType::Subtractive;
      cut.mobility = Object{}.mobility;
      cut.booleanScope = spot.scope;
      cut.transform = {.position = spot.position, .rotationDeg = spot.rotationDeg, .scale = spot.size};
      app.focusOwner = this;
      app.MarkCollisionDirty();
    }
    FinishPlacing(app);
    return;
  }
  const bool light = Owns(app.placing, "scene.light.");
  const bool numeric=precision_.numeric && app.placeNow && app.placing==precision_.numericItem;
  glm::vec3 at{};
  const bool precise=PrecisionPlacement(app,ro,rd,at);
  precision_.numeric=false;
  if (!precise && (precision_.plane || app.camera.Orthographic())) {
    if (app.placeNow || click) status_="The workplane is outside the view or edge-on.";
    app.placeNow=false;
    app.placeAtPixels=glm::vec2(-1.f);
    if (!ImGui::IsMouseDown(0)) layingFootprint_=false;
    return;
  }
  if (!precise) {
    float t = 12.f, tScene = 0.f;
    bool hit = app.Tools()->RaycastSurface(app, ro, rd, t);
    if (PlacementSurface(app, ro, rd, tScene) && (!hit || tScene < t)) {
      t = tScene;
      hit = true;
    }
    // Free placement keeps lights half a metre off the surface.
    at = hit ? ro + rd * std::max(t - (light ? .5f : 0.f), 0.f) : ro + rd * 6.f;
  }

  if (Owns(app.placing, "scene.water")) {
    PlaceWater(app, ro, rd, at, precision_.plane != 0, click);  // on the ground, unless a workplane was laid out for it
    return;
  }
  if (app.placing == "scene.stairs") {
    // They rise away from the camera, along the nearest of the four directions.
    const glm::vec3 look = app.camera.Forward();
    const glm::vec2 way = std::abs(look.x) > std::abs(look.z) ? glm::vec2(look.x < 0 ? -1 : 1, 0) : glm::vec2(0, look.z < 0 ? -1 : 1);
    float yaw = glm::degrees(std::atan2(way.x, way.y));
    if (arrange_.stairKind) {  // curved ones are built around their middle, but start at the pointer too
      if (arrange_.sweep > 0) yaw += 180;
      at -= RotationMatrix({0, yaw, 0}) * glm::vec3(arrange_.radius, 0, 0);
    }
    const bool fits = StairsFit(app);
    for (const Transform& step : StairSteps(at, yaw)) DrawBox(step.position, step.scale, RotationMatrix(step.rotationDeg));
    if (!fits && over) cursorNote_ = "These numbers make no stairs";
    if (!click && !app.placeNow) return;
    if (fits) BuildStairs(app, at, yaw);
    else status_ = "Stairs: check the object limit, the radius and the number of steps.";
    app.focusOwner = this;
    FinishPlacing(app);
    return;
  }
  if (app.placing == "scene.fog" || app.placing == "scene.probe") {
    const bool fog = app.placing == "scene.fog";
    const glm::vec3 size = fog ? FogZone{}.transform.scale : glm::vec3(0.5f);
    const glm::vec3 middle = at + glm::vec3(0, fog ? size.y * 0.5f : 1.5f, 0);  // reflections from the height of the eyes
    DrawBox(middle, size, glm::mat3(1));
    if (!click && !app.placeNow) return;
    const auto& render = app.scene.render;
    const size_t before = fog ? render.fogZones.size() : render.reflectionProbes.size();
    if (fog) AddFog(app);
    else AddReflection(app);
    if ((fog ? render.fogZones.size() : render.reflectionProbes.size()) == before)
      status_ = fog ? "This level has as much fog as it can hold." : "This level has as many reflection probes as it can hold.";
    else (fog ? app.scene.render.fogZones.back().transform : app.scene.render.reflectionProbes.back().transform).position = middle;
    FinishPlacing(app);
    return;
  }
  if (app.placing=="scene.playerstart" || Owns(app.placing,"scene.actor.")) {
    Im3d::DrawSphere(I3(at),.12f,12);
    if (!click && !app.placeNow) return;
    const bool player=app.placing=="scene.playerstart";
    if (player) app.scene.playerStart=at;
    else {
      auto name=app.placing.substr(std::string("scene.actor.").size());
      auto* asset=FindActorAsset(app.actorAssets,name);
      if (!asset || asset->kind!=ActorKind::Object) importStatus_="Actor asset unavailable.";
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
    FinishPlacing(app);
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
    FinishPlacing(app);
    return;
  }

  const auto shape = app.placing == "scene.sphere" ? PrimitiveShape::Sphere :
                     app.placing == "scene.cylinder" ? PrimitiveShape::Cylinder :
                     app.placing == "scene.plane" ? PrimitiveShape::Plane : PrimitiveShape::Box;
  const bool plane = shape == PrimitiveShape::Plane, room = app.placing == "scene.room";
  const auto axes=WorkAxes(app);
  glm::vec3 size=numeric?precision_.dimensions:room?room_.size:glm::vec3(1);
  bool commit = click || app.placeNow;
  if (!light && !app.placeNow && (click || layingFootprint_))
    commit = DragFootprint(app, at, size, click, precise);
  const float inside = 2 * room_.wall + 0.5f;  // half a metre of air between the walls
  if (room && !numeric) size = glm::vec3(std::max(size.x, inside), std::max(room_.size.y, inside), std::max(size.z, inside));
  const auto pos = light || plane || numeric ? at : at + axes[1]*(size.y*.5f - (room ? kRoomSink : 0.f));

  Im3d::PushColor(Im3d::Color(1, .85f, .3f, .9f));
  Im3d::PushSize(Px(2.0f));
  if (light) Im3d::DrawSphere(I3(pos), .25f, 16);
  else {
    Transform preview;
    preview.position = pos;
    preview.rotationDeg = RotationDegFromMatrix(axes);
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
    object.transform.rotationDeg = RotationDegFromMatrix(axes);
    object.transform.scale = size;
    handleObjectId_ = object.id;
    if (room) {
      object.name = "Room " + std::to_string(object.id);
      object.brushType = BrushType::Additive;  // openings cut it
      object.mobility = Object{}.mobility;
      object.profile = BrushProfile::Preset(ProfileKind::Extrude);
      object.profile.wall = room_.wall;
      object.profile.shell = true;
    }
  }
  app.focusOwner = this;
  FinishPlacing(app);
}

}  // namespace cave
