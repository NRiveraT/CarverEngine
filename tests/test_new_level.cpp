// What a new user gets: a level with light, a floor and somebody to play, also when files are missing.
#include <doctest/doctest.h>
#include <carver/Layout.h>
#include <carver/NewLevel.h>
#include <engine/App.h>
#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <engine/scene/BodyRig.h>
#include <engine/scene/Content.h>
#include <engine/scene/Skeleton.h>
#include <game/Person.h>

#include <algorithm>
#include <filesystem>
#include <memory>

using namespace cave;
namespace fs = std::filesystem;

namespace {
// A template character of this test beside the ones of the project, with a player file so that nothing has to be made. Gone at the end.
struct Double {
  std::string file;
  fs::path person, player;

  Double()
  {
    PersonFile p;
    std::string error;
    REQUIRE_MESSAGE(LoadPerson("builder", p, error), error);
    CHECK_FALSE(p.templateCharacter);
    p.name = "Zz Test Double";
    p.templateCharacter = true;
    file = FreePersonFile(p.name);
    person = ProjectRoot() / "assets" / "people" / (file + ".person.json");
    player = ProjectRoot() / "assets" / (file + ".actor.json");
    REQUIRE_MESSAGE(SavePerson(file, p, error), error);
    auto actor = MakeDefaultPlayer();
    actor.name = file;
    REQUIRE_MESSAGE(SaveActor(player.string(), actor, &error), error);
  }
  ~Double()
  {
    std::error_code ec;
    fs::remove(person, ec);
    fs::remove(player, ec);
  }
};

// Free for a test, without anything that an earlier run left there.
fs::path EmptyFolder(const char* name)
{
  const auto folder = fs::temp_directory_path() / name;
  fs::remove_all(folder);
  fs::create_directories(folder);
  return folder;
}
}  // namespace

// One case for everything that needs the double: it stands in the folder of the project while this runs.
TEST_CASE("The template character comes first in the lists and plays where there is no player file")
{
  const Double other;
  // The mark is kept in the file, and only there where it is set.
  PersonFile p;
  std::string error;
  REQUIRE(LoadPerson(other.file, p, error));
  CHECK(p.templateCharacter);
  CHECK(ReadTextFile(other.person.string())->find("templateCharacter") != std::string::npos);

  std::vector<std::string> names{"medic", "builder", other.file};
  SortPersons(names);
  CHECK(names == std::vector<std::string>{other.file, "builder", "medic"});
  const auto all = PersonFiles();
  const auto at = [&](const std::string& name) { return std::find(all.begin(), all.end(), name) - all.begin(); };
  REQUIRE(at("builder") < std::ssize(all));
  CHECK(at(other.file) < at("builder"));
  const auto first = TemplatePerson();  // the one of the project, where there is one
  REQUIRE_FALSE(first.empty());
  CHECK(at(first) <= at(other.file));

  // A project without a player file, and a level that asks for nobody.
  const auto folder = EmptyFolder("carver_no_player_test");
  const auto usual = (folder / "player.actor.json").string();
  Scene scene;
  CHECK(fs::path(LevelPlayerPath(usual, scene)).filename() == first + ".actor.json");
  CHECK(StandInPlayer().kind == ActorKind::Player);
  // A new level names him, so he goes on playing it when the project gets a player file later.
  {
    Scene fresh;
    carver::Layout land;
    std::string name;
    CHECK(carver::MakeNewLevel(carver::NewLevel::Empty, TemplatePerson(&name), fresh, land) == "");
    CHECK(fresh.playerActor == first);
    CHECK_FALSE(name.empty());
  }
  // A person who is only known by her files.
  scene.playerActor = other.file;
  CHECK(LevelPlayerPath(usual, scene) == other.player.string());
  // A level with a player of its own keeps him, whoever the template character is.
  scene.playerActor = "builder";
  CHECK(fs::path(LevelPlayerPath(usual, scene)).filename() == "builder.actor.json");
  // The values of an old level are not overruled.
  scene.playerActor.clear();
  scene.legacyPlayer = json::object();
  CHECK(LevelPlayerPath(usual, scene) == usual);
  scene.legacyPlayer = {};
  // Who has a player file keeps him, and nobody writes into it.
  REQUIRE(SaveActor(usual, MakeDefaultPlayer(), &error));
  const auto before = ReadTextFile(usual);
  CHECK(LevelPlayerPath(usual, scene) == usual);
  CHECK(ReadTextFile(usual) == before);

  // Without the mark she is a person like the others.
  p.templateCharacter = false;
  REQUIRE(SavePerson(other.file, p, error));
  CHECK(ReadTextFile(other.person.string())->find("templateCharacter") == std::string::npos);
  SortPersons(names);
  CHECK(names == std::vector<std::string>{"builder", "medic", other.file});
  // One whose body is not there yet is passed over, without a word to the user: he is no template character, no new level names
  // him, and a level that does gets the usual player.
  p.templateCharacter = true;
  p.body = "nowhere/nobody.glb";
  REQUIRE(SavePerson(other.file, p, error));
  CHECK_FALSE(LoadPerson(other.file, p, error));
  CHECK(error.find("nobody.glb") != std::string::npos);  // for the window People, where he is asked for
  CHECK(TemplatePerson() != other.file);
  fs::remove(other.player);
  Scene fresh;
  carver::Layout land;
  CHECK(carver::MakeNewLevel(carver::NewLevel::Empty, TemplatePerson(), fresh, land) == "");
  CHECK(fresh.playerActor != other.file);
  fresh.playerActor = other.file;
  CHECK(LevelPlayerPath(usual, fresh) == usual);
  CHECK_FALSE(fs::exists(other.player));
  CHECK(StandInPlayer().kind == ActorKind::Player);
}

// The check for a new model of him: it only has to take the place of these two files.
TEST_CASE("The template character of this project has the bones of all moves and plays a new level from behind")
{
  const std::string file = "carver";
  if (std::error_code ec; !fs::is_regular_file(ProjectRoot() / "assets" / "people" / (file + ".person.json"), ec)) {
    MESSAGE("There is no assets/people/carver.person.json here: nothing to check.");
    return;
  }
  PersonFile person;
  std::string error;
  REQUIRE_MESSAGE(LoadPerson(file, person, error), error);  // says which of the two is wrong
  CHECK(person.templateCharacter);
  CHECK(PersonFiles().front() == file);
  CHECK(TemplatePerson() == file);
  REQUIRE_MESSAGE(MakePerson(file, error), error);

  // The bones the moves are made for, by name and parent: then every move of the library fits him. He may have more, for a face.
  const auto model = ReadContent(PersonId(file)).model;
  REQUIRE(model.Geometry());
  REQUIRE(model.Geometry()->skin);
  const auto& rig = *model.Geometry()->skin;
  for (const auto& bone : BodyBones()) {
    const auto joint = std::find_if(rig.joints.begin(), rig.joints.end(), [&](const Skeleton::Joint& j) { return rig.nodes[j.node].name == bone.name; });
    REQUIRE_MESSAGE(joint != rig.joints.end(), bone.name);
    if (const int above = rig.nodes[joint->node].parent; bone.parent >= 0) {
      REQUIRE_MESSAGE(above >= 0, bone.name);
      CHECK_MESSAGE(rig.nodes[above].name == BodyBones()[bone.parent].name, bone.name);
    }
  }
  for (const char* move : {"idle", "walk", "run", "jump", "fall", "land", "crouch_idle", "crouch_walk"}) CHECK_MESSAGE(rig.FindClip(move), move);
  // Feet that do not slide at the speeds he moves with.
  CHECK(rig.GaitOf(*rig.FindClip("walk")).speed > 1.1f);
  CHECK(rig.GaitOf(*rig.FindClip("run")).speed > 2.6f);
  // He stands on the ground and is as tall as a person.
  float low = 1e9f, top = -1e9f;
  for (const auto& v : model.Geometry()->vertices) low = std::min(low, v.position.y), top = std::max(top, v.position.y);
  CHECK(std::abs(low) < .03f);
  CHECK(top > 1.5f);
  CHECK(top < 2.1f);

  Scene scene;
  carver::Layout land;
  CHECK(carver::MakeNewLevel(carver::NewLevel::Empty, TemplatePerson(), scene, land) == "");
  CHECK(scene.playerActor == file);
  ActorAsset player;
  REQUIRE_MESSAGE(LoadActor(LevelPlayerPath((ProjectRoot() / "assets" / "player.actor.json").string(), scene), player, &error), error);
  CHECK(player.kind == ActorKind::Player);
  CHECK(PersonOf(player) == file);
  const auto* camera = Find<PlayerCamera>(player);
  const auto* movement = Find<CharacterMovement>(player);
  REQUIRE(camera);
  REQUIRE(movement);
  CHECK(camera->armLength > 1);  // seen from behind, V goes to his eyes
  CHECK_FALSE(camera->firstPerson);
  CHECK(std::abs(movement->capsule.height - top) < .1f);  // measured from the body, or set as tall as it
  CHECK(camera->eyeHeight > top * .85f);
  CHECK(camera->eyeHeight < top);
  CHECK(movement->jump.enabled);
  CHECK(movement->crouch.enabled);
  CHECK(movement->sprint.enabled);
}

// Why a new model only has to take the place of the old files: nobody has to make the player again by hand.
TEST_CASE("Another body in the place of the first one gives the player its height")
{
  const auto people = ProjectRoot() / "assets" / "people";
  PersonFile p;
  std::string error;
  REQUIRE_MESSAGE(LoadPerson("medic", p, error), error);
  p.name = "Zz Test Swap";
  struct Files {
    std::string file;
    fs::path person, body, player;
    ~Files()
    {
      std::error_code ec;
      fs::remove(person, ec);
      fs::remove(player, ec);
      fs::remove_all(body.parent_path(), ec);
    }
  } hers{FreePersonFile(p.name)};
  hers.person = people / (hers.file + ".person.json");
  hers.body = people / hers.file / "body.glb";
  hers.player = ProjectRoot() / "assets" / (hers.file + ".actor.json");
  fs::create_directories(hers.body.parent_path());
  fs::copy_file(people / "medic" / "medic.glb", hers.body, fs::copy_options::overwrite_existing);
  p.body = hers.file + "/body.glb";
  REQUIRE_MESSAGE(SavePerson(hers.file, p, error), error);

  Scene scene;
  scene.playerActor = hers.file;
  const auto usual = (ProjectRoot() / "assets" / "player.actor.json").string();
  const auto height = [&] {
    ActorAsset actor;
    REQUIRE_MESSAGE(LoadActor(LevelPlayerPath(usual, scene), actor, &error), error);
    REQUIRE(PersonOf(actor) == hers.file);
    return Find<CharacterMovement>(actor)->capsule.height;
  };
  const float first = height();  // made here, measured from the medic
  const auto written = fs::last_write_time(hers.player);
  CHECK(height() == first);
  CHECK(fs::last_write_time(hers.player) == written);  // the same body: the file is left alone
  fs::copy_file(people / "builder" / "builder.glb", hers.body, fs::copy_options::overwrite_existing);
  CHECK(height() > first + .05f);  // the builder is taller
}

// The entry, the steps and the exit of Play without a window.
TEST_CASE("A new level has light, a floor and a player who stands on it")
{
  for (const auto kind : {carver::NewLevel::Yard, carver::NewLevel::Empty}) {
    CAPTURE(int(kind));
    auto app = std::make_unique<App>();
    app->options.offscreen = true;
    carver::Layout land;
    CHECK(carver::MakeNewLevel(kind, "somebody", app->scene, land) == "");
    CHECK(app->scene.playerActor == "somebody");
    CHECK(app->scene.render.sun.elevationDeg > 5);
    CHECK(app->scene.render.sun.sunIntensity > .5f);
    CHECK(app->scene.render.lightingMode == LightingMode::Approximate);  // nothing to wait for
    REQUIRE(app->physics.Init());
    app->EnterEdit();
    app->playerAsset = MakeDefaultPlayer();
    app->playerAsset.input.bindings.clear();
    LoadObjectActors((ProjectRoot() / "assets" / "player.actor.json").string(), app->scene, app->playerAsset, app->actorAssets);
    for (const auto& a : app->scene.actors) CHECK_MESSAGE(FindActorAsset(app->actorAssets, a.asset), a.asset);
    const auto start = app->scene.playerStart;
    // Play begins at the player start and not where the editor looks at him from. After a flight it begins there.
    app->ShowStart(start + glm::vec3(1.3f, 2.7f, 4.8f), 5, -9);
    app->EnterPlay();
    for (int i = 0; i < 60; ++i) app->UpdatePlay(1.f / 60);
    CHECK(app->physics.CharacterOnGround());
    CHECK(glm::distance(app->physics.CharacterFeet(), start) < .1f);
    app->EnterEdit();
    app->camera.position += glm::vec3(1, 2, 0);  // the editor came back at his eyes
    app->EnterPlay();
    CHECK(app->physics.CharacterFeet().x == doctest::Approx(app->camera.position.x).epsilon(.01));
    CHECK(app->physics.CharacterFeet().y > start.y + .5f);
    app->EnterEdit();
    if (kind == carver::NewLevel::Empty)
      for (const float x : {-19.f, 19.f})
        for (const float z : {-19.f, 19.f}) {
          RayHit hit;
          REQUIRE(app->physics.Raycast({x, 5, z}, {0, -1, 0}, 10, hit));
          CHECK(hit.position.y == doctest::Approx(0).epsilon(.001));
        }
    app->physics.Shutdown();
  }
}

TEST_CASE("A test yard that is missing or broken gives an empty level and says so")
{
  const auto folder = EmptyFolder("carver_no_yard_test");
  for (const char* text : {"", "{ this is no level"}) {
    const auto yard = (folder / "Yard").string();
    if (*text) for (const char* ending : {".scene.json", ".carver.json"}) REQUIRE(WriteFileAtomic(yard + ending, text));
    Scene scene;
    scene.objects.resize(3);  // what was there before
    carver::Layout land;
    const auto said = carver::MakeNewLevel(carver::NewLevel::Yard, "", scene, land, yard);
    CHECK(said.find("begins empty") != std::string::npos);
    CHECK(scene.playerActor.empty());
    CHECK(scene.objects.size() == 1);
    CHECK(scene.render.sun.sunIntensity > .5f);
  }
}
