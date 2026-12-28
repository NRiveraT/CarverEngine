#include "MoveLibrary.h"
#include "MoveText.h"

#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <set>
#include <unordered_map>
#include <utility>

namespace cave {
namespace {
namespace fs=std::filesystem;
using glm::quat;
using glm::vec3;
using Clock=std::chrono::steady_clock;

const char* const kFingers[]={"thumb","index","middle","ring","pinky"};
const std::string kText=".move.json",kGlb=".glb",kList="library.json";

// What plays while a basic move is missing. Followed until there is a file.
const std::map<std::string,std::string>& Nearest()
{
  static const std::map<std::string,std::string> all={
    {"sprint","run"},{"run","walk"},{"walk","idle"},{"leap","jump"},{"jump","fall"},{"land","idle"},{"land_hard","land"},{"fall","leap"},
    {"crouch_idle","idle"},{"crouch_walk","walk"},{"walk_back","walk"},{"strafe_left","walk"},{"strafe_right","walk"},
    {"turn_left","idle"},{"turn_right","idle"},{"sit_down","sit"},{"sit","idle"},{"stand_up","idle"},{"wave","idle"},{"talk","idle"},
    {"point","idle"},{"pick_up","idle"},{"carry_walk","walk"},{"push","walk"},{"punch","idle"},{"kick","idle"},{"block","idle"},
    {"hit","idle"},{"fall_down","fall"},{"get_up","idle"},{"climb","walk"},{"swim","walk"},{"swim_idle","idle"},{"dance","idle"}};
  return all;
}

struct File {
  fs::file_time_type time{};
  uintmax_t size=0;
  bool operator==(const File&) const=default;
};
struct Made {
  MoveSource move;
  std::string error;
  std::set<std::string> from;   // names whose files it was made from
};

struct Library {
  std::recursive_mutex lock;    // the importer asks from its own thread
  fs::path folder;              // empty: assets/moves of the project (SetMoveFolder)
  bool read=false;
  std::map<std::string,File> files;             // file name -> what it was when it was read
  std::vector<MoveInfo> moves;
  std::map<std::string,Made> made;
  std::map<std::string,MoveSource> captured;    // read GLB files, by name
  std::map<uint64_t,std::unordered_map<std::string,std::shared_ptr<const Skeleton::Clip>>> fitted;
  std::vector<std::pair<Clock::time_point,std::shared_ptr<const Skeleton::Clip>>> retired; // somebody may hold them for a picture more
  Clock::time_point looked{};
  unsigned changes=1;

  bool Has(const std::string& name) const { return files.contains(name+kText) || files.contains(name+kGlb); }
  void Ready() { if (!read) Look(); }

  std::map<std::string,File> Folder() const
  {
    std::map<std::string,File> out;
    std::error_code ec;
    for (fs::directory_iterator it(MoveFolder(),ec),end;!ec && it!=end;it.increment(ec)) {
      const auto name=it->path().filename().string();
      std::error_code no;
      if (!it->is_regular_file(no) || (!name.ends_with(kText) && !name.ends_with(kGlb) && name!=kList)) continue;
      const auto time=it->last_write_time(no);
      const auto size=it->file_size(no);
      if (!no) out[name]={time,size};
    }
    return out;
  }

  static std::string Stem(const std::string& file) { return file.substr(0,file.size()-(file.ends_with(kText)?kText.size():kGlb.size())); }

  bool Look()
  {
    looked=Clock::now();
    auto now=Folder();
    if (read && now==files) return false;
    std::set<std::string> changed;
    for (const auto& [name,file]:now) if (const auto old=files.find(name);old==files.end() || !(old->second==file)) changed.insert(name);
    for (const auto& [name,_]:files) if (!now.contains(name)) changed.insert(name);
    files=std::move(now);
    read=true;
    std::set<std::string> names;
    for (const auto& name:changed) if (name!=kList) {
      names.insert(Stem(name));
      if (name.ends_with(kGlb)) captured.erase(Stem(name));
    }
    std::erase_if(made,[&](const auto& m){
      return std::any_of(m.second.from.begin(),m.second.from.end(),[&](const auto& n){return names.contains(n);});
    });
    for (auto& [_,clips]:fitted) for (auto it=clips.begin();it!=clips.end();) {
      if (made.contains(it->first)) {++it;continue;}
      if (it->second) retired.push_back({looked,it->second});
      it=clips.erase(it);
    }
    List();
    ++changes;
    return true;
  }

  void List()
  {
    std::map<std::string,MoveInfo> lines;
    std::map<std::string,int> place,groups={{"Idle",0},{"Stand",0},{"Walk",1},{"Run",2},{"Jump",3}}; // as they stand in the list
    if (const auto text=ReadTextFile((MoveFolder()/kList).string())) try {
      const auto list=json::parse(*text);  // has to live as long as the loop
      for (const auto& line:list.at("moves")) {
        auto info=line.get<MoveInfo>();
        if (!Has(info.name)) continue;
        place.emplace(info.name,int(place.size()));
        groups.emplace(info.group,int(groups.size()));
        lines[info.name]=std::move(info);
      }
    } catch (const std::exception&) {} // a half written list: the files still speak for themselves
    for (const auto& [file,_]:files) if (file!=kList) {
      auto& info=lines[Stem(file)];
      const bool listed=!info.name.empty();
      info.name=Stem(file);
      if (!listed) {
        // Files put there by hand.
        info.group=GroupOf(info.name);
        info.loop=info.group=="Idle" || info.group=="Walk" || info.group=="Run" || info.name=="fall" || info.name=="leap";
        info.own=file.ends_with(kText);
      }
    }
    // A text move has what its base has, where it says nothing else.
    std::map<std::string,MoveText> texts;
    for (auto& [name,info]:lines) if (files.contains(name+kText)) {
      info.text=true;
      MoveText text;
      if (!LoadMoveText(name,text,info.error)) continue;
      info.base=text.base;
      if (text.base!=name && !Has(text.base)) info.error="There is no move \""+text.base+"\" to start from.";
      texts[name]=std::move(text);
    }
    const std::function<void(const std::string&,int)> inherit=[&](const std::string& name,int depth) {
      const auto t=texts.find(name);
      if (t==texts.end()) return;
      auto& info=lines[name];
      const auto& text=t->second;
      if (depth>8) {info.error="The moves name each other in a circle.";return;}
      if (text.base!=name) {
        inherit(text.base,depth+1);
        if (const auto b=lines.find(text.base);b!=lines.end()) {
          const auto& base=b->second;
          info.group=base.group;
          info.loop=base.loop;
          info.speed=base.speed;
          info.marks=base.marks;
          info.source=base.source;
          info.licence=base.licence;
        }
        info.own=true;
      }
      if (!text.group.empty()) info.group=text.group;
      if (text.loop) info.loop=*text.loop;
      if (text.speed) info.speed=*text.speed;
      if (!text.marks.empty()) info.marks=text.marks;
    };
    for (const auto& [name,_]:texts) inherit(name,0);
    moves.clear();
    for (auto& [_,info]:lines) moves.push_back(std::move(info));
    const auto rank=[&](const MoveInfo& m) {
      const auto g=groups.find(m.group);
      // A style stands right behind the move it starts from.
      auto name=m.name;
      int steps=0;
      while (!place.contains(name) && steps<8) {
        const auto t=texts.find(name);
        if (t==texts.end()) break;
        name=t->second.base;
        ++steps;
      }
      const auto p=place.find(name);
      return std::tuple{g==groups.end()?1000:g->second,p==place.end()?100000:p->second,steps};
    };
    std::stable_sort(moves.begin(),moves.end(),[&](const auto& a,const auto& b){return rank(a)<rank(b);});
  }
  static std::string GroupOf(const std::string& name)
  {
    const auto has=[&](const char* w){return name.find(w)!=std::string::npos;};
    if (has("walk") || has("strafe")) return "Walk";
    if (has("run") || has("sprint")) return "Run";
    if (has("jump") || has("leap") || has("fall") || has("land")) return "Jump";
    if (has("idle") || has("stand")) return "Idle";
    return "Other";
  }

  MoveSource Captured(const std::string& name,std::string& error)
  {
    if (const auto it=captured.find(name);it!=captured.end()) return it->second;
    auto rig=std::make_shared<Skeleton>();
    if (!ReadMove(MoveFolder()/(name+kGlb),*rig,name,error)) return nullptr;
    rig->clips.resize(1);
    rig->clips[0].name=name;
    return captured[name]=rig;
  }

  const Made& Make(const std::string& name,int depth=0)
  {
    if (const auto it=made.find(name);it!=made.end()) return it->second;
    Made m;
    m.from.insert(name);
    if (depth>8) m.error="The moves name each other in a circle.";
    else if (files.contains(name+kText)) {
      MoveText text;
      if (LoadMoveText(name,text,m.error)) try {
        MoveSource base;
        if (text.base==name) base=Captured(name,m.error);
        else if (Has(text.base)) {
          const auto& from=Make(text.base,depth+1);
          base=from.move;
          m.error=from.error;
          m.from.insert(from.from.begin(),from.from.end());
        } else {
          m.from.insert(text.base);
          m.error="There is no move \""+text.base+"\" to start from.";
        }
        if (base) {
          const auto info=std::find_if(moves.begin(),moves.end(),[&](const auto& i){return i.name==name;});
          auto rig=std::make_shared<Skeleton>(StyleMove(*base,text,info==moves.end() || info->loop));
          rig->clips[0].name=name;
          m.move=rig;
        }
      } catch (const std::exception& e) {m.error=e.what();}
      // A mistake in the text: the move goes on as it was before, and the list says what is wrong.
      if (!m.move && last.contains(name)) m.move=last[name];
    } else m.move=Captured(name,m.error);
    if (m.move && m.error.empty() && files.contains(name+kText)) last[name]=m.move;
    return made[name]=std::move(m);
  }
  std::map<std::string,MoveSource> last;
  std::map<std::string,std::map<std::string,std::string>> uses;
};

Library& Lib() { static Library library;return library; }

uint64_t KeyOf(const Skeleton& rig)
{
  if (rig.bodyKey) return rig.bodyKey;
  uint64_t h=0xcbf29ce484222325ull;
  const auto add=[&](const void* data,size_t size) {
    const auto* p=static_cast<const unsigned char*>(data);
    for (size_t i=0;i<size;++i) h=(h^p[i])*0x100000001b3ull;
  };
  add(&rig.scale,sizeof(rig.scale));
  for (const auto& n:rig.nodes) {
    add(n.name.data(),n.name.size()+1);
    add(&n.parent,sizeof(n.parent));
    add(&n.local,sizeof(n.local));
  }
  for (const auto& j:rig.joints) add(&j.node,sizeof(j.node));
  return rig.bodyKey=h|1;
}

bool SafeName(const std::string& s)
{
  return !s.empty() && s.size()<=64 && s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos;
}

using Listed=nlohmann::ordered_json; // the entries of a line keep their order
std::string ChangeList(const std::function<void(Listed& moves)>& change)
{
  const auto path=MoveFolder()/kList;
  Listed list={{"moves",Listed::array()}};
  if (const auto text=ReadTextFile(path.string())) try {
    list=Listed::parse(*text);
    if (!list.contains("moves") || !list["moves"].is_array()) return "library.json has no list \"moves\".";
  } catch (const std::exception& e) {return std::string("library.json cannot be read: ")+e.what();}
  change(list["moves"]);
  // One line for each move, so that two people can change the file at the same time.
  std::string out="{\"moves\":[\n";
  for (size_t i=0;i<list["moves"].size();++i) out+=list["moves"][i].dump()+(i+1<list["moves"].size()?",\n":"\n");
  out+="]}\n";
  return WriteFileAtomic(path.string(),out)?std::string():"Cannot write library.json.";
}

// The bones of other well-known skeletons by our names.
void OurNames(Skeleton& rig)
{
  static const std::map<std::string,std::string> mixamo={
    {"Hips","pelvis"},{"Spine","spine_01"},{"Spine1","spine_02"},{"Spine2","spine_03"},{"Neck","neck_01"},{"Head","head"},
    {"Shoulder","clavicle"},{"Arm","upperarm"},{"ForeArm","lowerarm"},{"Hand","hand"},
    {"UpLeg","thigh"},{"Leg","calf"},{"Foot","foot"},{"ToeBase","ball"}};
  static const std::map<std::string,std::string> biped={
    {"Pelvis","pelvis"},{"Spine","spine_01"},{"Spine1","spine_02"},{"Spine2","spine_03"},{"Neck","neck_01"},{"Head","head"},
    {"Clavicle","clavicle"},{"UpperArm","upperarm"},{"Forearm","lowerarm"},{"Hand","hand"},
    {"Thigh","thigh"},{"Calf","calf"},{"Foot","foot"},{"Toe0","ball"}};
  for (auto& n:rig.nodes) {
    auto name=n.name;
    if (const auto colon=name.rfind(':');colon!=std::string::npos) name=name.substr(colon+1);
    else if (name.starts_with("mixamorig")) name=name.substr(9);
    std::string side;
    if (name.starts_with("Bip01")) {
      name=name.substr(std::min<size_t>(name.size(),6));
      if (name.starts_with("L ") || name.starts_with("L_")) {side="_l";name=name.substr(2);}
      else if (name.starts_with("R ") || name.starts_with("R_")) {side="_r";name=name.substr(2);}
      if (const auto it=biped.find(name);it!=biped.end()) n.name=it->second+side;
      continue;
    }
    if (name.starts_with("Left")) {side="_l";name=name.substr(4);}
    else if (name.starts_with("Right")) {side="_r";name=name.substr(5);}
    if (const auto it=mixamo.find(name);it!=mixamo.end()) {n.name=it->second+side;continue;}
    if (!side.empty() && name.starts_with("Hand") && name.size()>5) for (const auto& [theirs,ours]:
        {std::pair{"Thumb","thumb"},std::pair{"Index","index"},std::pair{"Middle","middle"},std::pair{"Ring","ring"},std::pair{"Pinky","pinky"}}) {
      const auto finger=name.substr(4);
      if (finger.starts_with(theirs) && finger.back()>='1' && finger.back()<='3') n.name=std::string(ours)+"_0"+finger.back()+side;
    }
  }
}

bool Finger(const std::string& bone)
{
  return std::any_of(std::begin(kFingers),std::end(kFingers),[&](auto* f){return bone.starts_with(f);});
}
glm::vec4 Vec(quat q) { return {q.x,q.y,q.z,q.w}; }
quat Quat(glm::vec4 q) { return glm::normalize(quat(q.w,q.x,q.y,q.z)); }

// Travel is taken out of the hips. A loop stays in place, its speed stands in library.json. Something that is done once keeps
// its way in the top bone. A loop ends where it began: what is left over is spread over the whole move.
float Tidy(Skeleton& rig,bool loop)
{
  Skeleton::Leg leg[2];
  if (!rig.Legs(leg)) return 0;
  auto& clip=rig.clips[0];
  const int hips=rig.nodes[leg[0].thigh].parent,top=rig.nodes[hips].parent;
  std::vector<glm::mat4> rest;
  for (const auto& n:rig.nodes) rest.push_back(n.parent<0?n.local:rest[size_t(n.parent)]*n.local);
  Skeleton::Track* pelvis=nullptr;
  Skeleton::Track* root=nullptr;
  for (auto& t:clip.tracks) {
    if (t.path==Skeleton::Track::Translation && int(t.node)==hips) pelvis=&t;
    if (t.path==Skeleton::Track::Translation && int(t.node)==top) root=&t;
    if (t.path!=Skeleton::Track::Rotation || !loop || t.values.size()<2) continue;
    const auto back=Quat(t.values.front())*glm::inverse(Quat(t.values.back()));
    for (size_t k=0;k<t.values.size();++k)
      t.values[k]=Vec(glm::normalize(glm::slerp(quat(1,0,0,0),back.w<0?-back:back,float(k)/float(t.values.size()-1))*Quat(t.values[k])));
  }
  if (!pelvis || pelvis->values.size()<2 || top<0) return 0;
  // Both ways in the space of the body.
  const glm::mat3 ofTop(rest[top]),ofParent(rig.nodes[top].parent<0?glm::mat4(1):rest[rig.nodes[top].parent]);
  auto way=ofTop*vec3(pelvis->values.back()-pelvis->values.front());
  if (root) way+=ofParent*vec3(root->values.back()-root->values.front());
  const float up=way.y;
  way.y=0;
  if (!loop && glm::length(way)<.3f) return 0; // a step within a short action belongs to it
  const auto inTop=glm::inverse(ofTop),inParent=glm::inverse(ofParent);
  const size_t n=pelvis->values.size();
  std::vector<glm::vec4> travel;
  for (size_t k=0;k<n;++k) {
    const float u=float(k)/float(n-1);
    auto at=ofTop*vec3(pelvis->values[k]);
    if (root) at+=ofParent*vec3(root->Sample(pelvis->times[k])-root->values.front());
    at-=way*u;
    if (loop) at.y-=up*u;
    pelvis->values[k]=glm::vec4(inTop*at,0);
    travel.push_back(glm::vec4(rig.nodes[top].translation+inParent*(way*u),0));
  }
  Skeleton::Track moved;
  moved.node=uint32_t(top);
  moved.path=Skeleton::Track::Translation;
  moved.times=pelvis->times;
  moved.values=std::move(travel);
  if (loop) std::erase_if(clip.tracks,[&](const auto& t){return t.path==Skeleton::Track::Translation && int(t.node)==top;});
  else if (root) *root=std::move(moved);
  else clip.tracks.push_back(std::move(moved));
  return rig.scale*glm::length(way)/clip.duration;
}

} // namespace

fs::path MoveFolder()
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  return l.folder.empty()?ProjectRoot()/"assets"/"moves":l.folder;
}

fs::path SetMoveFolder(const fs::path& folder)
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  if (folder==l.folder) return folder;
  auto before=std::exchange(l.folder,folder);
  // Another folder is another library. What was read, made and fitted from the one before is let go of, and whoever
  // still shows a fitted clip keeps it for a moment, as when a file changes.
  const auto now=Clock::now();
  for (auto& [_,clips]:l.fitted) for (auto& [name,clip]:clips) if (clip) l.retired.push_back({now,clip});
  l.fitted.clear();
  l.files.clear();
  l.moves.clear();
  l.made.clear();
  l.captured.clear();
  l.last.clear();
  l.read=false;
  ++l.changes;
  return before;
}

const std::vector<MoveInfo>& Moves()
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  l.Ready();
  return l.moves;
}
const MoveInfo* FindMove(const std::string& name)
{
  const std::string_view wanted=std::string_view(name).substr(name.starts_with("=")?1:0);  // "=walk" is the file of that name
  for (const auto& m:Moves()) if (m.name==wanted) return &m;
  return nullptr;
}
bool HasMove(const std::string& name)
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  l.Ready();
  return l.Has(name);
}
std::string NearestMove(const std::string& name)
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  l.Ready();
  auto n=name;
  for (int i=0;i<8;++i) {
    if (l.Has(n)) return n;
    const auto it=Nearest().find(n);
    if (it==Nearest().end()) return {};
    n=it->second;
  }
  return {};
}

std::vector<std::string> MovesOf(const Skeleton& rig)
{
  std::vector<std::string> names;
  for (const auto& clip:rig.clips) names.push_back(clip.name);
  if (MoveFor(rig,"idle")) for (const auto& m:Moves()) if (!rig.OwnClip(m.name)) names.push_back(m.name);
  return names;
}
std::string FirstMove(const Skeleton& rig)
{
  return !rig.clips.empty()?rig.clips.front().name:MoveFor(rig,"idle")?"idle":"";
}

const Skeleton::Clip* MoveFor(const Skeleton& rig,const std::string& name)
{
  if (rig.nodes.empty() || rig.joints.empty()) return nullptr;
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  l.Ready();
  auto found=name;
  if (name[0]=='=') found=name.substr(1);
  else if (const auto person=l.uses.find(rig.owner);person!=l.uses.end())
    if (const auto use=person->second.find(name);use!=person->second.end() && l.Has(use->second)) found=use->second;
  if (!l.Has(found)) {
    if (!Nearest().contains(found)) return nullptr;
    found=NearestMove(found);
    if (found.empty()) return nullptr;
  }
  auto& clips=l.fitted[KeyOf(rig)];
  if (const auto it=clips.find(found);it!=clips.end()) return it->second.get();
  std::shared_ptr<const Skeleton::Clip> clip;
  if (const auto& made=l.Make(found);made.move) {
    auto fitted=FitMove(*made.move,made.move->clips[0],rig);
    fitted.name=found;
    if (!fitted.tracks.empty()) clip=std::make_shared<const Skeleton::Clip>(std::move(fitted));
  }
  return (clips[found]=clip).get();
}

void ForgetBody(const Skeleton& rig)
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  const auto it=l.fitted.find(KeyOf(rig));
  if (it==l.fitted.end()) return;
  for (auto& [_,clip]:it->second) if (clip) l.retired.push_back({Clock::now(),clip});
  l.fitted.erase(it);
}

void SetMoveUses(const std::string& owner,const std::map<std::string,std::string>& uses)
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  auto& mine=l.uses[owner];
  if (mine==uses) return;
  mine=uses;
  ++l.changes;
}

MoveSource MoveBefore(const std::string& name,std::string& error)
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  l.Ready();
  if (!l.Has(name)) {error="There is no move \""+name+"\".";return nullptr;}
  const auto& made=l.Make(name);
  error=made.error;
  return made.move;
}

void WatchMoves()
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  const auto now=Clock::now();
  std::erase_if(l.retired,[&](const auto& r){return now-r.first>std::chrono::seconds(5);});
  if (l.read && now-l.looked>std::chrono::milliseconds(330)) l.Look();
}
void ReloadMoves()
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  l.Look();
}
unsigned MovesChanged()
{
  auto& l=Lib();
  std::scoped_lock hold(l.lock);
  return l.changes;
}

std::string SaveMoveInfo(const MoveInfo& info)
{
  auto error=ChangeList([&](Listed& moves) {
    const Listed line=json(info);
    for (auto& m:moves) if (m.value("name","")==info.name) {m.update(line);return;}
    moves.push_back(line);
  });
  ReloadMoves();
  return error;
}

std::string FreeMoveName(const std::string& wanted)
{
  std::string name;
  for (const char c:wanted) {
    const bool plain=std::isalnum(static_cast<unsigned char>(c)) || c=='_' || c=='-';
    name+=plain?char(std::tolower(static_cast<unsigned char>(c))):'_';
  }
  if (name.empty()) name="move";
  name.resize(std::min<size_t>(name.size(),56));
  auto free=name;
  for (int i=2;HasMove(free);++i) free=name+"_"+std::to_string(i);
  return free;
}

std::string ImportMove(const fs::path& glb,const std::string& name,const std::string& group,bool loop)
{
  if (!SafeName(name)) return "A move has a plain name: letters, digits, _ and -.";
  if (HasMove(name)) return "There is a move \""+name+"\" already.";
  Skeleton theirs;
  std::string error;
  if (!ReadMove(glb,theirs,name,error)) return error;
  theirs.clips.resize(1);
  theirs.clips[0].name=name;
  // Steps and curves, as Blender writes them, become straight keys 30 times a second.
  for (auto& t:theirs.clips[0].tracks) if (t.mode!=Skeleton::Track::Linear) {
    Skeleton::Track straight;
    straight.node=t.node;
    straight.path=t.path;
    const float first=t.times.front(),length=t.times.back()-first;
    const int count=std::clamp(int(std::ceil(length*30)),length>0?1:0,30*600);
    for (int k=0;k<=count;++k) {
      straight.times.push_back(count?first+length*float(k)/float(count):first);
      straight.values.push_back(t.Sample(straight.times.back()));
    }
    t=std::move(straight);
  }
  OurNames(theirs);
  // Written for the body of the other moves, so that all files are alike.
  MoveSource body;
  for (const char* n:{"idle","walk","run"}) if (!body && HasMove(n)) body=MoveBefore(n,error);
  error.clear();
  Skeleton ours=body?*body:theirs;
  if (body) {
    auto clip=FitMove(theirs,theirs.clips[0],ours);
    size_t bones=0;
    for (const auto& t:clip.tracks) bones+=t.path==Skeleton::Track::Rotation;
    if (bones<10) return "The bones of this file have names Carver does not know. It knows those of its own people, of Mixamo and of Rocketbox.";
    clip.name=name;
    ours.clips={std::move(clip)};
    ours.bodyKey=0;
  }
  const float travel=Tidy(ours,loop);
  if (!WriteMove(MoveFolder()/(name+kGlb),ours,error)) return error;
  MoveInfo info;
  info.name=name;
  info.group=group;
  info.loop=loop;
  info.own=true;
  info.source=glb.filename().string();
  info.speed=loop?std::max(travel,ours.GaitOf(ours.clips[0]).speed):0;
  return SaveMoveInfo(info);
}

std::string RenameMove(const std::string& from,const std::string& to)
{
  if (!SafeName(to)) return "A move has a plain name: letters, digits, _ and -.";
  if (HasMove(to)) return "There is a move \""+to+"\" already.";
  std::error_code ec;
  for (const auto& end:{kText,kGlb}) if (const auto path=MoveFolder()/(from+end);fs::exists(path,ec)) {
    fs::rename(path,MoveFolder()/(to+end),ec);
    if (ec) return "Cannot rename "+path.filename().string()+": "+ec.message();
  }
  // Styles of this move go on with it under its new name.
  for (const auto& m:Moves()) if (m.text && (m.base==from || m.name==from)) {
    const auto file=m.name==from?to:m.name;
    MoveText text;
    std::string error;
    if (!LoadMoveText(file,text,error) || text.base!=from) continue;
    text.base=to;
    WriteFileAtomic((MoveFolder()/(file+kText)).string(),WriteMoveText(text));
  }
  auto error=ChangeList([&](Listed& moves){for (auto& m:moves) if (m.value("name","")==from) m["name"]=to;});
  ReloadMoves();
  return error;
}

std::string DeleteMove(const std::string& name)
{
  for (const auto& m:Moves()) if (m.text && m.base==name && m.name!=name) return "\""+m.name+"\" is a style of this move. Delete that one first.";
  // Kept beside the folder, so that a wrong click loses nothing.
  std::error_code ec;
  const auto bin=MoveFolder()/"deleted";
  fs::create_directories(bin,ec);
  for (const auto& end:{kText,kGlb}) if (const auto path=MoveFolder()/(name+end);fs::exists(path,ec)) {
    auto to=bin/(name+end);
    for (int i=2;fs::exists(to,ec);++i) to=bin/(name+"_"+std::to_string(i)+end);
    fs::rename(path,to,ec);
    if (ec) return "Cannot delete "+path.filename().string()+": "+ec.message();
  }
  auto error=ChangeList([&](Listed& moves){
    Listed rest=Listed::array();
    for (auto& m:moves) if (m.value("name","")!=name) rest.push_back(m);
    moves=std::move(rest);
  });
  ReloadMoves();
  return error;
}

std::vector<MoveFault> CheckMove(const Skeleton& rig,const std::string& name,bool loop)
{
  std::vector<MoveFault> out;
  const auto* clip=rig.FindClip(name);
  Skeleton::Leg leg[2];
  if (!clip || !(clip->duration>0) || !rig.Legs(leg)) return out;
  const auto gait=rig.GaitOf(*clip);
  const int count=std::clamp(int(std::ceil(clip->duration*60)),2,3600);
  const float dt=clip->duration/count;
  const size_t nodes=rig.nodes.size();
  std::vector<std::vector<vec3>> at;
  std::vector<std::vector<quat>> turn;
  std::vector<glm::mat4> world(nodes);
  std::vector<Skeleton::Bone> bones;
  JointPose pose;
  pose.clip=name;
  pose.loop=false;
  for (int k=-1;k<=count;++k) {
    if (k>=0) rig.Sample(pose,k*dt,bones);
    std::vector<vec3> p(nodes);
    std::vector<quat> q(nodes);
    for (size_t i=0;i<nodes;++i) {
      auto m=rig.nodes[i].local;
      if (k>=0 && bones[i].changed) {
        m=glm::mat4_cast(Quat(bones[i].v[1]));
        for (int c=0;c<3;++c) m[c]*=bones[i].v[2][c];
        m[3]=glm::vec4(vec3(bones[i].v[0]),1);
      }
      q[i]=glm::normalize(glm::quat_cast(glm::mat3(glm::normalize(vec3(m[0])),glm::normalize(vec3(m[1])),glm::normalize(vec3(m[2])))));
      world[i]=rig.nodes[i].parent<0?m:world[rig.nodes[i].parent]*m;
      p[i]=rig.scale*vec3(world[i][3]);
    }
    at.push_back(std::move(p));   // [0] is the person at rest
    turn.push_back(std::move(q));
  }
  const auto say=[&](float when,const char* format,auto... values) {
    char text[200];
    std::snprintf(text,sizeof(text),format,values...);
    out.push_back({text,when});
  };
  const char* side[2]={"left","right"};
  // The ground goes back under a move that stays in place.
  vec3 back(0);
  int standing=0;
  for (int s=0;s<2;++s) for (int k=0;k<count;++k) if (gait.down.size()==size_t(count) && (gait.down[k]>>s&1)) {
    back+=(at[k+2][leg[s].ball]-at[k+1][leg[s].ball])/dt;
    ++standing;
  }
  back=standing?back/float(standing):vec3(0);
  back.y=0;
  if (gait.speed<.2f) back=vec3(0);
  for (int s=0;s<2;++s) {
    float worst=0,when=0,low=0,lowAt=0;
    vec3 from(0);
    bool was=false;
    for (int k=0;k<count;++k) {
      const auto ball=at[k+1][leg[s].ball]-back*(k*dt);
      const bool down=gait.down.size()==size_t(count) && (gait.down[k]>>s&1);
      if (down && !was) from=ball;
      if (down) {
        const float slid=glm::length(glm::vec2(ball.x-from.x,ball.z-from.z));
        if (slid>worst) {worst=slid;when=k*dt;}
      }
      was=down;
      for (int b:{leg[s].ball,leg[s].foot}) {
        const float under=at[0][b].y-at[k+1][b].y;
        if (under>low) {low=under;lowAt=k*dt;}
      }
    }
    if (worst>.04f) say(when,"The %s foot slides %.0f cm while it stands",side[s],worst*100);
    if (low>.02f) say(lowAt,"The %s sole is %.0f cm below the floor",side[s],low*100);
  }
  const int hips=rig.nodes[leg[0].thigh].parent,top=rig.nodes[hips].parent;
  const auto plain=[&](size_t i) {
    auto n=rig.nodes[i].name;
    std::string end;
    if (n.ends_with("_l")) {end="left ";n.resize(n.size()-2);} else if (n.ends_with("_r")) {end="right ";n.resize(n.size()-2);}
    static const std::map<std::string,const char*> words={{"thigh","hip"},{"calf","knee"},{"foot","ankle"},{"ball","toes"},{"clavicle","shoulder"},
      {"upperarm","shoulder"},{"lowerarm","elbow"},{"hand","wrist"},{"pelvis","hips"},{"neck_01","neck"},{"spine_01","back"},{"spine_02","back"},{"spine_03","back"}};
    const auto it=words.find(n);
    return end+(it==words.end()?n:std::string(it->second));
  };
  std::vector<size_t> joints;
  for (size_t i=0;i<nodes;++i) {
    const auto& n=rig.nodes[i].name;
    if (int(i)==top || n.starts_with("face") || Finger(n)) continue;
    joints.push_back(i);
  }
  if (loop) {
    float most=0;
    size_t bone=0;
    for (auto i:joints) {
      const float a=glm::degrees(2*std::acos(std::min(1.f,std::abs(glm::dot(turn[1][i],turn.back()[i])))));
      if (a>most) {most=a;bone=i;}
    }
    const float jump=std::abs(at.back()[hips].y-at[1][hips].y);
    if (most>8) say(clip->duration,"The loop does not close: the %s jumps by %.0f degrees",plain(bone).c_str(),most);
    else if (jump>.02f) say(clip->duration,"The loop does not close: the hips jump by %.0f cm",jump*100);
  }
  // How much the speed of a joint changes from one thirtieth of a second to the next.
  float sharp=0,sharpAt=0;
  size_t which=0;
  const auto speed=[&](size_t i,int k){return glm::degrees(2*std::acos(std::min(1.f,std::abs(glm::dot(turn[size_t(k)+1][i],turn[size_t(k)+3][i])))))/(2*dt);};
  for (auto i:joints) for (int k=0;k+4<=count;++k) {
    const float change=std::abs(speed(i,k+2)-speed(i,k));
    if (change>sharp) {sharp=change;sharpAt=(k+2)*dt;which=i;}
  }
  if (sharp>650) say(sharpAt,"The %s turns too sharply, its speed changes by %.0f degrees per second at once",plain(which).c_str(),sharp);
  return out;
}

} // namespace cave
