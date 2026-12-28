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
// cache).

#include <engine/scene/ActorInstance.h>
#include <engine/scene/LevelMotion.h>
#include <engine/scene/Motion.h>
#include <game/ActorAsset.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cave {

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
// Nodes of a list variable. All of them name the variable as Get and Set do.
inline bool IsListNode(Operation op) {
  return op==Operation::ForEach || (op>=Operation::ListAdd && op<=Operation::ListTagged);
}
inline bool IsVariable(Operation op) {
  return op==Operation::GetVariable || op==Operation::SetVariable || IsListNode(op);
}
inline bool IsLoop(Operation op) { return op==Operation::Repeat || op==Operation::ForEach; }
inline constexpr const char* loopSignals[]{"Each","Done"};
inline constexpr const char* hitOutputs[]{"Actor","Speed","Point","Normal"};
// White outputs of a node, 0 when it has none.
int ExecOutputs(const BehaviorNode& node);
std::string NodeTitle(const BehaviorNode& node);
CardSpec DescribeCard(const BehaviorNode& node);
Port InputPort(const BehaviorNode& node, int pin);
inline Port OutputPort(const BehaviorNode& node,int signal) {
  if (!signal) return DescribeCard(node).output;
  if (node.op==Operation::ComponentWorld && signal>=1 && signal<=3) return Port::Vector;
  if (node.op==Operation::LineTrace && signal>=1 && signal<=5) {
    constexpr Port ports[]={Port::None,Port::ComponentRef,Port::Vector,Port::Vector,Port::Number,Port::Switch};
    return ports[signal];
  }
  if (node.op==Operation::Hit && signal>=1 && signal<=3) return signal==1 ? Port::Number : Port::Vector;
  if (node.op==Operation::ForEach && signal==1) return Port::Number;
  if (node.op!=Operation::Listen || signal<1 || signal>int(node.eventFields.size())) return Port::None;
  return node.eventFields[signal-1].type;
}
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
inline Behavior MovementBinding(uint64_t movement,uint64_t mesh) {
  Behavior g;
  g.name="Locomotion "+std::to_string(mesh);
  g.nodes.resize(3);
  auto& tick=g.nodes[0];
  tick.op=Operation::Tick; tick.x=40;tick.y=40;
  auto& read=g.nodes[1];
  read.op=Operation::ReadField;read.x=40;read.y=220;
  read.binding="CharacterMovement.groundSpeed";
  read.componentId=movement;
  auto& write=g.nodes[2];
  write.op=Operation::WriteField;write.x=390;write.y=40;
  write.binding="MeshPart.animSpeed";
  write.componentId=mesh;
  g.wires={{0,2,2},{1,2,0}};
  return g;
}
// How many white outputs a node has, less one, and what they are called.
int LastSignal(const BehaviorNode& node);
std::string SignalName(const BehaviorNode& node,int signal);
std::string CheckBehavior(const Behavior& graph, const ActorAsset& asset, std::vector<int>* order = nullptr);

struct FunctionSpec;
// Who is inside a trigger, in order. Zero is the player, an actor is its slot + 1.
struct Occupants {
  std::vector<int> slots;
  bool operator[](int slot) const { return std::binary_search(slots.begin(),slots.end(),slot); }
  void set(int slot)
  {
    const auto at=std::lower_bound(slots.begin(),slots.end(),slot);
    if (at==slots.end() || *at!=slot) slots.insert(at,slot);
  }
  void reset() { slots.clear(); }
  bool operator==(const Occupants&) const = default;
};
struct BehaviorRuntime {
  bool executing = false;  // a behavior never re-enters itself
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
    int ticket = 0;  // of the move this node started last
    unsigned events = 0;
    std::vector<int> body,after;  // of a loop: the nodes of every pass, and those worked out again after the last
  };
  std::vector<Inputs> inputs;
  std::vector<BoardValue> values;
  std::vector<float> time;
  struct Hit { int node; BoardValue point,normal,distance,success,component; };
  std::vector<Hit> hits;
  std::vector<uint8_t> fired;  // this dispatch: which nodes ran, and which of their white outputs
  std::vector<unsigned> signals;
};

// Something touched an actor or the player. Physics finds them, boards hear of them in the next step.
struct ActorHit {
  static constexpr int player=-1, world=-2;
  int other=world;   // slot of the other one
  float speed=0;     // m/s towards each other just before
  glm::vec3 point{},normal{0,1,0};  // the normal points away from the other one
};

struct LogicContext;
struct ActorState {
  bool alive=true;
  struct Argument {std::string name;Port type;BoardValue value;};
  struct Notice {
    std::string name;
    Port type;
    BoardValue payload;
    std::vector<Argument> arguments;
  };
  static constexpr size_t kInbox=4096;  // stops boards that answer each other for ever
  std::vector<Notice> inbox,delivery;
  std::vector<ActorHit> newHits,hits;  // found by physics, and those the boards see in this step
  float hitSpeed=1;  // of the hit a rule is answering
  std::vector<std::string> tags;  // of the placed actor, besides those of its asset
  bool HasTag(const std::string& tag) const;
  glm::vec3 moved{};  // m/s of the last step, however it was moved
  uint32_t random=1;
  int passes=0;  // of loops in this step
  int invocations=0;
  int holder=-2; // -1 player, -2 free, otherwise a world slot
  float carryDistance=1.25f;
  glm::vec3 velocity{},force{},impulse{};
  bool dynamicBody=false,simulating=false,collisionEnabled=true;
  int parentComponent=-1;
  Transform attachmentOffset; // legacy carry socket, independent of spatial links
  bool parented=false;
  Transform parentFrame;
  Transform RelativePose() const;
  void Rebase(const Transform& relative);
  void SetWorldPose(const Transform& world);
  Transform stepPose; // shared pre-step snapshot for other actors
  Transform local;
  std::vector<BehaviorRuntime> behaviors;
  std::vector<BoardValue> variables;
  std::vector<std::vector<BoardValue>> lists;  // one per variable, used by those that are lists
  uint32_t instance = 0;
  Mobility mobility = Mobility::Movable;
  bool castShadows = true;
  bool affectsGI=true, visibleInReflectionProbes=true;
  std::string name;
  ActorAsset asset;   // a copy: editing the asset mid-Play changes nothing here
  Transform base;     // where it was placed; Teleport / Translate move this
  bool visible = true;
  float speed = 1.0f;      // mover time scale (SetSpeed)
  float direction = 1.0f;  // -1 while reversed
  // How it goes over the ground, measured from where it really went.
  struct Going {
    float speed=0,rise=0;     // metres per second, along the ground and upwards
    bool ground=true,landed=false,known=false;
    float airSeconds=0,top=0; // since it left the ground, and the highest it was
    bool falling=false;       // jumped or fell, until it is on the ground again. A step down of a stair is no fall.
    glm::vec3 at{},way{};     // way: where it goes, length 1
    // As the body sees it. `directed`: it can walk sideways and backwards, so its moves follow the direction.
    float forward=0,side=0;   // metres per second, side to the right
    float turn=0,look=0;      // degrees per second to the left, degrees upwards
    float crouch=0;           // 0 standing, 1 crouched
    bool directed=false,hard=false;  // hard: the last landing was one
    bool swims=false;         // the water carries it
    int floats=0;             // move laid over states without one for water: 0 none, 1 floats, 2 swims
    float water=0;            // metres of water above the feet
    bool Falling() const { return falling; }
  } going;
  // Where the head and the eyes go. Without an order: to the player who comes near, the player's own to where the view goes.
  struct Looking {
    enum Way { Usual, Place, Nowhere } way=Usual;
    glm::vec3 at{0};
  } looking;
  bool watchesGround=false;   // its logic asks whether it stands on something
  bool inWater=false,playerInWater=false;  // as its boards know it
  std::vector<bool> lights;
  std::vector<MoverState> movers;  // one per component (unused for non-movers)
  std::vector<RuleState> rules;    // one per rule that runs

  // Placed transform plus what the movers add.
  Transform Pose() const;
};

// Takes down where the feet are now. After everything has moved, once per picture.
void Walk(ActorState& actor,glm::vec3 feet,bool ground,float dt);
// The final pose of every skeletal part, `body` for the parts of a player that hang on the feet.
// `carry` is the way the ground went. Drawing uses the result as it is.
struct Surroundings {
  FloorBelow floor;               // none: flat ground
  const glm::vec3* look=nullptr;  // what a head turns to, a place in the world
  float effort=0;                 // 1: out of breath
};
void PoseBodies(ActorState& actor,const Scene& scene,const glm::mat4& root,const glm::mat4* body,glm::vec3 carry,float dt,
                const Surroundings& around={});
// The ground for feet, without `self` and without other persons.
FloorBelow FloorFor(const LogicContext& context,const ActorState* self);
// One of the persons of assets/people.
bool IsPerson(const ActorState& actor);
bool SpeedIsWired(const ActorAsset& asset,uint64_t mesh);

// What the rules can see of the game each step.
class ActorWorld;
struct QueryHit {
  bool hit=false;
  int actor=-1,component=-1;
  float distance=0;
  glm::vec3 point{},normal{};
  bool Player() const;
};
inline constexpr int playerHit=-2;  // `component` of a hit on the player, who has no slot
inline bool QueryHit::Player() const { return hit && actor==-1 && component==playerHit; }
enum class RequestStatus {Rejected,Queued,Accepted};

// What boards ask of the player and of the level. They only write it down: the game does it after the step
// (Player::Obey), so no board sees a level that is half restarted.
struct GameOrders {
  struct Place { glm::vec3 feet{0}; std::optional<float> yaw; };
  std::optional<Place> teleport, checkpoint;
  std::optional<glm::vec3> launch;  // the new velocity, m/s
  float damage=0;
  bool respawn=false, restart=false;
};

struct LogicContext {
  ActorState* playerState=nullptr;
  GameOrders* orders=nullptr;
  bool respawned=false;  // the player came back in the last step
  glm::vec3 playerVelocity{0};
  float playerHealth=0;
  Transform playerView,playerBody;
  bool playerFrames=false;
  glm::vec3 eye{},forward{0,0,-1};
  std::function<QueryHit(glm::vec3,glm::vec3,float)> terrain;
  std::function<float(glm::vec3)> water;  // metres of water above a place, 0 without any
  // The same for a ball of this radius (the last number) on its way.
  std::function<QueryHit(glm::vec3,glm::vec3,float,float)> sweep;
  std::function<RequestStatus(ActorState&,const ActorState::Notice&)> nativeInteraction;
  const std::vector<ActorState>* actors = nullptr;
  std::vector<ActorState>* targets = nullptr;
  const std::vector<Object>* objects = nullptr;
  bool hasPlayer = false;
  bool interactPressed = false, interactReleased = false;
  float radius = .35f, height = 1.8f;
  glm::vec3 playerPosition{0.0f};
  // Whether a key of `action` in this actor's input map went down this step.
  std::function<bool(const ActorAsset& actor, const std::string& action)> pressed,down;
  const ActorBindings* playerBindings=nullptr;
  const std::vector<ActorInstance>* placements=nullptr;
  const std::vector<ActorAsset>* classes=nullptr;
  bool falling=false;     // the player is in the air
  float groundSpeed=0;    // of the player, metres per second
  float rise=0;           // of the player, metres per second upwards
  const struct Scene* scene=nullptr;
  ActorWorld* world=nullptr;
};

// channels: 1 the level, 2 actors, 4 trigger boxes, 8 the player.
QueryHit TraceScene(const LogicContext&,glm::vec3 start,glm::vec3 end,int channels=3,const ActorState* ignore=nullptr,float radius=0);
RequestStatus RequestUse(const LogicContext&,int target,int initiator,const std::string& verb);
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
void AppendActorDraws(const ActorAsset& asset, const glm::mat4& root, uint32_t instance, std::vector<ActorDraw>& out,
                      Mobility mobility=Mobility::Movable, bool castShadows=true,const Transform* body=nullptr,
                      bool affectsGI=true,bool visibleInReflectionProbes=true);
void AppendBakeDraws(const std::vector<ActorInstance>& placed, const std::vector<ActorAsset>& assets,
                     std::vector<ActorDraw>& out);

bool UsesBodyRoot(const std::vector<Component>& parts,int index);
uint64_t ParentId(const Component& part);
bool SetParent(std::vector<Component>& parts,int child,int parent);
glm::mat3 PartRotation(const std::vector<Component>& parts,int index,bool includeSelf);
glm::mat4 PartTransform(const std::vector<Component>& parts,int index,bool includeSelf=true);
// What a collision box of this part really is: a box, or the ball or cylinder that is drawn.
inline PrimitiveShape SolidShape(const MeshPart& part)
{
  return part.roundCollision && part.model.empty() && part.shape!=PrimitiveShape::Plane ? part.shape : PrimitiveShape::Box;
}
Light NestedLight(const std::vector<Component>& parts,int index,const Transform& root);
Light AttachedLight(const LightComponent& light, const Transform& root);
void AppendActorLights(const ActorAsset& asset, const Transform& root,
                       const std::vector<bool>* enabled, std::vector<Light>& out,const Transform* body=nullptr);

// A touch as physics reports it. `a` and `b` are actor instance ids, or kPlayer / kLevel.
struct BodyHit {
  static constexpr int64_t kPlayer=-1, kLevel=-2;
  int64_t a=kLevel,b=kLevel;
  float speed=0;
  glm::vec3 point{},normal{0,1,0};  // from b to a
};

class ActorWorld {
public:
  static constexpr size_t kMaxLog = 64;
  static constexpr float kMaxStep = 0.1f;  // a longer frame is clamped, not caught up

  // Spawns every enabled instance whose asset exists (kind Object). Starts from
  // the authored state every time.
  void Begin(const std::vector<ActorInstance>& instances, const std::vector<ActorAsset>& assets, const LogicContext& context = {});
  void End();
  bool Running() const { return running_; }

  // The same numbers from Random in every run with the same seed (automated runs, tests).
  void SeedRandom(uint32_t seed) { randomSeed_=seed; }

  // Rules first (they see the pose of the previous step), then movers.
  void Step(float dt, const LogicContext& context);
  // Tells both sides of each touch. Their boards hear of it in the next step.
  void Deliver(const std::vector<BodyHit>& hits, ActorState* player);

  // The persons take their final pose, after physics moved what it moves.
  void PoseBodies(const LogicContext& context,float dt);

  // A slot belongs to one actor while it lives. It is given to another only after
  // every board has forgotten the first one (ForgetRetired).
  int QueueSpawn(const ActorAsset&,const Transform&,const LogicContext&);
  bool QueueDestroy(int slot);
  const LevelMotion& Motion() const {return motion_;}
  bool ResolveParents(const LogicContext& context,bool afterPhysics=false);
  bool Attach(ActorState& child,int parent,int component,const LogicContext& context,
              const std::string& rule,const Transform& offset={});
  void Detach(ActorState& child);
  int ParentSlot(const ActorState& child) const;
  int ChildSlot(int parent,int index,int& count) const;
  int RootSlot(int slot) const;
  void CollectBoxes(std::vector<MovingBox>& out) const;
  std::vector<ActorState>& RuntimeTargets() { return actors_; }
  const std::vector<ActorState>& Actors() const { return actors_; }
  void Collect(std::vector<ActorDraw>& out) const;
  void Report(std::string line);
  // Lines written by Log actions, oldest first (the last kMaxLog).
  const std::vector<std::string>& Log() const { return log_; }

private:


  LevelMotion motion_;
  void InstallParents(const LogicContext& context);
  void PublishActor(int slot);
  ActorState* LiveActor(LevelKey key,MotionNode& node);
  struct Newcomer { int slot; ActorState actor; };
  std::vector<Newcomer> pending_;
  std::vector<int> retiring_;       // destroyed in this step
  struct Retired { int slot; int steps; LevelKey key; };
  std::vector<Retired> retired_;    // gone, but a board may still remember it
  std::vector<int> free_;           // ready for a new actor
  int appended_=0;                  // newcomers without a free slot
  float lastStep_=0;
  void ForgetRetired(ActorState* player);
  void Welcome(ActorState& actor,const LogicContext& context);
  uint32_t randomSeed_=1;
  uint32_t nextId_=0xffffffffu;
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
  ActorState& MutableState() {return state_;}
  const ActorState& State() const { return state_; }
  // Lines written by Log actions, oldest first (the last ActorWorld::kMaxLog).
  const std::vector<std::string>& Log() const { return log_; }

private:
  ActorState state_;
  std::vector<std::string> log_;
  bool running_ = false;
};

}  // namespace cave
