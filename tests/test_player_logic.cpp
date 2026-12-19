// The player's logic board: which nodes the player may use, and PlayerLogic
// running them on its Light components. CPU only: no app, renderer, physics or
// lighting code.
#include <doctest/doctest.h>

#include <game/ActorAsset.h>
#include <game/Gameplay.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace cave;

namespace {

// The default player plus two lights with no toggle key of their own:
// "Torch" (on at start) and "Lantern" (off at start).
ActorAsset PlayerWithLights()
{
  ActorAsset a = MakeDefaultPlayer();
  PlayerLight lamp;
  lamp.name = "Torch";
  lamp.toggleAction.name.clear();
  a.components.push_back(lamp);
  lamp.name = "Lantern";
  lamp.startEnabled = false;
  a.components.push_back(lamp);
  return a;
}

LogicRule Rule(LogicEventType event, LogicActionType action, const std::string& target = {})
{
  LogicRule rule;
  rule.event.type = event;
  LogicActionNode node;
  node.type = action;
  node.target = target;
  rule.actions.push_back(node);
  return rule;
}

void Run(PlayerLogic& logic, const ActorAsset& player, float seconds, const LogicContext& context = {})
{
  const int steps = static_cast<int>(seconds * 60.0f + 0.5f);
  for (int i = 0; i < steps; ++i) logic.Step(player, 1.0f / 60.0f, context);
}

// Whether the light named `light` is on.
bool On(const PlayerLogic& logic, const ActorAsset& player, const std::string& light)
{
  for (size_t i = 0; i < player.components.size(); ++i) {
    const PlayerLight* lamp = std::get_if<PlayerLight>(&player.components[i]);
    if (lamp && lamp->name == light) return i < logic.Lights().size() && logic.Lights()[i];
  }
  return false;
}

// A key source where `action` went down this step when `down` is true.
LogicContext Keys(const std::string& action, const bool& down)
{
  LogicContext context;
  context.pressed = [action, &down](const ActorAsset&, const std::string& asked) { return down && asked == action; };
  return context;
}

}  // namespace

TEST_CASE("Player logic: the player gets start, timer and key events, Log and its light actions; objects get the rest")
{
  const ActorKind player = ActorKind::Player, object = ActorKind::Object;
  CHECK(LogicEventAllowed(player, LogicEventType::PlayStart));
  CHECK(LogicEventAllowed(player, LogicEventType::Timer));
  CHECK(LogicEventAllowed(player, LogicEventType::ActionPressed));
  CHECK_FALSE(LogicEventAllowed(player, LogicEventType::PlayerEnter));
  CHECK_FALSE(LogicEventAllowed(player, LogicEventType::PlayerLeave));

  CHECK(LogicActionAllowed(player, LogicActionType::Log));
  CHECK(LogicActionAllowed(player, LogicActionType::SetPlayerLight));
  CHECK(LogicActionAllowed(player, LogicActionType::TogglePlayerLight));
  CHECK(LogicActionAllowed(player, LogicActionType::ToggleMoving));
  CHECK(LogicActionAllowed(player, LogicActionType::SetVisible));
  CHECK_FALSE(LogicActionAllowed(player, LogicActionType::Teleport));

  CHECK(LogicActionAllowed(object, LogicActionType::Log));
  CHECK(LogicActionAllowed(object, LogicActionType::ToggleMoving));
  CHECK(LogicActionAllowed(object, LogicActionType::SetPlayerLight));
  CHECK(LogicActionAllowed(object, LogicActionType::TogglePlayerLight));

  // Nothing is orphaned: an object may use every event, and every action suits some kind.
  boost::mp11::mp_for_each<boost::describe::describe_enumerators<LogicEventType>>(
      [&](auto D) { CHECK(LogicEventAllowed(object, D.value)); });
  boost::mp11::mp_for_each<boost::describe::describe_enumerators<LogicActionType>>([&](auto D) {
    INFO(D.name);
    CHECK((LogicActionAllowed(player, D.value) || LogicActionAllowed(object, D.value)));
  });
  // A new rule starts with an action its actor can use.
  CHECK(LogicActionAllowed(player, DefaultLogicAction(player)));
  CHECK(LogicActionAllowed(object, DefaultLogicAction(object)));
  CHECK(LogicActionNode{}.type == DefaultLogicAction(object));  // what object boards have always started with
}

TEST_CASE("Player logic: a player board saves with the player and loads back; older actions load with no target")
{
  ActorAsset a = PlayerWithLights();
  LogicRule rule = Rule(LogicEventType::ActionPressed, LogicActionType::SetPlayerLight, "Torch");
  rule.name = "Torch off";
  rule.event.action.name = "Interact";
  rule.actions[0].flag = false;
  a.logic.rules.push_back(rule);

  json j = a;
  CHECK(j["kind"] == "Player");
  CHECK(j["logic"]["rules"][0]["actions"][0]["type"] == "SetPlayerLight");
  CHECK(j["logic"]["rules"][0]["actions"][0]["target"] == "Torch");
  const ActorAsset b = j.get<ActorAsset>();
  CHECK(json(b) == j);
  REQUIRE(b.logic.rules.size() == 1);
  CHECK(b.logic.rules[0].actions[0].target == "Torch");
  CHECK_FALSE(b.logic.rules[0].actions[0].flag);

  j["logic"]["rules"][0]["actions"][0].erase("target");  // a file from before light actions
  CHECK(j.get<ActorAsset>().logic.rules[0].actions[0].target.empty());
}

TEST_CASE("Player logic: lights begin as authored; PlayStart fires once and can set one light by name")
{
  ActorAsset player = PlayerWithLights();
  LogicRule start = Rule(LogicEventType::PlayStart, LogicActionType::SetPlayerLight, "Lantern");
  start.actions[0].flag = true;
  LogicActionNode log;
  log.type = LogicActionType::Log;
  log.text = "ready";
  start.actions.push_back(log);
  player.logic.rules.push_back(start);
  const json before = player;

  PlayerLogic logic;
  CHECK_FALSE(logic.Running());
  CHECK(logic.Lights().empty());
  logic.Begin(player);
  REQUIRE(logic.Running());
  REQUIRE(logic.Lights().size() == player.components.size());
  CHECK(On(logic, player, "Torch"));
  CHECK_FALSE(On(logic, player, "Lantern"));
  CHECK_FALSE(logic.Lights()[0]);  // not a light: never on

  Run(logic, player, 0.5f);
  CHECK(On(logic, player, "Torch"));  // not named: untouched
  CHECK(On(logic, player, "Lantern"));
  REQUIRE(logic.Log().size() == 1);  // once, not every step
  CHECK(logic.Log()[0] == "Player: ready");
  CHECK(json(player) == before);  // the asset is only read

  logic.Begin(player);  // Play again: from the authored state
  CHECK_FALSE(On(logic, player, "Lantern"));
  CHECK(logic.Log().empty());
  logic.End();
  CHECK_FALSE(logic.Running());
  CHECK(logic.Lights().empty());
}

TEST_CASE("Player logic: a repeating timer toggles every light; a one-shot timer fires once")
{
  ActorAsset player = PlayerWithLights();
  LogicRule blink = Rule(LogicEventType::Timer, LogicActionType::TogglePlayerLight);  // no target: all lights
  blink.event.seconds = 1.0f;
  player.logic.rules.push_back(blink);
  LogicRule once = Rule(LogicEventType::Timer, LogicActionType::Log);
  once.event.seconds = 0.5f;
  once.event.repeat = false;
  once.actions[0].text = "once";
  player.logic.rules.push_back(once);

  PlayerLogic logic;
  Run(logic, player, 0.9f);  // Step begins it by itself
  CHECK(logic.Running());
  CHECK(On(logic, player, "Torch"));
  CHECK_FALSE(On(logic, player, "Lantern"));
  Run(logic, player, 0.2f);  // 1.1 s
  CHECK_FALSE(On(logic, player, "Torch"));
  CHECK(On(logic, player, "Lantern"));
  Run(logic, player, 1.0f);  // 2.1 s
  CHECK(On(logic, player, "Torch"));
  CHECK_FALSE(On(logic, player, "Lantern"));
  REQUIRE(logic.Log().size() == 1);
  CHECK(logic.Log()[0] == "Player: once");
}

TEST_CASE("Player logic: a key event asks for the player's own action; the action gets a key; disabled rules do nothing")
{
  ActorAsset player = PlayerWithLights();
  LogicRule toggle = Rule(LogicEventType::ActionPressed, LogicActionType::TogglePlayerLight, "Torch");
  toggle.event.action.name = "Interact";
  player.logic.rules.push_back(toggle);
  LogicRule off = Rule(LogicEventType::ActionPressed, LogicActionType::SetPlayerLight, "Lantern");
  off.enabled = false;
  off.event.action.name = "Interact";
  player.logic.rules.push_back(off);

  // New players already have Interact. Exercise migration from an older
  // asset that has no binding yet, and ensure it is added exactly once.
  CHECK(AddMissingBindings(player)==0);
  std::erase_if(player.input.bindings,[](const InputBinding& b){ return b.action=="Interact"; });
  // The action is in use, so the Input tab lists it and it gets its default key.
  const auto used = UsedActions(player);
  CHECK(std::find(used.begin(), used.end(), "Interact") != used.end());
  CHECK(AddMissingBindings(player) == 1);
  CHECK(std::any_of(player.input.bindings.begin(), player.input.bindings.end(),
                    [](const InputBinding& b) { return b.action == "Interact" && b.key == "E"; }));

  PlayerLogic logic;
  std::string asked;
  bool down = false;
  LogicContext context;
  context.pressed = [&](const ActorAsset& actor, const std::string& action) {
    asked = actor.name + "/" + action;
    return down;
  };
  Run(logic, player, 0.2f, context);
  CHECK(asked == "Player/Interact");
  CHECK(On(logic, player, "Torch"));

  down = true;
  logic.Step(player, 1.0f / 60.0f, context);
  down = false;
  CHECK_FALSE(On(logic, player, "Torch"));
  Run(logic, player, 0.2f, context);  // not held: stays off
  CHECK_FALSE(On(logic, player, "Torch"));
  CHECK_FALSE(On(logic, player, "Lantern"));  // the disabled rule never ran

  Run(logic, player, 0.2f);  // no key source at all: nothing fires, nothing crashes
  CHECK_FALSE(On(logic, player, "Torch"));
}

TEST_CASE("Player logic: a light's own toggle action still works, and comes before the rules")
{
  ActorAsset player = PlayerWithLights();
  std::get<PlayerLight>(player.components[2]).toggleAction.name = "ToggleLight";  // Torch
  bool down = false;
  const LogicContext context = Keys("ToggleLight", down);

  PlayerLogic logic;
  Run(logic, player, 0.1f, context);
  CHECK(On(logic, player, "Torch"));
  down = true;
  logic.Step(player, 1.0f / 60.0f, context);
  down = false;
  CHECK_FALSE(On(logic, player, "Torch"));
  CHECK_FALSE(On(logic, player, "Lantern"));  // has no toggle action

  // A rule setting the light on the same action wins: it runs after the light's own toggle.
  LogicRule on = Rule(LogicEventType::ActionPressed, LogicActionType::SetPlayerLight, "Torch");
  on.event.action.name = "ToggleLight";
  player.logic.rules.push_back(on);
  logic.Begin(player);
  down = true;
  logic.Step(player, 1.0f / 60.0f, context);
  down = false;
  CHECK(On(logic, player, "Torch"));

  // Explicit rules override matching shortcuts so one key toggles once.
  player.logic.rules[0].actions[0].type = LogicActionType::TogglePlayerLight;
  logic.Begin(player);
  down = true;
  logic.Step(player, 1.0f / 60.0f, context);
  down = false;
  CHECK_FALSE(On(logic, player, "Torch"));
}

TEST_CASE("Player logic: nodes of the other kind do nothing, on the player and on objects")
{
  ActorAsset player = PlayerWithLights();
  LogicRule start = Rule(LogicEventType::PlayStart, LogicActionType::ToggleMoving);
  LogicActionNode node;
  node.type = LogicActionType::SetVisible;
  node.flag = false;
  start.actions.push_back(node);
  node.type = LogicActionType::Teleport;
  node.vector = {9, 9, 9};
  start.actions.push_back(node);
  node.type = LogicActionType::Log;
  node.text = "ok";
  start.actions.push_back(node);
  player.logic.rules.push_back(start);
  LogicRule enter = Rule(LogicEventType::PlayerEnter, LogicActionType::TogglePlayerLight);  // the player is never near itself
  enter.event.radius = 100.0f;
  player.logic.rules.push_back(enter);
  LogicRule missing = Rule(LogicEventType::PlayStart, LogicActionType::TogglePlayerLight, "No Such Light");
  player.logic.rules.push_back(missing);

  PlayerLogic logic;
  LogicContext context;
  context.hasPlayer = true;
  Run(logic, player, 0.5f, context);
  CHECK(On(logic, player, "Torch"));
  CHECK_FALSE(On(logic, player, "Lantern"));
  REQUIRE(logic.Log().size() == 1);  // the allowed action after the ignored ones still ran
  CHECK(logic.Log()[0] == "Player: ok");

  // An object actor carrying player light actions: they are skipped, the rest runs.
  ActorAsset box = MakeObjectActor("Box");
  LogicRule rule = Rule(LogicEventType::PlayStart, LogicActionType::TogglePlayerLight);
  node.type = LogicActionType::SetPlayerLight;
  rule.actions.push_back(node);
  node.type = LogicActionType::Log;
  node.text = "after";
  rule.actions.push_back(node);
  box.logic.rules.push_back(rule);
  ActorInstance placed;
  placed.id = 1;
  placed.name = "Placed";
  placed.asset = box.name;
  ActorWorld world;
  world.Begin({placed}, {box});
  world.Step(1.0f / 60.0f, {});
  REQUIRE(world.Actors().size() == 1);
  CHECK(world.Actors()[0].visible);
  REQUIRE(world.Log().size() == 1);
  CHECK(world.Log()[0] == "Placed: after");
}

TEST_CASE("Player logic: a changed player starts again; a player without lights or rules runs")
{
  ActorAsset player = PlayerWithLights();
  player.logic.rules.push_back(Rule(LogicEventType::PlayStart, LogicActionType::SetPlayerLight));  // every light on
  PlayerLogic logic;
  Run(logic, player, 0.1f);
  CHECK(On(logic, player, "Lantern"));

  PlayerLight extra;
  extra.name = "Spare";
  extra.startEnabled = false;
  player.components.push_back(extra);  // a part added: begun again from the new state, PlayStart included
  logic.Step(player, 1.0f / 60.0f, {});
  REQUIRE(logic.Lights().size() == player.components.size());
  CHECK(On(logic, player, "Spare"));

  const ActorAsset plain = MakeDefaultPlayer();  // no lights, an empty board
  PlayerLogic none;
  Run(none, plain, 0.5f);
  CHECK(none.Running());
  CHECK(none.Lights().size() == plain.components.size());
  CHECK(std::none_of(none.Lights().begin(), none.Lights().end(), [](bool on) { return on; }));
  CHECK(none.Log().empty());
}

TEST_CASE("Player logic: bounded: extra rules and actions are ignored, long frames are clamped, the log is capped")
{
  ActorAsset player = PlayerWithLights();
  LogicRule many = Rule(LogicEventType::PlayStart, LogicActionType::Log);
  for (size_t i = 0; i < LogicBoard::kMaxActions + 4; ++i) many.actions.push_back(many.actions[0]);
  player.logic.rules.push_back(many);
  PlayerLogic logic;
  logic.Step(player, 1.0f / 60.0f, {});
  CHECK(logic.Log().size() == LogicBoard::kMaxActions);

  player.logic.rules.clear();
  LogicRule spam = Rule(LogicEventType::Timer, LogicActionType::Log);
  spam.event.seconds = 0.05f;
  player.logic.rules.push_back(spam);
  logic.Begin(player);
  logic.Step(player, 1000.0f, {});  // a hitch: one clamped step, one timer firing
  CHECK(logic.Log().size() == 1);
  Run(logic, player, 5.0f);
  CHECK(logic.Log().size() == ActorWorld::kMaxLog);

  player.logic.rules.clear();
  for (size_t i = 0; i < LogicBoard::kMaxRules + 5; ++i) player.logic.rules.push_back(Rule(LogicEventType::PlayStart, LogicActionType::Log));
  logic.Begin(player);
  logic.Step(player, 1.0f / 60.0f, {});
  CHECK(logic.Log().size() == LogicBoard::kMaxRules);
}
