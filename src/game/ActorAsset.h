#pragma once
// An actor asset: a named set of components plus an input map, assembled in
// the editor (live/PlayerEditor) and saved as assets/<name>.actor.json. The
// player is the first one (assets/player.actor.json, shared by every level).
//
// A component is a *part* of the actor (the camera, a light; later a mesh, a
// sound source). Abilities that share one state are *settings of one part*:
// walking, jumping, sprinting and crouching all drive one velocity and one
// capsule, so they are sections of Character Movement, each with its own
// on/off, as in Unreal's CharacterMovementComponent. Components are plain
// described structs in a std::variant; no ECS.
//
// Adding a component type: a described struct with kType / kLabel / kUnique /
// kRequired, added to Component below, plus its runtime in game/Player.cpp.

#include <engine/PlayerDims.h>
#include <engine/scene/Light.h>
#include <engine/scene/Object.h>
#include <engine/scene/States.h>
#include <engine/reflect/Reflect.h>

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace cave {

// What an actor is: the player (one, shared by every level) or an ordinary
// object placed in levels (Scene::actors). Component availability is checked separately.
enum class ActorKind { Player, Object };
BOOST_DESCRIBE_ENUM(ActorKind, Player, Object)

// An input action, by name ("Jump"); its keys are in the actor's InputMap.
struct ActionRef {
  std::string name;
  bool operator==(const ActionRef&) const = default;
};
void to_json(json& j, const ActionRef& a);
void from_json(const json& j, ActionRef& a);

// One key for one action. Keys are SDL scancode names ("W", "Space",
// "Left Shift") or "Mouse Left" / "Mouse Right" / "Mouse Middle".
struct InputBinding {
  std::string action;
  std::string key;
};
BOOST_DESCRIBE_STRUCT(InputBinding, (), (action, key))

struct InputMap {
  std::vector<InputBinding> bindings;  // an action may have several keys
};
BOOST_DESCRIBE_STRUCT(InputMap, (), (bindings))

// --- Character Movement ------------------------------------------------------
struct CapsuleSection {
  float radius = 0.35f;
  float height = 1.8f;
  float stepHeight = 0.4f;   // the highest step walked up
  float maxSlopeDeg = 35.0f;
  float slide = 1.0f;        // on steeper ground: 0 stands there, 1 slides down as on ice
  float massKg = 70.0f;      // presses on what it stands on
  float pushForce = 100.0f;  // N, against loose things in the way
};
BOOST_DESCRIBE_STRUCT(CapsuleSection, (), (radius, height, stepHeight, maxSlopeDeg, slide, massKg, pushForce))

// Which way the body looks when it is seen from outside. From the eyes it always looks with the camera.
enum class Facing { Walk, Look, Aim };  // where it walks, where you look, where you look only while aiming
BOOST_DESCRIBE_ENUM(Facing, Walk, Look, Aim)

struct WalkSection {
  float speed = 2.5f;       // m/s
  float airControl = 1.0f;  // 0: no steering in the air, 1: full
  // For a body that is seen from outside. 0: at full speed, stopped and turned at once, as with a view from the eyes.
  float acceleration = 0.0f;  // m/s per second
  float braking = 0.0f;       // m/s per second
  float turnSpeedDeg = 0.0f;  // degrees per second, 0: at once
  Facing facing = Facing::Walk;
  float backShare = 1.0f;     // backwards this part of the speed. Sideways half of the loss
  ActionRef forward{"MoveForward"};
  ActionRef back{"MoveBack"};
  ActionRef left{"MoveLeft"};
  ActionRef right{"MoveRight"};
};
BOOST_DESCRIBE_STRUCT(WalkSection, (), (speed, airControl, acceleration, braking, turnSpeedDeg, facing, backShare, forward, back, left, right))

struct JumpSection {
  bool enabled = true;
  float height = 1.0f;  // m
  float earlySeconds = 0.12f;  // a press this long before landing still jumps
  float lateSeconds = 0.10f;   // a press this long after the edge still jumps
  float tapShare = 1.0f;       // a short tap jumps this part of the height, 1: always the whole
  int airJumps = 0;            // more jumps before the ground is reached again
  float airJumpHeight = 0.8f;  // m
  ActionRef action{"Jump"};
};
BOOST_DESCRIBE_STRUCT(JumpSection, (), (enabled, height, earlySeconds, lateSeconds, tapShare, airJumps, airJumpHeight, action))

// The way up, down and onto the ground.
struct FallSection {
  float gravity = 9.81f;        // m/s per second
  float fallFactor = 1.0f;      // gravity on the way down, times this
  float maxSpeed = 0.0f;        // m/s downwards, 0: no limit
  float hardLandHeight = 0.0f;  // m, a fall from here is a hard landing. 0: never
  float hardLandSeconds = 0.5f; // stands still that long after it
};
BOOST_DESCRIBE_STRUCT(FallSection, (), (gravity, fallFactor, maxSpeed, hardLandHeight, hardLandSeconds))

struct SprintSection {
  bool enabled = true;
  float speed = 4.5f;      // m/s
  float fovKickDeg = 6.0f;  // wider view while sprinting
  ActionRef action{"Sprint"};
};
BOOST_DESCRIBE_STRUCT(SprintSection, (), (enabled, speed, fovKickDeg, action))

// Faster than sprint.speed, with a key of its own. In the window People: sprint is Run and this is Sprint.
struct DashSection {
  bool enabled = false;
  float speed = 5.5f;  // m/s
  ActionRef action{"Dash"};
};
BOOST_DESCRIBE_STRUCT(DashSection, (), (enabled, speed, action))

// Crouching swaps the capsule for a shorter one; standing up waits until
// there is room above.
struct CrouchSection {
  bool enabled = true;
  float height = 1.1f;      // capsule height crouched
  float eyeHeight = 0.95f;  // above the feet, crouched
  float speed = 1.3f;       // m/s
  float blendSeconds = 0.15f;  // eye moving between standing and crouched
  bool toggle = false;      // press to crouch / stand, instead of hold
  ActionRef action{"Crouch"};
};
BOOST_DESCRIBE_STRUCT(CrouchSection, (), (enabled, height, eyeHeight, speed, blendSeconds, toggle, action))

// Sprinting uses stamina; empty, sprinting stops until it is back to minToSprint.
struct StaminaSection {
  bool enabled = true;
  float max = 100.0f;
  float drainPerSecond = 20.0f;  // while sprinting (5 s from full)
  float regenPerSecond = 15.0f;
  float regenDelay = 1.0f;       // seconds after sprinting before it refills
  float minToSprint = 25.0f;     // after running out, sprint again from this much
  bool showBar = true;           // a bar at the bottom of the screen in Play while not full
};
BOOST_DESCRIBE_STRUCT(StaminaSection, (), (enabled, max, drainPerSecond, regenPerSecond, regenDelay, minToSprint, showBar))

// In water (engine/scene/Water.h). Where it is deep enough it carries the body, where it is shallow it only slows the legs.
// The keys are those for jump (up), crouch (down) and sprint (faster).
struct WaterSection {
  bool swims = true;      // off: walks on along the ground below
  float speed = 1.2f;     // m/s
  float fast = 2.0f;      // m/s
  float upDown = 1.1f;    // m/s
  float from = 0.72f;     // of the body's height: deeper water carries it
  float wade = 0.45f;     // walking speed left where the water nearly carries
  float rise = 0.5f;      // m/s upwards without a key. 0 stays, below 0 sinks
  float drag = 2.5f;      // per second, how quickly the speed follows the keys and fades
  float eyesOut = 0.12f;  // m the eyes are above calm water
  float climb = 0.6f;     // m above the water, the highest edge the body gets out onto
};
BOOST_DESCRIBE_STRUCT(WaterSection, (), (swims, speed, fast, upDown, from, wade, rise, drag, eyesOut, climb))

// What hits take away (Damage Player). At zero the player comes back at the last checkpoint.
struct HealthSection {
  float max = 100.0f;
  float regenPerSecond = 0.0f;  // 0: lost health stays lost until the player comes back
  float regenDelay = 3.0f;      // seconds after the last damage before it refills
  bool showBar = true;          // a bar at the bottom of the screen in Play while not full
};
BOOST_DESCRIBE_STRUCT(HealthSection, (), (max, regenPerSecond, regenDelay, showBar))

// Serialized separately from editable fields so the inspector cannot change identity.
uint64_t NewComponentId();
struct CharacterMovement {
  static constexpr const char* kType = "CharacterMovement";
  static constexpr const char* kLabel = "Character Movement";
  static constexpr bool kUnique = true;
  static constexpr bool kRequired = true;
  uint64_t componentId = NewComponentId();
  std::string name = "Movement";
  // Runtime only, readable by boards.
  float groundSpeed=0,verticalSpeed=0,airSeconds=0,currentHealth=0,waterDepth=0;
  bool onGround=true,falling=false,landed=false,swimming=false;
  glm::vec3 velocity{0};
  CapsuleSection capsule;
  WalkSection walk;
  JumpSection jump;
  FallSection fall;
  SprintSection sprint;
  DashSection dash;
  CrouchSection crouch;
  StaminaSection stamina;
  HealthSection health;
  WaterSection water;
};
BOOST_DESCRIBE_STRUCT(CharacterMovement, (), (name, capsule, walk, jump, fall, sprint, dash, crouch, stamina, health, water))

// --- Player Camera ------------------------------------------------------------
struct PlayerCamera {
  static constexpr const char* kType = "PlayerCamera";
  static constexpr const char* kLabel = "Player Camera";
  static constexpr bool kUnique = true;
  static constexpr bool kRequired = true;
  uint64_t componentId = NewComponentId();
  std::string name = "Camera";
  float offsetX=0,offsetZ=0;
  uint64_t parentId=0;
  bool viewAnchor=false; // runtime only
  glm::vec3 Position() const {return {offsetX,eyeHeight,offsetZ};}
  float eyeHeight = 1.65f;          // above the feet
  float fovDeg = 75.0f;
  float mouseSensitivity = 0.12f;   // degrees per pixel
  bool invertY = false;
  // Seen from outside: the camera hangs this far behind the eyes and comes closer where a wall is in the way.
  float armLength = 0.0f;   // m, 0: the view from the eyes
  float armSide = 0.4f;     // m to the right of the head
  float armUp = 0.0f;       // m above the eyes
  float wallGap = 0.18f;    // m the camera keeps from walls
  bool firstPerson = false; // begins with the view from the eyes, the view key changes it
  float eyeFovDeg = 75.0f;  // field of view from the eyes of a person with an arm
  float bob = 0.0f;         // 0..1, the head goes along with the steps in the view from the eyes
  float shake = 0.0f;       // 0..1 on a hard landing
  float placeSeconds = 0.0f;  // the camera follows the way this much later
  float turnSeconds = 0.0f;   // and the turning of the mouse
  float lookUpDeg = 89.0f, lookDownDeg = 89.0f;
  bool invertX = false;
  float stickSpeedDeg = 180.0f;  // degrees per second, the stick pushed all the way
  // Aiming: nearer, narrower, calmer.
  bool aim = false;
  float aimArm = 1.4f, aimSide = 0.5f, aimFovDeg = 45.0f, aimSeconds = 0.18f, aimSpeedShare = 0.6f;
  ActionRef viewAction{"View"}, shoulderAction{"Shoulder"}, aimAction{"Aim"};
};
BOOST_DESCRIBE_STRUCT(PlayerCamera, (), (name, eyeHeight, fovDeg, mouseSensitivity, invertY, offsetX, offsetZ, armLength, armSide,
  armUp, wallGap, firstPerson, eyeFovDeg, bob, shake, placeSeconds, turnSeconds, lookUpDeg, lookDownDeg, invertX, stickSpeedDeg,
  aim, aimArm, aimSide, aimFovDeg, aimSeconds, aimSpeedShare, viewAction, shoulderAction, aimAction))

// Every component type.
struct LightComponent : LightSettings {
  static constexpr const char* kType = "PlayerLight";
  static constexpr const char* kLabel = "Light";
  static constexpr bool kUnique = false;
  static constexpr bool kRequired = false;
  uint64_t componentId = NewComponentId();
  std::string name = "Light";
  LightType lightType = LightType::Spot;
  bool startEnabled = true;
  ActionRef toggleAction{"ToggleLight"};
  uint64_t parentId = 0;
  glm::vec3 offset{.12f, -.12f, -.1f};
  glm::vec3 rotationDeg{0};
  // Preserve the defaults of components saved before shared light settings.
  LightComponent() {
    color.rgb={1.f,.93f,.8f};
    intensity=65.f;
    range=18.f;
    spotAngleDeg=26.f;
    spotSoftness=.45f;
  }
};
using PlayerLight = LightComponent; // Compatibility with existing player code and saved type names.
BOOST_DESCRIBE_STRUCT(LightComponent, (), (name, lightType, startEnabled, toggleAction, offset, rotationDeg,
                                        color, intensity, range, spotAngleDeg, spotSoftness, castShadows, emitterRadius, lightsFog, fogScattering, heightFieldShadows))

// --- Object actors -------------------------------------------------------------
// A visible primitive, relative to the actor. Drawn as a runtime mesh: lit from
// the probe volume, never part of the static surface cache or the bake.
struct MeshPart {
  static constexpr const char* kType = "MeshPart";
  static constexpr const char* kLabel = "Mesh";
  static constexpr bool kUnique = false;
  static constexpr bool kRequired = false;
  uint64_t componentId = NewComponentId();
  std::string name = "Mesh";
  PrimitiveShape shape = PrimitiveShape::Box;
  uint64_t parentId = 0;
  glm::vec3 offset{0.0f};
  glm::vec3 rotationDeg{0.0f};
  glm::vec3 scale{1.0f};
  Color3 albedo{{0.85f, 0.45f, 0.2f}};
  std::string material;
  // On top of the material, here and by boards in Play.
  Color3 tint{{1,1,1}}, glow{{1,1,1}};
  float glowStrength = 0, materialGlow = 1, roughness = 1, slideU = 0, slideV = 0;
  std::string model, modelId;
  bool visible = true;
  bool triggerBox = false, collisionBox = false, overlapBox = false;
  bool roundCollision = false;  // a sphere rolls and a cylinder stands as what it is, not as its box
  JointPose pose;
  float stateSignal=0;
  float animSpeed=0,aimPitch=0,layerWeight=0,ikWeight=0,playRate=1;
  glm::vec3 ikTarget{};
  // The first collision box owns the actor's compound rigid body.
  bool simulatePhysics=false, fixedRotation=false;
  bool lockX=false,lockY=false,lockZ=false,lockPitch=false,lockYaw=false,lockRoll=false;
  float massKg=1, friction=.5f, restitution=.05f, gravityFactor=1, linearDamping=.05f, angularDamping=.05f;
  bool paused=false,restart=false,markerReached=false;
  float filteredSpeed=0;
  bool wiredSpeed=true;   // a board writes animSpeed. Otherwise it is the speed the actor really has
  float groundSpeed=0,verticalSpeed=0,airSeconds=0;
  bool onGround=true,falling=false,landed=false;
  glm::vec2 moving{},going{}; // metres per second to the right and forward of the body, as measured and followed softly
  float turning=0;            // degrees per second
  float yaw=1e9f;
  StateRun run;               // its states, layers, values and marks while the game runs
  std::shared_ptr<class BodyMotion> body; // of the running person, never shared with the authored part
  glm::mat4 socketPose{1};
  glm::vec3 rootDelta{};
  Mobility mobility = Mobility::Static;
  bool castShadows = true;
  bool affectsGI=true, visibleInReflectionProbes=true;
};
BOOST_DESCRIBE_STRUCT(MeshPart, (), (name, shape, offset, rotationDeg, scale, albedo, tint, glow, glowStrength, materialGlow, roughness, slideU, slideV, visible, material, model, modelId, triggerBox, collisionBox, overlapBox, roundCollision, mobility, castShadows, pose,stateSignal,animSpeed,aimPitch,layerWeight,ikWeight,ikTarget,playRate,paused,simulatePhysics,fixedRotation,lockX,lockY,lockZ,lockPitch,lockYaw,lockRoll,massKg,friction,restitution,gravityFactor,linearDamping,angularDamping,affectsGI,visibleInReflectionProbes))

enum class MoverMode { PingPong, Loop };
BOOST_DESCRIBE_ENUM(MoverMode, PingPong, Loop)

// Moves the whole actor in Play: along `travel` (metres, in the actor's own
// axes) and back, and/or spinning. No physics; the logic board starts, stops
// and reverses it.
struct Mover {
  static constexpr const char* kType = "Mover";
  static constexpr const char* kLabel = "Mover";
  static constexpr bool kUnique = false;
  static constexpr bool kRequired = false;
  uint64_t componentId = NewComponentId();
  std::string name = "Mover";
  bool startMoving = true;
  MoverMode mode = MoverMode::PingPong;
  glm::vec3 travel{3.0f, 0.0f, 0.0f};
  float seconds = 3.0f;  // one way
  bool smooth = true;    // ease in and out at the ends
  glm::vec3 spinDegPerSecond{0.0f};
};
BOOST_DESCRIBE_STRUCT(Mover, (), (name, startMoving, mode, travel, seconds, smooth, spinDegPerSecond))

using Component = std::variant<CharacterMovement, PlayerCamera, PlayerLight, MeshPart, Mover>;
// {"type": "<kType>", ...fields}
void to_json(json& j, const Component& c);
// False for an unknown type (the component is skipped when loading).
bool ComponentFromJson(const json& j, Component& c);

uint64_t ComponentId(const Component& c);
const char* ComponentType(const Component& c);
const char* ComponentLabel(const Component& c);
const std::string& ComponentName(const Component& c);
bool ComponentRequired(const Component& c);
bool ComponentUnique(const Component& c);

// --- Logic board ---------------------------------------------------------------
// Rules: "when <event> do <actions>". Each node is one described struct whose
// fields are its parameters (the editor shows only the ones its type uses), so
// a board saves with the actor and a node keeps its values when its type changes.
// Run in Play by game/Gameplay.h: ActorWorld for object actors, PlayerLogic for
// the player. Not every node suits both kinds: LogicEventAllowed and
// LogicActionAllowed below say which, for the editor and the runtime alike.
enum class LogicEventType { PlayStart, Timer, ActionPressed, PlayerEnter, PlayerLeave, Hit, PlayerRespawned };
BOOST_DESCRIBE_ENUM(LogicEventType, PlayStart, Timer, ActionPressed, PlayerEnter, PlayerLeave, Hit, PlayerRespawned)

struct LogicEventNode {
  LogicEventType type = LogicEventType::PlayStart;
  float seconds = 1.0f;  // Timer
  bool repeat = true;    // Timer
  ActionRef action;      // ActionPressed (keys in the actor's own input map)
  float radius = 2.0f;   // PlayerEnter / PlayerLeave: metres from the actor (object actors only)
  float speed = 1.0f;    // Hit: ignore softer ones (m/s towards each other)
  std::string who = "Player";  // Hit: "Player", "Anything", or a tag
};
BOOST_DESCRIBE_STRUCT(LogicEventNode, (), (type, seconds, repeat, action, radius, speed, who))

enum class LogicActionType {
  SetMoving, ToggleMoving, ReverseMover, SetSpeed, SetVisible, ToggleVisible, Teleport, Translate, Log,
  SetPlayerLight, TogglePlayerLight,  // legacy serialized names for shared light actions
  TeleportPlayer, LaunchPlayer, SetCheckpoint, RespawnPlayer, DamagePlayer, RestartLevel
};
BOOST_DESCRIBE_ENUM(LogicActionType, SetMoving, ToggleMoving, ReverseMover, SetSpeed, SetVisible, ToggleVisible, Teleport, Translate, Log,
                    SetPlayerLight, TogglePlayerLight, TeleportPlayer, LaunchPlayer, SetCheckpoint, RespawnPlayer, DamagePlayer, RestartLevel)

struct LogicActionNode {
  LogicActionType type = LogicActionType::ToggleMoving;
  bool flag = true;         // SetMoving, SetVisible, SetPlayerLight (on), DamagePlayer (times the speed of the hit)
  float number = 1.0f;      // SetSpeed: mover time scale; DamagePlayer: health taken
  glm::vec3 vector{0.0f};   // Teleport: world position; Translate: world offset (m); LaunchPlayer: m/s along the actor's axes
  std::string text;         // Log
  uint64_t componentId = 0;
  std::string target;       // SetPlayerLight / TogglePlayerLight: a Light component's name; empty: every light
};
BOOST_DESCRIBE_STRUCT(LogicActionNode, (), (type, flag, number, vector, text, target, componentId))

// Which nodes an actor of `kind` can use. The player has no movers or meshes
// and is never near itself; objects have no player lights. Log suits both.
// A rule whose event is not allowed never fires; an action that is not allowed
// does nothing.
bool LogicEventAllowed(ActorKind kind, LogicEventType type);
bool LogicActionAllowed(ActorKind kind, LogicActionType type);
// The action a new rule starts with.
LogicActionType DefaultLogicAction(ActorKind kind);

struct LogicRule {
  std::string name = "Rule";
  bool enabled = true;
  LogicEventNode event;
  std::vector<LogicActionNode> actions;
};
BOOST_DESCRIBE_STRUCT(LogicRule, (), (name, enabled, event, actions))

enum class Operation {
  Nearby, Timeline, Smooth, Interpolate, ApplyPose, Select, Intensity, Number, Multiply, Invert,
  BeginPlay, Tick, EndPlay, DeltaTime, SelfPosition, PlayerPosition, Point, Distance, AtMost, Input,
  Output, Print, ReadField, WriteField, Reference, Function, TargetTransform, Tween, OverlapBegin, OverlapEnd,
  Interact, InteractEnd, FilterActor, ActorPosition, GetVariable, SetVariable, SpawnActor, DestroyActor, ActorValid, SelfActor,
  FindActor, Entry, Call, Return, Listen, Emit, InlineFragment, TraceActor, TracePoint, TraceNormal,
  AddImpulse, AddForce, RequestInteraction, Hold, Release, IsHeld, InputAction, Branch, FindComponent, ComponentWorld,
  Attach, Detach, BodySwitch, LineTrace, AttachActor, ParentActor, RootActor, ChildActor, ChildCount, GetRelative,
  SetRelative,
  TeleportPlayer, LaunchPlayer, SetCheckpoint, RespawnPlayer, DamagePlayer, RestartLevel, PlayerRespawned, PlayerActor,
  ActorVelocity, Hit, HasTag, CountTagged, NearestTagged, Random, Repeat, ForEach, ListAdd, ListGet, ListSet, ListRemove,
  ListClear, ListCount, ListFind, ListTagged,
  PlayMove, StopMove, MoveTime, SetStateValue, SendSignal, OnMark,
  EnterWater, LeaveWater, WaterDepth
};
// Boost.Describe limits a single variadic list to 64 entries.
BOOST_DESCRIBE_ENUM_BEGIN(Operation)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, Nearby, Timeline, Smooth, Interpolate, ApplyPose, Select, Intensity, Number, Multiply, Invert)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, BeginPlay, Tick, EndPlay, DeltaTime, SelfPosition, PlayerPosition, Point, Distance, AtMost, Input)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, Output, Print, ReadField, WriteField, Reference, Function, TargetTransform, Tween, OverlapBegin, OverlapEnd)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, Interact, InteractEnd, FilterActor, ActorPosition, GetVariable, SetVariable, SpawnActor, DestroyActor, ActorValid, SelfActor)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, FindActor, Entry, Call, Return, Listen, Emit, InlineFragment, TraceActor, TracePoint, TraceNormal)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, AddImpulse, AddForce, RequestInteraction, Hold, Release, IsHeld, InputAction, Branch, FindComponent, ComponentWorld)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, Attach, Detach, BodySwitch, LineTrace, AttachActor, ParentActor, RootActor, ChildActor, ChildCount, GetRelative)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, SetRelative, TeleportPlayer, LaunchPlayer, SetCheckpoint, RespawnPlayer, DamagePlayer, RestartLevel, PlayerRespawned, PlayerActor, ActorVelocity)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, Hit, HasTag, CountTagged, NearestTagged, Random, Repeat, ForEach, ListAdd, ListGet, ListSet)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, ListRemove, ListClear, ListCount, ListFind, ListTagged)
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, PlayMove, StopMove, MoveTime, SetStateValue, SendSignal, OnMark, EnterWater, LeaveWater, WaterDepth)
BOOST_DESCRIBE_ENUM_END(Operation)

enum class Port { None, Switch, Number, Pose, Vector, Exec, ComponentRef, ActorRef };
BOOST_DESCRIBE_ENUM(Port, None, Switch, Number, Pose, Vector, Exec, ComponentRef, ActorRef)
struct Wire {
  int from = -1, to = -1;
  int pin = 0; // primary, second operand, execution
  unsigned fields = 511;
  int signal = 0;
};
BOOST_DESCRIBE_STRUCT(Wire, (), (from,to,pin,fields,signal))
struct PinDefault {
  float number = 0; // Switches use 0 or 1, as in BoardValue.
  Transform pose;
};
BOOST_DESCRIBE_STRUCT(PinDefault, (), (number,pose))

struct EventField {
  std::string name;
  Port type=Port::Number;
  PinDefault fallback;
};
BOOST_DESCRIBE_STRUCT(EventField, (), (name,type,fallback))

struct BehaviorNode {
  Operation op = Operation::Number;
  float x = 0, y = 0;
  uint64_t componentId = 0;
  uint32_t instanceId = 0;
  std::string targetAsset, findName;
  Port type = Port::Number;
  std::string binding;
  float value = 1, alternate = 0;
  Transform end;
  std::string target;
  PinDefault first, second, third;
  uint64_t slotId=0;
  unsigned splitInputs = 0;
  int repeats = 0, easing = 0;
  bool pingPong = false, occupancyEdge = false, excludeMatch = false;
  // 0..3 are the original socket IDs. Reserve nine scalar channels per data input.
  uint64_t definitionNode=0;
  std::string payloadName;
  std::vector<EventField> eventFields;
  std::vector<MoveMark> marks; // Play Move: each has its own output
  static constexpr int firstExtra=31, maxExtra=6, pinCount=firstExtra+maxExtra;
  static constexpr int child(int parent,int axis) { return 4+9*(parent == 3 ? 2 : parent)+axis; }
  static constexpr int parentOf(int pin) { return pin < 4 || pin>=firstExtra ? pin : pin >= 22 ? 3 : (pin-4)/9; }
  static constexpr int channel(int pin) { return (pin-4)%9; }
  static float& axisValue(Transform& t,int k) {
    return (k < 3 ? t.position : k < 6 ? t.rotationDeg : t.scale)[k%3];
  }
  bool split(int pin) const { return pin >= 0 && pin < 4 && (splitInputs & (1u<<pin)); }
  const PinDefault& defaultFor(int pin) const {
    if (pin>=firstExtra && pin-firstExtra<int(eventFields.size())) return eventFields[pin-firstExtra].fallback;
    return pin == 1 ? second : pin == 3 ? third : first;
  }
  PinDefault& defaultFor(int pin) {
    if (pin>=firstExtra && pin-firstExtra<int(eventFields.size())) return eventFields[pin-firstExtra].fallback;
    return pin == 1 ? second : pin == 3 ? third : first;
  }
  bool usesThreshold(int pin) const { return op == Operation::AtMost && pin == 1; }
};
BOOST_DESCRIBE_STRUCT(BehaviorNode, (), (op,x,y,type,binding,value,alternate,end,target,componentId,instanceId,first,second,third,splitInputs,targetAsset,findName,repeats,easing,pingPong,occupancyEdge,excludeMatch,slotId,definitionNode,payloadName,eventFields,marks))
struct Behavior {
  std::string name = "Behavior";
  std::vector<BehaviorNode> nodes;
  std::vector<Wire> wires;
  std::string fragmentId,fragmentBase;
  bool inlineOnly=false;
  std::vector<uint64_t> privateVariables;
  bool implicitTick = false; // compatibility with saved Phase 9 graphs
};
BOOST_DESCRIBE_STRUCT(Behavior, (), (name,nodes,wires,implicitTick,fragmentId,inlineOnly,privateVariables,fragmentBase))

struct BoardVariable {
  uint64_t id=NewComponentId();
  std::string name;
  Port type=Port::Number;
  std::string owner;
  PinDefault initial;
  uint32_t initialActor=0;
  uint64_t initialComponent=0;
  std::string initialAsset;
  bool initialPlayer=false;
  uint64_t slotId=0;
  bool list=false;  // holds many values of its type. Empty when Play starts
};
BOOST_DESCRIBE_STRUCT(BoardVariable, (), (id,name,type,owner,initial,initialActor,initialComponent,initialAsset,initialPlayer,slotId,list))

enum class SlotKind { Trigger, Component, Actor, Object };
BOOST_DESCRIBE_ENUM(SlotKind,Trigger,Component,Actor,Object)
struct ActorSlot {
  uint64_t id=NewComponentId();
  std::string name;
  SlotKind kind=SlotKind::Trigger;
  std::string owner; // required component type for Component slots
};
BOOST_DESCRIBE_STRUCT(ActorSlot, (), (id,name,kind,owner))

struct LogicBoard {
  // Behaviors, nodes, rules and variables have no count limit. In a step, a
  // behavior that listens for nothing that happened costs a bit test.
  std::vector<BoardVariable> variables;
  std::vector<Behavior> behaviors;
  // Stops a runaway tree of function calls. Far above what a board needs.
  static constexpr int maxCalls = 4096;  // received by one actor in one step
  // Stops a loop that would freeze the game.
  static constexpr int maxPasses = 100000;  // of all loops of one actor in one step
  // Stops a list that only ever grows before the memory is full.
  static constexpr size_t maxItems = 1000000;
  std::vector<LogicRule> rules;
  std::vector<ActorSlot> slots;
};
BOOST_DESCRIBE_STRUCT(LogicBoard, (), (rules, behaviors, variables, slots))

struct ActorAsset {
  std::string name = "Player";
  ActorKind kind = ActorKind::Player;
  InputMap input;
  std::vector<Component> components;
  LogicBoard logic;
  std::vector<std::string> tags;  // what boards can ask for: "Enemy", "Coin". A placed actor can add its own
  std::string category;           // of the Place panel. Empty: Actors
  // Disk load metadata only. Editor undo snapshots contain authored data.
  bool needsMigration=false;
};
void to_json(json& j, const ActorAsset& a);
void from_json(const json& j, ActorAsset& a);  // unknown component types are skipped (logged)

template <class T>
const T* Find(const ActorAsset& a)
{
  for (const Component& c : a.components)
    if (const T* t = std::get_if<T>(&c)) return t;
  return nullptr;
}
template <class T>
T* Find(ActorAsset& a)
{
  return const_cast<T*>(Find<T>(static_cast<const ActorAsset&>(a)));
}

// The default player: Character Movement, Player Camera and their keys. From
// a level's old "player" block (Scene::legacyPlayer) when given, so a level
// saved before actor assets plays the same.
ActorAsset MakeDefaultPlayer(const json& legacyPlayer = nullptr);
// A new object actor: one box mesh, nothing else.
ActorAsset MakeObjectActor(const std::string& name);
// The ready-made moving actor for checking runtime (probe) lighting in Play:
// a sphere going back and forth, paused and resumed with Interact (E).
ActorAsset MakeSecurityLight();
ActorAsset MakeMovingTestActor(const std::string& name = "Moving Test");
// A file name for an actor: letters, digits, '-' and '_' kept, the rest '_',
// lower case ("Moving Test" -> "moving_test"); "actor" when nothing is left.
std::string ActorFileStem(const std::string& name);
// Adds the default key for every action a component uses that has no key yet
// (e.g. after an update adds a section). Returns how many were added.
int AddMissingBindings(ActorAsset& a);
// The default key of a known action ("Jump" -> "Space"), or "".
const char* DefaultKey(const std::string& action);

// Actions a component uses (each ActionRef in it), in order.
std::vector<std::string> UsedActions(const ActorAsset& a);
// Every action: used ones first, then ones only in the input map.
std::vector<std::string> ActionNames(const ActorAsset& a);
// Keys bound to more than one action: key -> those actions.
std::vector<std::pair<std::string, std::vector<std::string>>> KeyConflicts(const InputMap& m);

PlayerDims PlayerDimsOf(const ActorAsset& a);

void MigrateActorBindings(ActorAsset& asset);
bool LoadActor(const std::string& path, ActorAsset& out, std::string* error = nullptr);
bool SaveActor(const std::string& path, const ActorAsset& a, std::string* error = nullptr);

}  // namespace cave
