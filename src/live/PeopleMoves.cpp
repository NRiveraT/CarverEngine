// The tool Moves of the window People: all moves of the library as small moving figures. A click plays one, "Use for" gives
// it to this person for walking, waiting and so on. At the bottom stands in words what is wrong with it.
// GLB files that are dropped on the window become moves.
#include <engine/core/Files.h>
#include <engine/scene/MoveLibrary.h>
#include <engine/scene/MoveText.h>
#include <engine/Paths.h>
#include <live/OwnModel.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/PeopleEditor.h>

#include <SDL3/SDL_dialog.h>
#include <glm/gtc/quaternion.hpp>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace cave {
namespace {

struct Use {
  const char *move,*label;
};
// What a person can be asked to do, in the words of the list "Use for".
constexpr Use kUses[]={
  {"idle","Standing"},{"walk","Walking"},{"run","Running"},{"sprint","Sprinting"},{"walk_back","Walking back"},
  {"strafe_left","Walking left"},{"strafe_right","Walking right"},{"turn_left","Turning left"},{"turn_right","Turning right"},
  {"crouch_idle","Crouching"},{"crouch_walk","Walking crouched"},{"jump","Jumping"},{"leap","Jumping while running"},{"fall","Falling"},
  {"land","Landing"},{"land_hard","Landing hard"},{"sit_down","Sitting down"},{"sit","Sitting"},{"stand_up","Standing up"},{"wave","Waving"},
  {"talk","Talking"},{"point","Pointing"},{"pick_up","Picking up"},{"carry_walk","Carrying"},{"push","Pushing"},{"punch","Punching"},
  {"kick","Kicking"},{"block","Blocking"},{"hit","Being hit"},{"fall_down","Falling down"},{"get_up","Getting up"},{"climb","Climbing"},
  {"swim","Swimming"},{"swim_idle","Treading water"},{"dance","Dancing"}};

std::string Lower(std::string s)
{
  for (auto& c:s) c=char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string Shown(std::string name)
{
  std::replace(name.begin(),name.end(),'_',' ');
  if (!name.empty()) name[0]=char(std::toupper(static_cast<unsigned char>(name[0])));
  return name;
}

// The way of 17 joints through one move, for the small figures.
constexpr const char* kJoints[]={"pelvis","spine_03","neck_01","head","upperarm_l","lowerarm_l","hand_l","upperarm_r","lowerarm_r","hand_r",
                                 "thigh_l","calf_l","foot_l","ball_l","thigh_r","calf_r","foot_r","ball_r"};
constexpr size_t kPoints=std::size(kJoints);
struct Figure {
  std::vector<std::array<glm::vec3,kPoints>> at;
  float seconds=1;
  bool made=false;
};

class MovesTool {
public:
  void Panel(App& app,PeopleEditor& people);
  bool Busy() const { return converted_.valid() || !waiting_.empty(); }
  static MovesTool& Get() { static MovesTool tool;return tool; }
  ~MovesTool()
  {
    stop_=true;
    if (converted_.valid()) converted_.wait();
  }

private:
  const Figure& FigureOf(const Skeleton& rig,const std::string& move);
  void Draw(const Figure& figure,ImVec2 a,ImVec2 b,float time) const;
  void Chosen(App& app,PeopleEditor& people,const Skeleton& rig,const MoveInfo& info);
  void Missing(PeopleEditor& people);
  void Incoming(App& app,PeopleEditor& people);
  void Questions(PeopleEditor& people);
  void Choose(PeopleEditor& people,const std::string& move)
  {
    people.move="="+move;
    people.time=0;
    people.playing=true;
  }
  static std::string Selected(const PeopleEditor& people)
  {
    if (people.move.starts_with("=")) return people.move.substr(1);
    return MoveOf(people.person,people.move);
  }

  std::map<std::string,Figure> figures_;
  std::string body_;            // the person and the state of the library the figures belong to
  int made_=-1;                 // the picture in which the last figure was made: one at a time
  std::string search_,reveal_,renamed_,typed_,asked_,error_;
  std::vector<std::filesystem::path> incoming_,waiting_;
  std::atomic<bool> stop_=false;
  std::future<std::pair<std::filesystem::path,std::string>> converted_;
  std::string checked_;
  std::vector<MoveFault> faults_;
};

struct Picked {
  std::mutex lock;
  std::vector<std::string> files;
};
Picked& FromDialog() { static Picked picked;return picked; }
void SDLCALL PickedMove(void*,const char* const* files,int)
{
  if (!files) return;
  std::scoped_lock hold(FromDialog().lock);
  for (;*files;++files) FromDialog().files.push_back(*files);
}

const Figure& MovesTool::FigureOf(const Skeleton& rig,const std::string& move)
{
  auto& f=figures_[move];
  if (f.made || made_==ImGui::GetFrameCount()) return f;
  made_=ImGui::GetFrameCount();
  f.made=true;
  const auto name="="+move;
  const auto* clip=rig.FindClip(name);
  if (!clip || !(clip->duration>0)) return f;
  f.seconds=clip->duration;
  int nodes[kPoints];
  for (size_t k=0;k<kPoints;++k) {
    nodes[k]=-1;
    for (size_t i=0;i<rig.nodes.size();++i) if (rig.nodes[i].name==kJoints[k]) nodes[k]=int(i);
    if (nodes[k]<0) return f;
  }
  JointPose pose;
  pose.clip=name;
  pose.loop=false;
  const int count=std::clamp(int(f.seconds*12),2,60);
  std::vector<Skeleton::Bone> bones;
  std::vector<glm::mat4> world(rig.nodes.size());
  for (int k=0;k<=count;++k) {
    rig.Sample(pose,f.seconds*float(k)/float(count),bones);
    for (size_t i=0;i<world.size();++i) {
      auto m=rig.nodes[i].local;
      if (bones[i].changed) {
        const auto* v=bones[i].v;
        m=glm::mat4_cast(glm::normalize(glm::quat(v[1].w,v[1].x,v[1].y,v[1].z)));
        for (int c=0;c<3;++c) m[c]*=v[2][c];
        m[3]=glm::vec4(glm::vec3(v[0]),1);
      }
      world[i]=rig.nodes[i].parent<0?m:world[rig.nodes[i].parent]*m;
    }
    std::array<glm::vec3,kPoints> p;
    for (size_t j=0;j<kPoints;++j) p[j]=rig.scale*glm::vec3(world[size_t(nodes[j])][3]);
    // It stays in the middle of its picture.
    const glm::vec3 hips(p[0].x,0,p[0].z);
    for (auto& v:p) v-=hips;
    f.at.push_back(p);
  }
  return f;
}

void MovesTool::Draw(const Figure& f,ImVec2 a,ImVec2 b,float time) const
{
  if (f.at.empty()) return;
  const float u=std::fmod(time,f.seconds)/f.seconds*float(f.at.size()-1);
  const auto i=std::min(size_t(u),f.at.size()-2);
  const float t=u-float(i),turn=glm::radians(52.f),high=b.y-a.y;
  const float scale=high/2.05f;
  std::array<ImVec2,kPoints> p;
  for (size_t k=0;k<kPoints;++k) {
    const auto v=glm::mix(f.at[i][k],f.at[i+1][k],t);
    p[k]={(a.x+b.x)*.5f+(v.x*std::cos(turn)+v.z*std::sin(turn))*scale,b.y-high*.05f-v.y*scale};
  }
  auto* draw=ImGui::GetWindowDrawList();
  const float w=std::max(1.5f,high*.055f);
  const auto line=[&](std::initializer_list<int> joints,ImU32 color,float width) {
    ImVec2 points[8];
    int n=0;
    for (int j:joints) points[n++]=p[size_t(j)];
    for (int k=0;k<n;++k) {
      if (k) draw->AddLine(points[k-1],points[k],color,width);
      draw->AddCircleFilled(points[k],width*.5f,color,8);
    }
  };
  const auto body=ImGui::GetColorU32(ui::Rgb(0xc6ced8)),left=ImGui::GetColorU32(ui::Rgb(0x5aa9f2)),right=ImGui::GetColorU32(ui::Rgb(0xe08a4c));
  draw->PushClipRect(a,b,true);
  line({0,14,15,16,17},right,w);
  line({2,7,8,9},right,w*.85f);
  line({0,1,2},body,w*1.7f);
  line({0,10,11,12,13},left,w);
  line({2,4,5,6},left,w*.85f);
  const ImVec2 head(p[3].x+(p[3].x-p[2].x)*.6f,p[3].y+(p[3].y-p[2].y)*.6f);
  draw->AddCircleFilled(head,high*.055f,body,16);
  draw->PopClipRect();
}

void MovesTool::Missing(PeopleEditor& people)
{
  // Moves a person needs in every level. The others are only worth a word when somebody asks for them.
  std::string text;
  int count=0;
  for (const auto& use:kUses) {
    const auto it=people.person.moves.find(use.move);
    const bool gone=it!=people.person.moves.end() && !HasMove(it->second);
    if (!gone && HasMove(use.move)) continue;
    const auto name=gone?it->second:std::string(use.move);
    const auto plays=gone && HasMove(use.move)?std::string(use.move):NearestMove(use.move);
    if (++count<=3) text+=(text.empty()?"":"\n")+std::string(use.label)+": there is no \""+name+"\", "+(plays.empty()?"nothing":"\""+plays+"\"")+" plays.";
  }
  if (!count) return;
  ImGui::PushStyleColor(ImGuiCol_Text,ui::kWarning);
  ImGui::TextWrapped(ICON_LC_TRIANGLE_ALERT " %s%s",text.c_str(),count>3?("\nand "+std::to_string(count-3)+" more").c_str():"");
  ImGui::PopStyleColor();
}

void MovesTool::Chosen(App& app,PeopleEditor& people,const Skeleton& rig,const MoveInfo& info)
{
  (void)app;
  const float unit=ImGui::GetFontSize();
  if (ui::boldFont) ImGui::PushFont(ui::boldFont,0);
  ImGui::TextUnformatted(Shown(info.name).c_str());
  if (ui::boldFont) ImGui::PopFont();
  const auto* clip=rig.FindClip("="+info.name);
  ImGui::SameLine();
  ImGui::TextDisabled("%.1f s%s%s",clip?clip->duration:0.f,info.loop?", goes round":", once",info.text?(", style of "+Shown(info.base)).c_str():"");
  ImGui::SetItemTooltip("assets/moves/%s%s\n%s%s%s",info.name.c_str(),info.text?".move.json":".glb",info.source.c_str(),info.licence.empty()?"":", ",info.licence.c_str());

  auto& moves=people.person.moves;
  if (ImGui::Button("Use for")) ImGui::OpenPopup("##uses");
  ImGui::SetItemTooltip("%s plays this move when she walks, stands and so on",people.person.name.c_str());
  if (ImGui::BeginPopup("##uses")) {
    ImGui::TextDisabled("%s plays \"%s\" for",people.person.name.c_str(),Shown(info.name).c_str());
    ImGui::BeginChild("##uselist",{unit*15,unit*17});
    for (const auto& use:kUses) {
      const auto now=MoveOf(people.person,use.move);
      const bool mine=now==info.name;
      if (ImGui::Selectable((std::string(mine?ICON_LC_CHECK "  ":"      ")+use.label+"##for_"+use.move).c_str(),mine)) {
        // A second click gives back the usual one.
        if (mine || info.name==use.move) moves.erase(use.move);
        else moves[use.move]=info.name;
        people.Changed(app);
        people.Say(people.person.name+": "+use.label+" is \""+Shown(MoveOf(people.person,use.move))+"\" now.");
        ImGui::CloseCurrentPopup();
      }
      if (!mine) ImGui::SetItemTooltip("Now: %s",Shown(now).c_str());
    }
    ImGui::EndChild();
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Copy as style")) {
    MoveText text;
    text.base=info.name;
    const auto name=FreeMoveName(info.name+"_style");
    error_=SaveMoveText(name,text);
    if (error_.empty()) {
      Choose(people,name);
      reveal_=renamed_=typed_=name;
      asked_="Rename";
    }
    return;
  }
  ImGui::SetItemTooltip("A new move that starts from this one: assets/moves/<name>.move.json. Only what you change is stored in it.");
  if (info.own) {
    ImGui::SameLine();
    if (ImGui::Button("Rename")) {renamed_=typed_=info.name;asked_="Rename";}
    ImGui::SameLine();
    if (ImGui::Button("Delete move")) {renamed_=info.name;asked_="Delete";}
  }
  if (!info.error.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text,ui::kError);
    ImGui::TextWrapped("%s",info.error.c_str());
    ImGui::PopStyleColor();
  }

  // The check. It belongs to this body and this state of the file.
  const auto key=info.name+"/"+people.file+"/"+std::to_string(MovesChanged());
  if (checked_!=key) {checked_=key;faults_=CheckMove(rig,"="+info.name,info.loop);}
  if (faults_.empty()) ImGui::TextColored(ui::kGood,ICON_LC_CHECK " Nothing wrong with it on this body");
  for (const auto& fault:faults_) {
    ImGui::PushStyleColor(ImGuiCol_Text,ui::kWarning);
    char text[260];
    std::snprintf(text,sizeof(text),ICON_LC_TRIANGLE_ALERT " %s, at %.2f s",fault.text.c_str(),fault.at);
    const auto at=ImGui::GetCursorPos();
    const float wide=ImGui::GetContentRegionAvail().x;
    ImGui::PushID(&fault);
    if (ImGui::Selectable("##fault",false,0,{0,ImGui::CalcTextSize(text,nullptr,false,wide).y})) {people.time=fault.at;people.playing=false;}
    ImGui::PopID();
    const bool over=ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
    const auto after=ImGui::GetCursorPos();
    ImGui::SetCursorPos(at);
    ImGui::TextWrapped("%s",text);
    ImGui::SetCursorPos(after);
    ImGui::Dummy({0,0});
    ImGui::PopStyleColor();
    if (over) ImGui::SetTooltip("Click: go to that moment");
  }
}

void MovesTool::Incoming(App& app,PeopleEditor& people)
{
  {
    std::scoped_lock hold(FromDialog().lock);
    for (auto& f:FromDialog().files) app.dropped.push_back(std::move(f));
    FromDialog().files.clear();
  }
  for (const auto& file:std::exchange(app.dropped,{})) {
    const std::filesystem::path path(file);
    const auto end=Lower(path.extension().string());
    if (end==".glb") incoming_.push_back(path);
    else if (end!=".fbx" && end!=".blend" && end!=".gltf" && end!=".dae") error_=path.filename().string()+" is no move. Drop a GLB or FBX file with an animation.";
    else if (FindBlender().empty()) error_=end+" files need Blender, which is free, from blender.org. Or export the move as GLB (glTF binary) and drop that file.";
    else waiting_.push_back(path);
  }
  // Blender turns other files into GLB in the background, one after the other.
  if (converted_.valid() && converted_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
    const auto [glb,error]=converted_.get();
    if (error.empty()) incoming_.push_back(glb);
    else error_=glb.stem().string()+": "+error;
  }
  if (!converted_.valid() && !waiting_.empty()) {
    const auto path=waiting_.front();
    waiting_.erase(waiting_.begin());
    converted_=std::async(std::launch::async,[path,stop=&stop_]()->std::pair<std::filesystem::path,std::string> {
      std::string error;
      const auto folder=ProjectRoot()/"assets"/"catalog"/"incoming";
      const auto glb=folder/(path.stem().string()+".glb");
      try {
        std::filesystem::create_directories(folder);
        RunBlender("to_glb.py",{path.string(),glb.string(),"move"},"CONVERTED",error,stop);
      } catch (const std::exception& e) {error=e.what();}
      return {glb,error};
    });
  }
  if (converted_.valid()) ImGui::TextDisabled("Blender reads the file ...");
  if (incoming_.empty()) return;
  if (!ImGui::IsPopupOpen("What is this move?")) ImGui::OpenPopup("What is this move?");
  if (ImGui::BeginPopupModal("What is this move?",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings)) {
    const auto path=incoming_.front();
    ImGui::TextUnformatted(path.filename().string().c_str());
    ImGui::Spacing();
    const auto take=[&](const char* group,bool loop) {
      const auto name=FreeMoveName(path.stem().string());
      error_=ImportMove(path,name,group,loop);
      if (error_.empty()) {
        search_.clear();
        reveal_=name;
        Choose(people,name);
        people.Say("\""+Shown(name)+"\" is a move now, for everybody.");
      } else error_=path.filename().string()+": "+error_;
      incoming_.erase(incoming_.begin());
      ImGui::CloseCurrentPopup();
    };
    if (ImGui::Button("Walking or running")) take("Walk",true);
    ImGui::SetItemTooltip("Goes round. The way forward is taken out, the game moves the person.");
    ImGui::SameLine();
    if (ImGui::Button("Stays in place, goes round")) take("Idle",true);
    ImGui::SetItemTooltip("Standing, sitting, talking, dancing");
    ImGui::SameLine();
    if (ImGui::Button("Done once")) take("Action",false);
    ImGui::SetItemTooltip("A wave, a jump, a punch");
    ImGui::Spacing();
    if (ImGui::Button("Leave it out") || ImGui::IsKeyPressed(ImGuiKey_Escape,false)) {
      incoming_.erase(incoming_.begin());
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void MovesTool::Questions(PeopleEditor& people)
{
  if (!asked_.empty()) ImGui::OpenPopup(std::exchange(asked_,{})=="Rename"?"Name of the move":"Delete this move?");
  if (ImGui::BeginPopupModal("Name of the move",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings)) {
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter=ImGui::InputText("##MoveName",&typed_,ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll);
    if (ImGui::Button("Keep this name") || enter) {
      auto name=Lower(typed_);
      std::replace(name.begin(),name.end(),' ','_');
      error_=name==renamed_?std::string():RenameMove(renamed_,name);
      if (error_.empty()) {
        if (name!=renamed_) MoveRenamed(renamed_,name);
        for (auto& [_,move]:people.person.moves) if (move==renamed_) move=name;
        reveal_=name;
        Choose(people,name);
      }
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape,false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopupModal("Delete this move?",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::Text("Take \"%s\" out of the library?",Shown(renamed_).c_str());
    ImGui::TextDisabled("Who used it plays the usual move again. The file is kept in assets/moves/deleted.");
    if (ImGui::Button("Take out")) {
      error_=DeleteMove(renamed_);
      if (error_.empty()) Choose(people,"idle");
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep it") || ImGui::IsKeyPressed(ImGuiKey_Escape,false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

void MovesTool::Panel(App& app,PeopleEditor& people)
{
  const auto* rig=people.Rig(app);
  if (!rig) {ImGui::TextDisabled("Her moves come with her body.");return;}
  const auto body=people.file+"/"+std::to_string(MovesChanged());
  if (body_!=body) {body_=body;figures_.clear();}
  Incoming(app,people);
  Questions(people);

  const float unit=ImGui::GetFontSize();
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x-unit*2.4f);
  ImGui::InputTextWithHint("##SearchMoves",ICON_LC_SEARCH "  Search",&search_);
  ImGui::SameLine();
  if (ImGui::Button(ICON_LC_PLUS "##Bring in a move")) {
    static const SDL_DialogFileFilter types[]={{"File with an animation","glb;fbx;blend;gltf;dae"}};
    SDL_ShowOpenFileDialog(PickedMove,nullptr,nullptr,types,1,nullptr,true);
  }
  ImGui::SetItemTooltip("Bring in a move: a GLB or FBX file with an animation. You can also drop it on the window.");
  Missing(people);
  if (!error_.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text,ui::kError);
    ImGui::TextWrapped("%s",error_.c_str());
    ImGui::PopStyleColor();
    if (ImGui::SmallButton("All right")) error_.clear();
  }

  const auto selected=Selected(people);
  const auto* chosen=FindMove(selected);
  const float below=chosen?unit*(5.6f+1.3f*float(std::max<size_t>(1,std::min<size_t>(faults_.size(),4)))+(chosen->error.empty()?0:2.6f)):0;
  std::string wanted;
  if (ImGui::BeginChild("##movelist",{0,std::max(unit*8,ImGui::GetContentRegionAvail().y-below)})) {
    const float gap=unit*.35f,wide=ImGui::GetContentRegionAvail().x;
    const int columns=std::max(2,int(wide/(unit*5.6f)));
    const ImVec2 tile((wide-gap*float(columns-1))/float(columns),unit*7.2f);
    const auto now=float(ImGui::GetTime());
    const auto search=Lower(search_);
    auto* draw=ImGui::GetWindowDrawList();
    std::string group;
    bool open=true;
    int column=0;
    for (const auto& move:Moves()) {
      const auto label=Shown(move.name);
      if (!search.empty() && Lower(label+" "+move.group).find(search)==std::string::npos) continue;
      if (group!=move.group) {
        group=move.group;
        column=0;
        if (!reveal_.empty()) if (const auto* r=FindMove(reveal_);r && r->group==group) ImGui::SetNextItemOpen(true);
        open=ImGui::CollapsingHeader((group+"##group").c_str(),ImGuiTreeNodeFlags_DefaultOpen);
      }
      if (!open) continue;
      if (column) ImGui::SameLine(0,gap);
      column=(column+1)%columns;
      const auto a=ImGui::GetCursorScreenPos();
      const ImVec2 b(a.x+tile.x,a.y+tile.y);
      if (ImGui::InvisibleButton((label+"##"+move.name).c_str(),tile)) wanted=move.name;
      if (reveal_==move.name) {ImGui::SetScrollHereY();reveal_.clear();}
      if (!ImGui::IsItemVisible()) continue;
      const bool mine=move.name==selected,over=ImGui::IsItemHovered();
      draw->AddRectFilled(a,b,ImGui::GetColorU32(mine?ui::Rgb(0x2a4a6e):over?ui::Rgb(0x343a42):ui::kField),unit*.35f);
      const float line=unit*1.35f;
      Draw(FigureOf(*rig,move.name),{a.x,a.y+unit*.2f},{b.x,b.y-line},now);
      const float text=ImGui::CalcTextSize(label.c_str()).x;
      draw->PushClipRect({a.x+2,a.y},{b.x-2,b.y},true);
      draw->AddText({a.x+std::max(unit*.25f,(tile.x-text)*.5f),b.y-line},ImGui::GetColorU32(move.error.empty()?ui::kText:ui::kError),label.c_str());
      draw->PopClipRect();
      // What she plays it for, where it is not the usual move of that name.
      std::string uses;
      for (const auto& use:kUses) if (const auto it=people.person.moves.find(use.move);it!=people.person.moves.end() && it->second==move.name)
        uses+=(uses.empty()?"":", ")+std::string(use.label);
      if (!uses.empty()) draw->AddCircleFilled({b.x-unit*.6f,a.y+unit*.6f},unit*.28f,ImGui::GetColorU32(ui::kGood));
      if (mine) draw->AddRect(a,b,ImGui::GetColorU32(ui::kAccent),unit*.35f,ImDrawFlags_None,2.0f);
      if (over) ImGui::SetTooltip("%s%s%s",label.c_str(),uses.empty()?"":"\nShe plays it for: ",uses.c_str());
    }
  }
  ImGui::EndChild();
  if (!wanted.empty()) Choose(people,wanted);
  ImGui::Separator();
  if (chosen) Chosen(app,people,*rig,*chosen);
}

void Panel(App& app,PeopleEditor& people) { MovesTool::Get().Panel(app,people); }
const bool added=PeopleEditor::Add({.name="Moves",.icon=ICON_LC_FOOTPRINTS,.order=61,.panel=Panel,.busy=[]{return MovesTool::Get().Busy();}});

} // namespace
} // namespace cave
