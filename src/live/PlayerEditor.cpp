// The actor editor window (see PlayerEditor.h).
#include "PlayerEditor.h"
#include <game/Person.h>
#include "LiveEditor.h"
#include <game/Fragments.h>

#include <engine/scene/Picking.h>
#include <engine/scene/MoveLibrary.h>
#include <game/ActorAsset.h>
#include <game/Gameplay.h>
#include <live/EditorUi.h>
#include <live/TagField.h>
#include <live/Icons.h>

#include <SDL3/SDL.h>
#include <im3d.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace cave {

// The action names of the actor being edited, for ActionRef dropdowns.
namespace {
const std::vector<std::string>* gActions = nullptr;
}

// An ActionRef field in the Details: a dropdown of the actor's actions (found
// by the inspector through argument-dependent lookup: ActionRef is in cave).
bool Inspect(const char* label, ActionRef& a)
{
  bool changed = false;
  if (ImGui::BeginCombo(ui::Label(label), a.name.empty() ? "(none)" : a.name.c_str())) {
    if (gActions)
      for (const std::string& name : *gActions)
        if (ImGui::Selectable(name.c_str(), name == a.name)) {
          a.name = name;
          changed = true;
        }
    if (ImGui::Selectable("(none)", a.name.empty())) {
      a.name.clear();
      changed = true;
    }
    ImGui::EndCombo();
  }
  ImGui::SetItemTooltip("Assign keys on the Input tab.");
  return changed;
}

void SetActionChoices(const std::vector<std::string>* actions) { gActions = actions; }

}  // namespace cave

#include <live/Inspector.h>  // after Inspect(ActionRef) so the inspector's templates see it
#include <live/LightEditor.h>
#include <live/AssetDraft.h>

namespace cave {

namespace {

constexpr const char* kWindow = "Player";
constexpr int kDiagnosticRows = 5;  // compile results shown above the footer before they scroll

const char* ComponentIcon(const Component& c)
{
  if (std::holds_alternative<CharacterMovement>(c)) return ICON_LC_PERSON_STANDING;
  if (std::holds_alternative<PlayerLight>(c)) return ICON_LC_LIGHTBULB;
  if (std::holds_alternative<PlayerCamera>(c)) return ICON_LC_VIDEO;
  if (std::holds_alternative<Mover>(c)) return ICON_LC_MOVE;
  return ICON_LC_BOX;
}

// A word after "<prefix>:" in the debug option list ("playercomp:Camera"), or "".
std::string DebugArg(const std::string& options, const char* prefix)
{
  const std::string key = std::string(prefix) + ":";
  const size_t at = options.find(key);
  if (at == std::string::npos) return {};
  const size_t start = at + key.size();
  return options.substr(start, options.find(',', start) - start);
}

// One Details row with its reset arrow.
template <class T>
bool Field(const char* name, T& v, const T& def)
{
  ImGui::PushID(name);
  const bool changed = inspect::Inspect(name, v, def);
  ImGui::PopID();
  return changed;
}

void NameField(std::string& name)
{
  ImGui::PushID("name");
  inspect::Inspect("name", name);
  ImGui::PopID();
}

// A light: where it is first (Transform), then what it emits.
void LightDetails(PlayerLight& l)
{
  const PlayerLight def;
  NameField(l.name);
  ImGui::SeparatorText("Transform");
  Field("offset", l.offset, def.offset);
  Field("rotationDeg", l.rotationDeg, def.rotationDeg);
  ImGui::SeparatorText("Light");
  inspect::LightDetails(l,l.lightType,def,def.lightType);
  ImGui::SeparatorText("Behaviour");
  Field("startEnabled", l.startEnabled, def.startEnabled);
  Field("toggleAction", l.toggleAction, def.toggleAction);
}

void MeshDetails(MeshPart& m,App& app)
{
  const MeshPart def;
  NameField(m.name);
  ImGui::SeparatorText("Transform");
  Field("offset",m.offset,def.offset);
  Field("rotationDeg",m.rotationDeg,def.rotationDeg);
  Field("scale",m.scale,def.scale);
  MobilityRow(m.mobility,IsSkinned(app.scene,m.model));
  if (MeshSlot(app.scene,m.model,m.shape)) {
    auto* selected=FindModel(app.scene,m.model);
    m.modelId=selected ? selected->assetId : "";
    m.pose={};
    if (IsSkinned(app.scene,m.model)) m.mobility=Mobility::Movable;
  }
  ImGui::SeparatorText("Materials");
  if (m.model.empty()) Field("albedo",m.albedo,def.albedo);
  MaterialPicker(m.model.empty()?"Surface":"All slots",m.material,app.scene.materials,true,true);
  if (ImGui::TreeNode("Tint and glow")) {
    Field("tint",m.tint,def.tint);
    Field("glow",m.glow,def.glow);
    Field("glowStrength",m.glowStrength,def.glowStrength);
    m.glowStrength=std::max(m.glowStrength,0.f);
    Field("roughness",m.roughness,def.roughness);
    m.roughness=std::max(m.roughness,0.f);
    if (!m.material.empty() || !m.model.empty()) {
      Field("materialGlow",m.materialGlow,def.materialGlow);
      Field("slideU",m.slideU,def.slideU);
      Field("slideV",m.slideV,def.slideV);
    }
    ImGui::TextWrapped("Only for this mesh, on top of its material. Boards can change these values in Play: Set Component Glow strength and so on.");
    ImGui::TreePop();
  }
  ImGui::SeparatorText("Collision");

  ImGui::Checkbox("Trigger box",&m.triggerBox);
  ImGui::SetItemTooltip("Use this box as an event source on any actor's Logic Board.");
  ImGui::Checkbox("Overlap participant",&m.overlapBox);
  ImGui::SetItemTooltip("Detect overlaps without blocking movement.");
  ImGui::Checkbox("Box collision",&m.collisionBox);
  ImGui::SetItemTooltip("Create a solid box in Play. Scale sets its size.");
  if (m.collisionBox && m.model.empty() && (m.shape==PrimitiveShape::Sphere || m.shape==PrimitiveShape::Cylinder)) {
    ImGui::Checkbox(m.shape==PrimitiveShape::Sphere ? "Round like the sphere##round" : "Round like the cylinder##round",&m.roundCollision);
    ImGui::SetItemTooltip("Collide with the shape that is drawn, so that it can roll. Off: with the box around it.");
  }
  if (m.collisionBox && ImGui::TreeNode("Rigid body")) {
    ImGui::TextWrapped("Movable actors use one compound body. The first collision box supplies these settings. Locks use world axes.");
    ImGui::Checkbox("Simulate at start",&m.simulatePhysics);
    ImGui::DragFloat("Mass (kg)",&m.massKg,.05f,.01f,10000.f);
    ImGui::SliderFloat("Friction",&m.friction,0,1);
    ImGui::SliderFloat("Restitution",&m.restitution,0,1);
    ImGui::DragFloat("Gravity scale",&m.gravityFactor,.01f,-10,10);
    ImGui::SliderFloat("Linear damping",&m.linearDamping,0,1);
    ImGui::SliderFloat("Angular damping",&m.angularDamping,0,1);
    ImGui::TextUnformatted("Lock position");
    ImGui::Checkbox("X",&m.lockX); ImGui::SameLine();
    ImGui::Checkbox("Y",&m.lockY); ImGui::SameLine();
    ImGui::Checkbox("Z",&m.lockZ);
    ImGui::Checkbox("Fixed rotation",&m.fixedRotation);
    ImGui::BeginDisabled(m.fixedRotation);
    ImGui::Checkbox("Pitch (X)",&m.lockPitch);
    ImGui::Checkbox("Yaw (Y)",&m.lockYaw);
    ImGui::Checkbox("Roll (Z)",&m.lockRoll);
    ImGui::EndDisabled();
    ImGui::TreePop();
  }
  if (m.triggerBox || m.collisionBox || m.overlapBox)
    ImGui::TextWrapped("Box follows the component. Use a child box for a custom fit.");
  ImGui::SeparatorText("Rendering");
  Field("visible",m.visible,def.visible);
  Field("castShadows",m.castShadows,def.castShadows);
  inspect::BakeVisibility(m);
}

// The settings of any component: lights and meshes grouped, the rest as declared.
void ComponentFields(Component& c,App& app)
{
  if (PlayerLight* light = std::get_if<PlayerLight>(&c)) LightDetails(*light);
  else if (MeshPart* mesh = std::get_if<MeshPart>(&c)) MeshDetails(*mesh,app);
  else std::visit([&](auto& v) { inspect::Members(v); }, c);
}

// The type of a hierarchy row, dimmed at its right end when there is room after the name.
void RowType(const char* type, float nameEndX)
{
  const float x = ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(type).x;
  if (x < nameEndX + ImGui::GetStyle().ItemSpacing.x) return;
  ImGui::SameLine(x);
  ImGui::TextDisabled("%s", type);
}

float DiagnosticsHeight(size_t count)
{
  const float rows = static_cast<float>(std::min<size_t>(count, kDiagnosticRows) + 1);  // + the title row
  return ImGui::GetTextLineHeightWithSpacing() * rows + ImGui::GetStyle().WindowPadding.y * 2.0f;
}

}  // namespace

struct PlayerEditor::Drafts {
  AssetDraft<EventDefinition> event{"event", "Event"};
  AssetDraft<ActorAsset> fragment{"fragment", "Fragment"};
  std::unique_ptr<PlayerEditor> canvas;  // keeps the fragment's selection, zoom and wires apart from the actor's
};

PlayerEditor::PlayerEditor(LiveEditor& editor) : drafts_(std::make_unique<Drafts>()), level_(editor)
{
  drafts_->fragment.shown = [this] {
    auto& canvas = drafts_->canvas;
    if (!canvas) canvas = std::make_unique<PlayerEditor>(level_);
    canvas->fragmentMode_ = true;
    canvas->boardOwner_.clear();
  };
}

PlayerEditor::~PlayerEditor() = default;

json PlayerEditor::Snapshot(const App& app)
{
  json doc = json::object();
  doc["player"] = app.playerAsset;
  json& actors = doc["actors"] = json::array();
  for (const ActorAsset& a : app.actorAssets) actors.push_back(json(a));
  return doc;
}

ActorAsset& PlayerEditor::Current(App& app)
{
  if (current_ >= static_cast<int>(app.actorAssets.size())) current_ = -1;  // removed by an undo
  return current_ < 0 ? app.playerAsset : app.actorAssets[static_cast<size_t>(current_)];
}

void PlayerEditor::SelectActor(int index)
{
  card_=selectedWire_=wire_=dragAxis_=-1;
  draggingCard_=false;
  graphIndex_=0;
  current_ = index;
  selected_ = 0;
  node_ = Node::Component;
  capturing_ = renaming_ = -1;
  simulate_ = simulatePaused_ = false;
  previewSource_.clear();
  previewWorld_.End();
  previewPlayer_.End();
  previewPan_ = glm::vec3(0.0f);
  diagnostics_.clear();
  compiled_ = showDiagnostics_ = false;
}

// Saves the open event, then updates every graph that dispatches or hears it.
std::string PlayerEditor::SaveEvent(App& app)
{
  auto& event=drafts_->event;
  auto& fragment=drafts_->fragment;
  event.message=Events().Save(event.id,event.value);
  if (!event.message.empty()) return event.message;
  event.saved=event.value;
  int issues=0;
  auto sync=[&](ActorAsset& a){
    Events().Sync(a);
    for (auto& b:a.logic.behaviors) if (!CheckBehavior(b,a).empty()) ++issues;
  };
  sync(app.playerAsset);
  for (auto& a:app.actorAssets) sync(a);
  for (auto& [key,d]:Fragments().assets) sync(d);
  if (fragment.open) {sync(fragment.value);Events().Sync(fragment.saved);}
  event.message=issues?"Saved. Check incompatible pins on "+std::to_string(issues)+" graphs.":"Saved and synchronized";
  return {};
}

void PlayerEditor::EventWindow(App& app)
{
  auto& event=drafts_->event;
  if (auto id=std::exchange(level_.openEvent,{});!id.empty()) {
    auto& stored=Events().entries;
    if (id=="new") event.Show(app,Events().directory,std::to_string(NewComponentId()),{"New Event",{{"Value",Port::Number}}});
    else if (stored.contains(id)) event.Show(app,Events().directory,id,stored.at(id));
  }
  if (!event.open) return;
  if (std::exchange(event.focus,false)) ImGui::SetNextWindowFocus();
  auto& definition=event.value;
  bool keep=true;
  ImGui::SetNextWindowSize({465,390},ImGuiCond_FirstUseEver);
  if (ImGui::Begin(event.Unsaved()?"Event definition *###EventEditor":"Event definition###EventEditor",&keep)) {
    ImGui::InputText("Name",&definition.name);
    ImGui::TextWrapped("Dispatch takes these inputs. On Event exposes the same outputs. Rename a field to keep its wires.");
    for (int k=0;k<int(definition.fields.size());++k) {
      ImGui::PushID(k);
      auto& f=definition.fields[k];
      ImGui::SetNextItemWidth(200);
      ImGui::InputText("##field",&f.name);
      ImGui::SameLine();
      constexpr Port types[]={Port::Switch,Port::Number,Port::Vector,Port::Pose,Port::ActorRef,Port::ComponentRef};
      const char* labels[]={"Bool","Float","Vector","Transform","Actor","Component"};
      int choice=0;
      for (int i=0;i<6;++i) if (f.type==types[i]) choice=i;
      ImGui::SetNextItemWidth(125);
      if (ImGui::Combo("##type",&choice,labels,k?6:5)) f.type=types[choice];
      ImGui::PopID();
    }
    if (definition.fields.size()<7 && ImGui::Button("+ Field"))
      definition.fields.push_back({"Field"+std::to_string(definition.fields.size()+1)});
    if (definition.fields.size()>1 && ImGui::Button("Remove last field")) definition.fields.pop_back();
    if (ImGui::Button("Save and update boards")) SaveEvent(app);
    ImGui::TextWrapped("%s",event.message.c_str());
  }
  ImGui::End();
  if (!keep) event.Close(app);
}

std::string PlayerEditor::SaveFragment(App& app)
{
  auto& fragment=drafts_->fragment;
  IdentifyNodes(fragment.value);
  fragment.message=Fragments().Save(fragment.id,fragment.value);
  if (!fragment.message.empty()) return fragment.message;
  fragment.saved=fragment.value;
  std::string issues;
  auto refresh=[&](ActorAsset& a) {
    auto error=RefreshFragments(a,Fragments());
    if (!error.empty()) issues+=" "+error;
  };
  refresh(app.playerAsset);
  for (auto& a:app.actorAssets) refresh(a);
  fragment.message=issues.empty()?"Saved and refreshed linked actors":"Saved. Refresh issues:"+issues;
  return {};
}

void PlayerEditor::FragmentWindow(App& app)
{
  auto& fragment=drafts_->fragment;
  if (auto id=std::exchange(level_.openFragment,{});!id.empty()) {
    auto& stored=Fragments().assets;
    if (id=="new") {
      ActorAsset fresh;
      fresh.name="New Fragment";
      fresh.kind=ActorKind::Object;
      fresh.logic.behaviors.emplace_back();
      fragment.Show(app,Fragments().dir,std::to_string(NewComponentId()),std::move(fresh));
    } else if (stored.contains(id)) fragment.Show(app,Fragments().dir,id,stored.at(id));
  }
  if (!fragment.open) return;
  if (std::exchange(fragment.focus,false)) ImGui::SetNextWindowFocus();
  auto& canvas=*drafts_->canvas;
  auto& draft=fragment.value;
  auto& message=fragment.message;
  bool keep=true;
  ImGui::SetNextWindowSize({1050,680},ImGuiCond_FirstUseEver);
  if (ImGui::Begin((draft.name+".fragment"+(fragment.Unsaved()?" *":"")+"###FragmentEditor").c_str(),&keep)) {
    ImGui::SetNextItemWidth(200);
    ImGui::InputText("Name",&draft.name);
    ImGui::SameLine();
    if (ImGui::Button("Save")) SaveFragment(app);
    ImGui::SameLine();
    if (ImGui::Button("Compile")) {
      message=FragmentLibrary::Check(draft);
      if (message.empty()) message="Valid";
    }
    ImGui::SameLine();
    if (ImGui::Button("Requirements")) ImGui::OpenPopup("Requirements");
    if (ImGui::BeginPopup("Requirements")) {
      auto add=[&](const char* label,Component part) {
        if (draft.components.size()<32 && ImGui::Button(label)) {
          std::visit([&](auto& p){p.name=std::string(label)+" "+std::to_string(draft.components.size()+1);},part);
          draft.components.push_back(std::move(part));
        }
      };
      add("Mesh",MeshPart{});ImGui::SameLine();
      MeshPart trigger;trigger.triggerBox=true;
      add("Trigger",trigger);ImGui::SameLine();add("Light",PlayerLight{});
      add("Mover",Mover{});ImGui::SameLine();add("Camera",PlayerCamera{});ImGui::SameLine();add("Movement",CharacterMovement{});
      int remove=-1;
      for(int i=0;i<int(draft.components.size());++i) {
        ImGui::PushID(i);
        std::visit([](auto& c){ImGui::InputText("##name",&c.name);},draft.components[i]);
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) remove=i;
        ImGui::PopID();
      }
      if (remove>=0) draft.components.erase(draft.components.begin()+remove);
      ImGui::EndPopup();
    }
    ImGui::SameLine();ImGui::TextUnformatted(message.c_str());
    canvas.deletePressed_=ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput &&
      (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace));
    ImGui::TextDisabled("Shared graph  /  Attach from Actor > Logic Board > + Fragment");
    if (draft.logic.behaviors.size()==1 && draft.logic.behaviors.front().nodes.empty()) {
      ImGui::TextWrapped("Right-click to add nodes or start with an event below. Attach keeps state. Inline calls reset it.");
      if (ImGui::Button("Listen to event")) ImGui::OpenPopup("Choose event");
      if (ImGui::BeginPopup("Choose event")) {
        for (auto& [key,d]:Events().entries) if (ImGui::Selectable(d.name.c_str())) {
          auto& n=draft.logic.behaviors.front().nodes.emplace_back();
          n.op=Operation::Listen;
          EventLibrary::Apply(n,key,d);
          n.x=20;n.y=20;
        }
        ImGui::EndPopup();
      }
      ImGui::SameLine();
      if (ImGui::Button("New event")) level_.openEvent="new";
      ImGui::SameLine();
      if (ImGui::Button("Inline function")) {
        auto& n=draft.logic.behaviors.front().nodes.emplace_back();
        n.op=Operation::Entry;n.target=draft.name;n.x=20;n.y=20;
      }
      ImGui::NewLine();
    }
    canvas.BehaviorCanvas(draft,app);
  }
  ImGui::End();
  if (!keep) fragment.Close(app);
}

void PlayerEditor::Update(App& app, float dt)
{
  if (!started_) {
    started_ = true;
    history_.Reset(Snapshot(app));
    // A player made at start (default, or from an old level) has no file yet.
    // A damaged file is never written over, so there is nothing to bring up to date.
    saved_[app.options.playerPath] = {app.playerAsset, app.playerAssetLoaded || app.PlayerFileProtected()};
    for (const ActorAsset& a : app.actorAssets) saved_[app.ActorPath(a.name)] = {a};
    if (!app.playerLoadFailure.empty()) status_=app.playerLoadFailure;
    playerShown_=app.options.playerPath;
  }
  if (playerShown_!=app.options.playerPath || reloaded_!=app.actorsReloaded) {
    // Another level, another player, or the window People made one again. Steps back belong to the one before.
    playerShown_=app.options.playerPath;
    reloaded_=app.actorsReloaded;
    saved_[playerShown_]={app.playerAsset,app.playerAssetLoaded || app.PlayerFileProtected()};
    for (const ActorAsset& a:app.actorAssets) saved_.try_emplace(app.ActorPath(a.name),Saved{a});
    history_.Reset(Snapshot(app));
    recorded_.reset();
    app.undo.Forget(this);
    if (current_<0) SelectActor(-1);
  }
  ++frame_;
  dt_ = dt;
  const std::string& dbg = app.options.carverDebug;
  if (frame_ == 3 && (dbg.find("player") != std::string::npos)) app.showWindow = kWindow;  // captures
  if (frame_ == 3) {
    const std::string comp = DebugArg(dbg, "playercomp");
    for (size_t i = 0; !comp.empty() && i < app.playerAsset.components.size(); ++i)
      if (ComponentName(app.playerAsset.components[i]) == comp) {
        selected_ = static_cast<int>(i);
        node_ = Node::Component;
      }
  }
  if (app.CurrentMode()==Mode::Edit) {EventWindow(app);FragmentWindow(app);}
  if (level_.openActorIndex>=-1 && level_.openActorIndex<int(app.actorAssets.size())) {
    SelectActor(level_.openActorIndex);
    level_.openActorIndex=-2;
    showViewportTab_=true;
    app.showWindow=kWindow;
  }
  if (level_.openActor) {
    for (const auto& p:app.scene.actors) if (p.id==level_.openActor) OpenAsset(app,p);
    level_.openActor=0;
  }
  if (app.showWindow == kWindow) {
    open_ = focus_ = true;
    app.showWindow.clear();
  }
  app.actorEditorFocused=false;
  deletePressed_=false;
  tune_.Update(app, dt, [&]() -> std::string {
    const auto error = SaveAsset(app, -1);
    return error.empty() ? "Kept." : error;
  });
  if (app.CurrentMode() != Mode::Edit) return;

  if (!app.gameView) OpenOnDoubleClick(app);
  if (open_) {
    Window(app);
    if (!app.gameView && current_ < 0) Preview(app);
  }
  if (!open_ && simulate_) {
    simulate_ = false;
    previewWorld_.End();
    previewPlayer_.End();
    previewSource_.clear();
  }
  if (level_.ActiveActor(app) && !app.gameView) InstanceGizmo(app);
  CommitIfSettled(app);
}

void PlayerEditor::WindowMenuItems(App& app)
{
  if (ImGui::MenuItem(ICON_LC_PERSON_STANDING "  Player & Actors", nullptr, open_)) {
    if (open_) open_ = false;
    else app.showWindow = kWindow;
  }

}

void PlayerEditor::OpenAsset(App& app, const ActorInstance& placed)
{
  level_.SelectPlaced(app,placed.id);
  for (size_t i = 0; i < app.actorAssets.size(); ++i) {
    if (app.actorAssets[i].name != placed.asset) continue;
    SelectActor(static_cast<int>(i));
    showViewportTab_ = true;
    app.showWindow = kWindow;
    return;
  }
  SDL_Log("Missing actor asset: %s",placed.asset.c_str());
}

void PlayerEditor::OutlinerItems(App& app, OutlinerBuilder& out)
{
  if (out.BeginFolder(ICON_LC_GAMEPAD_2, "Game", 1 + static_cast<int>(app.scene.actors.size()))) {
    if (out.Row(ICON_LC_PERSON_STANDING, app.playerAsset.name, app.scene.playerActor.empty() ? "Player (all levels)" : "Player (this level)", open_ && current_ < 0)) {
      if (current_ >= 0) SelectActor(-1);
      app.showWindow = kWindow;
    }
    // Select the instance with one click. Double-click opens its asset.
    for (const ActorInstance& placed : app.scene.actors)
      if (out.Row(ICON_LC_BOX, placed.name, placed.asset.c_str(), level_.ActiveActor(app)==placed.id, !placed.enabled)) {
        level_.SelectPlaced(app,placed.id);
        if (ImGui::IsMouseDoubleClicked(0)) OpenAsset(app,placed);
      }
    out.EndFolder();
  }
}

// Double-clicking the player-start capsule in the view opens the window.
void PlayerEditor::OpenOnDoubleClick(App& app)
{
  if (!ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || ImGui::GetIO().WantCaptureMouse || !app.CursorInView()) return;
  if (!app.view.show.playerStart) return;
  const PlayerDims d = app.Dims();
  glm::vec3 ro, rd;
  app.CursorRay(ro, rd);
  float t = 0.0f;
  const glm::vec3 feet = app.scene.playerStart;
  for (float y = d.radius; y <= d.height - d.radius + 1e-3f; y += d.radius)
    if (RayHitsSphere(feet + glm::vec3(0, y, 0), d.radius, ro, rd, t)) {
      if (auto person=PersonOf(app.playerAsset);!person.empty()) {
        level_.openPerson=person;
        return;
      }
      SelectActor(-1);
      showViewportTab_ = true;
      app.showWindow = kWindow;
      return;
    }
}

void PlayerEditor::Window(App& app)
{
  // First time: a large floating window over the view, like a Blueprint
  // editor; it can be docked anywhere (imgui.ini remembers).
  {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 size(std::min(1180.0f * ImGui::GetStyle().FontScaleDpi, vp->WorkSize.x * 0.86f), vp->WorkSize.y * 0.8f);
    ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_FirstUseEver,
                            ImVec2(0.5f, 0.5f));
  }
  if (focus_) {
    ImGui::SetNextWindowFocus();
    focus_ = false;
  }
  app.previewAsset=Current(app).name;
  // The document: "Player.actor", starred while unsaved.
  std::vector<Document> actors;
  ActorDocuments(app, actors);
  const std::string title = Current(app).name + ".actor" + (UnsavedTitles(actors).empty() ? "" : " *") + "###" + kWindow;
  if (!ImGui::Begin(title.c_str(), &open_)) {
    ImGui::End();
    return;
  }
  app.actorEditorFocused=ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  const auto& io=ImGui::GetIO();
  if (app.actorEditorFocused && !io.WantTextInput && !ImGui::IsAnyItemActive() &&
      !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) && !simulate_ &&
      capturing_<0 && renaming_<0 && !io.KeyAlt && !ImGui::IsMouseDown(0)) {
    if (io.KeyCtrl) {
      if (ImGui::IsKeyPressed(ImGuiKey_Z,false)) app.Request(io.KeyShift?App::kCmdRedo:App::kCmdUndo);
      if (ImGui::IsKeyPressed(ImGuiKey_Y,false)) app.Request(App::kCmdRedo);
    } else deletePressed_=ImGui::IsKeyPressed(ImGuiKey_Delete,false) || ImGui::IsKeyPressed(ImGuiKey_Backspace,false);
  }
  Header(app, !actors.empty());

  const ImGuiStyle& style = ImGui::GetStyle();
  float footer = ImGui::GetTextLineHeightWithSpacing() + style.ItemSpacing.y * 2.0f + 1.0f;
  if (showDiagnostics_ && !diagnostics_.empty()) footer += DiagnosticsHeight(diagnostics_.size()) + style.ItemSpacing.y;
  if (ImGui::BeginChild("##body", ImVec2(0, -footer))) {
    if (ImGui::BeginTabBar("##actor")) {
      const bool inputFirst = frame_ <= 5 && app.options.carverDebug.find("playerinput") != std::string::npos;  // captures
      if (ImGui::BeginTabItem(ICON_LC_EYE "  Viewport", nullptr, showViewportTab_ ? ImGuiTabItemFlags_SetSelected : 0)) {
        ViewportTab(app);
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem(ICON_LC_GAMEPAD_2 "  Logic Board",nullptr,showLogicTab_ ? ImGuiTabItemFlags_SetSelected : 0)) {
        LogicTab(app);
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem(ICON_LC_KEYBOARD "  Input", nullptr, inputFirst ? ImGuiTabItemFlags_SetSelected : 0)) {
        InputTab(app);
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem(ICON_LC_PENCIL "  Class Defaults")) {
        ClassDefaultsTab(app);
        ImGui::EndTabItem();
      }
      showLogicTab_=false;
      showViewportTab_ = false;
      ImGui::EndTabBar();
    }
  }
  ImGui::EndChild();
  Footer(app);
  ImGui::End();
}

// Save, Compile, Simulate (the window's own close button ends the row), then
// actor selection and placement.
void PlayerEditor::Header(App& app, bool savable)
{
  if (ui::IconButton(ICON_LC_SAVE "  Save", savable ? "Save changed actors. Ctrl+S also saves the level."
                                                   : "Nothing to save."))
    app.SaveWork([](const Document& d) { return d.kind == "player" || d.kind == "actor"; });

  if (!app.playerLoadFailure.empty()) {
    ImGui::SameLine();
    if (ImGui::Button("Save recovery copy")) {
      std::string error;
      const auto path=app.options.playerPath+".recovery-"+std::to_string(NewComponentId())+".json";
      status_=SaveActor(path,app.playerAsset,&error) ? "Recovery copy saved to "+path : error;
      SDL_Log("%s",status_.c_str());
    }
    ImGui::SetItemTooltip("Save the player as it is here to a file of its own. No player file is written over.");
  }
  // Compile: coloured by the last result while it still describes the asset.
  ImGui::SameLine();
  int errors = 0;
  for (const Diagnostic& d : diagnostics_) errors += d.error ? 1 : 0;
  const bool current = compiled_ && compiledSource_ == json(Current(app)).dump()+json(app.scene.actors).dump()+json(app.scene.playerBindings).dump();
  if (current) ImGui::PushStyleColor(ImGuiCol_Text, errors > 0 ? ui::kError : !diagnostics_.empty() ? ui::kWarning : ui::kGood);
  if (ImGui::Button("Compile")) Compile(app);
  if (current) ImGui::PopStyleColor();
  ImGui::SetItemTooltip("Check components, input and logic for errors.");

  ImGui::SameLine();
  if (ui::IconButton(simulate_ ? ICON_LC_X "  Stop###simulate" : ICON_LC_GAMEPAD_2 "  Simulate###simulate",
                     simulate_ ? "Stop and restore the original pose."
                               : "Test this actor. Hover over the viewport to use its controls.",
                     simulate_)) {
    simulate_ = !simulate_;
    simulatePaused_ = false;
    previewSource_.clear();
    previewWorld_.End();
    previewPlayer_.End();
    if (simulate_) {
      Compile(app);
      showViewportTab_ = true;
    }
  }
  if (simulate_) {
    ImGui::SameLine();
    if (ImGui::Button(simulatePaused_ ? "Resume" : "Pause")) simulatePaused_ = !simulatePaused_;
    ImGui::SameLine();
    if (ui::IconButton(ICON_LC_ROTATE_CCW, "Restart from the authored state")) {
      previewSource_.clear();
      previewWorld_.End();
      previewPlayer_.End();
    }
  }

  ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 3.0f);
  if (ImGui::GetContentRegionAvail().x < 300.0f * ImGui::GetStyle().FontScaleDpi) ImGui::NewLine();
  ActorPicker(app);
  ImGui::SameLine();
  if (ImGui::Button("Place in level")) {
    const auto& asset=Current(app);
    app.placing=asset.kind==ActorKind::Object?"scene.actor."+asset.name:"scene.playerstart";
    open_=false;
  }
  ImGui::SetItemTooltip("Click in the level to place this actor. Player moves the spawn point.");
  level_.PlayerTrouble(app);
}

// Which actor the editor shows, and making a new object actor.
void PlayerEditor::ActorPicker(App& app)
{
  const float dpi = ImGui::GetStyle().FontScaleDpi;
  const std::string shown = Current(app).name + (current_ < 0 ? "  (player)" : "");
  ImGui::SetNextItemWidth(std::min(220.0f * dpi, ImGui::GetContentRegionAvail().x * 0.5f));
  if (ImGui::BeginCombo("##actor", shown.c_str())) {
    int pick = current_;
    if (ImGui::Selectable((app.playerAsset.name + "  (player)").c_str(), current_ < 0)) pick = -1;
    for (int i = 0; i < static_cast<int>(app.actorAssets.size()); ++i) {
      ImGui::PushID(i);
      if (ImGui::Selectable(app.actorAssets[static_cast<size_t>(i)].name.c_str(), current_ == i)) pick = i;
      ImGui::PopID();
    }
    ImGui::EndCombo();
    if (pick != current_) SelectActor(pick);
  }
  ImGui::SetItemTooltip("The actor being edited.");
  ImGui::SameLine();
  if (ui::IconButton(ICON_LC_PLUS "  New actor", "Create an actor with its own components and logic.")) ImGui::OpenPopup("##newactor");
  if (ImGui::BeginPopup("##newactor")) {
    ImGui::SetNextItemWidth(240.0f * dpi);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputTextWithHint("##name", "New object actor name", &newActor_, ImGuiInputTextFlags_EnterReturnsTrue);
    static int preset=0;
    ImGui::Combo("Template",&preset,"Empty object\0Moving object\0Security light\0Light rig\0");
    const bool free = NameFree(app, newActor_);
    ImGui::SameLine();
    ImGui::BeginDisabled(!free);
    const bool create = ImGui::Button("Create");
    ImGui::EndDisabled();
    if (!free && !newActor_.empty()) ImGui::TextColored(ui::kWarning, "Another actor has this name or file name.");
    else ImGui::TextDisabled("Drag the new actor from Content Browser into the level.");
    if (free && (create || enter)) {
      auto asset=preset==1 ? MakeMovingTestActor(newActor_) : preset==2 ? MakeSecurityLight() :
                 preset==3 ? MakeLightRig() : MakeObjectActor(newActor_);
      asset.name=newActor_;
      app.actorAssets.push_back(std::move(asset));
      SelectActor(static_cast<int>(app.actorAssets.size()) - 1);
      newActor_.clear();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

bool PlayerEditor::NameFree(const App& app, const std::string& name)
{
  if (name.empty() || app.actorAssets.size() >= 256) return false;
  std::error_code ec;
  if (std::filesystem::exists(app.ActorPath(name),ec) || ec) return false;
  const std::string stem = ActorFileStem(name);
  const std::string playerFile = std::filesystem::path(app.options.playerPath).filename().string();
  if (stem + ".actor.json" == playerFile || name == app.playerAsset.name) return false;
  for (const ActorAsset& a : app.actorAssets)
    if (a.name == name || ActorFileStem(a.name) == stem) return false;
  return true;
}

// Components | the view | Details. Narrow (docked in a side column): stacked.
void PlayerEditor::ViewportTab(App& app)
{
  const float dpi = ImGui::GetStyle().FontScaleDpi;
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  if (avail.x > 720.0f * dpi) {
    const float left = std::clamp(avail.x * 0.2f, 200.0f * dpi, 300.0f * dpi);
    const float right = std::clamp(avail.x * 0.27f, 270.0f * dpi, 400.0f * dpi);
    if (ImGui::BeginChild("##components", ImVec2(left, 0), ImGuiChildFlags_Borders)) ComponentList(app);
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##view", ImVec2(avail.x - left - right - spacing * 2.0f, 0))) ViewportPanel(app, dt_);
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##details", ImVec2(0, 0), ImGuiChildFlags_Borders)) ComponentDetails(app);
    ImGui::EndChild();
  } else {
    const float rowH = ImGui::GetFrameHeightWithSpacing();
    if (ImGui::BeginChild("##components", ImVec2(0, rowH * 7.0f), ImGuiChildFlags_Borders)) ComponentList(app);
    ImGui::EndChild();
    if (ImGui::BeginChild("##view", ImVec2(0, std::max(240.0f * dpi, avail.y * 0.4f)))) ViewportPanel(app, dt_);
    ImGui::EndChild();
    if (ImGui::BeginChild("##details", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) ComponentDetails(app);
    ImGui::EndChild();
  }
}

// Store parts in stable insertion order. Parent IDs drive the visual tree.
void PlayerEditor::ComponentList(App& app)
{
  ActorAsset& actor = Current(app);
  std::vector<Component>& comps = actor.components;
  const int count = static_cast<int>(comps.size());
  selected_ = std::clamp(selected_, 0, std::max(0, count - 1));
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Components");
  AddComponentMenu(app);
  ImGui::Separator();

  int moveFrom = -1, moveTo = -1, remove = -1, duplicate = -1;
  const float labelPad = ImGui::GetTreeNodeToLabelSpacing();

  // One component's row; the ID scope stays open until endRow. True: an open branch.
  const auto row = [&](int i, bool branch) -> bool {
    const Component& c = comps[static_cast<size_t>(i)];
    ImGui::PushID(i);
    const bool renaming = renaming_ == i;
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen;
    if (!branch) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (node_ == Node::Component && selected_ == i) flags |= ImGuiTreeNodeFlags_Selected;
    const std::string text = std::string(ComponentIcon(c)) + "  " + ComponentName(c);
    const float nameEnd = ImGui::GetCursorPosX() + labelPad + ImGui::CalcTextSize(text.c_str()).x;
    const bool open = ImGui::TreeNodeEx("##row", flags, "%s", renaming ? "" : text.c_str());
    if (renaming) {
      ImGui::SameLine();
      ImGui::SetNextItemWidth(-FLT_MIN);
      if (ImGui::IsWindowAppearing() || !ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();
      if (ImGui::InputText("##rename", &renameText_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
        std::visit([&](auto& v) { v.name = renameText_.empty() ? v.name : renameText_; }, comps[static_cast<size_t>(i)]);
        renaming_ = -1;
      } else if (ImGui::IsItemDeactivated()) {
        renaming_ = -1;
      }
      return open && branch;
    }
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
      node_ = Node::Component;
      selected_ = i;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
      renaming_ = i;
      renameText_ = ComponentName(c);
    }
    // Resolve the drop after drawing the tree so the current traversal stays valid.
    if (ImGui::BeginDragDropSource()) {
      ImGui::SetDragDropPayload("PLAYER_COMPONENT", &i, sizeof(int));
      ImGui::TextUnformatted(text.c_str());
      ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("PLAYER_COMPONENT")) {
        moveFrom = *static_cast<const int*>(p->Data);
        moveTo = i;
      }
      ImGui::EndDragDropTarget();
    }
    if (ImGui::BeginPopupContextItem("##ctx")) {
      node_ = Node::Component;
      selected_ = i;
      if (ImGui::MenuItem(ICON_LC_PENCIL "  Rename", "F2")) {
        renaming_ = i;
        renameText_ = ComponentName(c);
      }
      if (ImGui::MenuItem(ICON_LC_COPY "  Duplicate", "Ctrl+D", false, !ComponentUnique(c))) duplicate = i;
      if (ImGui::MenuItem(ICON_LC_TRASH_2 "  Remove", "Del", false, (actor.kind != ActorKind::Player || !ComponentRequired(c)))) remove = i;
      ImGui::EndPopup();
    }
    RowType(ComponentLabel(c), nameEnd);
    return open && branch;
  };
  const auto endRow = [](bool open) {
    if (open) ImGui::TreePop();
    ImGui::PopID();
  };

  ui::PushSelectionColors();
  const bool player = actor.kind == ActorKind::Player;
  const std::string rootText = std::string(player ? ICON_LC_PERSON_STANDING : ICON_LC_BOX) + "  " + actor.name;
  const float rootEnd = ImGui::GetCursorPosX() + labelPad + ImGui::CalcTextSize(rootText.c_str()).x;
  const bool rootOpen =
      ImGui::TreeNodeEx("##root",
                        ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen |
                            (node_ == Node::Root ? ImGuiTreeNodeFlags_Selected : 0),
                        "%s", rootText.c_str());
  if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) node_ = Node::Root;
  if (ImGui::BeginDragDropTarget()) {
    if (const auto* payload=ImGui::AcceptDragDropPayload("PLAYER_COMPONENT")) {
      moveFrom=*static_cast<const int*>(payload->Data);
      moveTo=-1;
    }
    ImGui::EndDragDropTarget();
  }
  RowType(player ? "Player actor" : "Object actor", rootEnd);
  if (rootOpen) {
    int movement=-1;
    for (int i=0;i<count;++i) if (std::holds_alternative<CharacterMovement>(comps[i])) { movement=i; break; }
    if (movement >= 0) {
      // The capsule is not a component of its own: it is Character Movement's collision shape.
      const char* capsule = ICON_LC_BOX "  Capsule";
      const float capsuleEnd = ImGui::GetCursorPosX() + labelPad + ImGui::CalcTextSize(capsule).x;
      ImGui::TreeNodeEx("##capsule",
                        ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                            (node_ == Node::Capsule ? ImGuiTreeNodeFlags_Selected : 0),
                        "%s", capsule);
      if (ImGui::IsItemClicked()) node_ = Node::Capsule;
      ImGui::SetItemTooltip("The collision capsule. Its size is the Capsule section of %s.",
                            ComponentName(comps[static_cast<size_t>(movement)]).c_str());
      RowType("Collision", capsuleEnd);
      endRow(row(movement, false));
    }
    std::vector<bool> seen(count,false);
    if (movement>=0) seen[movement]=true;
    auto draw=[&](auto&& self,int i,bool visible,int depth)->void {
      if (seen[i] || depth>65) return;
      seen[i]=true;
      const auto id=ComponentId(comps[i]);
      bool children=std::any_of(comps.begin(),comps.end(),[&](auto& c){return ParentId(c)==id;});
      bool open=visible && row(i,children);
      if (children) for(int j=0;j<count;++j) if (ParentId(comps[j])==id) self(self,j,open,depth+1);
      if (visible) endRow(open);
    };
    for(int i=0;i<count;++i) if (!ParentId(comps[i])) draw(draw,i,true,0);
    for(int i=0;i<count;++i) if (!seen[i]) draw(draw,i,true,0);
    ImGui::TreePop();
  }
  ui::PopSelectionColors();

  // Keys, while the window has the focus, no text field is being typed in and
  // the simulation is not using the keyboard.
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && renaming_ < 0 && !simulate_ &&
      node_ == Node::Component && selected_ < count) {
    const bool ctrl = ImGui::GetIO().KeyCtrl;
    const Component& c = comps[static_cast<size_t>(selected_)];
    if (deletePressed_ && (actor.kind != ActorKind::Player || !ComponentRequired(c))) remove = selected_;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false) && !ComponentUnique(c)) duplicate = selected_;
    if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
      renaming_ = selected_;
      renameText_ = ComponentName(c);
    }
  }

  if (moveFrom>=0 && SetParent(comps,moveFrom,moveTo)) {
    selected_=moveFrom;
    node_=Node::Component;
  }
  if (duplicate >= 0) {
    Component copy = comps[static_cast<size_t>(duplicate)];
    std::visit([](auto& v) { v.name += " copy"; v.componentId = NewComponentId(); }, copy);
    comps.insert(comps.begin() + duplicate + 1, std::move(copy));
    selected_ = duplicate + 1;
    node_ = Node::Component;
  }
  if (remove >= 0) {
    const auto oldId=ComponentId(comps[remove]);
    for(int i=0;i<count;++i) if (ParentId(comps[i])==oldId) SetParent(comps,i,-1);
    comps.erase(comps.begin() + remove);
    selected_ = std::max(0, remove - 1);
    node_ = Node::Component;
  }
}

void PlayerEditor::AddComponentMenu(App& app)
{
  if (ui::IconButton(ICON_LC_PLUS "  Add Component", "Add a part to this actor")) ImGui::OpenPopup("##add");
  if (!ImGui::BeginPopup("##add")) return;
  if (ImGui::MenuItem("Trigger Box")) {
    MeshPart sensor;
    sensor.name="Trigger Box";
    sensor.visible=false;
    sensor.triggerBox=true;
    sensor.scale={2,2,2};
    sensor.offset.y=1;
    Current(app).components.emplace_back(sensor);
    selected_=int(Current(app).components.size())-1;
    node_=Node::Component;
  }
  ImGui::Separator();
  ActorAsset& actor = Current(app);
  std::vector<Component>& comps = actor.components;
  boost::mp11::mp_for_each<boost::mp11::mp_iota_c<std::variant_size_v<Component>>>([&](auto I) {
    using T = std::variant_alternative_t<I, Component>;
    const bool present = std::any_of(comps.begin(), comps.end(), [](const Component& c) { return std::holds_alternative<T>(c); });
    const Component probe = T{};
    const std::string label = std::string(ComponentIcon(probe)) + "  " + T::kLabel;
    if (ImGui::MenuItem(label.c_str(), nullptr, false, !(T::kUnique && present))) {
      comps.push_back(T{});
      selected_ = static_cast<int>(comps.size()) - 1;
      node_ = Node::Component;
      AddMissingBindings(actor);
    }
    if (T::kUnique && present) ImGui::SetItemTooltip("This actor has one already.");
  });
  ImGui::EndPopup();
}

// The selection's settings: the actor, the capsule, or a component.
void PlayerEditor::ComponentDetails(App& app)
{
  ActorAsset& actor = Current(app);
  std::vector<Component>& comps = actor.components;
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Details");
  ImGui::Separator();

  const std::vector<std::string> actions = ActionNames(actor);
  gActions = &actions;
  ui::ResetColumn resets;
  ImGui::PushTextWrapPos(0.0f);
  CharacterMovement* movement = Find<CharacterMovement>(actor);
  if (node_ == Node::Capsule && !movement) node_ = Node::Component;  // removed by an undo
  const bool player = actor.kind == ActorKind::Player;

  if (node_ == Node::Root) {
    const std::string path = current_ < 0 ? app.options.playerPath : app.ActorPath(actor.name);
    ImGui::TextColored(ui::kAccent, "%s", actor.name.c_str());
    ImGui::TextWrapped(player ? "The player actor: one, shared by every level, starting at the level's player start. "
                                "Its parts hang below it: the capsule, the camera at eye height, the lights on the camera."
                              : "An object actor: every copy placed in a level is built from these parts.");
    ImGui::SeparatorText("Actor");
    ui::ValueRow("name", "%s", actor.name.c_str());
    ui::ValueRow("kind", "%s", player ? "Player" : "Object");
    if (!player) TagField("tags", actor.tags);
    ui::ValueRow("file", "%s", std::filesystem::path(path).filename().string().c_str());
    ImGui::SetItemTooltip("%s", path.c_str());
    ImGui::SeparatorText("Contents");
    ui::ValueRow("components", "%d", static_cast<int>(comps.size()));
    ui::ValueRow("logic rules", "%d", static_cast<int>(actor.logic.rules.size()));
    ui::ValueRow("key bindings", "%d", static_cast<int>(actor.input.bindings.size()));
    if (!player) {
      int placed = 0;
      for (const ActorInstance& p : app.scene.actors) placed += p.asset == actor.name ? 1 : 0;
      ui::ValueRow("placed in this level", "%d", placed);
    }
  } else if (node_ == Node::Capsule) {
    ImGui::TextColored(ui::kAccent, ICON_LC_BOX "  Capsule");
    ImGui::TextWrapped("The collision capsule, standing on the actor's origin (the feet). It is not a part of its own: these are the "
                       "Capsule settings of %s. Crouching swaps it for a shorter one (Crouch, in the same part).",
                       movement->name.c_str());
    ImGui::SeparatorText("Shape");
    ImGui::PushID("capsule");
    inspect::Members(movement->capsule);
    ImGui::PopID();
    ImGui::SeparatorText("Transform");
    ui::ValueRow("position", "0, 0, 0  (feet)");
    ui::ValueRow("top", "%.2f m", movement->capsule.height);
    if (movement->crouch.enabled) ui::ValueRow("crouched top", "%.2f m", movement->crouch.height);
  } else if (comps.empty() || selected_ >= static_cast<int>(comps.size())) {
    ImGui::TextDisabled("No components. Add one in Components.");
  } else {
    Component& c = comps[static_cast<size_t>(selected_)];
    ImGui::PushID(selected_);
    ImGui::TextColored(ui::kAccent, "%s  %s", ComponentIcon(c), ComponentName(c).c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", ComponentLabel(c));
    if (std::holds_alternative<PlayerCamera>(c) || std::holds_alternative<PlayerLight>(c) || std::holds_alternative<MeshPart>(c)) {
      std::string parent=ParentId(c) ? "Missing parent" : "Actor root";
      for (int j=0;j<int(comps.size());++j) if (ComponentId(comps[j])==ParentId(c))
        parent=ComponentName(comps[j])+" #"+std::to_string(j+1);
      if (ImGui::BeginCombo("Parent",parent.c_str())) {
        if (ImGui::Selectable("Actor root",!ParentId(c))) SetParent(comps,selected_,-1);
        for (int j=0;j<int(comps.size());++j) {
          if (j==selected_ || !(std::holds_alternative<MeshPart>(comps[j]) ||
              std::holds_alternative<LightComponent>(comps[j]) || std::holds_alternative<PlayerCamera>(comps[j]))) continue;
          auto label=ComponentName(comps[j])+" #"+std::to_string(j+1);
          if (ImGui::Selectable(label.c_str(),ParentId(c)==ComponentId(comps[j]))) SetParent(comps,selected_,j);
        }
        ImGui::EndCombo();
      }
      ImGui::TextWrapped("Drag onto a parent or the actor root. Offsets stay local.");
    }
    if (auto* part=std::get_if<MeshPart>(&c)) {
      MeshDetails(*part,app);
      if (IsSkinned(app.scene,part->model)) {
        const auto& rig=*FindModel(app.scene,part->model)->Geometry()->skin;
        ImGui::SeparatorText("Skeletal mesh");
        ImGui::TextDisabled("%u joint bindings   /   Movable lighting",unsigned(rig.joints.size()));
        if (FirstMove(rig).empty()) ImGui::TextWrapped("No clips. Double-click the mesh in the Content Browser to import animation.");
        ImGui::DragFloat("Animation speed (m/s)",&part->animSpeed,.05f,0,100);
        ImGui::DragFloat("State signal",&part->stateSignal,.05f);
        ImGui::SliderFloat("Layer weight",&part->layerWeight,0,1);
        ImGui::SliderFloat("Aim pitch",&part->aimPitch,-90,90);
        ImGui::SliderFloat("IK weight",&part->ikWeight,0,1);
        if (part->ikWeight>0) ImGui::DragFloat3("IK target",&part->ikTarget.x,.01f);
        auto& pose=part->pose;
        if (ImGui::BeginCombo("Pose joint",pose.joint.empty()?"No override":pose.joint.c_str())) {
          if (ImGui::Selectable("No override",pose.joint.empty())) {pose.joint.clear();pose.rotationDeg={};}
          for (const auto& n:rig.nodes)
            if (ImGui::Selectable(n.name.c_str(),pose.joint==n.name) && n.name!=pose.joint) {pose.joint=n.name;pose.rotationDeg={};}
          ImGui::EndCombo();
        }
        if (!pose.joint.empty()) {
          if (std::none_of(rig.nodes.begin(),rig.nodes.end(),[&](const auto& n){return n.name==pose.joint;}))
            ImGui::TextWrapped("Joint missing after reimport. Choose a joint or reset the pose.");
          ImGui::DragFloat3("Joint rotation",&pose.rotationDeg.x,.25f,-180,180,"%.1f deg");
          if (ImGui::Button("Reset joint")) {pose.joint.clear();pose.rotationDeg={};}
        }
      }

    }
    if (std::holds_alternative<PlayerCamera>(c))
      ImGui::TextWrapped(player ? "The controlled view. Attachments use camera space." : "A camera marker on this actor. It does not take control of the game view.");
    if (std::holds_alternative<CharacterMovement>(c))
      ImGui::TextWrapped(player ? "The active character controller reads player input." : "Movement settings only. This actor has no possessed character or physics body.");
    if (std::holds_alternative<Mover>(c))
      ImGui::TextWrapped(player ? "Animates camera attachments without moving the physics capsule." :
                         "Travel is in local metres. Seconds is the one-way duration. "
                         "It is lit from the probe volume as it goes and never changes the level or the bake.");
    if (!std::holds_alternative<MeshPart>(c)) ComponentFields(c,app);
    ImGui::PopID();
  }
  ImGui::PopTextWrapPos();
  gActions = nullptr;
}

// The actor as a whole: what it is, then every part's settings in one list.
void PlayerEditor::ClassDefaultsTab(App& app)
{
  ActorAsset& actor = Current(app);
  std::vector<Component>& comps = actor.components;
  const bool player = actor.kind == ActorKind::Player;
  const std::string path = current_ < 0 ? app.options.playerPath : app.ActorPath(actor.name);
  const std::vector<std::string> actions = ActionNames(actor);
  gActions = &actions;
  ui::ResetColumn resets;
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("The values every copy of this actor starts Play with. The arrows reset a value to the engine's default.");
  ImGui::SeparatorText("Actor");
  ui::ValueRow("name", "%s", actor.name.c_str());
  ui::ValueRow("kind", "%s", player ? app.scene.playerActor.empty() ? "Player (every level)" : "Player (this level)" : "Object actor");
  ui::ValueRow("file", "%s", path.c_str());
  ui::ValueRow("logic rules", "%d", static_cast<int>(actor.logic.rules.size()));
  ui::ValueRow("actions", "%d", static_cast<int>(actions.size()));
  ImGui::SeparatorText("Components");
  if (comps.empty()) ImGui::TextDisabled("No components. Add one on the Viewport tab.");
  for (int i = 0; i < static_cast<int>(comps.size()); ++i) {
    Component& c = comps[static_cast<size_t>(i)];
    ImGui::PushID(i);
    const std::string label = std::string(ComponentIcon(c)) + "  " + ComponentName(c) + "   (" + ComponentLabel(c) + ")###part";
    if (ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) ComponentFields(c,app);
    ImGui::PopID();
  }
  ImGui::PopTextWrapPos();
  gActions = nullptr;
}

// The compile results (when shown), then one line: the state on the left, the
// component count on the right.
void PlayerEditor::Footer(App& app)
{
  ActorAsset& actor = Current(app);
  int errors = 0, warnings = 0;
  for (const Diagnostic& d : diagnostics_) (d.error ? errors : warnings) += 1;
  const bool stale = compiled_ && compiledSource_ != json(actor).dump()+json(app.scene.actors).dump()+json(app.scene.playerBindings).dump();

  if (showDiagnostics_ && !diagnostics_.empty()) {
    if (ImGui::BeginChild("##diagnostics", ImVec2(0, DiagnosticsHeight(diagnostics_.size())), ImGuiChildFlags_Borders)) {
      ImGui::TextDisabled("Compile results%s", stale ? "  (edited since: Compile again)" : "");
      ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight());
      if (ImGui::SmallButton(ICON_LC_X)) showDiagnostics_ = false;
      ImGui::SetItemTooltip("Hide the results");
      for (int i = 0; i < static_cast<int>(diagnostics_.size()); ++i) {
        const Diagnostic& d = diagnostics_[static_cast<size_t>(i)];
        ImGui::PushID(i);
        ImGui::PushStyleColor(ImGuiCol_Text, d.error ? ui::kError : ui::kWarning);
        const std::string line = std::string(ICON_LC_TRIANGLE_ALERT "  ") + (d.error ? "Error: " : "Warning: ") + d.text;
        bool clicked=ImGui::Selectable(line.c_str());
        if (clicked && !stale && d.graph>=0 && d.graph<int(actor.logic.behaviors.size())) {
          boardOwner_=actor.name;
          graphIndex_=d.graph;
          wire_=selectedWire_=card_=-1;
          showLogicTab_=true;
          const auto& nodes=actor.logic.behaviors[d.graph].nodes;
          if (d.card>=0 && d.card<int(nodes.size())) {
            card_=d.card;
            panX_=48-nodes[card_].x*zoom_;
            panY_=48-nodes[card_].y*zoom_;
          }
        }
        if (clicked && d.component >= 0 && d.component < static_cast<int>(actor.components.size())) {
          node_ = Node::Component;
          selected_ = d.component;
          showViewportTab_ = true;
        }
        ImGui::PopStyleColor();
        if (d.component >= 0) ImGui::SetItemTooltip("Click to select the part on the Viewport tab.");
        ImGui::PopID();
      }
    }
    ImGui::EndChild();
  }

  ImGui::Separator();
  if (simulate_) ImGui::TextColored(ui::kGood, simulatePaused_ ? "Simulating (paused)" : "Simulating");
  else if (!compiled_) ImGui::TextUnformatted("Ready");
  else if (stale) ImGui::TextUnformatted("Ready  (edited since Compile)");
  else if (errors > 0) ImGui::TextColored(ui::kError, "Compile failed: %d error(s), %d warning(s)", errors, warnings);
  else if (warnings > 0) ImGui::TextColored(ui::kWarning, "Compiled with %d warning(s)", warnings);
  else ImGui::TextColored(ui::kGood, "Ready  (compiled, no problems)");
  if (compiled_ && !diagnostics_.empty() && !showDiagnostics_) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Show results")) showDiagnostics_ = true;
  }
  if (!status_.empty()) {
    ImGui::SameLine();
    ImGui::TextDisabled("  %s", status_.c_str());
  }
  char count[48];
  const int n = static_cast<int>(actor.components.size());
  SDL_snprintf(count, sizeof count, "%d component%s", n, n == 1 ? "" : "s");
  const float x = ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(count).x;
  ImGui::SameLine();
  if (x > ImGui::GetCursorPosX()) {
    ImGui::SameLine(x);
    ImGui::TextDisabled("%s", count);
  } else {
    ImGui::NewLine();
  }
}

void PlayerEditor::InputTab(App& app)
{
  ActorAsset& a = Current(app);
  std::vector<InputBinding>& binds = a.input.bindings;
  const std::vector<std::string> used = UsedActions(a);
  const auto conflicts = KeyConflicts(a.input);
  auto conflictOf = [&](const std::string& key) -> const std::vector<std::string>* {
    for (const auto& [k, acts] : conflicts)
      if (k == key) return &acts;
    return nullptr;
  };

  // A binding waiting for a key: the next key (or a mouse button on its button) sets it.
  int removeBinding = -1;
  ImGui::TextDisabled("Click a key to change it, then press the new key (Esc cancels).");
  if (ImGui::BeginTable("##input", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("Keys", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    ImGui::TableHeadersRow();
    for (const std::string& action : ActionNames(a)) {
      ImGui::PushID(action.c_str());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      const bool isUsed = std::find(used.begin(), used.end(), action) != used.end();
      const bool hasKey = std::any_of(binds.begin(), binds.end(), [&](const InputBinding& b) { return b.action == action && !b.key.empty(); });
      if (!isUsed) ImGui::TextDisabled("%s", action.c_str());
      else if (!hasKey) ImGui::TextColored(ui::kWarning, "%s", action.c_str());
      else ImGui::TextUnformatted(action.c_str());
      if (!isUsed) ImGui::SetItemTooltip("No component uses this action.");
      else if (!hasKey) ImGui::SetItemTooltip("Assign a key to use this in Play.");
      ImGui::TableNextColumn();
      for (int i = 0; i < static_cast<int>(binds.size()); ++i) {
        if (binds[i].action != action) continue;
        ImGui::PushID(i);
        const bool waiting = capturing_ == i;
        const std::vector<std::string>* clash = conflictOf(binds[i].key);
        if (clash) ImGui::PushStyleColor(ImGuiCol_Text, ui::kError);
        const std::string label = waiting ? std::string("Press a key...") : (binds[i].key.empty() ? std::string("(none)") : binds[i].key);
        const bool clicked = ImGui::Button(label.c_str());
        const bool over = ImGui::IsItemHovered();
        if (clash) ImGui::PopStyleColor();
        if (clash) {
          std::string others;
          for (const std::string& o : *clash)
            if (o != action) others += (others.empty() ? "" : ", ") + o;
          ImGui::SetItemTooltip("Also bound to %s", others.c_str());
        }
        if (!waiting) {
          if (clicked) capturing_ = i;
        } else if (app.input.pressed[SDL_SCANCODE_ESCAPE]) {
          capturing_ = -1;
        } else if (clicked) {  // a left click on the waiting button binds the left button
          binds[i].key = "Mouse Left";
          capturing_ = -1;
        } else if (over && (app.input.mousePressed[SDL_BUTTON_RIGHT] || app.input.mousePressed[SDL_BUTTON_MIDDLE])) {
          binds[i].key = app.input.mousePressed[SDL_BUTTON_RIGHT] ? "Mouse Right" : "Mouse Middle";
          capturing_ = -1;
        } else if (!over && (app.input.mousePressed[SDL_BUTTON_LEFT] || app.input.mousePressed[SDL_BUTTON_RIGHT])) {
          capturing_ = -1;  // clicked elsewhere
        } else {
          for (int sc = 1; sc < SDL_SCANCODE_COUNT; ++sc)
            if (app.input.pressed[sc]) {
              const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(sc));
              if (name && *name) binds[i].key = name;
              capturing_ = -1;
              break;
            }
        }
        ImGui::SameLine(0.0f, 2.0f);
        if (ImGui::SmallButton(ICON_LC_X)) removeBinding = i;
        ImGui::SetItemTooltip("Remove this key");
        ImGui::SameLine();
        ImGui::PopID();
      }
      if (ImGui::SmallButton(ICON_LC_PLUS)) {
        binds.push_back({action, ""});
        capturing_ = static_cast<int>(binds.size()) - 1;
      }
      ImGui::SetItemTooltip("Add a key for %s", action.c_str());
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (removeBinding >= 0) {
    binds.erase(binds.begin() + removeBinding);
    capturing_ = -1;
  }

  ImGui::Spacing();
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
  ImGui::InputTextWithHint("##newaction", "New action name", &newAction_);
  ImGui::SameLine();
  const std::vector<std::string> names = ActionNames(a);
  const bool valid = !newAction_.empty() && std::find(names.begin(), names.end(), newAction_) == names.end();
  ImGui::BeginDisabled(!valid);
  if (ImGui::Button(ICON_LC_PLUS "  Add action")) {
    binds.push_back({newAction_, ""});
    capturing_ = static_cast<int>(binds.size()) - 1;
    newAction_.clear();
  }
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("Choose this action in a component's settings.");
  if (!conflicts.empty()) ImGui::TextColored(ui::kError, ICON_LC_TRIANGLE_ALERT "  %zu key(s) bound to more than one action.", conflicts.size());
}

// In the view, while the window is open: the eye over the player start.
void PlayerEditor::Preview(App& app)
{
  const PlayerDims d = app.Dims();
  const glm::vec3 feet = app.scene.playerStart;
  const glm::vec3 eye = feet + glm::vec3(0, d.eyeHeight, 0);
  Im3d::BeginPoints();
  Im3d::Vertex(Im3d::Vec3(eye.x, eye.y, eye.z), Px(10.0f), Im3d::Color(0.45f, 1.0f, 0.45f, 1.0f));
  Im3d::End();
  glm::vec2 sp;
  if (app.WorldToPixels(eye, sp))
    ImGui::GetBackgroundDrawList()->AddText(ImVec2(sp.x + 8, sp.y - 8), IM_COL32(140, 255, 140, 220), "Eye");
}

void PlayerEditor::CommitIfSettled(App& app)
{
  if (ImGui::IsAnyItemActive() || (draggingCard_ && ImGui::IsMouseDown(0)) ||
      capturing_ >= 0 || renaming_ >= 0) return;
  // Runs every frame. Building the document costs milliseconds, so only do it
  // once something differs from the last state seen here.
  if (recorded_ && SameActor(recorded_->player, app.playerAsset) && SameActors(recorded_->actors, app.actorAssets)) return;
  if (history_.Commit(Snapshot(app))) app.undo.Record(this, "Actor edit", history_.UndoCount());
  recorded_ = Recorded{app.playerAsset, app.actorAssets};
}

void PlayerEditor::ApplyState(App& app, const json& state)
{
  ActorAsset player;
  state.at("player").get_to(player);
  std::vector<ActorAsset> actors;
  for (const json& j : state.at("actors")) actors.push_back(j.get<ActorAsset>());
  app.playerAsset = std::move(player);
  app.actorAssets = std::move(actors);
  card_=selectedWire_=wire_=dragAxis_=-1;
  draggingCard_=false;
  if (current_ >= static_cast<int>(app.actorAssets.size())) SelectActor(-1);
  capturing_ = renaming_ = -1;
}

bool PlayerEditor::Undo(App& app)
{
  if (!history_.CanUndo()) return false;
  ApplyState(app, history_.Undo());
  return true;
}

bool PlayerEditor::Redo(App& app)
{
  if (!history_.CanRedo()) return false;
  ApplyState(app, history_.Redo());
  return true;
}

// ---------------------------------------------------------------------------
// Saving
// ---------------------------------------------------------------------------
bool PlayerEditor::Editing(App&)
{
  const PlayerEditor* canvas = drafts_->canvas.get();
  return draggingCard_ || dragAxis_ >= 0 || (canvas && canvas->draggingCard_);
}

void PlayerEditor::Documents(App& app, std::vector<Document>& out)
{
  // Saving an event or a fragment updates the actors that use it.
  drafts_->event.List(out, [this, &app] { return SaveEvent(app); });
  drafts_->fragment.List(out, [this, &app] { return SaveFragment(app); });
  if (started_) ActorDocuments(app, out);
}

// The actors whose files are not as they are here. -1 is the player.
void PlayerEditor::ActorDocuments(App& app, std::vector<Document>& out)
{
  for (int i = -1; i < static_cast<int>(app.actorAssets.size()); ++i) {
    const ActorAsset& asset = i < 0 ? app.playerAsset : app.actorAssets[static_cast<size_t>(i)];
    const std::string file = i < 0 ? app.options.playerPath : app.ActorPath(asset.name);
    const auto saved = saved_.find(file);
    const SaveNeed need = saved == saved_.end() ? SaveNeed::Unsaved : NeedOfSave(&saved->second.asset, saved->second.hasFile, asset);
    if (need == SaveNeed::None) continue;
    out.emplace_back(i < 0 ? "player" : "actor", i < 0 ? asset.name : "Actor " + asset.name, std::vector{file}, need == SaveNeed::Unsaved,
                     [this, &app, i] { return SaveAsset(app, i); }, [&asset] { return [copy = asset] { return json(copy).dump(); }; });
  }
}

std::string PlayerEditor::SaveAsset(App& app, int index)
{
  const bool player = index < 0;
  const ActorAsset& asset = player ? app.playerAsset : app.actorAssets[static_cast<size_t>(index)];
  const std::string file = player ? app.options.playerPath : app.ActorPath(asset.name);
  if (player && !app.playerLoadFailure.empty()) return app.playerLoadFailure;  // it says what to do
  std::error_code ec;
  if (!player && !app.actorPaths.contains(asset.name) && (std::filesystem::exists(file, ec) || ec))
    return "Another file is in its place, " + file;
  std::string error;
  if (!SaveActor(file, asset, &error)) return error.empty() ? "Cannot write " + file : error;
  if (player) {
    app.playerAssetLoaded = true;
    // Movement and camera of a person stand in her own file. Her player is made from it.
    const auto name = std::filesystem::path(file).filename().string();
    const std::string end = ".actor.json";
    if (name.size() > end.size() && !KeepPersonSettings(name.substr(0, name.size() - end.size()), asset, error) && !error.empty()) return error;
  }
  else app.actorPaths[asset.name] = file;
  saved_[file] = {asset};
  return {};
}

std::optional<std::function<void()>> PlayerEditor::Recover(App& app, const RecoveryCopy& copy)
{
  if (auto event = drafts_->event.Recover(copy, Events().directory, Events().entries)) return event;
  if (auto fragment = drafts_->fragment.Recover(copy, Fragments().dir, Fragments().assets)) return fragment;
  const bool player = copy.kind == "player";
  if (!player && copy.kind != "actor") return std::nullopt;
  const auto asset = copy.Data().get<ActorAsset>();
  const std::string file = player ? app.options.playerPath : app.ActorPath(asset.name);
  if (!copy.Of(file)) return std::nullopt;
  const auto saved = saved_.find(file);
  if (saved != saved_.end() && SameActor(saved->second.asset, asset)) return std::function<void()>{};
  return [this, &app, asset, player] {
    auto& actors = app.actorAssets;
    const auto at = std::find_if(actors.begin(), actors.end(), [&](const ActorAsset& a) { return a.name == asset.name; });
    if (player) app.playerAsset = asset;
    else if (at != actors.end()) *at = asset;
    else actors.push_back(asset);  // it was never saved
    SelectActor(current_);
  };
}

}  // namespace cave
