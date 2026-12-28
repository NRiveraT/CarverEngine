#pragma once
#include <game/ActorAsset.h>
#include <game/Gameplay.h>
#include <game/Swimming.h>
#include <game/Walking.h>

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

// A place to stand and a way to look.
struct PlaySpot {
  glm::vec3 feet{0.0f};
  float yaw = 0.0f, pitch = 0.0f;
};

class Player {
public:
  static constexpr float kStep = 1.0f / 60.0f;
  static constexpr float kFadeOut = 0.35f, kFadeIn = 0.45f;  // seconds, around coming back

  // `dark`: the picture comes back out of black.
  void Reset(const PlaySpot& start, bool dark = false);
  // Mouse and right stick turn the view: `yaw` and `pitch` are where it is meant to look, the camera follows.
  void Look(App& app, float& yaw, float& pitch, float dt);
  void Update(App& app, float dt);
  // Does what the boards asked for in this step (GameOrders), and what losing asks for. Last in a step.
  void Obey(App& app, float dt);
  // What boards can see of the player and ask of the game, for the boards of the level too.
  void Describe(App& app, LogicContext& context);
  // The same when a game begins, before her first step, for Begin Play of the actors of the level: where she stands,
  // which way she faces and where they write what they ask of her. It is done after her first step (Obey), once.
  void DescribeStart(const PlaySpot& start, LogicContext& context);
  // Put elsewhere: stands there at once, without the old speed.
  void Placed(const PlaySpot& spot);

  float Health() const { return health_; }
  int Respawns() const { return respawns_; }
  const PlaySpot& Checkpoint() const { return checkpoint_; }
  // Stamina bar and the like, over the view (Play only).
  void DrawHud(App& app) const;
  Transform AttachmentRoot(const App& app) const;
  const Transform& BodyRoot() const {return bodyRoot_;}
  ActorState& RuntimePlayer() {return logic_.MutableState();}
  const ActorState& Attachments() const { return logic_.State(); }
  void AddLights(const App& app, std::vector<Light>& lights) const;

  // The camera is so close that the body would cover the view.
  bool BodyHidden() const { return bodyHidden_; }
  bool Crouched() const { return crouched_; }
  bool Sprinting() const { return sprinting_; }
  float Stamina() const { return stamina_.value; }
  bool FirstPerson() const { return firstPerson_; }
  bool Aiming() const { return aiming_; }
  float Speed() const { return actualSpeed_; }
  float LastDrop() const { return drop_; }  // m, of the last landing
  const SwimBody& InWater() const { return water_; }
  // What the water noticed of the player since the last call.
  std::optional<WaterStir> StirWater(const PlayerDims& dims);
  void EndPlay() { logic_.End(); }
  const PlayerLogic& Logic() const { return logic_; }

private:
  bool SeenFromOutside(const ActorAsset& actor) const;
  void PlaceCamera(App& app, const PlayerCamera& cam, const CharacterMovement* mv, const PlayerDims& dims, glm::vec3 feet, float dt);
  void HideHead(App& app);
  // What the keys ask for, for a body in water. PlayerSwim.cpp.
  struct Keys {
    glm::vec3 dir{0.0f}, forward{0.0f}, right{0.0f};  // dir: where to, along the ground
    float push = 1.0f, rise = 0.0f;                   // rise: 1 up, -1 down
    bool fast = false, outside = false, strafes = false;
  };
  bool Swim(App& app, const CharacterMovement& mv, const PlayerDims& dims, const Keys& keys);
  void LieInWater(const PlayerDims& dims, float dt);
  void StartClimb(App& app, const CharacterMovement& mv, const PlayerDims& dims, const WaterHere& here, glm::vec3 way);
  void Hurt(const HealthSection& health, float amount);
  void Heal(const HealthSection& health, float dt);

  GameOrders orders_;
  PlaySpot checkpoint_;
  enum class Leaving { No, ToCheckpoint, ToStart } leaving_ = Leaving::No;
  float black_ = 0.0f;       // 1: the picture is black
  float health_ = 1e30f;     // clamped to max on the first step
  float sinceHurt_ = 1e30f;  // seconds
  float hurt_ = 0.0f;        // the red edge, 1 .. 0
  int respawns_ = 0;
  bool respawned_ = false;   // in the last step
  glm::vec3 velocity_{0.0f};
  Transform bodyRoot_;
  PlayerLogic logic_;  // the logic board, and which lights are on
  float accumulator_ = 0.0f;
  float actualSpeed_=0;
  glm::vec3 prevFeet_{0.0f};
  // A jump key counts a little before landing and a little after the edge.
  float jumpEarly_ = -1.0f;   // seconds the last press still counts
  float sinceGround_ = 0.0f, sinceJump_ = 1e3f;
  bool jumped_ = false;       // in the air because of a jump
  // A body seen from outside: speeds up, brakes and turns by itself.
  WalkBody body_;
  SwimBody water_;
  // Out of the water over an edge.
  struct Climb {
    float left = 0.0f, top = 0.0f;  // seconds it may still take, and the height of the edge
    glm::vec3 way{0.0f};
    bool over = false;              // the feet are above the edge
  } climb_;
  WaterTrail trail_;
  glm::vec2 rest_{0.0f};  // where the player is in the water at rest
  float stroke_ = 0.0f;   // strokes and steps made in the water
  float splash_ = 0.0f;   // m/s of the last fall into it, until the water has noticed
  float prone_ = 0.0f, lean_ = 0.0f;  // the drawn body: 1 stretched out, and degrees it points upwards
  float prevYaw_ = 0.0f;
  float arm_ = 0.0f;
  bool bodyHidden_ = false, placed_ = false;
  bool crouchToggled_ = false;
  bool crouched_ = false;
  bool sprinting_ = false;
  bool dashToggled_ = false;  // the stick pressed down: until it is let go
  int airJumps_ = 0;          // done since the ground
  float top_ = 0, drop_ = 0;  // highest feet in the air, and how far the last fall went
  float stunned_ = 0;         // seconds left of a hard landing
  bool turning_ = false;      // on the spot, after the view
  // Camera
  bool firstPerson_ = false, aiming_ = false;
  float shoulder_ = 1, side_ = 0, aimBlend_ = 0;
  float shake_ = 0, shakeTime_ = 1e3f, bobWay_ = 0;
  glm::vec3 focus_{0.0f};     // feet as the camera follows them
  glm::vec2 look_{0.0f};      // yaw and pitch shown
  bool looks_ = false;
  float crouchBlend_ = 0.0f;  // eye: 0 standing .. 1 crouched
  float sprintBlend_ = 0.0f;  // FOV kick
  StaminaState stamina_;
  int logFrame_ = 0;
};

// Whether any key or gamepad button bound to `action` in `map` is held / went down this frame.
bool ActionDown(const App& app, const InputMap& map, const std::string& action);
bool ActionPressed(const App& app, const InputMap& map, const std::string& action);

}  // namespace cave
