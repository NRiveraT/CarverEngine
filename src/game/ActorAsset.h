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
#include <engine/reflect/Reflect.h>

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
};
BOOST_DESCRIBE_STRUCT(CapsuleSection, (), (radius, height, stepHeight, maxSlopeDeg))

struct WalkSection {
  float speed = 2.5f;       // m/s
  float airControl = 1.0f;  // 0: no steering in the air, 1: full
  ActionRef forward{"MoveForward"};
  ActionRef back{"MoveBack"};
  ActionRef left{"MoveLeft"};
  ActionRef right{"MoveRight"};
};
BOOST_DESCRIBE_STRUCT(WalkSection, (), (speed, airControl, forward, back, left, right))

struct JumpSection {
  bool enabled = true;
  float height = 1.0f;  // m
  ActionRef action{"Jump"};
};
BOOST_DESCRIBE_STRUCT(JumpSection, (), (enabled, height, action))

struct SprintSection {
  bool enabled = true;
  float speed = 4.5f;      // m/s
  float fovKickDeg = 6.0f;  // wider view while sprinting
  ActionRef action{"Sprint"};
};
BOOST_DESCRIBE_STRUCT(SprintSection, (), (enabled, speed, fovKickDeg, action))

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

// Serialized separately from editable fields so the inspector cannot change identity.
uint64_t NewComponentId();
struct CharacterMovement {
  static constexpr const char* kType = "CharacterMovement";
  static constexpr const char* kLabel = "Character Movement";
  static constexpr bool kUnique = true;
  static constexpr bool kRequired = true;
  uint64_t componentId = NewComponentId();
  std::string name = "Movement";
  float groundSpeed=0; // runtime only
  CapsuleSection capsule;
  WalkSection walk;
  JumpSection jump;
  SprintSection sprint;
  CrouchSection crouch;
  StaminaSection stamina;
};
BOOST_DESCRIBE_STRUCT(CharacterMovement, (), (name, capsule, walk, jump, sprint, crouch, stamina))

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
};
BOOST_DESCRIBE_STRUCT(PlayerCamera, (), (name, eyeHeight, fovDeg, mouseSensitivity, invertY, offsetX, offsetZ))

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
  std::string model, modelId;
  bool visible = true;
  bool triggerBox = false, collisionBox = false, overlapBox = false;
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
  glm::mat4 socketPose{1};
  glm::vec3 rootDelta{};
  Mobility mobility = Mobility::Static;
  bool castShadows = true;
  bool affectsGI=true, visibleInReflectionProbes=true;
};
BOOST_DESCRIBE_STRUCT(MeshPart, (), (name, shape, offset, rotationDeg, scale, albedo, visible, material, model, modelId, triggerBox, collisionBox, overlapBox, mobility, castShadows, pose,stateSignal,animSpeed,aimPitch,layerWeight,ikWeight,ikTarget,playRate,paused,simulatePhysics,fixedRotation,lockX,lockY,lockZ,lockPitch,lockYaw,lockRoll,massKg,friction,restitution,gravityFactor,linearDamping,angularDamping,affectsGI,visibleInReflectionProbes))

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
enum class LogicEventType { PlayStart, Timer, ActionPressed, PlayerEnter, PlayerLeave };
BOOST_DESCRIBE_ENUM(LogicEventType, PlayStart, Timer, ActionPressed, PlayerEnter, PlayerLeave)

struct LogicEventNode {
  LogicEventType type = LogicEventType::PlayStart;
  float seconds = 1.0f;  // Timer
  bool repeat = true;    // Timer
  ActionRef action;      // ActionPressed (keys in the actor's own input map)
  float radius = 2.0f;   // PlayerEnter / PlayerLeave: metres from the actor (object actors only)
};
BOOST_DESCRIBE_STRUCT(LogicEventNode, (), (type, seconds, repeat, action, radius))

enum class LogicActionType {
  SetMoving, ToggleMoving, ReverseMover, SetSpeed, SetVisible, ToggleVisible, Teleport, Translate, Log,
  SetPlayerLight, TogglePlayerLight  // legacy serialized names for shared light actions
};
BOOST_DESCRIBE_ENUM(LogicActionType, SetMoving, ToggleMoving, ReverseMover, SetSpeed, SetVisible, ToggleVisible, Teleport, Translate, Log,
                    SetPlayerLight, TogglePlayerLight)

struct LogicActionNode {
  LogicActionType type = LogicActionType::ToggleMoving;
  bool flag = true;         // SetMoving, SetVisible, SetPlayerLight (on)
  float number = 1.0f;      // SetSpeed: mover time scale
  glm::vec3 vector{0.0f};   // Teleport: world position; Translate: world offset (m)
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
  SetRelative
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
  BOOST_DESCRIBE_PP_FOR_EACH(BOOST_DESCRIBE_ENUM_ENTRY, Operation, SetRelative)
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
BOOST_DESCRIBE_STRUCT(BehaviorNode, (), (op,x,y,type,binding,value,alternate,end,target,componentId,instanceId,first,second,third,splitInputs,targetAsset,findName,repeats,easing,pingPong,occupancyEdge,excludeMatch,slotId,definitionNode,payloadName,eventFields))
struct Behavior {
  static constexpr int limit = 48;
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
};
BOOST_DESCRIBE_STRUCT(BoardVariable, (), (id,name,type,owner,initial,initialActor,initialComponent,initialAsset,initialPlayer,slotId))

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
  // Behaviors and variables have no count limit. In a step, one that listens
  // for nothing that happened costs a bit test.
  std::vector<BoardVariable> variables;
  std::vector<Behavior> behaviors;
  // Stops a runaway tree of function calls. Far above what a board needs.
  static constexpr int maxCalls = 4096;  // received by one actor in one step
  // What runs: rules and actions past these are kept in the file but ignored.
  static constexpr size_t kMaxRules = 32;
  static constexpr size_t kMaxActions = 8;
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
