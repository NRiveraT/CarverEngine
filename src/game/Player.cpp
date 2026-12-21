#include "Player.h"

#include <engine/App.h>
#include <game/ActorAsset.h>

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>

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

bool KeyDown(const App& app, const std::string& key)
{
  if (const int b = MouseButton(key)) return (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_MASK(b)) != 0;
  const SDL_Scancode sc = SDL_GetScancodeFromName(key.c_str());
  return sc != SDL_SCANCODE_UNKNOWN && app.input.KeyDown(sc);
}

bool KeyPressed(const App& app, const std::string& key)
{
  if (const int b = MouseButton(key)) return app.input.mousePressed[b];
  const SDL_Scancode sc = SDL_GetScancodeFromName(key.c_str());
  return sc != SDL_SCANCODE_UNKNOWN && app.input.Pressed(sc);
}

}  // namespace

bool ActionDown(const App& app, const InputMap& map, const std::string& action)
{
  for (const InputBinding& b : map.bindings)
    if (b.action == action && KeyDown(app, b.key)) return true;
  return false;
}

bool ActionPressed(const App& app, const InputMap& map, const std::string& action)
{
  for (const InputBinding& b : map.bindings)
    if (b.action == action && KeyPressed(app, b.key)) return true;
  return false;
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

void Player::Reset(const glm::vec3& feet)
{
  accumulator_ = 0.0f;
  actualSpeed_=0;
  logic_.End();  // the next Update begins it from the authored state
  prevFeet_ = feet;
  jumpQueued_ = false;
  crouchToggled_ = crouched_ = sprinting_ = false;
  crouchBlend_ = sprintBlend_ = 0.0f;
  stamina_ = {};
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
  context.falling=!app.physics.CharacterOnGround();
  context.groundSpeed=actualSpeed_;
  context.playerPosition = app.physics.CharacterFeet();
  context.height=app.physics.CharacterHeight();
  context.radius=app.Dims().radius;
  context.interactPressed=ActionPressed(app,app.playerAsset.input,"Interact");
  context.interactReleased=!ActionDown(app,app.playerAsset.input,"Interact");
  context.down = [&app](const ActorAsset& a,const std::string& key){return ActionDown(app,a.input,key);};
  context.pressed = [&app](const ActorAsset& a, const std::string& action) { return ActionPressed(app, a.input, action); };
  context.playerFrames=true;
  context.playerView=AttachmentRoot(app);
  context.playerBody.position=context.playerPosition;
  context.playerBody.rotationDeg.y=app.camera.yawDeg;
  logic_.Step(actor, dt, context);
  const auto& runtime = logic_.State().asset;
  const PlayerDims dims = PlayerDimsOf(runtime);
  const CharacterMovement* mv = Find<CharacterMovement>(runtime);
  const PlayerCamera* cam = Find<PlayerCamera>(runtime);

  glm::vec3 forward = app.camera.Forward();
  forward.y = 0.0f;
  forward = glm::length(forward) > 1e-4f ? glm::normalize(forward) : glm::vec3(0, 0, -1);
  const glm::vec3 right = app.camera.Right();

  glm::vec3 dir(0.0f);
  bool wantCrouch = false, wantSprint = false;
  if (mv) {
    if (ActionDown(app, keys, mv->walk.forward.name)) dir += forward;
    if (ActionDown(app, keys, mv->walk.back.name)) dir -= forward;
    if (ActionDown(app, keys, mv->walk.right.name)) dir += right;
    if (ActionDown(app, keys, mv->walk.left.name)) dir -= right;
    if (mv->jump.enabled && ActionPressed(app, keys, mv->jump.action.name)) jumpQueued_ = true;  // kept until a step consumes it
    if (mv->crouch.enabled) {
      if (mv->crouch.toggle) {
        if (ActionPressed(app, keys, mv->crouch.action.name)) crouchToggled_ = !crouchToggled_;
        wantCrouch = crouchToggled_;
      } else {
        wantCrouch = ActionDown(app, keys, mv->crouch.action.name);
      }
    }
    wantSprint = mv->sprint.enabled && glm::length(dir) > 1e-4f && ActionDown(app, keys, mv->sprint.action.name);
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
  accumulator_ += dt;
  while (accumulator_ >= kStep) {
    // Crouch: a shorter capsule; standing up waits for room above.
    const float target = wantCrouch ? dims.crouchHeight : dims.height;
    if (std::abs(app.physics.CharacterHeight() - target) > 1e-4f) app.physics.SetCharacterHeight(target);
    crouched_ = app.physics.CharacterHeight() < dims.height - 1e-3f;

    sprinting_ = wantSprint && !crouched_ && (!mv || CanSprint(mv->stamina, stamina_));
    if (mv) StepStamina(mv->stamina, stamina_, sprinting_, kStep);
    const float speed = !mv ? 0.0f : crouched_ ? mv->crouch.speed : sprinting_ ? mv->sprint.speed : mv->walk.speed;

    prevFeet_ = app.physics.CharacterFeet();
    app.physics.UpdateCharacter(kStep, drive ? rootVelocity : dir * speed, jumpQueued_, dims, airControl);
    const auto delta=app.physics.CharacterFeet()-prevFeet_;
    actualSpeed_=glm::length(glm::vec2(delta.x,delta.z))/kStep;
    jumpQueued_ = false;
    accumulator_ -= kStep;
  }
  const glm::vec3 feet = glm::mix(prevFeet_, app.physics.CharacterFeet(), accumulator_ / kStep);

  bodyRoot_.position=feet;
  bodyRoot_.rotationDeg.y=app.camera.yawDeg;
  // Eye height eases between standing and crouched; the view widens while sprinting.
  const float blendTime = mv ? std::max(mv->crouch.blendSeconds, 0.01f) : 0.15f;
  crouchBlend_ = std::clamp(crouchBlend_ + (crouched_ ? dt : -dt) / blendTime, 0.0f, 1.0f);
  sprintBlend_ = std::clamp(sprintBlend_ + (sprinting_ ? dt : -dt) * 4.0f, 0.0f, 1.0f);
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
  if (cam) app.camera.fovDeg = cam->fovDeg + (mv ? mv->sprint.fovKickDeg : 0.0f) * sprintBlend_;

  // Automated runs holding keys (--play-keys) log what the player is doing.
  if (!app.options.playKeys.empty() && ++logFrame_ % 30 == 0)
    SDL_Log("Play: feet %.2f %.2f %.2f  capsule %.2f  eye %.2f  %s%s stamina %.0f  fov %.1f", feet.x, feet.y, feet.z,
            app.physics.CharacterHeight(), eye, crouched_ ? "crouched " : "", sprinting_ ? "sprinting " : "",
            std::min(stamina_.value, mv ? mv->stamina.max : 0.0f), app.camera.fovDeg);
}

void Player::DrawHud(App& app) const
{
  const CharacterMovement* mv = Find<CharacterMovement>(app.playerAsset);
  if (!mv || !mv->stamina.enabled || !mv->stamina.showBar || mv->stamina.max <= 0.0f) return;
  const float f = std::clamp(stamina_.value / mv->stamina.max, 0.0f, 1.0f);
  if (f >= 0.999f) return;  // only while not full
  const glm::vec4 v = app.viewRect;
  const float w = std::min(260.0f, v.z * 0.3f), h = 6.0f;
  const ImVec2 a(v.x + 0.5f * (v.z - w), v.y + v.w - 48.0f), b(a.x + w, a.y + h);
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 120), 3.0f);
  const ImU32 fill = stamina_.exhausted ? IM_COL32(220, 90, 70, 220) : IM_COL32(230, 230, 230, 200);
  dl->AddRectFilled(a, ImVec2(a.x + w * f, b.y), fill, 3.0f);
}

}  // namespace cave
