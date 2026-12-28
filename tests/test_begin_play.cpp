// What a placed actor asks of the player on Begin Play is done once in every game, when the player is there to do it.
#include <doctest/doctest.h>
#include <engine/App.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace cave;

namespace {
constexpr float kFrame=1.f/60;

// A game without a window, through the entry into Play, the step and the way out that the editor and the game use
// (as in test_play_smoke.cpp). The level is made here in memory: nothing is read from a project or written to one.
// It has no ground. The player starts ten metres up and falls a few centimetres in the steps of a case.
struct Game {
  std::unique_ptr<App> app=std::make_unique<App>();
  Game() {
    app->options.offscreen=true;
    REQUIRE(app->physics.Init());
    app->EnterEdit();
    app->playerAsset=MakeDefaultPlayer();
    app->playerAsset.input.bindings.clear(); // no input system required
    app->scene.playerStart={0,10,0};
    app->actorAssets.reserve(4);             // a class keeps its address while a case adds another
  }
  ~Game() {
    if (app->CurrentMode()==Mode::Play) app->EnterEdit();
    app->physics.Shutdown();
  }
  // A class of actors with one board, and one actor of it in the level.
  Behavior& Actor(const std::string& name,uint32_t id,glm::vec3 at={30,0,30}) {
    auto& asset=app->actorAssets.emplace_back(MakeObjectActor(name));
    auto& placed=app->scene.actors.emplace_back();
    placed.id=id;
    placed.name=name;
    placed.asset=asset.name;
    placed.transform.position=at;
    return asset.logic.behaviors.emplace_back();
  }
  bool Valid(const Behavior& board,const std::string& actor) const {
    for (const auto& asset:app->actorAssets) if (asset.name==actor) return CheckBehavior(board,asset).empty();
    return false;
  }
  // Every game starts at the player start, also the second one of an editor session.
  void Play() {
    app->camera.position=glm::vec3{0,10,0}+glm::vec3{0,app->Dims().eyeHeight,0};
    app->EnterPlay();
    REQUIRE(app->CurrentMode()==Mode::Play);
  }
  void Step(int frames=1) { for (int i=0;i<frames;++i) app->UpdatePlay(kFrame); }
  glm::vec3 Feet() const { return app->physics.CharacterFeet(); }
  float Health() const { return app->ThePlayer().Health(); }
  int Said(const std::string& line) const {
    const auto& log=app->actorWorld.Log();
    return int(std::count(log.begin(),log.end(),line));
  }
};

// One more card on the white wire of the card before it.
int Then(Behavior& board,Operation op) {
  const int at=int(board.nodes.size());
  board.nodes.emplace_back().op=op;
  if (at>0) board.wires.push_back({at-1,at,2});
  return at;
}

// Begin Play (or Tick, the control) and then Teleport Player to a place eight metres along X.
void TeleportOn(Behavior& board,Operation event) {
  board.nodes.clear();
  board.wires.clear();
  Then(board,event);
  board.nodes[Then(board,Operation::TeleportPlayer)].first.pose.position={8,9,0};
}

// The event and then Damage Player by ten. The player has a hundred and gets nothing back by herself.
void DamageOn(Behavior& board,Operation event) {
  board.nodes.clear();
  board.wires.clear();
  Then(board,event);
  board.nodes[Then(board,Operation::DamagePlayer)].first.number=10;
}
}

TEST_CASE("Begin Play: Teleport Player of a placed actor moves the player when the game begins")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  SUBCASE("on Begin Play") { TeleportOn(board,Operation::BeginPlay); }
  SUBCASE("on Tick, the control") { TeleportOn(board,Operation::Tick); }
  REQUIRE(game.Valid(board,"Welcome"));
  game.Play();
  game.Step();
  CHECK(game.Feet().x==doctest::Approx(8).epsilon(.001));
  CHECK(std::abs(game.Feet().y-9)<.1f);
  game.Step();
  CHECK(game.Feet().x==doctest::Approx(8).epsilon(.001));
}

TEST_CASE("Begin Play: an order that adds up is done exactly once")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  SUBCASE("on Begin Play: ten, once") {
    DamageOn(board,Operation::BeginPlay);
    REQUIRE(game.Valid(board,"Welcome"));
    game.Play();
    game.Step();
    CHECK(game.Health()==doctest::Approx(90));
    game.Step(4);
    CHECK(game.Health()==doctest::Approx(90));
  }
  SUBCASE("on Tick, the control: ten in every step") {
    DamageOn(board,Operation::Tick);
    REQUIRE(game.Valid(board,"Welcome"));
    game.Play();
    game.Step(3);
    CHECK(game.Health()==doctest::Approx(70));
  }
}

TEST_CASE("Begin Play: every game of an editor session gets its order once")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  Then(board,Operation::BeginPlay);
  board.nodes[Then(board,Operation::Print)].target="hello";
  board.nodes[Then(board,Operation::DamagePlayer)].first.number=10;
  board.nodes[Then(board,Operation::TeleportPlayer)].first.pose.position={8,9,0};
  REQUIRE(game.Valid(board,"Welcome"));
  for (int session=0;session<3;++session) {
    CAPTURE(session);
    // The third game is the second one started again, as with F5 or by Restart Level.
    if (session<2) game.Play();
    else game.app->RestartPlay();
    CHECK(game.Said("Welcome: hello")==1);
    game.Step();
    CHECK(game.Feet().x==doctest::Approx(8).epsilon(.001));
    CHECK(game.Health()==doctest::Approx(90));
    game.Step(3);
    CHECK(game.Feet().x==doctest::Approx(8).epsilon(.001));
    CHECK(game.Health()==doctest::Approx(90));
    CHECK(game.Said("Welcome: hello")==1);
    if (session==0) game.app->EnterEdit();
  }
}

TEST_CASE("Begin Play: what comes after an order on the same wire runs too")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  SUBCASE("on Begin Play") { TeleportOn(board,Operation::BeginPlay); }
  SUBCASE("on Tick, the control") { TeleportOn(board,Operation::Tick); }
  board.nodes[Then(board,Operation::Print)].target="arrived";
  REQUIRE(game.Valid(board,"Welcome"));
  game.Play();
  game.Step();
  CHECK(game.Said("Welcome: arrived")==1);
}

TEST_CASE("Begin Play: an order can take the player to an actor that is placed after the one that asks")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  game.Actor("Goal",2,{20,5,3});
  game.app->actorAssets.back().logic.behaviors.clear(); // it only stands there
  game.app->scene.actors.back().tags={"Arrival"};
  SUBCASE("on Begin Play") { Then(board,Operation::BeginPlay); }
  SUBCASE("on Tick, the control") { Then(board,Operation::Tick); }
  const int teleport=Then(board,Operation::TeleportPlayer);
  board.nodes[teleport].binding="Actor";
  const int nearest=int(board.nodes.size());
  board.nodes.emplace_back().op=Operation::NearestTagged;
  board.nodes[nearest].target="Arrival";
  board.nodes[nearest].value=0; // however far
  board.wires.push_back({nearest,teleport,0});
  REQUIRE(game.Valid(board,"Welcome"));
  game.Play();
  game.Step();
  CHECK(game.Feet().x==doctest::Approx(20).epsilon(.001));
  CHECK(game.Feet().z==doctest::Approx(3).epsilon(.001));
  CHECK(std::abs(game.Feet().y-5)<.1f);
}

TEST_CASE("Begin Play: an order of a game that ended before its first step is not kept for the next game")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  Then(board,Operation::BeginPlay);
  board.nodes[Then(board,Operation::DamagePlayer)].first.number=10;
  board.nodes[Then(board,Operation::TeleportPlayer)].first.pose.position={8,9,0};
  REQUIRE(game.Valid(board,"Welcome"));
  game.Play();
  game.app->EnterEdit();                        // out again before anything was done
  game.app->scene.actors.front().enabled=false; // and the next game is without that actor
  game.Play();
  game.Step(2);
  CHECK(game.Health()==doctest::Approx(100));
  CHECK(std::abs(game.Feet().x)<.01f);
}

TEST_CASE("Begin Play: what an actor does itself is done when the game is entered, before the first step")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  Then(board,Operation::BeginPlay);
  board.nodes[Then(board,Operation::Print)].target="hello";
  REQUIRE(game.Valid(board,"Welcome"));
  game.Play();
  CHECK(game.Said("Welcome: hello")==1);
  game.Step(3);
  CHECK(game.Said("Welcome: hello")==1);
}

TEST_CASE("Begin Play: Set Checkpoint of a placed actor sets the place the player comes back to")
{
  Game game;
  auto& board=game.Actor("Welcome",1,{12,4,-7});
  SUBCASE("on Begin Play") { Then(board,Operation::BeginPlay); }
  SUBCASE("on Tick, the control") { Then(board,Operation::Tick); }
  Then(board,Operation::SetCheckpoint); // at the actor that asks
  REQUIRE(game.Valid(board,"Welcome"));
  game.Play();
  game.Step();
  CHECK(glm::distance(game.app->ThePlayer().Checkpoint().feet,glm::vec3{12,4,-7})<.001f);
}

TEST_CASE("Begin Play: a card of a placed actor sees where the player starts and which way she faces")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  SUBCASE("on Begin Play") { Then(board,Operation::BeginPlay); }
  SUBCASE("on Tick, the control") { Then(board,Operation::Tick); }
  board.nodes[Then(board,Operation::SetCheckpoint)].binding="Player"; // where the player is
  REQUIRE(game.Valid(board,"Welcome"));
  game.app->camera.yawDeg=37;
  game.app->camera.pitchDeg=20;
  game.Play();
  game.Step();
  const auto& back=game.app->ThePlayer().Checkpoint();
  CHECK(glm::distance(back.feet,glm::vec3{0,10,0})<.05f);
  CHECK(back.yaw==doctest::Approx(37));
  // The start of a game is a place to come back to as well, with the pitch of the view. One that a card sets is level.
  CHECK(back.pitch==doctest::Approx(0));
}

TEST_CASE("Begin Play: the player's own board gets its order once in every game (the control)")
{
  Game game;
  auto& board=game.app->playerAsset.logic.behaviors.emplace_back();
  Then(board,Operation::BeginPlay);
  board.nodes[Then(board,Operation::Print)].target="ready";
  board.nodes[Then(board,Operation::DamagePlayer)].first.number=10;
  REQUIRE(CheckBehavior(board,game.app->playerAsset).empty());
  for (int session=0;session<2;++session) {
    CAPTURE(session);
    game.Play();
    game.Step();
    CHECK(game.Health()==doctest::Approx(90));
    game.Step(3);
    CHECK(game.Health()==doctest::Approx(90));
    const auto& log=game.app->ThePlayer().Logic().Log();
    CHECK(std::count_if(log.begin(),log.end(),[](const std::string& line) { return line.ends_with(": ready"); })==1);
    game.app->EnterEdit();
  }
}

TEST_CASE("Begin Play: what the actors of the level and the player's own board ask adds up, each once")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  DamageOn(board,Operation::BeginPlay);
  REQUIRE(game.Valid(board,"Welcome"));
  auto& own=game.app->playerAsset.logic.behaviors.emplace_back();
  Then(own,Operation::BeginPlay);
  own.nodes[Then(own,Operation::DamagePlayer)].first.number=5;
  REQUIRE(CheckBehavior(own,game.app->playerAsset).empty());
  game.Play();
  game.Step();
  CHECK(game.Health()==doctest::Approx(85));
  game.Step(4);
  CHECK(game.Health()==doctest::Approx(85));
}

TEST_CASE("Begin Play: a level that a board starts again gets its order once in the new game")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  Then(board,Operation::BeginPlay);
  board.nodes[Then(board,Operation::Print)].target="hello";
  board.nodes[Then(board,Operation::DamagePlayer)].first.number=10;
  board.nodes[Then(board,Operation::TeleportPlayer)].first.pose.position={8,9,0};
  REQUIRE(game.Valid(board,"Welcome"));
  // A second actor starts the level again a fifth of a second into every game: a rule, Timer once, then Restart Level.
  // The player does it at the end of a step, after the picture went black (Player::Obey).
  game.Actor("Again",2);
  auto& again=game.app->actorAssets.back();
  again.logic.behaviors.clear();
  auto& rule=again.logic.rules.emplace_back();
  rule.event.type=LogicEventType::Timer;
  rule.event.seconds=.2f;
  rule.event.repeat=false;
  rule.actions.emplace_back().type=LogicActionType::RestartLevel;
  const auto restarts=[&] { return game.app->State()["restarts"]; };
  game.Play();
  game.Step();
  CHECK(game.Feet().x==doctest::Approx(8).epsilon(.001));
  CHECK(game.Health()==doctest::Approx(90));
  REQUIRE(restarts()=="0");
  for (int step=0;step<120 && restarts()=="0";++step) game.Step();
  REQUIRE(restarts()=="1");
  // The new game is entered: its Begin Play has run and she stands at the start. Her first step is still to come.
  CHECK(game.Said("Welcome: hello")==1);
  CHECK(std::abs(game.Feet().x)<.01f);
  game.Step();
  CHECK(game.Feet().x==doctest::Approx(8).epsilon(.001));
  CHECK(game.Health()==doctest::Approx(90));
  game.Step(3);
  CHECK(game.Feet().x==doctest::Approx(8).epsilon(.001));
  CHECK(game.Health()==doctest::Approx(90));
  CHECK(game.Said("Welcome: hello")==1);
  CHECK(restarts()=="1");
}

TEST_CASE("Begin Play: a card of a placed actor knows that the player is there and how near (as before)")
{
  Game game;
  auto& board=game.Actor("Welcome",1,{3,10,0}); // three metres from where she starts
  SUBCASE("on Begin Play") { Then(board,Operation::BeginPlay); }
  SUBCASE("on Tick, the control") { Then(board,Operation::Tick); }
  const int branch=Then(board,Operation::Branch);
  const int nearby=int(board.nodes.size());
  board.nodes.emplace_back().op=Operation::Nearby;
  board.nodes[nearby].value=5; // metres
  board.wires.push_back({nearby,branch,0});
  const int yes=int(board.nodes.size());
  board.nodes.emplace_back().op=Operation::Print;
  board.nodes[yes].target="she is near";
  board.wires.push_back({branch,yes,2});
  const int no=int(board.nodes.size());
  board.nodes.emplace_back().op=Operation::Print;
  board.nodes[no].target="nobody near";
  board.wires.push_back({branch,no,2,511,1}); // the wire of "no"
  REQUIRE(game.Valid(board,"Welcome"));
  game.Play();
  game.Step();
  CHECK(game.Said("Welcome: she is near")==1);
  CHECK(game.Said("Welcome: nobody near")==0);
}

TEST_CASE("Begin Play: Launch Player of a placed actor sends the player up when the game begins")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  SUBCASE("on Begin Play") { Then(board,Operation::BeginPlay); }
  SUBCASE("on Tick, the control") { Then(board,Operation::Tick); }
  const int launch=Then(board,Operation::LaunchPlayer);
  board.nodes[launch].binding="World";
  board.nodes[launch].first.pose.position={0,12,0}; // metres per second
  REQUIRE(game.Valid(board,"Welcome"));
  game.Play();
  game.Step(10);
  CHECK(game.Feet().y>10.5f); // she starts at ten and falls without it
}

TEST_CASE("Begin Play: Respawn Player of a placed actor brings the player back once")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  SUBCASE("on Begin Play: once") {
    Then(board,Operation::BeginPlay);
    Then(board,Operation::RespawnPlayer);
    REQUIRE(game.Valid(board,"Welcome"));
    game.Play();
    game.Step(30); // the picture goes black first (Player::kFadeOut)
    CHECK(game.app->ThePlayer().Respawns()==1);
    game.Step(60);
    CHECK(game.app->ThePlayer().Respawns()==1);
  }
  SUBCASE("on Tick, the control: again and again") {
    Then(board,Operation::Tick);
    Then(board,Operation::RespawnPlayer);
    REQUIRE(game.Valid(board,"Welcome"));
    game.Play();
    game.Step(90);
    CHECK(game.app->ThePlayer().Respawns()>1);
  }
}

TEST_CASE("Begin Play: Restart Level on Begin Play starts every game again, as the board says, and the game can be left")
{
  Game game;
  auto& board=game.Actor("Welcome",1);
  Then(board,Operation::BeginPlay);
  Then(board,Operation::RestartLevel);
  REQUIRE(game.Valid(board,"Welcome"));
  const auto restarts=[&] { return std::stoi(game.app->State()["restarts"]); };
  game.Play();
  game.Step(10);
  CHECK(restarts()==0); // the picture goes black first
  game.Step(50);
  CHECK(restarts()>10); // then every game ends with its first step
  game.app->EnterEdit();
  CHECK(game.app->CurrentMode()==Mode::Edit);
}
