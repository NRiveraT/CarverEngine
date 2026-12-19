#pragma once
// Object actors at run time: the actors placed in a level (Scene::actors),
// moved by their Mover parts and driven by their logic boards while in Play.
// The player's own logic board is run by PlayerLogic, at the end.
//
// The authored data is never touched: Begin copies the instances and their
// assets, Step changes only the copies, End drops them. Leaving Play therefore
// restores the edit state by construction, and nothing here changes
// Scene::objects, so playing never invalidates baked lighting.
//
// CPU only (no App, GPU or physics): input and the player's position come in
// through LogicContext, and the result goes out as ActorDraw records, which
// the app turns into runtime draw items (probe-lit, outside the static surface
// cache). Bounded: at most kMaxActors actors, LogicBoard::kMaxRules rules each.

#include <engine/scene/ActorInstance.h>
#include <game/ActorAsset.h>

#include <functional>
#include <bitset>
#include <string>
#include <vector>

namespace cave {

// One primitive to draw this frame.
struct ActorDraw {
  uint32_t instance = 0;  // ActorInstance::id
  PrimitiveShape shape = PrimitiveShape::Box;
  glm::mat4 model{1.0f};
  glm::vec3 albedo{0.6f};
  std::string material, modelAsset;
};

// How far along its travel a mover is after `time` seconds: 0 at the start,
// 1 at the far end. PingPong goes there and back; Loop jumps back to 0.
float MoverFraction(const Mover& mover, float time);

struct MoverState {
  bool moving = false;
  float time = 0.0f;  // seconds along the cycle; runs backwards while reversed
};

struct RuleState {
  float timer = 0.0f;
  bool done = false;    // PlayStart and one-shot timers: already fired
  bool inside = false;  // the player was within the radius last step
};


inline bool OverlapEvent(Operation op) {
  return op==Operation::OverlapBegin || op==Operation::OverlapEnd;
}
inline bool VolumeEvent(Operation op) {
  return op==Operation::OverlapBegin || op==Operation::OverlapEnd ||
         op==Operation::Interact || op==Operation::InteractEnd;
}
inline constexpr const char* tweenCommands[]{"Forward","Reverse","Toggle","Pause","Restart","Resume","Stop"};
inline constexpr const char* tweenSignals[]{"Update","Started","Loop","Finished","Paused","Stopped","Reversed"};
struct CardSpec { const char* label; Port input, output; };
bool RenameVariable(LogicBoard& board,uint64_t id,const std::string& name);
inline bool IsVariable(Operation op) {
  return op==Operation::GetVariable || op==Operation::SetVariable;
}
std::string NodeTitle(const BehaviorNode& node);
CardSpec DescribeCard(const BehaviorNode& node);
Port InputPort(const BehaviorNode& node, int pin);
bool CanAddOperation(const ActorAsset& actor, Operation op);
bool HasExecution(const BehaviorNode& node);
bool IsEvent(Operation op);
struct BoardValue {
  Transform pose;
  float number = 0;
  bool valid = false;
  bool missing = false;
  int component = -1;
  int actorIndex = -1;
};
struct BoardField {
  std::string key, owner, label, category;
  Port type;
  bool writable;
  std::function<void(Component&, BoardValue&, bool, unsigned)> access;
};
const std::vector<BoardField>& BoardFields();
const BoardField* FieldFor(const BehaviorNode& node);
std::vector<BehaviorNode> NodePalette(const ActorAsset& actor, bool contextual, Port from = Port::None,
                                      const std::string& fromClass = {});
ActorAsset MakeLightRig();
std::string CheckBehavior(const Behavior& graph, const ActorAsset& asset, std::vector<int>* order = nullptr);

struct FunctionSpec;
// Slot zero is the player. Other slots are stable for one Play session.
using Occupants=std::bitset<257>;
struct BehaviorRuntime {
  struct Sensor { Occupants current,previous; };
  std::vector<Sensor> sensors;
  std::vector<int> order;
  unsigned subscriptions = 0;
  struct Inputs {
    int wire[BehaviorNode::pinCount];
    Inputs() { for (int& index : wire) index = -1; }
    int component = -1, actorIndex = -1;
    bool resolved = false;
    bool inside = false, interacting = false;
    int sensor=-1, variable=-1;
    struct Motion {
      float phase = 0;
      int direction = 1, loops = 0;
      bool reversed=false, emitPause=false;
      bool active = false, started = false, paused = false, stopped = false;
    } motion;
    const BoardField* field = nullptr;
    const struct FunctionSpec* function = nullptr;
    int graph = -1, output = -1;
    unsigned events = 0;
  };
  std::vector<Inputs> inputs;
  std::vector<BoardValue> values;
  std::vector<float> time;
};

struct ActorState {
  Transform stepPose; // shared pre-step snapshot for other actors
  Transform local;
  std::vector<BehaviorRuntime> behaviors;
  std::vector<BoardValue> variables;
  uint32_t instance = 0;
  std::string name;
  ActorAsset asset;   // a copy: editing the asset mid-Play changes nothing here
  Transform base;     // where it was placed; Teleport / Translate move this
  bool visible = true;
  float speed = 1.0f;      // mover time scale (SetSpeed)
  float direction = 1.0f;  // -1 while reversed
  std::vector<bool> lights;
  std::vector<MoverState> movers;  // one per component (unused for non-movers)
  std::vector<RuleState> rules;    // one per rule that runs

  // Placed transform plus what the movers add.
  Transform Pose() const;
};

// What the rules can see of the game each step.
struct LogicContext {
  const std::vector<ActorState>* actors = nullptr;
  std::vector<ActorState>* targets = nullptr;
  const std::vector<Object>* objects = nullptr;
  bool hasPlayer = false;
  bool interactPressed = false, interactReleased = false;
  float radius = .35f, height = 1.8f;
  glm::vec3 playerPosition{0.0f};
  // Whether a key of `action` in this actor's input map went down this step.
  std::function<bool(const ActorAsset& actor, const std::string& action)> pressed;
  const ActorBindings* playerBindings=nullptr;
  const std::vector<ActorInstance>* placements=nullptr;
  const std::vector<ActorAsset>* classes=nullptr;
};

const ActorSlot* FindSlot(const ActorAsset&,uint64_t);
bool SlotAccepts(const ActorSlot&,const Component&);
struct Scene;
struct ActorIssue {
  uint32_t instance=0;
  std::string asset,behavior,message;
  int node=-1;
  std::string Text() const;
};
std::vector<ActorIssue> ValidateActors(const Scene&,const std::vector<ActorAsset>&,const ActorAsset* player=nullptr);
const ActorAsset* FindActorAsset(const std::vector<ActorAsset>& assets, const std::string& name);

// The visible mesh parts of an actor at `root` (edit view, previews and Play).
void AppendActorDraws(const ActorAsset& asset, const glm::mat4& root, uint32_t instance, std::vector<ActorDraw>& out);

uint64_t ParentId(const Component& part);
bool SetParent(std::vector<Component>& parts,int child,int parent);
glm::mat3 PartRotation(const std::vector<Component>& parts,int index,bool includeSelf);
glm::mat4 PartTransform(const std::vector<Component>& parts,int index,bool includeSelf=true);
Light NestedLight(const std::vector<Component>& parts,int index,const Transform& root);
Light AttachedLight(const LightComponent& light, const Transform& root);
void AppendActorLights(const ActorAsset& asset, const Transform& root,
                       const std::vector<bool>* enabled, std::vector<Light>& out);

class ActorWorld {
public:
  static constexpr size_t kMaxActors = 256;
  static constexpr size_t kMaxLog = 64;
  static constexpr float kMaxStep = 0.1f;  // a longer frame is clamped, not caught up

  // Spawns every enabled instance whose asset exists (kind Object). Starts from
  // the authored state every time.
  void Begin(const std::vector<ActorInstance>& instances, const std::vector<ActorAsset>& assets, const LogicContext& context = {});
  void End();
  bool Running() const { return running_; }

  // Rules first (they see the pose of the previous step), then movers.
  void Step(float dt, const LogicContext& context);

  void CollectBoxes(std::vector<glm::mat4>& out) const;
  std::vector<ActorState>& RuntimeTargets() { return actors_; }
  const std::vector<ActorState>& Actors() const { return actors_; }
  void Collect(std::vector<ActorDraw>& out) const;
  // Lines written by Log actions, oldest first (the last kMaxLog).
  const std::vector<std::string>& Log() const { return log_; }

private:


  std::vector<ActorState> actors_;
  std::vector<std::string> log_;
  bool running_ = false;
};

// The player's logic board at run time, and which of its Light components are
// on. The player is not placed in a level, so it is not in ActorWorld; this
// runs the same rules for it (game/Player.cpp steps it in Play), limited to
// what LogicEventAllowed / LogicActionAllowed give the player:
//   events   PlayStart, Timer, ActionPressed (keys in the player's input map)
//   actions  Log, SetPlayerLight, TogglePlayerLight
// The asset is only read. CPU only, like ActorWorld.
class PlayerLogic {
public:
  // From the authored state: every light as its startEnabled says, no rule fired yet.
  void Begin(const ActorAsset& player,const LogicContext& context = {});
  void End();
  bool Running() const { return running_; }

  // Each light's own toggleAction first, then the rules in order. Begins by
  // itself when not running, or when the player's parts or rules were changed.
  void Step(const ActorAsset& player, float dt, const LogicContext& context);

  // One entry per component of the player; true for a Light that is on.
  const std::vector<bool>& Lights() const { return state_.lights; }
  const ActorState& State() const { return state_; }
  // Lines written by Log actions, oldest first (the last ActorWorld::kMaxLog).
  const std::vector<std::string>& Log() const { return log_; }

private:
  ActorState state_;
  std::vector<std::string> log_;
  bool running_ = false;
};

}  // namespace cave
