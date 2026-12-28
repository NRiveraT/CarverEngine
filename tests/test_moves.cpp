// The library of moves: any move on any body, text moves, changes on disk, the check in words.
// No case here writes the moves of the project: each works on a copy of the library in a folder of its own (MoveFixture).
#include <doctest/doctest.h>

#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <engine/scene/Content.h>
#include <engine/scene/MeshData.h>
#include <engine/scene/MoveLibrary.h>
#include <engine/scene/MoveText.h>
#include <engine/scene/Scene.h>
#include <game/Person.h>

#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>
#include <glm/gtx/vector_angle.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <system_error>

using namespace cave;

namespace {
ModelAsset Body(const std::string& person)
{
  std::string error;
  REQUIRE_MESSAGE(ImportPerson(person,error),error);
  return ReadContent(PersonId(person)).model;
}
// Places of all bones at one moment, metres.
std::map<std::string,glm::vec3> At(const Skeleton& rig,const std::string& move,float seconds)
{
  JointPose pose;
  pose.clip=move;
  pose.loop=false;
  std::vector<Skeleton::Bone> bones;
  rig.Sample(pose,seconds,bones);
  std::vector<glm::mat4> world;
  std::map<std::string,glm::vec3> out;
  for (size_t i=0;i<rig.nodes.size();++i) {
    auto m=rig.nodes[i].local;
    if (bones[i].changed) {
      const auto* v=bones[i].v;
      m=glm::mat4_cast(glm::normalize(glm::quat(v[1].w,v[1].x,v[1].y,v[1].z)));
      for (int k=0;k<3;++k) m[k]*=v[2][k];
      m[3]=glm::vec4(glm::vec3(v[0]),1);
    }
    world.push_back(rig.nodes[i].parent<0?m:world[size_t(rig.nodes[i].parent)]*m);
    out[rig.nodes[i].name]=rig.scale*glm::vec3(world.back()[3]);
  }
  return out;
}
float Lean(const std::map<std::string,glm::vec3>& p)
{
  const auto d=p.at("neck_01")-p.at("pelvis");
  return glm::degrees(std::atan2(d.z,d.y));
}
namespace fs=std::filesystem;

// The files of a folder and of the folders in it, each with its bytes.
using Listing=std::map<std::string,std::string>;
Listing ListFiles(const fs::path& folder)
{
  Listing out;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(folder,ec),end;!ec && it!=end;it.increment(ec)) {
    std::error_code no;
    if (!it->is_regular_file(no)) continue;
    const auto bytes=ReadBinaryFile(it->path().string());
    out[fs::relative(it->path(),folder,no).generic_string()]=bytes?std::string(bytes->begin(),bytes->end()):"cannot be read";
  }
  return out;
}
// What became of the files, in words. Empty when the names and the bytes are the same.
std::string Changes(const Listing& before,const Listing& now)
{
  std::string out;
  for (const auto& [name,bytes]:before) {
    const auto it=now.find(name);
    if (it==now.end()) out+=" gone: "+name+".";
    else if (it->second!=bytes) out+=" changed: "+name+".";
  }
  for (const auto& [name,_]:now) if (!before.contains(name)) out+=" new: "+name+".";
  return out;
}
bool Within(const fs::path& inner,const fs::path& outer)
{
  std::error_code ec;
  for (auto p=fs::weakly_canonical(inner,ec);!ec;p=p.parent_path()) {
    if (fs::equivalent(p,outer,ec)) return true;
    ec.clear();
    if (p==p.parent_path()) break;
  }
  return false;
}

// The moves of one test: a copy of the library in a folder made for it. While this lives the library reads and writes
// the copy, and the folder it was copied from is only read. When the test ends, also when it stops early, the library is
// the one from before again, the copy is removed, and the folder it was copied from is compared with what it was.
struct MoveFixture {
  fs::path source;   // where the moves were when the test began
  fs::path folder;   // the copy: made here, removed here
  Listing was;       // the files of `source` when the test began

  MoveFixture()
  {
    try {Begin();} catch (...) {End();throw;}
  }
  ~MoveFixture()
  {
    End();
    std::string changes;
    try {changes=Changes(was,ListFiles(source));} catch (const std::exception& e) {changes=std::string(" cannot be compared: ")+e.what();}
    CHECK_MESSAGE(changes.empty(),"The moves this test began with did not stay as they were:"<<changes);
  }
  MoveFixture(const MoveFixture&)=delete;
  MoveFixture& operator=(const MoveFixture&)=delete;

private:
  fs::path before;   // what the library was set to: empty for the moves of the project
  bool made=false,chosen=false;

  void Begin()
  {
    source=MoveFolder();
    REQUIRE(fs::is_directory(source));
    was=ListFiles(source);
    // A folder that could be made new belongs to this test and to nobody else. Only such a folder is used.
    const auto stamp=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    for (int i=0;i<16 && !made;++i) {
      std::error_code ec;
      folder=fs::temp_directory_path()/("CarverMoves-"+stamp+"-"+std::to_string(i));
      made=fs::create_directory(folder,ec);
    }
    REQUIRE_MESSAGE(made,"A folder for the moves of the test cannot be made: "<<folder.string());
    REQUIRE(!Within(folder,source));
    // What the library reads of its folder: captured moves, text moves and the list.
    for (const auto& [name,_]:was) {
      if (name.find('/')!=std::string::npos) continue;
      if (!name.ends_with(".glb") && !name.ends_with(".move.json") && name!="library.json") continue;
      std::error_code ec;
      fs::copy_file(source/name,folder/name,ec);
      REQUIRE_MESSAGE(!ec,"Cannot copy "<<name<<": "<<ec.message());
    }
    before=SetMoveFolder(folder);
    chosen=true;
    // Before the test writes anything: the library has to be the copy.
    REQUIRE(fs::equivalent(MoveFolder(),folder));
  }
  void End() noexcept
  {
    std::error_code ec;
    if (chosen) SetMoveFolder(before);
    if (made) fs::remove_all(folder,ec);
    chosen=made=false;
  }
};

// A file of the test in its copy of the library, gone afterwards. A file of that name that came with the copy makes way.
struct Temporary {
  fs::path path;
  Temporary(const MoveFixture& moves,const std::string& name):path(moves.folder/name) {Remove();}
  ~Temporary() {Remove();}
  void Write(const std::string& text) {REQUIRE(WriteFileAtomic(path.string(),text));ReloadMoves();}
private:
  void Remove() {std::error_code ec;fs::remove(path,ec);ReloadMoves();}
};
} // namespace

TEST_CASE("Every move of the library plays on every person")
{
  MoveFixture moves;
  const auto a=Body("builder"),b=Body("medic");
  REQUIRE(Moves().size()>=7);
  for (const auto* model:{&a,&b}) {
    const auto& rig=*model->Geometry()->skin;
    CHECK(rig.clips.empty()); // the mesh of a person has no copy of them
    for (const auto& move:Moves()) {
      CAPTURE(move.name);
      CHECK(move.error.empty());
      const auto* clip=rig.FindClip("="+move.name);
      REQUIRE(clip);
      CHECK(clip->name==move.name);
      CHECK(clip->duration>.1f);
      for (const auto& [bone,p]:At(rig,"="+move.name,clip->duration*.4f)) CHECK(std::isfinite(glm::dot(p,p)));
    }
    CHECK(rig.FindClip("no_such_move")==nullptr);
    CHECK(rig.FindClip("")==nullptr);
    CHECK(rig.FindClip("sprint")!=nullptr); // missing or not, something nearest plays
  }
}

TEST_CASE("A style changes what it names and leaves the feet on the ground")
{
  MoveFixture moves;
  const auto model=Body("builder");
  const auto& rig=*model.Geometry()->skin;
  const auto* walk=rig.FindClip("=walk");
  const auto* tired=rig.FindClip("=walk_tired");
  REQUIRE(walk);
  REQUIRE(tired);
  CHECK(tired->duration==doctest::Approx(1.35f).epsilon(.01));
  CHECK(rig.GaitOf(*tired).speed==doctest::Approx(.8f).epsilon(.12));
  float lean=0,before=0;
  for (int i=0;i<10;++i) {
    lean+=Lean(At(rig,"=walk_tired",tired->duration*i/10))/10;
    before+=Lean(At(rig,"=walk",walk->duration*i/10))/10;
  }
  CHECK(lean-before>8);
  CHECK(lean-before<20);
  // The first and the last moment are the same but for the way.
  auto from=At(rig,"=walk_tired",0),to=At(rig,"=walk_tired",tired->duration);
  for (auto* p:{&from,&to}) {const auto hips=p->at("pelvis");for (auto& [_,v]:*p) v-=glm::vec3(hips.x,0,hips.z);}
  for (const auto& [bone,p]:from) {
    CAPTURE(bone);
    if (bone!="Root" && bone!="Skeleton") CHECK(glm::distance(p,to[bone])<.02f);
  }
}

TEST_CASE("Each value of a text move does what its name says, and mirroring swaps the sides")
{
  MoveFixture moves;
  const auto model=Body("builder");
  const auto& rig=*model.Geometry()->skin;
  Temporary file(moves,"test_move.move.json");
  const auto with=[&](const std::string& entry) {
    file.Write("{\"base\":\"idle\",\"corrections\":[{\"name\":\"x\","+entry+"}]}");
    const auto* info=FindMove("test_move");
    REQUIRE(info);
    REQUIRE_MESSAGE(info->error.empty(),info->error);
    return At(rig,"=test_move",.5f);
  };
  const auto plain=At(rig,"=idle",.5f);
  auto p=with("\"add\":{\"l_arm.forward\":60}");
  CHECK(p["hand_l"].z>plain.at("hand_l").z+.2f);
  CHECK(glm::distance(p["hand_r"],plain.at("hand_r"))<.002f);
  p=with("\"add\":{\"arms.out\":60}");
  CHECK(p["hand_l"].x>plain.at("hand_l").x+.2f);
  CHECK(p["hand_r"].x<plain.at("hand_r").x-.2f);
  p=with("\"set\":{\"r_arm.elbow\":90}");
  CHECK(std::acos(glm::dot(glm::normalize(p["lowerarm_r"]-p["upperarm_r"]),glm::normalize(p["hand_r"]-p["lowerarm_r"])))==doctest::Approx(glm::radians(90.f)).epsilon(.03));
  p=with("\"add\":{\"hips.up\":-0.2}");
  CHECK(p["pelvis"].y<plain.at("pelvis").y-.18f);
  CHECK(glm::distance(p["foot_l"],plain.at("foot_l"))<.01f);
  CHECK(glm::distance(p["foot_r"],plain.at("foot_r"))<.01f);
  p=with("\"add\":{\"legs.knee\":40}");
  CHECK(p["pelvis"].y<plain.at("pelvis").y-.02f);
  CHECK(glm::distance(p["foot_l"],plain.at("foot_l"))<.01f);
  p=with("\"add\":{\"l_leg.forward\":50}");
  CHECK(p["foot_l"].z>plain.at("foot_l").z+.3f);
  p=with("\"add\":{\"l_leg.knee\":60}");
  CHECK(p["foot_l"].z<plain.at("foot_l").z-.2f);
  p=with("\"add\":{\"spine.bend\":40}");
  CHECK(Lean(p)>Lean(plain)+20);
  p=with("\"add\":{\"spine.side\":25}");
  CHECK(p["head"].x>plain.at("head").x+.1f);
  p=with("\"add\":{\"head.bend\":40}");
  CHECK(glm::distance(p["hand_l"],plain.at("hand_l"))<.002f);
  p=with("\"bones\":[\"lowerarm_l\"],\"add\":[-70,0,0]");
  CHECK(p["hand_l"].z>plain.at("hand_l").z+.1f);
  // Only for a while.
  p=with("\"from\":0.6,\"to\":0.8,\"fade\":0.05,\"add\":{\"l_arm.forward\":60}");
  CHECK(glm::distance(p["hand_l"],plain.at("hand_l"))<.002f);

  file.Write("{\"base\":\"walk\",\"mirror\":true}");
  const auto a=At(rig,"=walk",.3f),b=At(rig,"=test_move",.3f);
  CHECK(glm::distance(a.at("foot_l")*glm::vec3(-1,1,1),b.at("foot_r"))<.03f);
  CHECK(glm::distance(a.at("hand_r")*glm::vec3(-1,1,1),b.at("hand_l"))<.03f);
}

TEST_CASE("A move file that changes on disk plays at once, and a mistake in it is said in words")
{
  MoveFixture moves;
  const auto model=Body("medic");
  const auto& rig=*model.Geometry()->skin;
  Temporary file(moves,"test_change.move.json");
  file.Write("{\"base\":\"walk\",\"corrections\":[{\"name\":\"a\",\"add\":{\"spine.bend\":5}}]}");
  const float before=Lean(At(rig,"=test_change",.2f));
  const auto changes=MovesChanged();
  file.Write("{\"base\":\"walk\",\"corrections\":[{\"name\":\"a\",\"add\":{\"spine.bend\":35}}]}");
  CHECK(MovesChanged()!=changes);
  CHECK(Lean(At(rig,"=test_change",.2f))>before+15);
  // Half written: the last good one goes on.
  file.Write("{\"base\":\"walk\",\"corrections\":[{\"name\":\"a\",\"add\":{\"spine.bnd\":35}}]}");
  REQUIRE(FindMove("test_change"));
  CHECK(FindMove("test_change")->error.find("spine.bnd")!=std::string::npos);
  CHECK(Lean(At(rig,"=test_change",.2f))>before+15);
  // What is written can be read again.
  MoveText text;
  std::string error;
  REQUIRE(LoadMoveText("walk_hurt",text,error));
  MoveText back;
  REQUIRE(ReadMoveText(WriteMoveText(text),back,error));
  CHECK(WriteMoveText(back)==WriteMoveText(text));
  // The names in a circle.
  file.Write("{\"base\":\"walk_tired\"}");
  CHECK(FindMove("test_change")->error.empty());
  CHECK(FindMove("test_change")->group=="Walk");
}

TEST_CASE("A person plays another walk when her file says so")
{
  MoveFixture moves;
  const auto model=Body("medic");
  const auto& rig=*model.Geometry()->skin;
  REQUIRE(rig.owner==PersonId("medic"));
  SetMoveUses(rig.owner,{{"walk","walk_tired"}});
  CHECK(rig.FindClip("walk")->name=="walk_tired");
  CHECK(rig.FindClip("=walk")->name=="walk");
  SetMoveUses(rig.owner,{{"walk","gone"}});
  CHECK(rig.FindClip("walk")->name=="walk");
  SetMoveUses(rig.owner,{});
  CHECK(rig.FindClip("walk")->name=="walk");
}

TEST_CASE("The check finds faults and is quiet about good moves")
{
  MoveFixture moves;
  const auto model=Body("builder");
  const auto& rig=*model.Geometry()->skin;
  for (const char* good:{"walk","run","idle"}) {
    CAPTURE(good);
    for (const auto& f:CheckMove(rig,std::string("=")+good,true)) FAIL_CHECK(f.text);
  }
  Temporary file(moves,"test_fault.move.json");
  file.Write("{\"base\":\"walk\",\"corrections\":[{\"name\":\"a\",\"from\":0.4,\"to\":0.42,\"fade\":0.02,\"add\":{\"l_arm.forward\":80}}]}");
  bool sharp=false;
  for (const auto& f:CheckMove(rig,"=test_fault",true)) sharp|=f.text.find("too sharply")!=std::string::npos;
  CHECK(sharp);
}

TEST_CASE("A GLB with a clip becomes a move that closes and stays under the hips")
{
  MoveFixture moves;
  std::string error;
  Temporary glb(moves,"test_import.glb");
  const auto library=ReadTextFile((MoveFolder()/"library.json").string());
  error=ImportMove(MoveFolder()/"walk.glb","test_import","Walk",true);
  REQUIRE_MESSAGE(error.empty(),error);
  const auto model=Body("medic");
  const auto& rig=*model.Geometry()->skin;
  const auto* a=rig.FindClip("=walk");
  const auto* b=rig.FindClip("=test_import");
  REQUIRE(b);
  CHECK(rig.GaitOf(*b).speed==doctest::Approx(rig.GaitOf(*a).speed).epsilon(.03));
  CHECK(FindMove("test_import")->own);
  CHECK(CheckMove(rig,"=test_import",true).empty());
  if (library) CHECK(WriteFileAtomic((MoveFolder()/"library.json").string(),*library));
  else std::filesystem::remove(MoveFolder()/"library.json");
}

TEST_CASE("The tests of moves work on a copy: the library they began with stays as it was, also when a test stops early")
{
  // The library these checks begin with is a copy as well, and it has a file of every name the cases above use.
  MoveFixture began;
  const std::string same="{\"base\":\"walk\",\"corrections\":[]}";
  for (const char* name:{"test_move.move.json","test_change.move.json","test_fault.move.json"}) REQUIRE(WriteFileAtomic((began.folder/name).string(),same));
  std::error_code ec;
  REQUIRE(fs::copy_file(began.folder/"walk.glb",began.folder/"test_import.glb",fs::copy_options::overwrite_existing,ec));
  ReloadMoves();
  REQUIRE(FindMove("test_change"));
  REQUIRE(FindMove("test_import"));
  const auto before=ListFiles(began.folder);
  REQUIRE(before.contains("library.json"));

  // What the cases above do with their files: write them, change them and bring a GLB in, which also writes the list.
  const auto work=[](const MoveFixture& moves) {
    Temporary change(moves,"test_change.move.json"),move(moves,"test_move.move.json"),fault(moves,"test_fault.move.json"),glb(moves,"test_import.glb");
    change.Write("{\"base\":\"walk\",\"corrections\":[{\"name\":\"a\",\"add\":{\"spine.bend\":35}}]}");
    move.Write("{\"base\":\"idle\"}");
    fault.Write("{\"base\":\"walk\",\"mirror\":true}");
    const auto error=ImportMove(moves.folder/"walk.glb","test_import","Walk",true);
    REQUIRE_MESSAGE(error.empty(),error);
    // It did happen, in the copy: the list names the new move and the file of the same name says something else.
    REQUIRE(FindMove("test_import"));
    CHECK(FindMove("test_import")->own);
    CHECK(ReadTextFile((moves.folder/"library.json").string())!=ReadTextFile((moves.source/"library.json").string()));
    CHECK(ReadTextFile((moves.folder/"test_change.move.json").string())!=ReadTextFile((moves.source/"test_change.move.json").string()));
  };

  SUBCASE("a test that runs to its end") {
    {
      MoveFixture moves;
      REQUIRE(fs::equivalent(moves.source,began.folder));
      work(moves);
    }
    CHECK(Changes(before,ListFiles(began.folder))=="");
    CHECK(fs::equivalent(MoveFolder(),began.folder));
    REQUIRE(FindMove("test_import"));
    CHECK(!FindMove("test_import")->own);  // the file that was there before, not the one the test brought in
  }
  SUBCASE("a test that stops early") {
    struct Stop {};
    fs::path copy;
    try {
      MoveFixture moves;
      copy=moves.folder;
      work(moves);
      throw Stop{};  // as REQUIRE does where it fails
    } catch (const Stop&) {}
    CHECK(Changes(before,ListFiles(began.folder))=="");
    CHECK(fs::equivalent(MoveFolder(),began.folder));
    CHECK(!copy.empty());
    CHECK(!fs::exists(copy));
  }
  SUBCASE("the comparison sees what these tests did before they had a copy") {
    // The control: the file of a test written over the one that was there, then removed.
    const auto path=began.folder/"test_change.move.json";
    REQUIRE(WriteFileAtomic(path.string(),std::string("{\"base\":\"idle\"}")));
    CHECK(Changes(before,ListFiles(began.folder))==" changed: test_change.move.json.");
    REQUIRE(fs::remove(path,ec));
    CHECK(Changes(before,ListFiles(began.folder))==" gone: test_change.move.json.");
  }
}
