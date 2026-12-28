#include "Person.h"
#include "PersonWear.h"

#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <engine/scene/AnimBoard.h>
#include <engine/scene/Content.h>
#include <engine/scene/MoveLibrary.h>
#include <engine/scene/Scene.h>

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace cave {
namespace {
namespace fs=std::filesystem;
const std::string kPerson=".person.json",kActor=".actor.json",kStanding="_person";

fs::path Folder() { return ProjectRoot()/"assets"/"people"; }

struct Fnv {
  uint64_t value=0xcbf29ce484222325ull;
  void Add(const void* data,size_t size) {
    const auto* p=static_cast<const unsigned char*>(data);
    for (size_t i=0;i<size;++i) value=(value^p[i])*0x100000001b3ull;
  }
};

bool SafeStem(const std::string& s)
{
  return !s.empty() && s.size()<=64 && s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos;
}

// What her mesh was made from. Another content of one of the files makes her again.
std::string Stamp(const PersonFile& person)
{
  constexpr int converter=2; // raise it when the importer gives another result
  Fnv sum;
  sum.Add(&converter,sizeof(converter));
  sum.Add(&person.scale,sizeof(person.scale));
  sum.Add(person.name.data(),person.name.size());
  const auto file=[&](const fs::path& path) {
    if (const auto bytes=ReadBinaryFile(path.string())) sum.Add(bytes->data(),bytes->size());
  };
  if (person.look.made) {
    const auto look=json(person.look).dump();
    sum.Add(look.data(),look.size());
    constexpr int maker=1; // raise it when WriteLook gives another result
    sum.Add(&maker,sizeof(maker));
    file(Folder()/"base"/"base.json");
    file(Folder()/"wear"/"wear.json");
    for (const auto& worn:person.look.worn) if (FindWear(worn.item)) file(Folder()/"wear"/worn.item/"wear.bin");
  } else file(Folder()/person.body);
  if (person.rig.own) {
    const auto rig=json(person.rig).dump();
    sum.Add(rig.data(),rig.size());
  }
  return std::to_string(sum.value);
}
fs::path StampFile(const std::string& id) { return ProjectRoot()/"assets"/"catalog"/(id+".person"); }
// The same for her player file: its heights are measured from the body.
fs::path PlayerStampFile(const std::string& id) { return ProjectRoot()/"assets"/"catalog"/(id+".player"); }

fs::path ReportFile(const std::string& id) { return ProjectRoot()/"assets"/"catalog"/(id+".body"); }

// Everybody whose file was read, by the number of the mesh.
struct Known {
  std::mutex lock;
  std::map<std::string,std::shared_ptr<const PersonFile>> all;
};
Known& Persons() { static Known known;return known; }

float BoneHeight(const Skeleton& rig,const std::string& name)
{
  std::vector<glm::mat4> world;
  for (const auto& n:rig.nodes) {
    world.push_back(n.parent<0?n.local:world[n.parent]*n.local);
    if (n.name==name) return rig.scale*world.back()[3].y;
  }
  return 0;
}

// Whether a person file has "templateCharacter": true. Lists ask for everybody at once and often, so a file is read again only
// after it changed.
bool Marked(const fs::path& path)
{
  struct Seen {
    fs::file_time_type written{};
    uintmax_t size=0;
    bool marked=false;
  };
  static std::mutex lock;
  static std::map<fs::path,Seen> files;
  std::error_code ec;
  Seen now{fs::last_write_time(path,ec),fs::file_size(path,ec)};
  std::scoped_lock hold(lock);
  auto& seen=files[path];
  if (seen.written!=now.written || seen.size!=now.size) {
    // What is wrong with a file says LoadPerson.
    if (const auto text=ReadTextFile(path.string())) try {now.marked=json::parse(*text).value("templateCharacter",false);} catch (const json::exception&) {}
    seen=now;
  }
  return seen.marked;
}

} // namespace

void SortPersons(std::vector<std::string>& files)
{
  std::vector<std::pair<bool,std::string>> order;
  for (auto& f:files) order.push_back({!Marked(Folder()/(f+kPerson)),std::move(f)});
  std::sort(order.begin(),order.end());
  for (size_t i=0;i<files.size();++i) files[i]=std::move(order[i].second);
}

std::vector<std::string> PersonFiles()
{
  std::vector<std::string> out;
  std::error_code ec;
  for (fs::directory_iterator it(Folder(),ec),end;!ec && it!=end && out.size()<256;it.increment(ec)) {
    const auto name=it->path().filename().string();
    if (name.ends_with(kPerson) && SafeStem(name.substr(0,name.size()-kPerson.size()))) out.push_back(name.substr(0,name.size()-kPerson.size()));
  }
  SortPersons(out);
  return out;
}

std::string PersonId(const std::string& file)
{
  Fnv sum;
  const auto text="person/"+file;
  sum.Add(text.data(),text.size());
  return std::to_string(sum.value);
}

namespace {
bool ReadPerson(const std::string& file,PersonFile& out,std::string& error)
{
  if (!SafeStem(file)) {error="A person file has a plain name: letters, digits, _ and -.";return false;}
  const auto path=Folder()/(file+kPerson);
  try {
    std::error_code ec;
    if (!fs::is_regular_file(path,ec)) {
      error="There is no "+path.string()+".";
      const auto all=PersonFiles();
      for (size_t i=0;i<all.size();++i) error+=(i?", ":" Persons: ")+all[i];
      return false;
    }
    std::ifstream in(path);
    const auto text=json::parse(in);
    const json known=PersonFile{};
    for (const auto& [key,_]:text.items()) if (!known.contains(key)) {error=path.filename().string()+" has an unknown entry \""+key+"\".";return false;}
    out=text.get<PersonFile>();
    if (!text.contains("movement")) {
      out.movement.walk.speed=out.walkSpeed;
      out.movement.sprint.speed=out.runSpeed;
      out.movement.dash.speed=std::max(out.movement.dash.speed,out.runSpeed*1.4f);
      out.movement.jump.height=out.jumpHeight;
    }
  } catch (const std::exception& e) {error=path.filename().string()+": "+e.what();return false;}
  if (out.name.empty() || out.name.size()>64) {error=path.filename().string()+" needs a name.";return false;}
  if (!out.look.made && (out.body.empty() || out.body.find("..")!=std::string::npos || fs::path(out.body).is_absolute())) {
    error=path.filename().string()+" needs a body, a GLB file below assets/people.";
    return false;
  }
  std::error_code ec;
  if (!out.look.made && !fs::is_regular_file(Folder()/out.body,ec)) {error="Missing body "+(Folder()/out.body).string();return false;}
  for (const auto& [use,move]:out.moves) if (!SafeStem(move)) {
    error=path.filename().string()+": the move for \""+use+"\" has no plain name.";
    return false;
  }
  const auto within=[&](const char* what,float v,float lo,float hi) {
    if (v>=lo && v<=hi) return true;
    char text[96];
    std::snprintf(text,sizeof(text),"%s must be %g to %g.",what,lo,hi);
    error=text;
    return false;
  };
  return within("scale",out.scale,.01f,100) && within("walkSpeed",out.walkSpeed,.3f,6) && within("runSpeed",out.runSpeed,.5f,12) &&
         within("jumpHeight",out.jumpHeight,0,5);
}
} // namespace

bool LoadPerson(const std::string& file,PersonFile& out,std::string& error)
{
  if (!ReadPerson(file,out,error)) return false;
  SetMoveUses(PersonId(file),out.moves);
  TryPerson(PersonId(file),out);
  return true;
}

std::string TemplatePerson(std::string* name)
{
  PersonFile person;
  std::string error;
  for (const auto& file:PersonFiles()) if (ReadPerson(file,person,error)) {
    if (!person.templateCharacter) break;  // they come first
    if (name) *name=person.name;
    return file;
  }
  if (name) name->clear();
  return {};
}

bool SavePerson(const std::string& file,const PersonFile& person,std::string& error)
{
  if (!SafeStem(file)) {error="A person file has a plain name: letters, digits, _ and -.";return false;}
  const auto path=(Folder()/(file+kPerson)).string();
  json text=person;
  for (const char* old:{"walkSpeed","runSpeed","jumpHeight"}) text.erase(old); // the block movement has them
  if (!person.templateCharacter) text.erase("templateCharacter");
  if (!person.look.made) text.erase("look");
  else { // only what differs from the average person
    const json usual=PersonLook{};
    for (const auto& [key,value]:usual.items()) if (text["look"][key]==value) text["look"].erase(key);
  }
  if (WriteFileAtomic(path,text.dump(2)+"\n")) return true;
  error="Cannot write "+path+".";
  return false;
}

std::string PersonOf(const std::string& modelId)
{
  if (!modelId.empty()) for (const auto& file:PersonFiles()) if (PersonId(file)==modelId) return file;
  return {};
}

std::shared_ptr<const PersonFile> PersonWith(const std::string& modelId)
{
  if (modelId.empty()) return nullptr;
  auto& known=Persons();
  std::scoped_lock hold(known.lock);
  const auto it=known.all.find(modelId);
  return it==known.all.end()?nullptr:it->second;
}

void TryPerson(const std::string& modelId,const PersonFile& person)
{
  auto& known=Persons();
  std::scoped_lock hold(known.lock);
  known.all[modelId]=std::make_shared<const PersonFile>(person);
}

std::string PersonOf(const ActorAsset& actor)
{
  for (const auto& c:actor.components) if (const auto* m=std::get_if<MeshPart>(&c))
    if (auto file=PersonOf(m->modelId);!file.empty()) return file;
  return {};
}

std::string FreePersonFile(const std::string& name)
{
  std::string stem;
  for (const unsigned char c:name)
    if (std::isalnum(c) && c<128) stem+=char(std::tolower(c));
    else if (!stem.empty() && stem.back()!='_') stem+='_';
  while (!stem.empty() && stem.back()=='_') stem.pop_back();
  if (stem.empty()) stem="person";
  stem.resize(std::min<size_t>(stem.size(),40));
  std::error_code ec;
  const auto taken=[&](const std::string& s) {
    return fs::exists(Folder()/(s+kPerson),ec) || fs::exists(Folder()/"deleted"/(s+kPerson),ec) ||
           fs::exists(ProjectRoot()/"assets"/(s+kActor),ec) || fs::exists(ProjectRoot()/"assets"/(s+kStanding+kActor),ec);
  };
  auto file=stem;
  for (int n=2;taken(file);++n) file=stem+std::to_string(n);
  return file;
}

namespace {
bool MovePerson(const std::string& file,bool away,std::string& error)
{
  if (!SafeStem(file)) {error="A person file has a plain name: letters, digits, _ and -.";return false;}
  const auto store=Folder()/"deleted";
  std::error_code ec;
  fs::create_directories(store,ec);
  const std::pair<fs::path,std::string> files[]={{ProjectRoot()/"assets",file+kActor},{ProjectRoot()/"assets",file+kStanding+kActor},{Folder(),file+kPerson}};
  for (const auto& [home,name]:files) {
    const auto from=away?home/name:store/name,to=away?store/name:home/name;
    if (!fs::exists(from,ec)) continue;
    if (!away && fs::exists(to,ec)) {error="There is a new "+to.string()+" already.";return false;}
    fs::rename(from,to,ec);
    if (ec) {error="Cannot move "+from.string()+": "+ec.message();return false;}
  }
  return true;
}
} // namespace
bool RetirePerson(const std::string& file,std::string& error) { return MovePerson(file,true,error); }
bool ReturnPerson(const std::string& file,std::string& error) { return MovePerson(file,false,error); }

std::string MoveOf(const PersonFile& person,const std::string& use)
{
  const auto it=person.moves.find(use);
  return it!=person.moves.end() && HasMove(it->second)?it->second:use;
}

void MoveRenamed(const std::string& from,const std::string& to)
{
  for (const auto& file:PersonFiles()) try {
    const auto path=(Folder()/(file+kPerson)).string();
    const auto old=ReadTextFile(path);
    if (!old) continue;
    auto text=nlohmann::ordered_json::parse(*old);
    bool changed=false;
    if (text.contains("moves")) for (auto& [_,move]:text["moves"].items()) if (move==from) {move=to;changed=true;}
    if (changed && !WriteFileAtomic(path,text.dump(2)+"\n")) SDL_Log("Cannot write %s",path.c_str());
  } catch (const std::exception& e) {SDL_Log("Person %s: %s",file.c_str(),e.what());}
}

bool SetPersonMove(const std::string& file,const std::string& use,const std::string& move,std::string& error)
{
  const auto path=Folder()/(file+kPerson);
  try {
    const auto old=ReadTextFile(path.string());
    if (!old) {error="There is no "+path.string()+".";return false;}
    auto text=nlohmann::ordered_json::parse(*old);
    if (move.empty() || move==use) {if (text.contains("moves")) text["moves"].erase(use);}
    else text["moves"][use]=move;
    if (!WriteFileAtomic(path.string(),text.dump(2)+"\n")) {error="Cannot write "+path.string()+".";return false;}
  } catch (const std::exception& e) {error=path.filename().string()+": "+e.what();return false;}
  return MakePerson(file,error);
}

bool ImportPerson(const std::string& file,std::string& error,bool* made)
{
  if (made) *made=false;
  PersonFile person;
  if (!LoadPerson(file,person,error)) return false;
  const auto id=PersonId(file),stamp=Stamp(person);
  if (ReadTextFile(StampFile(id).string())==stamp) try {
    if (ReadContent(id).model.Geometry()) return true;
  } catch (const std::exception&) {} // the catalogue is not in Git: make it again
  const auto start=SDL_GetTicks();
  ImportProgress progress;
  BodyReport report;
  fs::path source=Folder()/person.body;
  if (person.look.made) {
    source=ProjectRoot()/"assets"/"imported"/(id+"_look.glb");
    std::error_code ec;
    fs::create_directories(source.parent_path(),ec);
    if (!WriteLook(person.look,source.string(),error)) return false;
  }
  auto body=person.rig.own?ConvertPerson(source,person.name,id,person.rig,report,progress):
                           ConvertContent(source,person.name,person.scale,id,false,progress,-1,true);
  if (person.rig.own) {
    std::error_code ec;
    fs::create_directories(ReportFile(id).parent_path(),ec);
    WriteFileAtomic(ReportFile(id).string(),json(report).dump());
  }
  if (!body.error.empty()) {error=source.filename().string()+": "+body.error;return false;}
  if (!body.asset.model.Geometry() || !body.asset.model.Geometry()->skin) {error=source.filename().string()+" has no skeleton.";return false;}
  if (!PublishContent(body.asset,error)) return false;
  if (!WriteFileAtomic(StampFile(id).string(),stamp)) {error="Cannot write "+StampFile(id).string();return false;}
  if (made) *made=true;
  SDL_Log("Person %s: body imported in %.1f s",file.c_str(),double(SDL_GetTicks()-start)/1000);
  return true;
}

BodyReport PersonBody(const std::string& file)
{
  try {
    if (const auto text=ReadTextFile(ReportFile(PersonId(file)).string())) return json::parse(*text).get<BodyReport>();
  } catch (const std::exception&) {}
  return {};
}

bool MakePerson(const std::string& file,std::string& error)
{
  PersonFile person;
  if (!LoadPerson(file,person,error) || !ImportPerson(file,error)) return false;
  const auto id=PersonId(file);
  try {
    const auto model=ReadContent(id).model;
    if (!model.Geometry() || !model.Geometry()->skin) {error="The body of "+file+" has no skeleton.";return false;}
    StateSet set;
    if (!ReadStates(person.states,set)) {
      error=file+kPerson+" names the states \""+person.states+"\", which are not there. Ready are:";
      for (const auto& r:ReadySets()) error+=std::string(" ")+r.file;
      return false;
    }
    const auto path=(ProjectRoot()/"assets"/(file+kActor)).string();
    std::error_code ec;
    ActorAsset actor;
    const bool old=fs::exists(path,ec);
    if (old && !LoadActor(path,actor,&error)) return false;
    if (old && actor.kind!=ActorKind::Player) {error=path+" is an object actor. Give the person file another name.";return false;}
    if (!old) {
      actor=MakeDefaultPlayer();
      MeshPart body;
      body.name="Body";
      body.rotationDeg={0,180,0};  // a model looks along +Z, a player along -Z
      body.mobility=Mobility::Movable;
      body.albedo.rgb=glm::vec3(1);
      actor.components.push_back(body);
    }
    actor.name=person.name;
    auto* move=Find<CharacterMovement>(actor);
    MeshPart* body=nullptr;
    for (auto& c:actor.components) if (auto* m=std::get_if<MeshPart>(&c)) if (!body || m->modelId==id) body=m;
    if (!move || !body) {error=path+" has no movement or no mesh any more. Delete it to make it again.";return false;}
    auto* camera=Find<PlayerCamera>(actor);
    if (!camera) {error=path+" has no camera any more. Delete it to make it again.";return false;}
    TakeMovement(*move,person.movement,true);
    TakeCamera(*camera,person.camera,true);
    float top=0;
    for (const auto& v:model.Geometry()->vertices) top=std::max(top,v.position.y);
    if (move->capsule.height<=0) move->capsule.height=std::clamp(top+.02f,.8f,2.6f);
    if (camera->eyeHeight<=0) {
      const float head=BoneHeight(*model.Geometry()->skin,"head");
      camera->eyeHeight=head>.5f?head+.08f:top*.93f;
    }
    AddMissingBindings(actor);
    // C crouches as well as Ctrl.
    const auto bound=[&](const std::string& key){return std::any_of(actor.input.bindings.begin(),actor.input.bindings.end(),[&](auto& b){return b.key==key;});};
    if (!bound("C")) actor.input.bindings.push_back({move->crouch.action.name,"C"});
    body->model=person.name;
    body->modelId=id;
    body->pose.board=person.states;
    // Keys for the signals of the states, where nobody chose others: an action of the same name sends the signal.
    static constexpr const char* kKeys[][3]={{"attack","Attack","Mouse Left"},{"wave","Wave","Q"},{"kick","Kick","F"},{"block","Block","B"},
                                             {"talk","Talk","T"},{"point","Point","G"},{"use","Use","R"}};
    for (const auto& [value,action,key]:kKeys)
      if (std::any_of(set.values.begin(),set.values.end(),[&](const StateValue& v){return v.name==value;}) &&
          std::none_of(actor.input.bindings.begin(),actor.input.bindings.end(),[&](const auto& b){return b.action==action && !b.key.starts_with("Pad ");}))
        actor.input.bindings.push_back({action,key});
    if (!SaveActor(path,actor,&error)) return false;
    WriteFileAtomic(PlayerStampFile(id).string(),Stamp(person));
    return true;
  } catch (const std::exception& e) {error=e.what();return false;}
}

bool MakePersonActor(const std::string& file,ActorAsset& out,std::string& path,std::string& error)
{
  PersonFile person;
  if (!LoadPerson(file,person,error)) return false;
  path=(ProjectRoot()/"assets"/(file+kStanding+kActor)).string();
  std::error_code ec;
  if (fs::exists(path,ec)) return LoadActor(path,out,&error);
  const auto id=PersonId(file);
  try {
    const auto model=ReadContent(id).model;
    if (!model.Geometry()) {error="The mesh of "+file+" is missing.";return false;}
    float top=0;
    for (const auto& v:model.Geometry()->vertices) top=std::max(top,v.position.y);
    out={};
    out.kind=ActorKind::Object;
    out.name=file;
    MeshPart body;
    body.name="Body";
    body.rotationDeg={0,180,0};  // like the player: a model looks along +Z, an actor along -Z
    body.mobility=Mobility::Movable;
    body.albedo.rgb=glm::vec3(1);
    body.model=person.name;
    body.modelId=id;
    body.pose.board=person.states;
    MeshPart room;               // nobody walks through her
    room.name="Room";
    room.offset={0,top*.5f,0};
    room.scale={.5f,top,.4f};
    room.visible=false;
    room.collisionBox=true;
    room.mobility=Mobility::Movable;
    out.components={body,room};
    return SaveActor(path,out,&error);
  } catch (const std::exception& e) {error=e.what();return false;}
}

bool KeepPersonSettings(const std::string& file,const ActorAsset& player,std::string& error)
{
  const auto path=Folder()/(file+kPerson);
  std::error_code ec;
  if (!SafeStem(file) || !fs::is_regular_file(path,ec)) return false;
  const auto tried=PersonWith(PersonId(file));  // the life is tried out there
  PersonFile person;
  if (!LoadPerson(file,person,error)) return false;
  if (tried) person.life=tried->life;
  const auto* movement=Find<CharacterMovement>(player);
  const auto* camera=Find<PlayerCamera>(player);
  if (!movement || !camera) return false;
  // A height that was measured from the body stays measured.
  const auto height=person.movement.capsule.height,eyes=person.camera.eyeHeight;
  TakeMovement(person.movement,*movement,true);
  TakeCamera(person.camera,*camera,true);
  if (height<=0) person.movement.capsule.height=0;
  if (eyes<=0) person.camera.eyeHeight=0;
  try {
    std::ifstream in(path);
    auto text=json::parse(in);
    in.close();
    text["movement"]=person.movement;
    text["camera"]=person.camera;
    text["life"]=person.life;
    TryPerson(PersonId(file),person);
    for (const char* old:{"walkSpeed","runSpeed","jumpHeight"}) text.erase(old);
    if (WriteFileAtomic(path.string(),text.dump(2))) return true;
    error="Cannot write "+path.string();
  } catch (const std::exception& e) {error=e.what();}
  return false;
}

void PreparePersons(Scene& scene,const ActorAsset& player,const std::vector<ActorAsset>& actors)
{
  for (const auto& file:PersonFiles()) {
    const auto id=PersonId(file);
    const auto uses=[&](const ActorAsset& a) {
      return std::any_of(a.components.begin(),a.components.end(),[&](const Component& c){
        const auto* m=std::get_if<MeshPart>(&c);
        return m && m->modelId==id;
      });
    };
    const auto pinned=std::find_if(scene.models.begin(),scene.models.end(),[&](const ModelAsset& m){return m.assetId==id;});
    if (pinned==scene.models.end() && !uses(player) && std::none_of(actors.begin(),actors.end(),[&](const ActorAsset& a){
          return uses(a) && std::any_of(scene.actors.begin(),scene.actors.end(),[&](const ActorInstance& p){return p.asset==a.name;});})) continue;
    std::string error;
    if (!ImportPerson(file,error)) {SDL_Log("Person %s: %s",file.c_str(),error.c_str());continue;}
    if (pinned==scene.models.end()) continue; // the model is attached with everything else a level needs
    try {
      const auto asset=ReadContent(id);
      if (pinned->revision!=asset.model.revision && !AttachContent(scene,asset,error,false)) // her materials come from her own files
        SDL_Log("Person %s: %s",file.c_str(),error.c_str());
    } catch (const std::exception& e) {SDL_Log("Person %s: %s",file.c_str(),e.what());}
  }
}

namespace {
// Whether her player file was made from another body than the one her files name now. Nothing was made here yet: no.
bool OtherBody(const std::string& file)
{
  PersonFile person;
  std::string error;
  if (!ReadPerson(file,person,error)) return false;
  const auto id=PersonId(file);
  auto made=ReadTextFile(PlayerStampFile(id).string());
  if (!made) made=ReadTextFile(StampFile(id).string());  // a player file from before such a note was kept is as old as her mesh
  return made && *made!=Stamp(person);
}

// The player file of a person. It is made now when only the person file came along, and again when another body took the place
// of hers: her height is measured from it. Empty: there is no such person.
std::string PlayerOf(const std::string& file)
{
  std::error_code ec;
  if (!fs::is_regular_file(Folder()/(file+kPerson),ec)) return {};
  const auto path=(ProjectRoot()/"assets"/(file+kActor)).string();
  const bool there=fs::is_regular_file(path,ec);
  if (there && !OtherBody(file)) return path;
  std::string error;
  if (MakePerson(file,error)) return path;
  SDL_Log("Person %s: %s",file.c_str(),error.c_str());
  return there?path:std::string();
}
} // namespace

std::string LevelPlayerPath(const std::string& usual,const Scene& scene)
{
  std::error_code ec;
  if (SafeStem(scene.playerActor)) {
    if (auto made=PlayerOf(scene.playerActor);!made.empty()) return made;
    const auto path=fs::path(usual).parent_path()/(scene.playerActor+kActor);
    if (fs::is_regular_file(path,ec)) return path.string();
    SDL_Log("This level wants the player %s, but there is no %s.",scene.playerActor.c_str(),path.string().c_str());
  }
  // Old levels bring the values of their player along, those are not overruled.
  if (!fs::is_regular_file(usual,ec) && !scene.legacyPlayer.is_object())
    if (const auto file=TemplatePerson();!file.empty()) if (auto made=PlayerOf(file);!made.empty()) return made;
  return usual;
}

ActorAsset StandInPlayer()
{
  ActorAsset player;
  std::string error;
  if (const auto file=TemplatePerson();!file.empty())
    if (const auto path=PlayerOf(file);!path.empty() && LoadActor(path,player,&error) && player.kind==ActorKind::Player) return player;
  return MakeDefaultPlayer();
}

std::vector<std::string> PlayerFiles(const std::string& usual)
{
  std::vector<std::string> out;
  std::error_code ec;
  for (fs::directory_iterator it(fs::path(usual).parent_path(),ec),end;!ec && it!=end;it.increment(ec)) {
    const auto name=it->path().filename().string();
    if (!name.ends_with(kActor) || it->path().filename()==fs::path(usual).filename()) continue;
    const auto stem=name.substr(0,name.size()-kActor.size());
    ActorAsset actor;
    if (SafeStem(stem) && LoadActor(it->path().string(),actor) && actor.kind==ActorKind::Player) out.push_back(stem);
  }
  SortPersons(out);
  return out;
}
} // namespace cave
