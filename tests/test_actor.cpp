#include <doctest/doctest.h>

#include <engine/scene/Scene.h>
#include <game/ActorAsset.h>
#include <game/Player.h>

#include <algorithm>
#include <filesystem>

using namespace cave;

TEST_CASE("Actor: the default player has movement, camera and keys for every action it uses")
{
  const ActorAsset a = MakeDefaultPlayer();
  REQUIRE(Find<CharacterMovement>(a));
  REQUIRE(Find<PlayerCamera>(a));
  for (const std::string& action : UsedActions(a)) {
    INFO(action);
    CHECK(std::any_of(a.input.bindings.begin(), a.input.bindings.end(),
                      [&](const InputBinding& b) { return b.action == action && !b.key.empty(); }));
  }
  CHECK(KeyConflicts(a.input).empty());
  // Today's game, unchanged.
  const PlayerDims d = PlayerDimsOf(a);
  CHECK(d.radius == doctest::Approx(0.35f));
  CHECK(d.height == doctest::Approx(1.8f));
  CHECK(d.eyeHeight == doctest::Approx(1.65f));
  CHECK(d.walkSpeed == doctest::Approx(2.5f));
  CHECK(d.jumpHeight == doctest::Approx(1.0f));
}

TEST_CASE("Actor: a level's old player block becomes the player asset")
{
  const json legacy = json::parse(R"({ "capsuleRadius": 0.3, "capsuleHeight": 1.7, "eyeHeight": 1.5, "walkSpeed": 4.0,
                                       "maxSlopeDeg": 40, "stepHeight": 0.35, "jumpHeight": 0.8, "mouseSensitivity": 0.2 })");
  const ActorAsset a = MakeDefaultPlayer(legacy);
  const PlayerDims d = PlayerDimsOf(a);
  CHECK(d.radius == doctest::Approx(0.3f));
  CHECK(d.height == doctest::Approx(1.7f));
  CHECK(d.eyeHeight == doctest::Approx(1.5f));
  CHECK(d.walkSpeed == doctest::Approx(4.0f));
  CHECK(d.maxSlopeDeg == doctest::Approx(40.0f));
  CHECK(d.stepHeight == doctest::Approx(0.35f));
  CHECK(d.jumpHeight == doctest::Approx(0.8f));
  CHECK(Find<PlayerCamera>(a)->mouseSensitivity == doctest::Approx(0.2f));
}

TEST_CASE("Actor: an old level's player block is kept aside, not in the scene's data")
{
  const json j = json::parse(R"({ "player": { "walkSpeed": 4.0 }, "playerStart": [1, 2, 3] })");
  Scene s;
  j.get_to(s);
  CHECK(s.playerStart.y == doctest::Approx(2.0f));
  CHECK_FALSE(json(s).contains("player"));  // never written back
}

TEST_CASE("Actor: JSON round trip; unknown component types are skipped")
{
  ActorAsset a = MakeDefaultPlayer();
  Find<CharacterMovement>(a)->walk.speed = 3.25f;
  Find<CharacterMovement>(a)->jump.enabled = false;
  a.input.bindings.push_back({"Jump", "Mouse Right"});
  json j = a;
  CHECK(j["components"][0]["type"] == "CharacterMovement");
  CHECK(j["components"][0]["walk"]["forward"] == "MoveForward");  // action refs are plain names
  ActorAsset b;
  j.get_to(b);
  CHECK(json(b) == j);
  CHECK(PlayerDimsOf(b).jumpHeight == 0.0f);  // jumping switched off

  j["components"].push_back(json{{"type", "TimeMachine"}, {"name", "x"}});
  ActorAsset c;
  j.get_to(c);
  CHECK(c.components.size() == b.components.size());
}

TEST_CASE("Actor: unique and required components")
{
  const ActorAsset a = MakeDefaultPlayer();
  for (const Component& c : a.components) {
    CHECK(ComponentUnique(c));
    CHECK(ComponentRequired(c));
  }
}

TEST_CASE("Actor: key conflicts and missing bindings")
{
  ActorAsset a = MakeDefaultPlayer();
  a.input.bindings.push_back({"Interact", "W"});  // W also moves forward
  const auto conflicts = KeyConflicts(a.input);
  REQUIRE(conflicts.size() == 1);
  CHECK(conflicts[0].first == "W");
  CHECK(conflicts[0].second.size() == 2);

  std::erase_if(a.input.bindings, [](const InputBinding& b) { return b.action == "Jump"; });
  CHECK(AddMissingBindings(a) == 1);
  CHECK(AddMissingBindings(a) == 0);
  const auto names = ActionNames(a);
  CHECK(std::find(names.begin(), names.end(), "Interact") != names.end());  // only in the input map, still listed
}

TEST_CASE("Actor: the capsule stays valid whatever is typed in")
{
  ActorAsset a = MakeDefaultPlayer();
  Find<CharacterMovement>(a)->capsule.radius = 0.5f;
  Find<CharacterMovement>(a)->capsule.height = 0.2f;
  const PlayerDims d = PlayerDimsOf(a);
  CHECK(d.height > 2.0f * d.radius);
}

TEST_CASE("Actor: saves to a new folder and loads back")
{
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("cave_test_actor"+std::to_string(NewComponentId()));
  std::filesystem::remove_all(dir);
  const std::string path = (dir / "assets" / "player.actor.json").string();
  ActorAsset a = MakeDefaultPlayer();
  Find<PlayerCamera>(a)->fovDeg = 82.0f;
  REQUIRE(SaveActor(path, a));
  ActorAsset b;
  REQUIRE(LoadActor(path, b));
  CHECK(json(b) == json(a));
  std::filesystem::remove_all(dir);
}

TEST_CASE("Stamina: drains while sprinting, exhaustion blocks sprint until regen reaches the minimum")
{
  StaminaSection s;  // max 100, drain 20/s, regen 15/s after 1 s, min to sprint 25
  StaminaState st;
  CHECK(CanSprint(s, st));
  for (int i = 0; i < 60; ++i) StepStamina(s, st, true, 1.0f / 60.0f);  // 1 s
  CHECK(st.value == doctest::Approx(80.0f).epsilon(0.01));
  for (int i = 0; i < 5 * 60; ++i) StepStamina(s, st, true, 1.0f / 60.0f);  // runs out
  CHECK(st.value == 0.0f);
  CHECK(st.exhausted);
  CHECK_FALSE(CanSprint(s, st));
  for (int i = 0; i < 60; ++i) StepStamina(s, st, false, 1.0f / 60.0f);  // the delay: no regen yet
  CHECK(st.value == doctest::Approx(0.0f).epsilon(0.01));
  for (int i = 0; i < 60; ++i) StepStamina(s, st, false, 1.0f / 60.0f);  // 1 s of regen: 15
  CHECK(st.value == doctest::Approx(15.0f).epsilon(0.05));
  CHECK_FALSE(CanSprint(s, st));
  for (int i = 0; i < 60; ++i) StepStamina(s, st, false, 1.0f / 60.0f);  // 30 >= 25
  CHECK(CanSprint(s, st));
  s.enabled = false;
  st = {};
  st.exhausted = true;
  CHECK(CanSprint(s, st));
}

TEST_CASE("Actor: crouch height reaches PlayerDims only when crouching is enabled")
{
  ActorAsset a = MakeDefaultPlayer();
  CharacterMovement* mv = Find<CharacterMovement>(a);
  REQUIRE(mv);
  mv->crouch.height = 1.2f;
  CHECK(PlayerDimsOf(a).crouchHeight == doctest::Approx(1.2f));
  mv->crouch.enabled = false;
  CHECK(PlayerDimsOf(a).crouchHeight == doctest::Approx(PlayerDimsOf(a).height));
}

TEST_CASE("Optional player lights follow camera axes and persist as actor components")
{
  ActorAsset asset = MakeDefaultPlayer();
  CHECK_FALSE(Find<PlayerLight>(asset));
  PlayerLight lamp;
  lamp.offset = {0, 0, -1};
  asset.components.push_back(lamp);
  lamp.lightType = LightType::Point;
  asset.components.push_back(lamp);
  CHECK(AddMissingBindings(asset) == 1);
  auto restored = json(asset).get<ActorAsset>();
  REQUIRE(Find<PlayerLight>(restored));
  CHECK(std::get<PlayerLight>(restored.components.back()).lightType == LightType::Point);
  CHECK_FALSE(ComponentRequired(restored.components.back()));
  CHECK_FALSE(ComponentUnique(restored.components.back()));
  const auto light = CameraLight(*Find<PlayerLight>(restored), {1, 2, 3}, 90, 0);
  CHECK(glm::distance(light.position, glm::vec3(0, 2, 3)) < .001f);
  CHECK(glm::distance(RotationMatrix(light.rotationDeg) * glm::vec3(0, 0, -1), glm::vec3(-1, 0, 0)) < .001f);
}

#include <engine/core/Files.h>

TEST_CASE("Actor disk protection never replaces damaged or unsupported files")
{
  auto dir=std::filesystem::temp_directory_path()/("CarverProtect"+std::to_string(NewComponentId()));
  std::filesystem::create_directories(dir);
  auto path=(dir/"player.actor.json").string();
  auto player=MakeDefaultPlayer();
  auto reject=[&](std::string text) {
    REQUIRE(WriteFileAtomic(path,text));
    ActorAsset loaded;
    loaded.name="unchanged";
    std::string issue;
    CHECK_FALSE(LoadActor(path,loaded,&issue));
    CHECK(loaded.name=="unchanged");
    CHECK_FALSE(issue.empty());
    CHECK_FALSE(SaveActor(path,player,&issue));
    CHECK(ReadTextFile(path).value()==text);
  };
  reject("{broken");
  reject("{}");
  json j=player;
  j["version"]=999;
  reject(j.dump());
  j=player;
  j["components"][0]["type"]="FutureComponent";
  reject(j.dump());
  j=player;
  j["components"][0]["future"]=42;
  reject(j.dump());
  j=player;
  j["logic"]["behaviors"]=json::array({json{{"nodes",json::array({json{{"op",99999}}})}}});
  reject(j.dump());
  j=player;
  j["kind"]="SomethingElse";
  reject(j.dump());
  j=player;
  j["logic"]["rules"]=json::array({json{{"actions",json::array({json{{"type","UnknownAction"}}})}}});
  reject(j.dump());
  std::filesystem::remove_all(dir);
}

TEST_CASE("Legacy actors migrate on a copy, preserving identity, old wires and original bytes")
{
  auto dir=std::filesystem::temp_directory_path()/("CarverMigration"+std::to_string(NewComponentId()));
  std::filesystem::create_directories(dir);
  auto path=(dir/"legacy.actor.json").string();
  auto a=MakeDefaultPlayer();
  json legacy=a;
  legacy.erase("version");
  for (auto& p:legacy["components"]) p.erase("componentId");
  legacy["logic"]["behaviors"]=json::array({json{{"nodes",json::array({
    json{{"op","Number"}},json{{"op","Multiply"},{"source",0},{"fields",5}}})}}});
  REQUIRE(WriteFileAtomic(path,legacy.dump()));
  ActorAsset b;
  std::string issue;
  INFO(issue);
  REQUIRE(LoadActor(path,b,&issue));
  REQUIRE(b.needsMigration);
  REQUIRE(b.logic.behaviors[0].wires.size()==1);
  CHECK(b.logic.behaviors[0].wires[0].fields==5);
  CHECK(b.logic.behaviors[0].implicitTick);
  REQUIRE(SaveActor(path,b,&issue));
  CHECK(ReadTextFile(path+".pre18.bak").value()==legacy.dump());
  ActorAsset c;
  REQUIRE(LoadActor(path,c,&issue));
  CHECK_FALSE(c.needsMigration);
  CHECK(json(b)==json(c));
  std::filesystem::remove_all(dir);
}

TEST_CASE("Shipped actor documents load and round-trip through scratch files")
{
  auto dir=std::filesystem::temp_directory_path()/("CarverRoundTrip"+std::to_string(NewComponentId()));
  auto assets=std::filesystem::path(__FILE__).parent_path().parent_path()/"assets";
  int count=0;
  for (auto& entry:std::filesystem::directory_iterator(assets)) {
    if (!entry.path().string().ends_with(".actor.json")) continue;
    auto copy=dir/entry.path().filename();
    ActorAsset actor,reloaded;
    std::string issue;
    INFO(entry.path().string());
    INFO(issue);
    REQUIRE(LoadActor(entry.path().string(),actor,&issue));
    REQUIRE(SaveActor(copy.string(),actor,&issue));
    REQUIRE(LoadActor(copy.string(),reloaded,&issue));
    CHECK(json(actor)==json(reloaded));
    ++count;
  }
  CHECK(count>0);
  std::filesystem::remove_all(dir);
}
