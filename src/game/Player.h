#pragma once
#include <game/ActorAsset.h>
#include <game/Gameplay.h>

#include <glm/glm.hpp>

#include <string>

namespace cave {
class App;

// Stamina between steps (Character Movement > Stamina).
struct StaminaState {
  float value = 1e30f;        // clamped to max on the first step
  float sinceSprint = 1e30f;  // seconds since sprinting stopped
  bool exhausted = false;     // ran out: no sprinting until back to minToSprint
};
bool CanSprint(const StaminaSection& s, const StaminaState& st);
void StepStamina(const StaminaSection& s, StaminaState& st, bool sprinting, float dt);

// The player in Play mode, run from the player actor asset (game/ActorAsset.h):
// Character Movement moves the Jolt character (walk, sprint, crouch, jump,
// stamina), Player Camera places the view. The character moves on a fixed
// 60 Hz step ("fix your timestep"), so its behaviour (step climbing, jump
// height) doesn't depend on the display rate; the camera is interpolated
// between steps. Mouse look is applied by the App. The player's logic board
// and its lights' on/off state are run by PlayerLogic (game/Gameplay.h).
Light CameraLight(const PlayerLight& component, glm::vec3 eye, float yaw, float pitch);

class Player {
public:
  static constexpr float kStep = 1.0f / 60.0f;

  void Reset(const glm::vec3& feet);
  void Update(App& app, float dt);
  // Stamina bar and the like, over the view (Play only).
  void DrawHud(App& app) const;
  Transform AttachmentRoot(const App& app) const;
  const Transform& BodyRoot() const {return bodyRoot_;}
  ActorState& RuntimePlayer() {return logic_.MutableState();}
  const ActorState& Attachments() const { return logic_.State(); }
  void AddLights(const App& app, std::vector<Light>& lights) const;

  bool Crouched() const { return crouched_; }
  bool Sprinting() const { return sprinting_; }
  float Stamina() const { return stamina_.value; }
  void EndPlay() { logic_.End(); }
  const PlayerLogic& Logic() const { return logic_; }

private:
  Transform bodyRoot_;
  PlayerLogic logic_;  // the logic board, and which lights are on
  float accumulator_ = 0.0f;
  float actualSpeed_=0;
  glm::vec3 prevFeet_{0.0f};
  bool jumpQueued_ = false;
  bool crouchToggled_ = false;
  bool crouched_ = false;
  bool sprinting_ = false;
  float crouchBlend_ = 0.0f;  // eye: 0 standing .. 1 crouched
  float sprintBlend_ = 0.0f;  // FOV kick
  StaminaState stamina_;
  int logFrame_ = 0;
};

// Whether any key bound to `action` in `map` is held / went down this frame.
bool ActionDown(const App& app, const InputMap& map, const std::string& action);
bool ActionPressed(const App& app, const InputMap& map, const std::string& action);

}  // namespace cave
