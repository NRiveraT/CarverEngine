#include "MovePanel.h"

#include <engine/App.h>
#include <game/Person.h>
#include <game/Player.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/Inspector.h>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace cave {
namespace {

// One value: name, slider with its unit, arrow back. Ctrl+click types a number, also beyond the slider.
bool Row(const char* name, float& v, float usual, float least, float most, const char* format, const char* tip)
{
  ImGui::PushID(name);
  ui::Label(name);
  bool changed = ImGui::SliderFloat((std::string("##") + name).c_str(), &v, least, most, format);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", tip);
  if (!std::isfinite(v)) v = usual;
  changed |= inspect::Reset(v, usual);
  ImGui::PopID();
  return changed;
}
bool Row(const char* name, int& v, int usual, int least, int most, const char* tip)
{
  ImGui::PushID(name);
  ui::Label(name);
  bool changed = ImGui::SliderInt((std::string("##") + name).c_str(), &v, least, most, "%d", ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", tip);
  changed |= inspect::Reset(v, usual);
  ImGui::PopID();
  return changed;
}
bool Row(const char* name, bool& v, bool usual, const char* tip)
{
  ImGui::PushID(name);
  ui::Label(name);
  bool changed = ImGui::Checkbox((std::string("##") + name).c_str(), &v);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", tip);
  changed |= inspect::Reset(v, usual);
  ImGui::PopID();
  return changed;
}
constexpr const char *kSpeed = "%.1f m/s", *kMetres = "%.2f m", *kSeconds = "%.2f s", *kDegrees = "%.0f°", *kPart = "%.2f";

}  // namespace

bool MovementRows(CharacterMovement& m, const CharacterMovement& u)
{
  const ui::ResetColumn arrows;
  bool c = false;
  c |= Row("Walk", m.walk.speed, u.walk.speed, .2f, 8, kSpeed, "How fast the person goes when only W is held. People walk with 1.4 m/s.");
  c |= Row("Run", m.sprint.speed, u.sprint.speed, .5f, 12, kSpeed, "With Shift, or the stick pushed all the way. An easy run is 3.5 m/s.");
  c |= Row("Sprint", m.dash.speed, u.dash.speed, .5f, 15, kSpeed, "With Left Alt, or the left stick pressed down. As fast as the person can.");
  c |= Row("Crouched", m.crouch.speed, u.crouch.speed, .1f, 5, kSpeed, "With Ctrl or C.");
  c |= Row("Speeding up", m.walk.acceleration, u.walk.acceleration, 0, 60, "%.1f m/s²", "Small: heavy, the person needs time to get going. Large: at once. 0: full speed in the same moment.");
  c |= Row("Braking", m.walk.braking, u.walk.braking, 0, 60, "%.1f m/s²", "Small: the person slides on for a while. Large: the person stands when you let go. 0: stands at once.");
  c |= Row("Turning", m.walk.turnSpeedDeg, u.walk.turnSpeedDeg, 0, 1440, "%.0f°/s", "How quickly the body turns round. 360 needs a second for a full turn. 0: at once.");
  {
    ImGui::PushID("Body looks");
    ui::Label("Body looks");
    static const char* names[] = {"where it walks", "where you look", "where you look while aiming"};
    int pick = int(m.walk.facing);
    if (ImGui::Combo("##Body looks", &pick, names, 3)) { m.walk.facing = Facing(pick); c = true; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
      ImGui::SetTooltip("Where it walks: the person turns into every direction, as in adventure games.\nWhere you look: the person keeps the front to the view and walks sideways and backwards, as in shooters.");
    c |= inspect::Reset(m.walk.facing, u.walk.facing);
    ImGui::PopID();
  }
  c |= Row("Jump height", m.jump.height, u.jump.height, 0, 5, kMetres, "How high the feet get with the key held.");
  c |= Row("Gravity", m.fall.gravity, u.fall.gravity, 1, 40, "%.1f m/s²", "Earth has 9.8. More makes jumps short and snappy, less makes them float. The height stays the same.");
  if (!ImGui::CollapsingHeader("All other movement settings")) return c;
  ImGui::SeparatorText("Jump and fall");
  c |= Row("Can jump", m.jump.enabled, u.jump.enabled, "Off: the key does nothing.");
  c |= Row("Short tap", m.jump.tapShare, u.jump.tapShare, .1f, 1, kPart, "How much of the height a short tap reaches. 1: every jump is the same.");
  c |= Row("Jumps in the air", m.jump.airJumps, u.jump.airJumps, 0, 5, "1 gives a second jump before the ground is reached again.");
  c |= Row("Height in the air", m.jump.airJumpHeight, u.jump.airJumpHeight, 0, 5, kMetres, "How high a jump in the air goes from where it starts.");
  c |= Row("Too early", m.jump.earlySeconds, u.jump.earlySeconds, 0, .5f, kSeconds, "A key pressed this long before the person lands still counts.");
  c |= Row("Too late", m.jump.lateSeconds, u.jump.lateSeconds, 0, .5f, kSeconds, "A key pressed this long after the person ran over an edge still counts.");
  c |= Row("Steering in the air", m.walk.airControl, u.walk.airControl, 0, 1, kPart, "0: a jump goes where it was started. 1: as on the ground.");
  c |= Row("Falling faster", m.fall.fallFactor, u.fall.fallFactor, .3f, 4, "%.2f x", "Gravity on the way down, times this. Above 1 a jump feels firm.");
  c |= Row("Fastest fall", m.fall.maxSpeed, u.fall.maxSpeed, 0, 100, kSpeed, "The person falls no faster than this. 0: no limit.");
  c |= Row("Hard landing from", m.fall.hardLandHeight, u.fall.hardLandHeight, 0, 15, kMetres, "A fall from here shakes the camera and stops the person for a moment. 0: never.");
  c |= Row("Stopped for", m.fall.hardLandSeconds, u.fall.hardLandSeconds, 0, 3, kSeconds, "How long the person needs after a hard landing.");
  ImGui::SeparatorText("Ground");
  c |= Row("Highest step", m.capsule.stepHeight, u.capsule.stepHeight, 0, 1, kMetres, "The person walks up anything lower without a jump. Stairs have 0.18 m.");
  c |= Row("Steepest slope", m.capsule.maxSlopeDeg, u.capsule.maxSlopeDeg, 5, 85, kDegrees, "The person walks up to this angle. On steeper ground the person slides.");
  c |= Row("Sliding", m.capsule.slide, u.capsule.slide, 0, 1, kPart, "On too steep ground. 0: the person holds on but gets no higher. 1: down as on ice.");
  c |= Row("Backwards", m.walk.backShare, u.walk.backShare, .1f, 1, kPart, "Backwards the person has this part of the speed. Sideways half of the loss.");
  c |= Row("Can run", m.sprint.enabled, u.sprint.enabled, "Off: Shift does nothing.");
  c |= Row("Can sprint", m.dash.enabled, u.dash.enabled, "Off: Left Alt does nothing.");
  c |= Row("Wider view", m.sprint.fovKickDeg, u.sprint.fovKickDeg, 0, 30, kDegrees, "The field of view grows by this at top speed, so that it feels faster. 0: never.");
  ImGui::SeparatorText("Crouching");
  c |= Row("Can crouch", m.crouch.enabled, u.crouch.enabled, "Off: the key does nothing.");
  c |= Row("One press", m.crouch.toggle, u.crouch.toggle, "On: press once to go down, again to stand up. Off: hold the key.");
  c |= Row("Crouched height", m.crouch.height, u.crouch.height, .6f, 1.8f, kMetres, "The person fits below anything higher. The person stands up only where there is room.");
  c |= Row("Eyes when crouched", m.crouch.eyeHeight, u.crouch.eyeHeight, .3f, 1.7f, kMetres, "Height of the view above the feet.");
  c |= Row("Going down takes", m.crouch.blendSeconds, u.crouch.blendSeconds, .02f, 1, kSeconds, "Time between standing and crouching.");
  ImGui::SeparatorText("Water");
  c |= Row("Can swim", m.water.swims, u.water.swims, "Off: the person walks on along the ground, below the water too.");
  c |= Row("Swimming", m.water.speed, u.water.speed, .2f, 6, kSpeed, "How fast the person swims. An easy stroke is 1.2 m/s.");
  c |= Row("Swimming fast", m.water.fast, u.water.fast, .2f, 10, kSpeed, "With the key for running. The fastest people reach 2 m/s.");
  c |= Row("Up and down", m.water.upDown, u.water.upDown, .1f, 6, kSpeed, "With the key for jumping upwards, with the key for crouching downwards.");
  c |= Row("Swims from", m.water.from, u.water.from, .3f, 1, kPart, "Part of the person's height that has to be under water. 0.72 is the chest. In shallower water the person wades.");
  c |= Row("Wading", m.water.wade, u.water.wade, .1f, 1, kPart, "Part of the walking speed that is left where the water is almost deep enough to swim. 1: water does not slow the legs.");
  c |= Row("Comes up by itself", m.water.rise, u.water.rise, -2, 3, kSpeed, "Without a key. 0: stays where it is. Below 0: sinks.");
  c |= Row("Water resistance", m.water.drag, u.water.drag, .3f, 10, "%.1f", "Small: glides on for a long time. Large: starts and stops at once.");
  c |= Row("Eyes above water", m.water.eyesOut, u.water.eyesOut, -.2f, .6f, kMetres, "How high the person floats.");
  c |= Row("Climbs out up to", m.water.climb, u.water.climb, 0, 1.5f, kMetres, "The highest edge above the water the person gets out onto. Swim against it.");
  ImGui::SeparatorText("Body");
  bool measured = m.capsule.height <= 0;
  ui::Label("Height from the body");
  if (ImGui::Checkbox("##Height from the body", &measured)) { m.capsule.height = measured ? 0 : 1.8f; c = true; }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("On: as tall as the person looks. Off: type a height.");
  if (!measured) c |= Row("Height", m.capsule.height, u.capsule.height > 0 ? u.capsule.height : 1.8f, .5f, 3, kMetres, "Lower openings stop the person.");
  c |= Row("Half width", m.capsule.radius, u.capsule.radius, .1f, 1, kMetres, "How near the person gets to walls, and how narrow a gap the person fits through.");
  c |= Row("Weight", m.capsule.massKg, u.capsule.massKg, 1, 500, "%.0f kg", "Presses on loose things the person stands on.");
  c |= Row("Pushing", m.capsule.pushForce, u.capsule.pushForce, 0, 3000, "%.0f N", "How hard the person pushes loose things out of the way. 100 moves a chair, 1000 a cupboard.");
  ImGui::SeparatorText("Breath");
  c |= Row("Gets tired", m.stamina.enabled, u.stamina.enabled, "On: the fastest way to go uses up breath, a bar shows it.");
  if (m.stamina.enabled) {
    c |= Row("Breath", m.stamina.max, u.stamina.max, 1, 500, "%.0f", "The whole bar.");
    c |= Row("Used per second", m.stamina.drainPerSecond, u.stamina.drainPerSecond, 0, 200, "%.0f", "While the person runs at top speed.");
    c |= Row("Back per second", m.stamina.regenPerSecond, u.stamina.regenPerSecond, 0, 200, "%.0f", "While the person does not.");
    c |= Row("Waits before", m.stamina.regenDelay, u.stamina.regenDelay, 0, 10, kSeconds, "Until the breath begins to come back.");
    c |= Row("Needed again", m.stamina.minToSprint, u.stamina.minToSprint, 0, 500, "%.0f", "After it ran out the person runs again from this much.");
  }
  ImGui::SeparatorText("Health");
  c |= Row("Health", m.health.max, u.health.max, 1, 1000, "%.0f", "How much the person has. When it is gone the person comes back at the last checkpoint.");
  c |= Row("Heals per second", m.health.regenPerSecond, u.health.regenPerSecond, 0, 100, "%.1f", "0: lost health stays lost.");
  c |= Row("Heals after", m.health.regenDelay, u.health.regenDelay, 0, 30, "%.1f s", "Time without being hurt until it begins to come back.");
  c |= Row("Show health", m.health.showBar, u.health.showBar, "On: a bar below while the person is hurt.");
  return c;
}

bool LifeRows(LifeSettings& l, const LifeSettings& u)
{
  const ui::ResetColumn arrows;
  bool c = false;
  c |= Row("Looks at the player", l.look, u.look, "On: head and eyes turn to the player who comes near. The player's own head follows the view.");
  c |= Row("Notices from", l.lookDistance, u.lookDistance, 0, 30, "%.1f m", "How near the player has to be.");
  c |= Row("Head turns to", l.lookHead, u.lookHead, 0, 90, kDegrees, "To each side. The eyes go a little further, the chest follows a little.");
  c |= Row("Head turns with", l.lookSpeed, u.lookSpeed, .2f, 4, "%.1f x", "1: calm, as people do. 3: nervous.");
  c |= Row("Feet on the ground", l.feet, u.feet, "On: each foot stands on the step or slope below it. Off: the moves as they were recorded.");
  c |= Row("Feet reach", l.feetReach, u.feetReach, 0, .8f, kMetres, "How far a foot goes up or down to find the ground.");
  c |= Row("Breathing", l.breathing, u.breathing, 0, 3, "%.1f x", "How much chest and shoulders rise. After running it gets quicker and deeper by itself.");
  c |= Row("Shifts weight", l.shift, u.shift, 0, 3, "%.1f x", "How much the hips go from leg to leg while the person stands.");
  c |= Row("Blinks", l.blink, u.blink, "Needs eyelids with bones, or a face with a shape for closed eyes.");
  if (l.blink) c |= Row("Blinks every", l.blinkSeconds, u.blinkSeconds, .5f, 15, "%.1f s", "About. It is never quite regular.");
  return c;
}

bool CameraRows(PlayerCamera& p, const PlayerCamera& u)
{
  const ui::ResetColumn arrows;
  bool c = false;
  c |= Row("Starts in the eyes", p.firstPerson, u.firstPerson, "On: the game begins with the view from the eyes. V changes it while you play.");
  c |= Row("Distance", p.armLength, u.armLength, .5f, 12, kMetres, "How far the camera is behind the person.");
  c |= Row("To the side", p.armSide, u.armSide, -2, 2, kMetres, "Over the right shoulder, below 0 over the left. X changes the shoulder while you play.");
  c |= Row("Higher", p.armUp, u.armUp, -1.5f, 3, kMetres, "Above the eyes.");
  c |= Row("Field of view", p.fovDeg, u.fovDeg, 20, 120, kDegrees, "Small: like a long lens, the person is large. Large: much is seen, speed feels faster.");
  c |= Row("Seen from the eyes", p.eyeFovDeg, u.eyeFovDeg, 40, 120, kDegrees, "Field of view in the view from the eyes.");
  c |= Row("Mouse", p.mouseSensitivity, u.mouseSensitivity, .01f, .6f, "%.2f°", "Degrees per point the mouse moves.");
  c |= Row("Stick", p.stickSpeedDeg, u.stickSpeedDeg, 20, 500, "%.0f°/s", "Turning with the right stick pushed all the way.");
  if (!ImGui::CollapsingHeader("All other camera settings")) return c;
  ImGui::SeparatorText("Aiming, right mouse button");
  c |= Row("Can aim", p.aim, u.aim, "Off: the button does nothing.");
  c |= Row("Distance aiming", p.aimArm, u.aimArm, .3f, 8, kMetres, "The camera comes this near.");
  c |= Row("Side aiming", p.aimSide, u.aimSide, -2, 2, kMetres, "Moves the person out of the way of the point in the middle.");
  c |= Row("View aiming", p.aimFovDeg, u.aimFovDeg, 10, 100, kDegrees, "Smaller brings the target nearer.");
  c |= Row("Aiming takes", p.aimSeconds, u.aimSeconds, 0, 1, kSeconds, "Time until the camera is there.");
  c |= Row("Mouse aiming", p.aimSpeedShare, u.aimSpeedShare, .05f, 1.5f, "%.2f x", "The mouse turns slower while aiming.");
  ImGui::SeparatorText("How it follows");
  c |= Row("Follows after", p.placeSeconds, u.placeSeconds, 0, .6f, kSeconds, "0: fixed to the person. More: it comes behind softly.");
  c |= Row("Turns after", p.turnSeconds, u.turnSeconds, 0, .4f, kSeconds, "0: with the mouse at once. More: soft, but slower to aim.");
  c |= Row("Away from walls", p.wallGap, u.wallGap, .05f, .6f, kMetres, "The camera comes nearer before a wall gets this close.");
  c |= Row("Furthest up", p.lookUpDeg, u.lookUpDeg, 10, 89, kDegrees, "How far you can look up.");
  c |= Row("Furthest down", p.lookDownDeg, u.lookDownDeg, 10, 89, kDegrees, "How far you can look down.");
  c |= Row("Up is down", p.invertY, u.invertY, "Mouse and stick upwards look down.");
  c |= Row("Left is right", p.invertX, u.invertX, "Mouse and stick to the left look right.");
  ImGui::SeparatorText("Feeling");
  c |= Row("Shake", p.shake, u.shake, 0, 2, kPart, "On a hard landing. 0: none.");
  c |= Row("Head goes along", p.bob, u.bob, 0, 1, kPart, "In the view from the eyes the picture rises and sinks with the steps. 0 is calmest.");
  bool measured = p.eyeHeight <= 0;
  ui::Label("Eyes from the body");
  if (ImGui::Checkbox("##Eyes from the body", &measured)) { p.eyeHeight = measured ? 0 : 1.65f; c = true; }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("On: where the eyes are. Off: type a height.");
  if (!measured) c |= Row("Eye height", p.eyeHeight, u.eyeHeight > 0 ? u.eyeHeight : 1.65f, .3f, 2.5f, kMetres, "Above the feet.");
  return c;
}

bool SetPicker::Rows(CharacterMovement& movement, PlayerCamera& camera)
{
  bool changed = false;
  ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Save as set...").x - 3 * ImGui::GetStyle().FramePadding.x - ImGui::GetStyle().ItemSpacing.x));
  if (ImGui::BeginCombo("##Ready sets", "Ready sets")) {
    for (const auto& set : MoveSets()) {
      if (ImGui::Selectable(set.name.c_str())) {
        TakeMovement(movement, set.movement, false);
        TakeCamera(camera, set.camera, false);
        message = set.name + ": " + set.about;
        changed = true;
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", set.about.c_str());
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  const bool begins = ImGui::Button("Save as set...");
  if (begins) { naming = !naming; message.clear(); }
  if (naming) {
    ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 90));
    if (begins) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputTextWithHint("##Name of the set", "Name of the set", &name, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Save set") || enter) {
      std::string error;
      if (SaveMoveSet(name, movement, camera, error)) { message = "Saved. " + name + " is in the list for every person."; naming = false; }
      else message = error;
    }
  }
  if (!message.empty()) ImGui::TextWrapped("%s", message.c_str());
  return changed;
}

void TuneCard::Hints(App& app)
{
  const auto& view = app.viewRect;
  if (!ui::BeginCard("##playkeys", ImVec2(view.x + 16, view.y + view.w - 16), ImVec2(0, 1), ImGuiWindowFlags_NoInputs)) { ui::EndCard(); return; }
  // Every action of this person with the keys it has now, so own keys and own actions are in the list too.
  const auto& asset = app.ThePlayer().RuntimePlayer().asset;
  const auto* m = Find<CharacterMovement>(asset);
  const auto* c = Find<PlayerCamera>(asset);
  std::vector<std::pair<std::string, std::string>> rows;  // action, keys
  const auto add = [&](const std::string& action) -> std::string* {
    for (auto& row : rows) if (row.first == action) return &row.second;
    rows.push_back({action, ""});
    return &rows.back().second;
  };
  const std::map<std::string, std::string> say = m && c ? std::map<std::string, std::string>{
    {m->sprint.action.name, "run"}, {m->dash.action.name, "sprint"}, {m->jump.action.name, "jump, up in water"}, {m->crouch.action.name, "crouch, down in water"},
    {c->aimAction.name, "aim"}, {c->viewAction.name, "from the eyes or behind"}, {c->shoulderAction.name, "other shoulder"},
    {"Interact", "use"}, {"ToggleLight", "lamp"}} : std::map<std::string, std::string>{};
  for (const auto& [action, text] : say) if (action != "Interact" && action != "ToggleLight") add(action);
  for (const auto& b : asset.input.bindings) {
    if (b.action.empty() || b.key.starts_with("Pad ") || !m || b.action == m->walk.forward.name || b.action == m->walk.back.name || b.action == m->walk.left.name ||
        b.action == m->walk.right.name) continue;
    auto* keys = add(b.action);
    *keys += (keys->empty() ? "" : " or ") + b.key;
  }
  if (ImGui::BeginTable("##keys", 2, ImGuiTableFlags_SizingFixedFit)) {
    const auto line = [](const std::string& key, const std::string& what) {
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(key.c_str());
      ImGui::TableNextColumn();
      ImGui::TextColored(ui::kTextDim, "%s", what.c_str());
    };
    line("W A S D", "walk");
    for (const auto& [action, keys] : rows) if (!keys.empty()) {
      const auto known = say.find(action);
      std::string text = known != say.end() ? known->second : action;
      if (known == say.end()) text[0] = char(std::tolower((unsigned char)text[0]));
      line(keys, text);
    }
    line("F2", "tune all settings");
    line("Esc", "stop");
    ImGui::EndTable();
  }
  ui::EndCard();
}

bool TuneCard::Draw(App& app, float dt)
{
  if (app.CurrentMode() != Mode::Play) {
    if (playing_ && !message_.empty()) message_.clear();
    playing_ = open_ = false;
    shown_ = 0;
    tried_.reset();
    return false;
  }
  auto& player = app.ThePlayer();
  auto& state = player.RuntimePlayer();
  auto* movement = Find<CharacterMovement>(state.asset);
  auto* camera = Find<PlayerCamera>(state.asset);
  std::string model;
  for (const auto& part : state.asset.components) if (const auto* mesh = std::get_if<MeshPart>(&part); mesh && PersonWith(mesh->modelId)) model = mesh->modelId;
  auto person = PersonWith(model);
  if (!playing_ && person) life_ = person->life;
  if (!playing_) { playing_ = true; std::fill(std::begin(speeds_), std::end(speeds_), 0.0f); message_.clear(); }
  shown_ += dt;
  for (next_ += dt; next_ >= 1.0f / 30; next_ -= 1.0f / 30) { speeds_[at_] = player.Speed(); at_ = (at_ + 1) % int(std::size(speeds_)); }
  if (app.options.hideUi || !movement || !camera) return false;
  const auto& kept = app.playerAsset;
  const auto* wasMovement = Find<CharacterMovement>(kept);
  const auto* wasCamera = Find<PlayerCamera>(kept);
  const auto differs = [&] { return json(*movement) != json(*wasMovement) || json(*camera) != json(*wasCamera); };
  // F5 and coming back begin with the values of the file again.
  if (tried_ && wasMovement && wasCamera && !differs()) {
    TakeMovement(*movement, tried_->first, true);
    TakeCamera(*camera, tried_->second, true);
  }
  if (app.input.Pressed(SDL_SCANCODE_F2)) { open_ = !open_; app.FreePlayMouse(open_); }
  else if (open_ && !app.playMouseFree) open_ = false;  // Esc
  if (camera->armLength > 0 && (open_ || shown_ < 12)) Hints(app);
  if (!open_) return false;

  if (!wasMovement || !wasCamera) return false;
  const bool changed = differs() || (person && person->life != life_);
  const auto& view = app.viewRect;
  bool keep = false;
  ImGui::SetNextWindowSizeConstraints(ImVec2(400, 0), ImVec2(400, view.w - 32));
  if (ui::BeginCard("##tune", ImVec2(view.x + view.z - 16, view.y + 16), ImVec2(1, 0), ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus)) {
    ImGui::Text("Tune %s", kept.name.c_str());
    ImGui::SameLine();
    ImGui::TextColored(ui::kTextDim, "right mouse button turns the view");
    char text[48];
    std::snprintf(text, sizeof text, "%.1f m/s", player.Speed());
    const float top = std::max({movement->dash.enabled ? movement->dash.speed : 0.f, movement->sprint.speed, movement->walk.speed, 1.f}) * 1.15f;
    ImGui::PlotLines("##speed", speeds_, int(std::size(speeds_)), at_, text, 0, top, ImVec2(-1, 64));
    ImGui::BeginDisabled(!changed);
    if (ImGui::Button("Keep")) {
      auto& asset = app.playerAsset;
      TakeMovement(*Find<CharacterMovement>(asset), *movement, true);
      TakeCamera(*Find<PlayerCamera>(asset), *camera, true);
      if (person) life_ = person->life;
      message_.clear();
      keep = true;
    }
    ImGui::SetItemTooltip("Writes these values to %s.", kept.name.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Back")) {
      TakeMovement(*movement, *wasMovement, true);
      TakeCamera(*camera, *wasCamera, true);
      if (person) { auto old = *person; old.life = life_; TryPerson(model, old); }
      sets_.message.clear();
      message_ = "As it was.";
    }
    ImGui::SetItemTooltip("Takes back everything that was not kept.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextColored(ui::kTextDim, "%s", changed ? "tried, not kept yet" : message_.empty() ? "nothing changed" : message_.c_str());
    sets_.Rows(*movement, *camera);
    if (ImGui::BeginTabBar("##what")) {
      if (ImGui::BeginTabItem("Movement")) { tab_ = 0; ImGui::EndTabItem(); }
      if (ImGui::BeginTabItem("Camera")) { tab_ = 1; ImGui::EndTabItem(); }
      if (person && ImGui::BeginTabItem("Life")) { tab_ = 2; ImGui::EndTabItem(); }
      ImGui::EndTabBar();
    }
    if (ImGui::BeginChild("##rows", ImVec2(0, std::max(160.0f, view.w - 330)), ImGuiChildFlags_None, ImGuiWindowFlags_NoNavInputs)) {
      if (tab_ == 2 && person) {
        auto tried = *person;
        if (LifeRows(tried.life, life_)) TryPerson(model, tried);
      } else if (tab_ == 1) CameraRows(*camera, *wasCamera);
      else MovementRows(*movement, *wasMovement);
    }
    ImGui::EndChild();
  }
  ui::EndCard();
  if (differs()) tried_.emplace(*movement, *camera);
  else tried_.reset();
  return keep;
}

}  // namespace cave
