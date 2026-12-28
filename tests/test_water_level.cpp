// Water as a thing of the level: what older levels turn into, several bodies at once, and what the commands of the
// editor do with it.
#include <doctest/doctest.h>
#include <live/ArrangeLevel.h>
#include <live/LevelCommands.h>
#include <live/LinkedMembers.h>
#include <carver/WorldCheck.h>
#include <engine/Paths.h>
#include <engine/scene/Content.h>
#include <engine/scene/LevelMotion.h>
#include <engine/scene/WaterField.h>

#include <filesystem>
#include <fstream>
#include <set>
#include <system_error>

using namespace cave;

namespace {
// Lies still: its surface is its level.
WaterBody Still(uint32_t id,glm::vec3 position,glm::vec2 size,float turnDeg=0)
{
  WaterBody b;
  b.id=id;
  b.name="Lake";
  b.position=position;
  b.size=size;
  b.turnDeg=turnDeg;
  b.waveHeight=0;
  return b;
}
LevelSelection Only(LevelKey key)
{
  LevelSelection set;
  set.Pick(key);
  return set;
}
// What somebody at this place stands or swims in.
WaterHere Asked(const Scene& scene,glm::vec3 place)
{
  WaterField field;
  field.Set(scene.render.water,0);
  return field.At(place);
}
// Everything `written` says, `kept` says too, numbers as a level holds them. `kept` may say more: what a file left to
// the values a thing starts with is written out when the level is saved.
bool SaysTheSame(const json& written,const json& kept)
{
  if (written.is_object()) {
    if (!kept.is_object()) return false;
    for (const auto& [key,value]:written.items()) if (!kept.contains(key) || !SaysTheSame(value,kept.at(key))) return false;
    return true;
  }
  if (written.is_array()) {
    if (!kept.is_array() || kept.size()!=written.size()) return false;
    for (size_t i=0;i<written.size();++i) if (!SaysTheSame(written[i],kept[i])) return false;
    return true;
  }
  if (written.is_number() && kept.is_number()) return float(written.get<double>())==float(kept.get<double>());
  return written==kept;
}
}  // namespace

TEST_CASE("Water of an older level becomes things of the level, where it was")
{
  // As older levels have it: numbers missing or the same twice, and the level's counter knows nothing of them.
  Scene old;
  old.render.water.windDeg=40;
  old.render.water.bodies={Still(0,{3,1,2},glm::vec2(0)),Still(0,{30,8.35f,-3},{34,28},20),Still(1,{-20,-.1f,19},{18,14}),Still(1,{5,2,5},{4,4})};
  old.render.water.bodies[1].clarity=.7f;
  Object crate;
  crate.id=old.NewId();
  old.objects.push_back(crate);
  const auto folder=std::filesystem::temp_directory_path()/("carver-water-"+NewContentId());
  std::filesystem::create_directories(folder);
  const std::string file=(folder/"old.scene.json").string();
  REQUIRE(SaveScene(file,old));
  Scene level;
  REQUIRE(LoadScene(file,level));
  std::filesystem::remove(file);
  std::filesystem::remove(folder);

  const auto& bodies=level.render.water.bodies;
  REQUIRE(bodies.size()==4);
  std::set<uint32_t> numbers;
  for (size_t i=0;i<bodies.size();++i) {
    CAPTURE(i);
    CHECK(bodies[i].id!=0);
    CHECK(numbers.insert(bodies[i].id).second);
    // A number that was good is kept: links of the level point at it.
    if (i==2) CHECK(bodies[i].id==1);
    auto same=old.render.water.bodies[i];
    same.id=bodies[i].id;
    CHECK(json(bodies[i])==json(same));
  }
  CHECK(level.render.water.windDeg==40);
  // What is put into the level next gets a number no water has.
  CHECK(!numbers.contains(level.NewId()));

  // Each is a row of the level's list, a sea under that name.
  carver::Layout layout;
  int seas=0,waters=0;
  for (const auto& row:LevelItems{level,layout}.Rows()) if (row.key.kind==LevelKind::Water) {
    CHECK(numbers.contains(row.key.id));
    (row.type=="Sea" ? seas : waters)++;
  }
  CHECK(seas==1);
  CHECK(waters==3);
}

TEST_CASE("Water gets a number of its own even where the highest number there can be is taken")
{
  LevelWater water;
  water.bodies={Still(~0u,{0,0,0},{4,4}),Still(0,{9,0,0},{4,4}),Still(0,{18,0,0},{4,4}),Still(1,{27,0,0},{4,4})};
  water.Settle();
  std::set<uint32_t> numbers;
  for (size_t i=0;i<water.bodies.size();++i) {
    CAPTURE(i);
    CHECK(water.bodies[i].id!=0);
    CHECK(numbers.insert(water.bodies[i].id).second);
  }
  // Numbers that were good are kept: links of the level point at them.
  CHECK(water.bodies[0].id==~0u);
  CHECK(water.bodies[3].id==1);
  // Water put in after that gets a number too.
  CHECK(water.NewId()!=0);
  CHECK(!numbers.contains(water.NewId()));
}

TEST_CASE("Water of a level that was not read from its file gets the numbers the file gives it")
{
  // As a level written by hand has it: water without numbers. An older editor worked on it like that, and what it kept
  // of unsaved work is the level as it had it.
  Scene old;
  old.render.water.bodies={Still(0,{3,1,2},{6,6}),Still(0,{30,8.35f,-3},{34,28},20)};
  Object crate;
  crate.id=old.NewId();
  old.objects.push_back(crate);
  const auto folder=std::filesystem::temp_directory_path()/("carver-water-"+NewContentId());
  std::filesystem::create_directories(folder);
  const std::string file=(folder/"old.scene.json").string();
  REQUIRE(SaveScene(file,old));
  Scene level;
  REQUIRE(LoadScene(file,level));
  std::filesystem::remove(file);
  std::filesystem::remove(folder);
  REQUIRE(level.render.water.bodies.size()==2);

  Scene kept=json(old).get<Scene>();
  SettleWater(kept);
  REQUIRE(kept.render.water.bodies.size()==2);
  for (size_t i=0;i<2;++i) {
    CAPTURE(i);
    CHECK(kept.render.water.bodies[i].id!=0);
    CHECK(kept.render.water.bodies[i].id==level.render.water.bodies[i].id);
  }
  CHECK(kept.render.water.bodies[0].id!=kept.render.water.bodies[1].id);
  // Settled, it stays as it is.
  const json once=kept;
  SettleWater(kept);
  CHECK(json(kept)==once);
  // What is put into the level next gets a number no water has.
  const uint32_t next=kept.NewId();
  for (const auto& body:kept.render.water.bodies) CHECK(body.id!=next);
}

TEST_CASE("Several waters: a place has the one that covers it, and water that was moved is swum in where it is now")
{
  Scene scene;
  carver::Layout layout;
  scene.render.water.bodies={Still(scene.NewId(),{0,0,0},{10,10}),Still(scene.NewId(),{40,5,0},{6,6})};
  const LevelKey lake{LevelKind::Water,scene.render.water.bodies[0].id},tarn{LevelKind::Water,scene.render.water.bodies[1].id};
  CHECK(Asked(scene,{2,-1,2}).id==lake.id);
  CHECK(Asked(scene,{2,-1,2}).depth==doctest::Approx(1));
  CHECK(Asked(scene,{41,4.5f,1}).id==tarn.id);
  CHECK(!Asked(scene,{20,-1,0}));
  // Below the upper one but beside it there is no water.
  CHECK(!Asked(scene,{44,4,0}));

  // Dragged across the level: 20 m along x, and up by half a metre.
  LevelCommands edit{scene,layout};
  edit.TransformSet(Only(lake),edit.Anchor(lake).position,{20,.5f,0});
  CHECK(!Asked(scene,{2,-1,2}));
  CHECK(Asked(scene,{22,-1,2}).id==lake.id);
  CHECK(Asked(scene,{22,-1,2}).depth==doctest::Approx(1.5f));
  CHECK(Asked(scene,{41,4.5f,1}).id==tarn.id);

  // A side pulled out: twice as long along x, around its middle.
  edit.TransformSet(Only(lake),edit.Anchor(lake).position,glm::vec3(0),glm::mat3(1),{2,1,1});
  CHECK(scene.render.water.Find(lake.id)->size==glm::vec2(20,10));
  CHECK(Asked(scene,{11,0,0}).id==lake.id);
  CHECK(!Asked(scene,{11,0,6}));

  // One above the other: who is under both is in the one whose surface is next above.
  scene.render.water.Find(tarn.id)->position={20,5,0};
  CHECK(Asked(scene,{20,-.2f,0}).id==lake.id);
  CHECK(Asked(scene,{20,4,0}).id==tarn.id);
  // Switched off, it is no water.
  scene.render.water.Find(tarn.id)->enabled=false;
  CHECK(!Asked(scene,{20,4,0}));
}

TEST_CASE("Water is moved, turned, sized, copied and removed like the other things of a level")
{
  Scene scene;
  carver::Layout layout;
  Object rock;
  rock.id=scene.NewId();
  rock.transform.position={1,0,1};
  scene.objects.push_back(rock);
  scene.render.water.bodies={Still(scene.NewId(),{4,2,-6},{8,4},30),Still(scene.NewId(),{0,0,0},glm::vec2(0))};
  const LevelKey lake{LevelKind::Water,scene.render.water.bodies[0].id},sea{LevelKind::Water,scene.render.water.bodies[1].id};
  const LevelKey stone{LevelKind::Object,rock.id};
  LevelCommands edit{scene,layout};
  const auto body=[&](LevelKey key) -> WaterBody& {return *scene.render.water.Find(key.id);};

  // Where it is held: its middle, turned around the upright axis only.
  CHECK(edit.Anchor(lake).position==glm::vec3(4,2,-6));
  CHECK(edit.Anchor(lake).rotationDeg==glm::vec3(0,30,0));

  // Turned by a quarter around a point beside it: it goes around that point and stays level.
  const glm::mat3 quarter=RotationMatrix({0,90,0});
  edit.TransformSet(Only(lake),{0,2,-6},glm::vec3(0),quarter);
  CHECK(body(lake).turnDeg==doctest::Approx(120));
  CHECK(glm::distance(body(lake).position,quarter*glm::vec3(4,0,0)+glm::vec3(0,2,-6))<1e-4f);
  CHECK(body(lake).position.y==doctest::Approx(2));
  // A turn that would tip it over leaves it level: it keeps what there is of it around the upright axis.
  edit.TransformSet(Only(lake),body(lake).position,glm::vec3(0),RotationMatrix({90,0,0}));
  CHECK(body(lake).position.y==doctest::Approx(2));
  CHECK(body(lake).size==glm::vec2(8,4));

  // Sized along the level's x: each of its sides takes its share, and its depth nothing.
  body(lake).turnDeg=90;
  edit.TransformSet(Only(lake),body(lake).position,glm::vec3(0),glm::mat3(1),{3,5,1});
  CHECK(body(lake).size.x==doctest::Approx(8));
  CHECK(body(lake).size.y==doctest::Approx(12));
  // A sea has no size to change, only a level.
  edit.TransformSet(Only(sea),glm::vec3(0),{0,1.5f,0},glm::mat3(1),{2,2,2});
  CHECK(body(sea).Endless());
  CHECK(body(sea).position.y==doctest::Approx(1.5f));

  // Held by something else, it goes where that goes.
  REQUIRE(LevelHierarchy{scene}.ParentTo(Only(lake),stone));
  LevelHierarchy{scene}.Validate(layout);
  CHECK(LevelHierarchy{scene}.Parent(lake)==stone);
  const glm::vec3 before=body(lake).position;
  edit.TransformSet(Only(stone),rock.transform.position,{0,3,7});
  CHECK(glm::distance(body(lake).position,before+glm::vec3(0,3,7))<1e-4f);

  // A copy has a number of its own, and the original stays.
  auto picked=Only(lake);
  REQUIRE(edit.Duplicate(picked));
  REQUIRE(scene.render.water.bodies.size()==3);
  const LevelKey copy=picked.Primary();
  CHECK(copy.kind==LevelKind::Water);
  CHECK(copy.id!=lake.id);
  CHECK(copy.id!=sea.id);
  CHECK(copy.id!=stone.id);
  CHECK(body(copy).name=="Lake copy");
  CHECK(body(copy).size==body(lake).size);
  CHECK(LevelHierarchy{scene}.Parent(copy)==stone);

  // Removed, it is gone with what the level noted about it.
  auto gone=Only(lake);
  edit.Erase(gone);
  CHECK(!scene.render.water.Find(lake.id));
  CHECK(scene.render.water.Find(copy.id));
  CHECK(scene.render.water.Find(sea.id));
  CHECK(!LevelHierarchy{scene}.Find(lake));
  CHECK(scene.objects.size()==1);
}

TEST_CASE("A level with water still opens where water is not yet a thing of the level")
{
  // Files hold the kinds by name. A name a program does not know is no kind for it, and what the level notes about such
  // a thing is dropped when it opens: folders, groups and what holds it. The water itself is in the render settings as
  // it always was.
  const auto link=json::parse(R"({"key":{"kind":"Brine","id":7},"parent":{"kind":"Object","id":1},"folder":"Pools"})").get<LevelLink>();
  CHECK(link.key.kind==LevelKind::None);
  CHECK(link.parent==LevelKey{LevelKind::Object,1});
  std::vector<LevelLink> links{link};
  ValidateLevelLinks(links,{{LevelKind::Object,1}});
  CHECK(links.empty());
  CHECK(json(LevelKey{LevelKind::Water,3}).at("kind")=="Water");

  // The kinds of Carver come after all others: what asks whether rock is hidden counts on it.
  for (const auto kind:{LevelKind::Object,LevelKind::Light,LevelKind::Actor,LevelKind::Fog,LevelKind::Reflection,LevelKind::Water}) {
    CHECK(kind<LevelKind::Shape);
    CHECK(!LevelKey{kind,1}.Carver());
  }
  for (const auto kind:{LevelKind::Shape,LevelKind::Chamber,LevelKind::Passage}) CHECK(LevelKey{kind,1}.Carver());
}

TEST_CASE("Water held by something that moves in Play stays where it is, and the level knows that it does")
{
  // Fog follows what holds it. Water has one place for as long as a level plays: the level's motion knows it as a
  // thing that stays, so that the editor can say "Fixed in Play" instead of showing a hold that does nothing.
  Scene scene;
  ActorInstance raft;
  raft.id=scene.NewId();
  raft.mobility=Mobility::Movable;
  scene.actors.push_back(raft);
  FogZone mist;
  mist.id=scene.NewId();
  scene.render.fogZones.push_back(mist);
  Light lamp;
  lamp.id=scene.NewId();
  lamp.position={2,3,0};
  scene.lights.push_back(lamp);
  scene.render.water.bodies={Still(scene.NewId(),{4,1,0},{6,6},30)};
  const LevelKey boat{LevelKind::Actor,raft.id},fog{LevelKind::Fog,mist.id},light{LevelKind::Light,lamp.id};
  const LevelKey pool{LevelKind::Water,scene.render.water.bodies[0].id};
  LevelHierarchy tree{scene};
  tree.Edit(fog).parent=boat;
  tree.Edit(pool).parent=boat;
  tree.Edit(light).parent=pool;

  LevelMotion motion;
  motion.Build(scene);
  // The control: fog goes along with the raft.
  REQUIRE(motion.nodes.contains(fog));
  CHECK(motion.Moving(fog));
  CHECK(!motion.nodes.at(fog).blocked);
  // Water is known, stays, and is marked as held back.
  REQUIRE(motion.nodes.contains(pool));
  CHECK(!motion.Moving(pool));
  CHECK(motion.nodes.at(pool).blocked);
  CHECK(motion.World(pool,{}).position==glm::vec3(4,1,0));
  CHECK(motion.World(pool,{}).rotationDeg==glm::vec3(0,30,0));
  // What water holds stays with it.
  REQUIRE(motion.nodes.contains(light));
  CHECK(motion.nodes.at(light).parent==pool);
  CHECK(!motion.Moving(light));
  CHECK(!motion.nodes.at(light).blocked);
  // Held by something that stands still, nothing is held back.
  scene.actors[0].mobility=Mobility::Static;
  motion.Build(scene);
  REQUIRE(motion.nodes.contains(pool));
  CHECK(!motion.nodes.at(pool).blocked);
}

TEST_CASE("Mirrored, water covers the other side and is turned the other way")
{
  Scene scene;
  carver::Layout layout;
  std::vector<ActorAsset> assets;
  scene.render.water.bodies={Still(scene.NewId(),{6,2,3},{8,4},30)};
  const LevelKey lake{LevelKind::Water,scene.render.water.bodies[0].id};
  auto& body=scene.render.water.bodies[0];
  const ArrangeLevel edit{{scene,layout},assets};
  // A place near one of its corners, and one just beyond that side.
  const glm::vec3 in=body.position+3.5f*body.Axis(0)+1.5f*body.Axis(1),out=body.position+3.5f*body.Axis(0)+2.5f*body.Axis(1);
  REQUIRE(body.Covers({in.x,in.z}));
  REQUIRE(!body.Covers({out.x,out.z}));

  // Across x, around a point of the level: what it covered on this side it covers on the other.
  REQUIRE(edit.Mirror(Only(lake),0,{1,0,0}));
  CHECK(body.position==glm::vec3(-4,2,3));
  CHECK(body.turnDeg==doctest::Approx(-30));
  CHECK(body.size==glm::vec2(8,4));
  CHECK(body.Covers({2-in.x,in.z}));
  CHECK(!body.Covers({2-out.x,out.z}));
  // Across z it turns back.
  REQUIRE(edit.Mirror(Only(lake),2,{0,0,0}));
  CHECK(body.position==glm::vec3(-4,2,-3));
  CHECK(body.turnDeg==doctest::Approx(30));
  CHECK(body.Covers({2-in.x,-in.z}));
  CHECK(!body.Covers({2-out.x,-out.z}));
  // Across the upright axis only its level changes: it still lies flat, turned as it was.
  REQUIRE(edit.Mirror(Only(lake),1,{0,0,0}));
  CHECK(body.position==glm::vec3(-4,-2,-3));
  CHECK(body.turnDeg==doctest::Approx(30));
  CHECK(body.size==glm::vec2(8,4));
}

TEST_CASE("A linked copy of water follows its source in what it is, not in where it lies")
{
  Scene scene;
  carver::Layout layout;
  scene.render.water.bodies={Still(scene.NewId(),{0,1,0},{10,6},15)};
  const LevelKey lake{LevelKind::Water,scene.render.water.bodies[0].id};
  auto picked=Only(lake);
  REQUIRE(LinkedMembers::Place({scene,layout},picked,{30,0,0}));
  REQUIRE(scene.render.water.bodies.size()==2);
  const LevelKey copy=picked.Primary();
  REQUIRE(copy.kind==LevelKind::Water);
  REQUIRE(copy.id!=lake.id);
  REQUIRE(LevelHierarchy{scene}.Find(copy));
  CHECK(LevelHierarchy{scene}.Find(copy)->prototype==lake);
  const auto body=[&](LevelKey key) -> WaterBody& {return *scene.render.water.Find(key.id);};
  CHECK(body(copy).position==glm::vec3(30,1,0));
  body(copy).clarity=2;  // changed on the copy: its own from now on

  const Scene prior=scene;
  body(lake).waveHeight=.4f;
  body(lake).clarity=9;
  body(lake).size={14,6};
  body(lake).position={5,2,5};
  body(lake).turnDeg=45;
  CHECK(LinkedMembers::Refresh(prior,layout,scene,layout)==0);
  // What it is comes from the source, as long as the copy has not been given its own.
  CHECK(body(copy).waveHeight==doctest::Approx(.4f));
  CHECK(body(copy).size==glm::vec2(14,6));
  CHECK(body(copy).clarity==doctest::Approx(2));
  // Where it lies and how it is turned is the copy's.
  CHECK(body(copy).position==glm::vec3(30,1,0));
  CHECK(body(copy).turnDeg==doctest::Approx(15));
  CHECK(body(copy).id==copy.id);
  CHECK(body(copy).name=="Lake copy");
}

TEST_CASE("The check of the world knows water: what the level notes about it is no loose end")
{
  Scene scene;
  scene.playerStart={};
  carver::Layout layout;
  const auto said=[&](const char* words) {
    const auto issues=carver::CheckWorld(scene,layout,nullptr,PlayerDims{});
    return std::count_if(issues.begin(),issues.end(),[&](const carver::CheckIssue& issue) {
      return issue.text.find(words)!=std::string::npos;});
  };
  // The control: a level without water and without notes has nothing to say.
  REQUIRE(carver::CheckWorld(scene,layout,nullptr,PlayerDims{}).empty());

  scene.render.water.bodies={Still(scene.NewId(),{0,1,0},{10,6}),Still(scene.NewId(),{40,1,0},{4,4})};
  const LevelKey lake{LevelKind::Water,scene.render.water.bodies[0].id},tarn{LevelKind::Water,scene.render.water.bodies[1].id};
  LevelHierarchy tree{scene};
  tree.Edit(lake).folder="Pools";
  tree.Edit(tarn).parent=lake;
  CHECK(carver::CheckWorld(scene,layout,nullptr,PlayerDims{}).empty());
  CHECK(said("organization entry")==0);
  CHECK(said("broken parent link")==0);

  // Two waters under one number are told apart by nothing: that is said, where the second one lies.
  scene.render.water.bodies[1].id=lake.id;
  const auto issues=carver::CheckWorld(scene,layout,nullptr,PlayerDims{});
  CHECK(said("duplicate item ID")==1);
  const auto twice=std::find_if(issues.begin(),issues.end(),[](const carver::CheckIssue& issue) {
    return issue.text.find("duplicate item ID")!=std::string::npos;});
  REQUIRE(twice!=issues.end());
  CHECK(twice->pos==glm::vec3(40,1,0));
}

TEST_CASE("The water of every level of the project is read and written again as its file has it")
{
  const auto folder=std::filesystem::temp_directory_path()/("carver-water-"+NewContentId());
  std::filesystem::create_directories(folder);
  struct Gone {
    std::filesystem::path folder;
    ~Gone() {std::error_code ignored; std::filesystem::remove_all(folder,ignored);}
  } gone{folder};
  const std::string again=(folder/"again.scene.json").string();
  const json::json_pointer where("/render/water/bodies"),wind("/render/water/windDeg");

  // Compares what a file says of its water with the level it becomes: when read, when written again and when that is
  // read. Gives the number of waters the file has. The file itself is only read.
  const auto waters=[&](const std::filesystem::path& file) {
    std::ifstream in(file,std::ios::binary);
    const json said=json::parse(in,nullptr,false);
    if (!said.is_object() || !said.contains(where) || !said.at(where).is_array() || said.at(where).empty()) return 0;
    const json& written=said.at(where);
    Scene level;
    REQUIRE(LoadScene(file.string(),level));
    REQUIRE(SaveScene(again,level));
    std::ifstream back(again,std::ios::binary);
    const json saved=json::parse(back,nullptr,false);
    REQUIRE(saved.is_object());
    REQUIRE(saved.contains(where));
    const json& kept=saved.at(where);
    Scene second;
    REQUIRE(LoadScene(again,second));

    const auto& bodies=level.render.water.bodies;
    REQUIRE(bodies.size()==written.size());
    REQUIRE(kept.size()==written.size());
    std::set<uint32_t> numbers,ofFile;
    for (size_t i=0;i<bodies.size();++i) {
      CAPTURE(i);
      json body=written[i];
      const uint32_t number=body.value("id",0u);
      body.erase("id");
      // A number of its own stays, what the level notes about the water points at it. Without one, or with one an
      // earlier water has, the water gets a new one.
      if (number && ofFile.insert(number).second) CHECK(bodies[i].id==number);
      CHECK(bodies[i].id!=0);
      CHECK(numbers.insert(bodies[i].id).second);
      CHECK(SaysTheSame(body,json(bodies[i])));
      CHECK(SaysTheSame(body,kept[i]));
      CHECK(kept[i].value("id",0u)==bodies[i].id);
    }
    if (said.contains(wind)) CHECK(float(said.at(wind).get<double>())==level.render.water.windDeg);
    CHECK(json(second.render.water)==json(level.render.water));
    // What is put into the level next gets a number no water has.
    CHECK(!numbers.contains(second.NewId()));
    return int(bodies.size());
  };

  // The control: a level this program wrote, a lake in a folder and a sea held by the lake.
  {
    Scene made;
    made.render.water.windDeg=25;
    made.render.water.bodies={Still(made.NewId(),{0,1,0},{10,6},15),Still(made.NewId(),{40,1,0},glm::vec2(0))};
    const LevelKey lake{LevelKind::Water,made.render.water.bodies[0].id},sea{LevelKind::Water,made.render.water.bodies[1].id};
    LevelHierarchy tree{made};
    tree.Edit(lake).folder="Pools";
    tree.Edit(sea).parent=lake;
    const auto file=folder/"made.scene.json";
    REQUIRE(SaveScene(file.string(),made));
    CHECK(waters(file)==2);
    Scene level;
    REQUIRE(LoadScene(file.string(),level));
    carver::Layout layout;
    LevelHierarchy notes{level};
    notes.Validate(layout);
    REQUIRE(notes.Find(lake));
    CHECK(notes.Find(lake)->folder=="Pools");
    CHECK(notes.Parent(sea)==lake);
    // A file without water becomes a level without water.
    Scene dry;
    const auto none=folder/"dry.scene.json";
    REQUIRE(SaveScene(none.string(),dry));
    CHECK(waters(none)==0);
    Scene empty;
    REQUIRE(LoadScene(none.string(),empty));
    CHECK(empty.render.water.bodies.empty());
  }

  // The levels of the project the tests were given, whatever they hold today.
  int read=0,holding=0,all=0;
  if (const auto levels=ProjectRoot()/"levels";std::filesystem::is_directory(levels)) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry:std::filesystem::directory_iterator(levels))
      if (entry.path().filename().string().ends_with(".scene.json")) files.push_back(entry.path());
    std::sort(files.begin(),files.end());
    for (const auto& file:files) {
      const std::string name=file.filename().string();
      CAPTURE(name);
      const int found=waters(file);
      ++read;
      if (found>0) {
        ++holding;
        all+=found;
      }
    }
  }
  MESSAGE("levels of the project: " << read << ", with water: " << holding << ", waters: " << all);
  // Without a level that holds water only the control was measured: that is no answer about the project's levels.
  REQUIRE_MESSAGE(read>0,"No level of the project was read, so nothing of the project was measured.");
  CHECK_MESSAGE(holding>0,"No level of the project holds water, so only the control was measured.");
}
