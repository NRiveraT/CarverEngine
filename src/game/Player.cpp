#include "Player.h"

#include <engine/App.h>
#include <engine/scene/Model.h>
#include <engine/scene/Scene.h>
#include <engine/scene/Skeleton.h>
#include <game/ActorAsset.h>

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace cave {

namespace {

// A key name from the input map: an SDL scancode name, or "Mouse Left/Right/Middle".
int MouseButton(const std::string& key)
{
  if (key == "Mouse Left") return SDL_BUTTON_LEFT;
  if (key == "Mouse Right") return SDL_BUTTON_RIGHT;
  if (key == "Mouse Middle") return SDL_BUTTON_MIDDLE;
  return 0;
}

// "Pad a": a button of the gamepad by its SDL name, "Pad lefttrigger" counts as one.
int PadButton(const std::string& key) { return key.starts_with("Pad ") ? Gamepad::Button(key.substr(4)) : -1; }

// The gamepad works without any setup: these buttons count until an action has one of its own.
const char* DefaultPad(const std::string& action)
{
  static constexpr const char* table[][2] = {
      {"Jump", "Pad a"}, {"Crouch", "Pad b"}, {"Interact", "Pad x"}, {"Sprint", "Pad leftshoulder"}, {"Dash", "Pad leftstick"},
      {"Aim", "Pad lefttrigger"}, {"Attack", "Pad righttrigger"}, {"View", "Pad back"}, {"Shoulder", "Pad rightstick"},
      {"ToggleLight", "Pad dpup"}};
  for (const auto& row : table) if (action == row[0]) return row[1];
  return "";
}

template <class F>
bool PadAny(const InputMap& map, const std::string& action, F&& f)
{
  bool own = false, hit = false;
  for (const InputBinding& b : map.bindings) if (b.action == action) if (const int i = PadButton(b.key); i >= 0) {own = true; hit |= f(i);}
  if (!own) if (const int i = PadButton(DefaultPad(action)); i >= 0) hit = f(i);
  return hit;
}

bool KeyDown(const App& app, const std::string& key)
{
  // While the mouse is free it belongs to the card on screen.
  if (app.playMouseFree && (MouseButton(key) || ImGui::GetIO().WantTextInput)) return false;
  if (const int b = MouseButton(key)) return app.input.mouseHeld[size_t(b)];
  const SDL_Scancode sc = SDL_GetScancodeFromName(key.c_str());
  return sc != SDL_SCANCODE_UNKNOWN && app.input.KeyDown(sc);
}

bool KeyPressed(const App& app, const std::string& key)
{
  if (app.playMouseFree && (MouseButton(key) || ImGui::GetIO().WantTextInput)) return false;
  if (const int b = MouseButton(key)) return app.input.mousePressed[b];
  const SDL_Scancode sc = SDL_GetScancodeFromName(key.c_str());
  return sc != SDL_SCANCODE_UNKNOWN && app.input.Pressed(sc);
}

}  // namespace

bool ActionDown(const App& app, const InputMap& map, const std::string& action)
{
  for (const InputBinding& b : map.bindings)
    if (b.action == action && KeyDown(app, b.key)) return true;
  return PadAny(map, action, [&](int i) { return app.input.pad.Down(i); });
}

bool ActionPressed(const App& app, const InputMap& map, const std::string& action)
{
  for (const InputBinding& b : map.bindings)
    if (b.action == action && KeyPressed(app, b.key)) return true;
  return PadAny(map, action, [&](int i) { return app.input.pad.Pressed(i); });
}

bool CanSprint(const StaminaSection& s, const StaminaState& st)
{
  if (!s.enabled) return true;
  return !st.exhausted && st.value > 0.0f;
}

void StepStamina(const StaminaSection& s, StaminaState& st, bool sprinting, float dt)
{
  if (!s.enabled) return;
  st.value = std::min(st.value, s.max);
  if (sprinting) {
    st.value = std::max(0.0f, st.value - s.drainPerSecond * dt);
    st.sinceSprint = 0.0f;
    if (st.value <= 0.0f) st.exhausted = true;
  } else {
    st.sinceSprint += dt;
    if (st.sinceSprint >= s.regenDelay) st.value = std::min(s.max, st.value + s.regenPerSecond * dt);
  }
  if (st.exhausted && st.value >= std::min(s.minToSprint, s.max)) st.exhausted = false;
}

Light CameraLight(const PlayerLight& component, glm::vec3 eye, float yaw, float pitch)
{
  Transform root;
  root.position = eye;
  root.rotationDeg = {pitch,yaw,0};
  return AttachedLight(component,root);
}

Transform Player::AttachmentRoot(const App& app) const
{
  const auto pose = logic_.State().Pose();
  const auto basis = RotationMatrix({app.camera.pitchDeg,app.camera.yawDeg,0});
  Transform root;
  root.scale = pose.scale;
  root.position = app.camera.position + basis*pose.position;
  root.rotationDeg = RotationDegFromMatrix(basis*RotationMatrix(pose.rotationDeg));
  return root;
}

void Player::AddLights(const App& app, std::vector<Light>& lights) const
{
  if (logic_.State().visible) AppendActorLights(logic_.Running() ? logic_.State().asset : app.playerAsset,AttachmentRoot(app),&logic_.Lights(),lights,&bodyRoot_);
}

void Player::Reset(const PlaySpot& start, bool dark)
{
  const glm::vec3 feet = start.feet;
  orders_ = {};
  checkpoint_ = start;
  leaving_ = Leaving::No;
  black_ = dark ? 1.0f : 0.0f;
  health_ = sinceHurt_ = 1e30f;
  hurt_ = 0.0f;
  respawns_ = 0;
  respawned_ = false;
  velocity_ = {};
  accumulator_ = 0.0f;
  actualSpeed_=0;
  logic_.End();  // the next Update begins it from the authored state
  prevFeet_ = feet;
  jumpEarly_ = -1.0f;
  sinceGround_ = 0.0f;
  sinceJump_ = 1e3f;
  jumped_ = bodyHidden_ = placed_ = false;
  body_ = {};
  water_ = {};
  climb_ = {};
  prone_ = lean_ = 0.0f;
  arm_ = 0.0f;
  crouchToggled_ = crouched_ = sprinting_ = false;
  crouchBlend_ = sprintBlend_ = 0.0f;
  stamina_ = {};
  dashToggled_ = turning_ = aiming_ = looks_ = false;
  airJumps_ = 0;
  top_ = feet.y;
  drop_ = stunned_ = shake_ = aimBlend_ = bobWay_ = side_ = 0;
  shakeTime_ = 1e3f;
  shoulder_ = 1;
  focus_ = feet;
}

void Player::Look(App& app, float& yaw, float& pitch, float dt)
{
  const auto* cam = Find<PlayerCamera>(logic_.Running() ? logic_.State().asset : app.playerAsset);
  const PlayerCamera usual;
  const PlayerCamera& c = cam ? *cam : usual;
  const float x = c.invertX ? -1.0f : 1.0f, y = c.invertY ? -1.0f : 1.0f;
  const float calm = glm::mix(1.0f, std::clamp(c.aimSpeedShare, 0.05f, 1.0f), aimBlend_);
  // With the mouse free for a card, the right button turns the view.
  const bool mouse = !app.playMouseFree || app.input.mouseHeld[SDL_BUTTON_RIGHT];
  if (mouse) {
    yaw -= app.input.mouseDelta.x * c.mouseSensitivity * x * calm;
    pitch -= app.input.mouseDelta.y * c.mouseSensitivity * y * calm;
  }
  // The stick gets faster towards its edge, so small corrections are possible.
  const glm::vec2 stick = app.input.pad.right * glm::length(app.input.pad.right);
  yaw -= stick.x * c.stickSpeedDeg * dt * x * calm;
  pitch -= stick.y * c.stickSpeedDeg * .7f * dt * y * calm;
  pitch = glm::clamp(pitch, -std::clamp(c.lookDownDeg, 0.0f, 89.0f), std::clamp(c.lookUpDeg, 0.0f, 89.0f));
  if (!looks_ || c.turnSeconds <= 0) look_ = {yaw, pitch};
  else look_ = glm::mix(glm::vec2(yaw, pitch), look_, std::exp(-dt / c.turnSeconds));
  looks_ = true;
  app.camera.yawDeg = look_.x;
  app.camera.pitchDeg = look_.y;
}

void Player::Placed(const PlaySpot& spot)
{
  prevFeet_ = spot.feet;
  body_ = {};
  water_ = {};
  climb_ = {};
  body_.yaw = prevYaw_ = spot.yaw;
  top_ = spot.feet.y;  // what was above the old place is no fall
  drop_ = stunned_ = 0.0f;
  focus_ = spot.feet;
  looks_ = false;
}

void Player::Describe(App& app, LogicContext& context)
{
  context.orders = &orders_;
  context.respawned = respawned_;
  context.playerVelocity = velocity_;
  context.water = [&app](glm::vec3 at) { return std::max(app.WaterAt(at).depth, 0.0f); };
  const auto* mv = Find<CharacterMovement>(logic_.Running() ? logic_.State().asset : app.playerAsset);
  context.playerHealth = mv ? std::min(health_, mv->health.max) : 0.0f;
  context.sweep = [&app](glm::vec3 from, glm::vec3 way, float length, float radius) {
    RayHit hit;
    if (!app.physics.Sweep(from, way, length, radius, hit)) return QueryHit{};
    return QueryHit{true, -1, -1, hit.distance, hit.position, hit.normal};
  };
}

void Player::DescribeStart(const PlaySpot& start, LogicContext& context)
{
  context.orders = &orders_;
  context.hasPlayer = true;
  context.playerPosition = context.playerBody.position = start.feet;
  context.playerBody.rotationDeg.y = start.yaw;
}

void Player::Hurt(const HealthSection& health, float amount)
{
  if (amount == 0.0f || !std::isfinite(amount)) return;
  health_ = std::clamp(health_ - amount, 0.0f, health.max);
  if (amount < 0.0f) return;
  sinceHurt_ = 0.0f;
  hurt_ = 1.0f;
}

void Player::Heal(const HealthSection& health, float dt)
{
  health_ = std::min(health_, health.max);
  sinceHurt_ += dt;
  hurt_ = std::max(0.0f, hurt_ - dt / 0.5f);
  if (sinceHurt_ >= health.regenDelay) health_ = std::min(health.max, health_ + health.regenPerSecond * dt);
}

void Player::Obey(App& app, float dt)
{
  respawned_ = false;
  const GameOrders orders = std::exchange(orders_, {});
  const auto* mv = Find<CharacterMovement>(logic_.State().asset);
  const HealthSection health = mv ? mv->health : HealthSection{};
  Heal(health, dt);
  if (orders.checkpoint) checkpoint_ = {orders.checkpoint->feet, orders.checkpoint->yaw.value_or(app.camera.yawDeg), 0.0f};
  if (leaving_ == Leaving::No) {
    if (orders.teleport) app.PlacePlayer({orders.teleport->feet, orders.teleport->yaw.value_or(app.camera.yawDeg), app.camera.pitchDeg});
    if (orders.launch) app.physics.LaunchCharacter(*orders.launch);
    Hurt(health, orders.damage);
    if (orders.respawn || health_ <= 0.0f || app.physics.CharacterFeet().y < app.FallHeight()) leaving_ = Leaving::ToCheckpoint;
  }
  if (orders.restart) leaving_ = Leaving::ToStart;
  black_ = std::clamp(black_ + (leaving_ == Leaving::No ? -dt / kFadeIn : dt / kFadeOut), 0.0f, 1.0f);
  if (leaving_ == Leaving::No || black_ < 1.0f) return;
  if (std::exchange(leaving_, Leaving::No) == Leaving::ToStart) {
    app.RestartPlay(true);
    return;
  }
  app.PlacePlayer(checkpoint_);
  health_ = health.max;
  hurt_ = 0.0f;
  velocity_ = {};
  stamina_ = {};
  jumpEarly_ = -1.0f;
  crouchToggled_ = false;
  respawned_ = true;
  ++respawns_;
}

bool Player::SeenFromOutside(const ActorAsset& actor) const
{
  const auto* cam=Find<PlayerCamera>(actor);
  return cam && cam->armLength>0 && !firstPerson_;
}

void Player::Update(App& app, float dt)
{
  const ActorAsset& actor = app.playerAsset;
  const InputMap& keys = actor.input;
  // Light toggle keys and the logic board (PlayStart, timers, action keys).
  LogicContext context;
  context.playerBindings=&app.scene.playerBindings;
  context.placements=&app.scene.actors;
  context.classes=&app.actorAssets;
  context.actors = &app.actorWorld.Actors();
  context.targets = &app.actorWorld.RuntimeTargets();
  context.objects = &app.scene.objects;
  context.hasPlayer = true;
  context.scene=&app.scene;
  context.world=&app.actorWorld;
  context.eye=app.camera.position;
  context.forward=app.camera.Forward();
  context.playerState=&logic_.MutableState();
  context.terrain=[&](glm::vec3 p,glm::vec3 dir,float length){
    RayHit hit;
    if (app.physics.Raycast(p,dir,length,hit,true))
      return QueryHit{true,-1,-1,hit.distance,hit.position,hit.normal};
    return QueryHit{};
  };
  if (!placed_) {
    placed_=true;
    body_.yaw=prevYaw_=app.camera.yawDeg;
    const auto* start=Find<PlayerCamera>(actor);
    firstPerson_=start && start->armLength>0 && start->firstPerson;
    if (start) side_=start->armSide;
  }
  const auto& going=logic_.State().going;
  context.falling=going.Falling();
  context.groundSpeed=actualSpeed_;
  context.rise=going.rise;
  context.playerPosition = app.physics.CharacterFeet();
  context.height=app.physics.CharacterHeight();
  context.radius=app.Dims().radius;
  context.interactPressed=ActionPressed(app,app.playerAsset.input,"Interact");
  context.interactReleased=!ActionDown(app,app.playerAsset.input,"Interact");
  context.down = [&app](const ActorAsset& a,const std::string& key){return ActionDown(app,a.input,key);};
  context.pressed = [&app](const ActorAsset& a, const std::string& action) { return ActionPressed(app, a.input, action); };
  Describe(app,context);
  context.playerFrames=true;
  context.playerView=AttachmentRoot(app);
  context.playerBody.position=context.playerPosition;
  context.playerBody.rotationDeg.y=SeenFromOutside(actor)?body_.yaw:app.camera.yawDeg;
  logic_.Step(actor, dt, context);
  const auto& runtime = logic_.State().asset;
  const PlayerDims dims = PlayerDimsOf(runtime);
  const CharacterMovement* mv = Find<CharacterMovement>(runtime);
  const PlayerCamera* cam = Find<PlayerCamera>(runtime);

  glm::vec3 forward = app.camera.Forward();
  forward.y = 0.0f;
  forward = glm::length(forward) > 1e-4f ? glm::normalize(forward) : glm::vec3(0, 0, -1);
  const glm::vec3 right = app.camera.Right();

  if (cam) {
    if (cam->armLength>0 && ActionPressed(app,keys,cam->viewAction.name)) firstPerson_=!firstPerson_;
    if (ActionPressed(app,keys,cam->shoulderAction.name)) shoulder_=-shoulder_;
    aiming_=cam->aim && ActionDown(app,keys,cam->aimAction.name);
  }

  glm::vec3 dir(0.0f);
  float push = 1.0f;  // how far the stick is pushed
  bool wantCrouch = false, wantRun = false, wantDash = false, jumpHeld = false;
  if (mv && leaving_ == Leaving::No) {
    if (ActionDown(app, keys, mv->walk.forward.name)) dir += forward;
    if (ActionDown(app, keys, mv->walk.back.name)) dir -= forward;
    if (ActionDown(app, keys, mv->walk.right.name)) dir += right;
    if (ActionDown(app, keys, mv->walk.left.name)) dir -= right;
    const glm::vec2 stick = app.input.pad.left;
    const bool byStick = glm::length(dir) < 1e-4f && glm::length(stick) > 0.0f;
    if (byStick) {
      dir = right*stick.x - forward*stick.y;
      push = std::min(glm::length(stick), 1.0f);
    }
    const bool moves = glm::length(dir) > 1e-4f;
    if (mv->jump.enabled && ActionPressed(app, keys, mv->jump.action.name))
      jumpEarly_ = std::max(mv->jump.earlySeconds, 0.0f);  // kept for at least the next step
    jumpHeld = ActionDown(app, keys, mv->jump.action.name);
    if (mv->crouch.enabled) {
      const bool pad = PadAny(keys, mv->crouch.action.name, [&](int i) { return app.input.pad.Pressed(i); });
      if (mv->crouch.toggle ? ActionPressed(app, keys, mv->crouch.action.name) : pad) crouchToggled_ = !crouchToggled_;
      const bool held = std::any_of(keys.bindings.begin(), keys.bindings.end(), [&](const InputBinding& b) {
        return b.action == mv->crouch.action.name && KeyDown(app, b.key); });
      wantCrouch = crouchToggled_ || (!mv->crouch.toggle && held);
    } else crouchToggled_ = false;
    wantRun = mv->sprint.enabled && moves && ActionDown(app, keys, mv->sprint.action.name);
    if (!moves) dashToggled_ = false;
    if (byStick && PadAny(keys, mv->dash.action.name, [&](int i) { return app.input.pad.Pressed(i); })) dashToggled_ = !dashToggled_;
    wantDash = mv->dash.enabled && moves && (dashToggled_ || ActionDown(app, keys, mv->dash.action.name));
    if (aiming_) wantRun = wantDash = false;
    if (byStick && !wantRun && !wantDash && !aiming_ && mv->sprint.enabled && push > .6f && mv->sprint.speed > mv->walk.speed) {
      // Half of the way is a walk, all of it a run.
      const float run = (push - .6f) / .4f;
      push = glm::mix(1.0f, mv->sprint.speed / std::max(mv->walk.speed, .01f), run);
    } else if (byStick) push = std::min(1.0f, push / .6f);
  }
  const bool moving = glm::length(dir) > 1e-4f;
  if (moving) dir = glm::normalize(dir);
  const float airControl = mv ? mv->walk.airControl : 1.0f;

  glm::vec3 rootVelocity{};
  bool drive=false;
  for (const auto& c:runtime.components) if (auto* part=std::get_if<MeshPart>(&c);
      part && dt>0 && glm::length(part->rootDelta)>1e-7f) {
    auto d=part->rootDelta;
    float strike=glm::length(glm::vec2(d.x,d.z))/std::min(dt,ActorWorld::kMaxStep);
    drive=moving && std::isfinite(strike) && strike>.01f && strike<50.f;
    rootVelocity=dir*strike;
    break;
  }
  const bool outside=mv && SeenFromOutside(runtime);
  // Speeds up and brakes. Without these values it is at full speed at once, as players without a body always were.
  const bool weighty=mv && (outside || mv->walk.acceleration>0 || mv->walk.braking>0);
  // The body looks where the camera looks, so it walks sideways and backwards.
  const bool strafes=mv && (!outside || mv->walk.facing==Facing::Look || (mv->walk.facing==Facing::Aim && aiming_));
  const float yawBefore=body_.yaw;
  Keys swim{dir,forward,right,push,0,wantRun || wantDash,outside,strafes};
  if (mv && leaving_==Leaving::No) swim.rise=float(jumpHeld)-float(ActionDown(app,keys,mv->crouch.action.name));
  accumulator_ += dt;
  while (accumulator_ >= kStep) {
    if (mv && Swim(app,*mv,dims,swim)) {
      accumulator_-=kStep;
      continue;
    }
    // Crouch: a shorter capsule; standing up waits for room above.
    const float target = wantCrouch ? dims.crouchHeight : dims.height;
    if (std::abs(app.physics.CharacterHeight() - target) > 1e-4f) app.physics.SetCharacterHeight(target);
    crouched_ = app.physics.CharacterHeight() < dims.height - 1e-3f;

    // Stamina is for the fastest way to go.
    const bool rested = !mv || CanSprint(mv->stamina, stamina_);
    const bool dashing = wantDash && !crouched_ && rested;
    const bool running = wantRun && !crouched_ && (rested || (mv && mv->dash.enabled));
    sprinting_ = mv && mv->dash.enabled ? dashing : running;
    if (mv) StepStamina(mv->stamina, stamina_, sprinting_, kStep);
    float speed = !mv ? 0.0f : crouched_ ? mv->crouch.speed : dashing ? mv->dash.speed : running ? mv->sprint.speed : mv->walk.speed;
    if (!dashing && !running) speed *= push;
    if (mv && strafes && moving) {
      const float back = std::max(0.0f, -glm::dot(dir, forward));
      const float across = std::abs(glm::dot(dir, right));
      speed *= 1 - (1 - std::clamp(mv->walk.backShare, .1f, 1.0f)) * std::max(back, .5f * across);
    }

    if (mv) speed *= water_.Wading(mv->water, dims.height, dims.eyeHeight);

    prevFeet_ = app.physics.CharacterFeet();
    prevYaw_ = body_.yaw;
    const bool ground=app.physics.CharacterOnGround();
    if (!ground) top_=sinceGround_<=0?prevFeet_.y:std::max(top_,prevFeet_.y);
    else if (sinceGround_>0) {
      drop_=std::max(0.0f,top_-prevFeet_.y-2*water_.deep);  // shallow water takes some of it
      if (mv && mv->fall.hardLandHeight>0 && drop_>=mv->fall.hardLandHeight) {
        stunned_=std::max(mv->fall.hardLandSeconds,0.0f);
        body_.walk*=.15f;
        shakeTime_=0;
        shake_=cam?cam->shake*std::clamp(drop_/std::max(mv->fall.hardLandHeight,.1f),1.0f,2.0f):0;
      }
    }
    sinceGround_=ground?0.0f:sinceGround_+kStep;
    sinceJump_+=kStep;
    stunned_=std::max(0.0f,stunned_-kStep);
    if (ground && sinceJump_>.1f) {jumped_=false;airJumps_=0;}
    const bool late=!ground && !jumped_ && mv && sinceGround_<=mv->jump.lateSeconds;
    const bool again=!ground && !late && mv && airJumps_<mv->jump.airJumps && sinceJump_>.1f;
    const bool jump=jumpEarly_>=0 && stunned_<=0 && (ground || late || again);
    if (jump && !ground && !late) ++airJumps_;

    glm::vec3 wish=drive ? rootVelocity : dir*speed;
    if (stunned_>0) wish=glm::vec3(0);
    float steer=airControl;
    if (mv && !outside) body_.yaw=app.camera.yawDeg;
    else if (outside) {
      const auto turnTo=[&](float want) {return body_.TurnTo(want,mv->walk,ground,kStep);};
      if (strafes) {
        // Standing, the body lets the eyes go ahead and comes after them on the spot.
        const float off=std::abs(std::remainder(app.camera.yawDeg-body_.yaw,360.0f));
        if (moving || aiming_ || off>60) turning_=true;
        if (turning_ && stunned_<=0 && turnTo(app.camera.yawDeg)<3 && !moving && !aiming_) turning_=false;
      } else if (moving && stunned_<=0) {
        turnTo(glm::degrees(std::atan2(-dir.x,-dir.z)));
        if (ground) wish*=body_.Ahead(dir);
      }
    }
    if (weighty) {
      wish=body_.Weigh(wish,mv->walk,ground,moving,kStep);
      steer=1;
    }
    Physics::CharacterAir air;
    if (mv) {
      air=AirOf(*mv);
      air.jumpHeight=!mv->jump.enabled?0:airJumps_>0?mv->jump.airJumpHeight:mv->jump.height;
      // The key is up while the body still rises: a tap is a small jump.
      if (jumped_ && !jump && !jumpHeld && mv->jump.tapShare<1)
        air.cutRise=std::sqrt(2*air.gravity*air.jumpHeight*std::max(mv->jump.tapShare,.05f));
    }
    app.physics.UpdateCharacter(kStep, wish, jump, dims, steer, late || again, air);
    if (jump) {
      jumped_=true;
      sinceJump_=0;
      jumpEarly_=-1;
      top_=prevFeet_.y;
    } else jumpEarly_-=kStep;
    const auto carried=app.physics.CharacterGroundVelocity()*kStep;
    const auto whole=app.physics.CharacterFeet()-prevFeet_;
    const auto delta=whole-carried;
    velocity_=whole/kStep;
    actualSpeed_=glm::length(glm::vec2(delta.x,delta.z))/kStep;
    if (weighty) body_.Settle(delta,ground && app.physics.CharacterOnGround(),dims.stepHeight,kStep);
    accumulator_ -= kStep;
  }
  const float between=accumulator_/kStep;
  glm::vec3 feet = glm::mix(prevFeet_, app.physics.CharacterFeet(), between);
  if (weighty) feet.y+=body_.stair;
  const auto carry=app.physics.CharacterGroundVelocity();
  {
    auto& go=logic_.MutableState().going;
    go.swims=water_.swims;
    go.water=water_.deep;
    const bool ground=app.physics.CharacterOnGround() && !go.swims;
    Walk(logic_.MutableState(),feet,ground,dt);
    go.speed=actualSpeed_;
    go.rise=ground?0:app.physics.CharacterVelocity().y;
    const float yaw=glm::radians(body_.yaw);
    const auto way=glm::vec3(app.physics.CharacterFeet()-prevFeet_)/kStep-carry;
    go.directed=strafes;
    go.forward=strafes?glm::dot(way,glm::vec3(-std::sin(yaw),0,-std::cos(yaw))):actualSpeed_;
    go.side=strafes?glm::dot(way,glm::vec3(std::cos(yaw),0,-std::sin(yaw))):0;
    if (dt>0) go.turn=glm::mix(std::remainder(body_.yaw-yawBefore,360.0f)/dt,go.turn,std::exp(-dt/.08f));
    go.look=app.camera.pitchDeg;
    go.hard=mv && mv->fall.hardLandHeight>0 && drop_>=mv->fall.hardLandHeight;
  }

  bodyRoot_.position=feet;
  bodyRoot_.rotationDeg.y=outside?prevYaw_+std::remainder(body_.yaw-prevYaw_,360.0f)*between:app.camera.yawDeg;
  LieInWater(dims,dt);
  // Eye height eases between standing and crouched; the view widens while sprinting.
  const float blendTime = mv ? std::max(mv->crouch.blendSeconds, 0.01f) : 0.15f;
  crouchBlend_ = std::clamp(crouchBlend_ + (crouched_ ? dt : -dt) / blendTime, 0.0f, 1.0f);
  sprintBlend_ = std::clamp(sprintBlend_ + (sprinting_ ? dt : -dt) * 4.0f, 0.0f, 1.0f);
  logic_.MutableState().going.crouch = crouchBlend_*crouchBlend_*(3-2*crouchBlend_);
  const float crouchEye = mv ? std::min(mv->crouch.eyeHeight, dims.crouchHeight - 0.05f) : dims.eyeHeight;
  const float eye = glm::mix(dims.eyeHeight, crouchEye, crouchBlend_);
  app.camera.position = feet + glm::vec3(0, eye, 0);
  if (cam) {
    for (int i=0;i<int(runtime.components.size());++i) if (std::get_if<PlayerCamera>(&runtime.components[i])==cam) {
      const glm::vec3 p(PartTransform(runtime.components,i)[3]);
      app.camera.position=feet+right*p.x-forward*p.z+glm::vec3(0,glm::mix(p.y,crouchEye,crouchBlend_),0);
      break;
    }
  }
  const auto body=ToMatrix(bodyRoot_);
  // The head goes along with the view, and to where it was told to look.
  Surroundings around;
  context.playerPosition=app.physics.CharacterFeet();
  around.floor=FloorFor(context,&logic_.State());
  const auto& looking=logic_.State().looking;
  const float back=glm::radians(app.camera.yawDeg-bodyRoot_.rotationDeg.y);
  const auto look=looking.way==ActorState::Looking::Place?looking.at:app.camera.position+app.camera.Forward()*8.f;
  if (looking.way==ActorState::Looking::Place || (looking.way==ActorState::Looking::Usual && outside && std::cos(back)>-.35f)) around.look=&look;
  around.effort=mv?std::clamp((actualSpeed_-mv->walk.speed*1.2f)/std::max(mv->dash.speed-mv->walk.speed*1.2f,1.f),0.f,1.f):0;
  cave::PoseBodies(logic_.MutableState(),app.scene,ToMatrix(AttachmentRoot(app)),&body,carry*dt,dt,around);
  if (cam) PlaceCamera(app,*cam,mv,dims,feet,dt);

  // Automated runs holding keys (--play-keys) log what the player is doing.
  if (!app.options.playKeys.empty() && ++logFrame_ % 30 == 0)
    SDL_Log("Play: feet %.2f %.2f %.2f  capsule %.2f  eye %.2f  %s%s stamina %.0f  fov %.1f", feet.x, feet.y, feet.z,
            app.physics.CharacterHeight(), eye, crouched_ ? "crouched " : "", sprinting_ ? "sprinting " : "",
            std::min(stamina_.value, mv ? mv->stamina.max : 0.0f), app.camera.fovDeg);
}

// The camera after the body has its pose: from behind on its arm, or from the eyes of the body.
void Player::PlaceCamera(App& app, const PlayerCamera& cam, const CharacterMovement* mv, const PlayerDims& dims, glm::vec3 feet, float dt)
{
  const auto ease=[dt](float& value,float to,float seconds) {
    value=seconds<=0?to:glm::mix(to,value,std::exp(-dt/seconds));
  };
  ease(aimBlend_,aiming_?1.f:0.f,cam.aimSeconds*.4f);
  bodyHidden_=false;
  const bool outside=SeenFromOutside(logic_.State().asset);
  const bool legs=cam.armLength>0;  // a person with a body, also in the view from the eyes
  const auto head=app.camera.position;
  const auto ahead=app.camera.Forward();
  auto level=glm::vec3(ahead.x,0,ahead.z);
  level=glm::length(level)>1e-4f?glm::normalize(level):glm::vec3(0,0,-1);
  const auto right=app.camera.Right();
  float fov=legs && !outside?cam.eyeFovDeg:cam.fovDeg;
  if (outside) {
    // The arm: first to the side of the head, then back, each as far as a ball gets. Nearer at once, further away softly.
    const float ball=std::clamp(cam.wallGap,.05f,1.0f);
    if (cam.placeSeconds>0 && glm::distance(focus_,feet)<5) focus_=glm::mix(feet,focus_,std::exp(-dt/cam.placeSeconds));
    else focus_=feet;
    ease(side_,shoulder_*glm::mix(cam.armSide,cam.aimSide,aimBlend_),.09f);
    auto eye=head+(focus_-feet);
    const float up=app.physics.SphereWay(head,{0,cam.armUp<0?-1.f:1.f,0},std::abs(cam.armUp),ball);
    eye.y+=cam.armUp<0?-up:up;
    const float sign=side_<0?-1.f:1.f;
    const float side=app.physics.SphereWay(eye,right*sign,std::abs(side_),ball)*sign;
    const auto shoulder=eye+right*side;
    const auto back=-ahead;
    const float wanted=glm::mix(cam.armLength,cam.aimArm,aimBlend_);
    const float free=app.physics.SphereWay(shoulder,back,wanted,ball);
    arm_=free<arm_ || arm_<=0?free:glm::mix(free,arm_,std::exp2(-dt/.12f));
    app.camera.position=shoulder+back*arm_;
    // Somebody swims at the surface: the camera stays above it too, or the picture would change with every wave.
    if (water_.swims && !water_.under)
      if (const auto here=app.WaterAt(app.camera.position,.3f)) app.camera.position.y=std::max(app.camera.position.y,here.surface+.3f);
    bodyHidden_=glm::distance(app.camera.position,head)<.38f;
  } else {
    arm_=.05f;  // back outside, the camera goes away from the head
    focus_=feet;
    glm::vec3 eye=head;
    bool found=false;
    if (legs) {
      // The eyes are where the head of the body is, a little in front of it: the chest stays below and behind them.
      for (const auto& c:logic_.State().asset.components) if (const auto* m=std::get_if<MeshPart>(&c);m && m->pose.solved) {
        const auto* model=FindModel(app.scene,m->model);
        const auto* rig=model && model->Geometry()?model->Geometry()->skin.get():nullptr;
        const int j=rig?rig->HeadJoint():-1;
        if (j<0 || j>=int(m->pose.solved->size())) continue;
        const int index=int(&c-logic_.State().asset.components.data());
        const auto place=ToMatrix(bodyRoot_)*PartTransform(logic_.State().asset.components,index);
        const auto at=glm::vec3(place*(*m->pose.solved)[j]*glm::inverse(rig->joints[j].inverseBind)[3]);
        const float above=at.y+.09f;
        eye={at.x,glm::mix(head.y,above,std::max(std::clamp(cam.bob,0.f,1.f),crouchBlend_)),at.z};
        eye+=level*.13f;
        found=true;
        break;
      }
      HideHead(app);
    }
    if (!found && cam.bob>0) {
      bobWay_+=(logic_.State().going.ground?actualSpeed_:0)*dt;
      const float phase=bobWay_*4.2f,much=cam.bob*.045f*std::clamp(actualSpeed_/2.f,0.f,1.f);
      eye+=glm::vec3(0,std::sin(2*phase)*much,0)+right*(std::sin(phase)*much*.6f);
    }
    app.camera.position=eye;
  }
  if (shake_>0 && shakeTime_<1.5f) {
    shakeTime_+=dt;
    const float now=shake_*std::exp(-5*shakeTime_);
    app.camera.pitchDeg+=now*(-5*std::exp(-9*shakeTime_)+1.6f*std::sin(47*shakeTime_));
    app.camera.yawDeg+=now*1.1f*std::sin(39*shakeTime_+1);
  }
  fov+=(mv?mv->sprint.fovKickDeg:0.0f)*sprintBlend_;
  app.camera.fovDeg=std::clamp(glm::mix(fov,cam.aimFovDeg,aimBlend_),5.0f,150.0f);
}

// In the view from the eyes the own head would be in the way: its points go together into the neck.
void Player::HideHead(App& app)
{
  for (auto& c:logic_.MutableState().asset.components) if (auto* m=std::get_if<MeshPart>(&c);m && m->pose.solved) {
    const auto* model=FindModel(app.scene,m->model);
    const auto* rig=model && model->Geometry()?model->Geometry()->skin.get():nullptr;
    const int head=rig?rig->HeadJoint():-1;
    if (head<0) continue;
    auto palette=std::make_shared<std::vector<glm::mat4>>(*m->pose.solved);
    if (palette->size()!=rig->joints.size()) continue;
    const auto neck=glm::vec3(glm::inverse(rig->joints[head].inverseBind)[3]);
    auto shut=glm::mat4(1e-4f);
    shut[3]=glm::vec4(neck*(1-1e-4f),1);
    for (size_t j=0;j<rig->joints.size();++j) {
      int n=int(rig->joints[j].node);
      while (n>=0 && n!=int(rig->joints[head].node)) n=rig->nodes[n].parent;
      if (n>=0) (*palette)[j]=(*palette)[head]*shut;
    }
    m->pose.solved=std::move(palette);
  }
}

void Player::DrawHud(App& app) const
{
  const glm::vec4 v = app.viewRect;
  ImDrawList* dl = ImGui::GetBackgroundDrawList();
  const ImVec2 from(v.x, v.y), to(v.x + v.z, v.y + v.w);
  if (hurt_ > 0.0f) {  // a red edge that fades: something took health
    const ImU32 red = IM_COL32(190, 20, 10, int(170.0f * hurt_)), clear = IM_COL32(190, 20, 10, 0);
    const float d = 0.16f * std::min(v.z, v.w);
    dl->AddRectFilledMultiColor(from, ImVec2(to.x, from.y + d), red, red, clear, clear);
    dl->AddRectFilledMultiColor(ImVec2(from.x, to.y - d), to, clear, clear, red, red);
    dl->AddRectFilledMultiColor(from, ImVec2(from.x + d, to.y), red, clear, clear, red);
    dl->AddRectFilledMultiColor(ImVec2(to.x - d, from.y), to, clear, red, red, clear);
  }
  if (aiming_ && !app.options.hideUi) {
    const ImVec2 middle(0.5f * (from.x + to.x), 0.5f * (from.y + to.y));
    dl->AddCircleFilled(middle, 4.0f, IM_COL32(0, 0, 0, 130));
    dl->AddCircleFilled(middle, 2.5f, IM_COL32(255, 255, 255, 230));
  }
  const CharacterMovement* mv = Find<CharacterMovement>(app.playerAsset);
  float row = to.y - 48.0f;
  auto bar = [&](float part, ImU32 fill, float h) {
    const float w = std::min(260.0f, v.z * 0.3f);
    const ImVec2 a(v.x + 0.5f * (v.z - w), row), b(a.x + w, a.y + h);
    dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 120), 3.0f);
    if (part > 0.0f) dl->AddRectFilled(a, ImVec2(a.x + w * part, b.y), fill, 3.0f);
    dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), IM_COL32(255, 255, 255, 150), 3.0f);
    row -= 22.0f;
  };
  // Both only while not full.
  if (mv && mv->stamina.enabled && mv->stamina.showBar && mv->stamina.max > 0.0f)
    if (const float part = std::clamp(stamina_.value / mv->stamina.max, 0.0f, 1.0f); part < 0.999f)
      bar(part, stamina_.exhausted ? IM_COL32(220, 90, 70, 220) : IM_COL32(230, 230, 230, 200), 6.0f);
  if (mv && mv->health.showBar && mv->health.max > 0.0f)
    if (const float part = std::clamp(health_ / mv->health.max, 0.0f, 1.0f); part < 0.999f)
      bar(part, IM_COL32(222, 52, 38, 245), 14.0f);
  if (black_ > 0.0f) dl->AddRectFilled(from, to, IM_COL32(0, 0, 0, int(255.0f * black_)));
}

}  // namespace cave
