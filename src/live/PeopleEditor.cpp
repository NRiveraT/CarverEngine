#include "PeopleEditor.h"

#include <engine/scene/AnimBoard.h>
#include <engine/scene/Content.h>
#include <engine/scene/MoveLibrary.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/LiveEditor.h>
#include <live/PeopleLook.h>
#include <live/PeopleBody.h>

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

namespace cave {
namespace {
constexpr float kNear=.7f,kFar=9.f;

// Goes round without an end. The others play once.
bool Repeats(const std::string& move)
{
  const auto* info=FindMove(move);
  return !info || info->loop;
}

// Everything this body can play: what came with its own file, then the library by group.
void MoveList(const Skeleton& rig,const std::string& chosen,const std::function<void(const std::string&)>& choose)
{
  const auto line=[&](const std::string& name) {
    if (ImGui::Selectable((ui::DisplayName(name.c_str())+"##"+name).c_str(),chosen==name || chosen=="="+name)) choose(name);
  };
  if (!rig.clips.empty()) {
    ImGui::SeparatorText("Of this body");
    for (const auto& clip:rig.clips) line(clip.name);
  }
  std::string group;
  for (const auto& m:Moves()) {
    if (m.group!=group) ImGui::SeparatorText((group=m.group).c_str());
    line(m.name);
  }
}

void MovesPanel(App& app,PeopleEditor& people)
{
  const auto* rig=people.Rig(app);
  if (!rig) {ImGui::TextDisabled("The moves come with the body.");return;}
  ImGui::TextDisabled("Click a move to see it.");
  ImGui::Spacing();
  ui::PushSelectionColors();
  MoveList(*rig,people.move,[&](const std::string& name) {
    people.move=name;
    people.time=0;
    people.playing=true;
  });
  ui::PopSelectionColors();
}
const bool movesAdded=PeopleEditor::Add({"Moves",ICON_LC_FOOTPRINTS,60,MovesPanel});

ImGuiWindowFlags Fixed(ImGuiWindowFlags more=0)
{
  return ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoCollapse|
         ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoBringToFrontOnFocus|more;
}
bool BeginPart(const char* name,ImVec2 at,ImVec2 size,ImGuiWindowFlags more=0)
{
  ImGui::SetNextWindowPos(at);
  ImGui::SetNextWindowSize(size);
  return ImGui::Begin(name,nullptr,Fixed(more));
}
} // namespace

bool PeopleEditor::Stage::Point(glm::vec3 world,ImVec2& out) const
{
  const auto p=viewProj*glm::vec4(world,1);
  if (p.w<=1e-4f) return false;
  out={min.x+(max.x-min.x)*(p.x/p.w*.5f+.5f),min.y+(max.y-min.y)*(.5f-p.y/p.w*.5f)};
  return true;
}
void PeopleEditor::Stage::Ray(ImVec2 at,glm::vec3& from,glm::vec3& way) const
{
  const glm::vec2 p((at.x-min.x)/(max.x-min.x)*2-1,1-(at.y-min.y)/(max.y-min.y)*2);
  const auto far=glm::inverse(viewProj)*glm::vec4(p,.5f,1);
  from=eye;
  way=glm::normalize(glm::vec3(far)/far.w-eye);
}

std::vector<PeopleEditor::Tool>& PeopleEditor::Tools()
{
  static std::vector<Tool> all;
  return all;
}
bool PeopleEditor::Add(const Tool& tool)
{
  auto& all=Tools();
  const auto same=std::find_if(all.begin(),all.end(),[&](const Tool& t){return std::string_view(t.name)==tool.name;});
  if (same!=all.end()) {
    if (tool.order<same->order) return false;
    *same=tool;
  } else all.push_back(tool);
  std::stable_sort(all.begin(),all.end(),[](const Tool& a,const Tool& b){return a.order<b.order;});
  return true;
}
const PeopleEditor::Tool* PeopleEditor::Active() const
{
  for (const auto& t:Tools()) if (tool_==t.name) return &t;
  return Tools().empty()?nullptr:&Tools().front();
}

const ModelAsset* PeopleEditor::Model(const App& app) const
{
  return app.showroom && !app.showroom->scene.models.empty()?&app.showroom->scene.models.front():nullptr;
}
const Skeleton* PeopleEditor::Rig(const App& app) const
{
  const auto* model=Model(app);
  const auto* mesh=model?model->Geometry():nullptr;
  return mesh?mesh->skin.get():nullptr;
}

const std::string& PeopleEditor::NameOf(const std::string& who)
{
  if (who==file) return person.name;
  auto [it,fresh]=names_.try_emplace(who,who);
  PersonFile p;
  std::string error;
  if (fresh && LoadPerson(who,p,error)) it->second=p.name;
  return it->second;
}

void PeopleEditor::Open(App& app,const std::string& wanted)
{
  Settle(app);
  Refresh();
  std::string who=wanted;
  if (who.empty()) who=PersonOf(app.playerAsset);
  if (who.empty()?people_.empty():std::find(people_.begin(),people_.end(),who)==people_.end()) {
    level_.WorkMessage(app,who.empty()?"There is nobody in assets/people.":"There is no "+who+" in assets/people.");
    return;
  }
  const bool fresh=!open_ || !app.showroom;
  if (fresh) message_.clear();
  // Nobody was asked for, or she cannot be shown and nobody else is open.
  if ((who.empty() || !Load(who)) && (who.empty() || file.empty())) LoadFirst(who);
  if (file.empty()) {
    level_.WorkMessage(app,message_);
    return;
  }
  if (fresh) {
    open_=true;
    app.showroom=std::make_unique<Showroom>();
    app.showroom->owner=this;
    // Somebody whose mesh is not here yet is made now, so that everybody has a picture.
    for (const auto& p:people_) try {ReadContent(PersonId(p));} catch (const std::exception&) {Make(p);}
  }
  Show(app);
}

bool PeopleEditor::Load(const std::string& who)
{
  std::string error;
  PersonFile next;
  if (!LoadPerson(who,next,error)) {message_=error;return false;}
  names_[file]=person.name;
  file=who;
  person=next;
  history_.Reset(json(person));
  revealed_=false;
  Make(who);
  return true;
}

bool PeopleEditor::LoadFirst(const std::string& but)
{
  for (const auto& p:people_) if (p!=but && Load(p)) return true;
  return false;
}

void PeopleEditor::Close(App& app)
{
  Settle(app);
  open_=false;
  app.showroom.reset();
}

bool PeopleEditor::OpenActor(App& app,bool look)
{
  int index=-2;
  if (PersonOf(app.playerAsset)==file) index=-1;
  else for (int i=0;i<int(app.actorAssets.size());++i) if (PersonOf(app.actorAssets[i])==file) {index=i;break;}
  if (index==-2 || look) return index!=-2;
  Close(app);
  level_.openActorIndex=index;
  return true;
}

void PeopleEditor::Settle(App& app)
{
  if (!dirty_ || file.empty()) return;
  dirty_=false;
  if (!history_.Commit(json(person))) return;
  std::string error;
  if (!SavePerson(file,person,error)) message_=error;
  else WhenMade([](App&){});
  (void)app;
}

void PeopleEditor::Step(App& app,bool back)
{
  Settle(app);
  if (back?!history_.CanUndo():!history_.CanRedo()) return;
  person=(back?history_.Undo():history_.Redo()).get<PersonFile>();
  std::string error;
  if (!SavePerson(file,person,error)) message_=error;
  else WhenMade([](App&){});
}

void PeopleEditor::WhenMade(std::function<void(App&)> next)
{
  next_.push_back({file,std::move(next)});
  Make(file);
}

void PeopleEditor::Make(const std::string& who)
{
  if (std::find(todo_.begin(),todo_.end(),who)==todo_.end()) todo_.push_back(who);
}

// The worker makes the mesh. Boards, player files and the level belong to this thread.
void PeopleEditor::Poll(App& app)
{
  if (job_.valid()) {
    if (job_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
    const auto made=job_.get();
    const bool again=std::find(todo_.begin(),todo_.end(),made.file)!=todo_.end();  // changed meanwhile: that one counts
    if (!made.error.empty()) {
      message_=made.error;
      std::erase_if(next_,[&](const Next& n){return n.file==made.file;});
    } else if (!again) {
      std::vector<Next> now;
      std::erase_if(next_,[&](Next& n){if (n.file!=made.file) return false;now.push_back(std::move(n));return true;});
      if (made.changed || !now.empty()) {
        // Her player file is written now. What was changed in it and not saved yet goes first.
        const auto docs=app.Documents();
        const auto hers=[&](const Document& d){return d.unsaved && (d.kind=="player" || d.kind=="actor");};
        if (std::any_of(docs.begin(),docs.end(),hers)) app.SaveWork(hers);
        std::string error;
        if (!MakePerson(made.file,error)) message_=error;
        else {
          if (std::filesystem::path(app.options.playerPath).filename().string()==made.file+".actor.json") app.ReloadPlayer();
          if (made.changed) {
            pictures_.Changed(made.file);
            level_.PersonMade(app);
            if (open_ && made.file==file) Show(app);
          }
          for (auto& n:now) n.run(app);
        }
      }
      if (open_ && made.file==file && !Model(app)) Show(app);
    }
  }
  if (todo_.empty() || job_.valid()) return;
  const auto chosen=std::find(todo_.begin(),todo_.end(),file);
  const auto it=chosen!=todo_.end()?chosen:todo_.begin();
  const auto who=*it;
  todo_.erase(it);
  job_=std::async(std::launch::async,[who] {
    Made out{who};
    try {if (!ImportPerson(who,out.error,&out.changed) && out.error.empty()) out.error="Cannot make "+who+".";}
    catch (const std::exception& e) {out.error=e.what();}
    return out;
  });
}

void PeopleEditor::Show(App& app)
{
  ++version_;
  if (!app.showroom) return;
  Scene scene;
  scene.objects.clear();
  scene.lights.clear();
  auto& r=scene.render;
  r.sun.azimuthDeg=-32;
  r.sun.elevationDeg=42;
  r.sun.sunColor.rgb={1,.96f,.9f};
  r.sun.sunIntensity=1.5f;
  r.sun.skyTop.rgb={.30f,.33f,.38f};
  r.sun.skyHorizon.rgb={.44f,.47f,.52f};
  r.sun.ground.rgb={.22f,.22f,.23f};
  r.ambient=.55f;
  r.skyOcclusion=r.sunContainment=r.hybridLighting=r.autoReflections=false;
  r.lightingMode=LightingMode::Approximate;
  std::string error;
  auto& room=*app.showroom;
  room.model.clear();
  try {
    if (AttachContent(scene,ReadContent(PersonId(file)),error,false)) room.model=scene.models.front().name;
    else message_=error;
  } catch (const std::exception&) {}  // not made yet: the floor is empty until the worker is done
  room.scene=std::move(scene);
  room.pose={};
  if (const auto* tool=Active();tool && tool->face && Model(app)) Usual(app,true,false);  // her head is somewhere else now
  body_={};
  shownMove_.clear();
}

void PeopleEditor::Animate(App& app,float dt)
{
  auto& room=*app.showroom;
  const auto* rig=Rig(app);
  if (!rig) return;
  if (!rig->FindClip(move)) move="idle";
  const auto* clip=rig->FindClip(move);
  if (shownMove_!=move) {
    shownMove_=move;
    ++changes_;
    rest_=0;
  }
  const float length=clip?std::max(clip->duration,.001f):1;
  const float step=playing?dt*speed:0;
  if (Repeats(move)) time=std::fmod(time+step,length);
  else if ((time+=step)>=length) {
    time=length;
    if ((rest_+=step)>.7f) time=rest_=0;
  }
  if (time<0) time+=length;
  std::vector<glm::mat4> bones;
  JointPose pose;
  if (clip) pose.clip=move;  // the name that was asked for: a person may play another file for it
  pose.loop=Repeats(move);
  pose.cursor=time;
  pose.changes=changes_;
  pose.fadeSeconds=.2f;
  pose.lockedRoot=AutoRoot(*rig);
  const auto* tool=Active();
  bool posed=tool && tool->pose && tool->pose(app,*this,*rig,bones);
  if (posed) body_={};
  else {
    BodyMotion::Now now;
    now.dt=step>0?dt:0.f;
    if (tool && tool->life) {
      now.life=&person.life;
      now.looks=person.life.look;
      now.look=app.camera.position;
      now.standing=move=="idle";
      now.ground=true;
    }
    body_.Begin(now);
    posed=rig->Pose(pose,bones,time,nullptr,{},playing?&body_:nullptr);
  }
  pose.solved=posed?std::make_shared<const std::vector<glm::mat4>>(std::move(bones)):nullptr;
  pose.stream=~uint64_t(0);
  room.pose=std::move(pose);
}

bool PeopleEditor::Posed(const App& app,const char* bone,glm::vec3 at,glm::vec3& out) const
{
  const auto* rig=Rig(app);
  if (!rig || !app.showroom->pose.solved) return false;
  const auto& palette=*app.showroom->pose.solved;
  for (size_t i=0;i<rig->joints.size() && i<palette.size();++i) if (rig->nodes[rig->joints[i].node].name==bone) {
    out=glm::vec3(palette[i]*glm::vec4(at,1));
    return true;
  }
  return false;
}

void PeopleEditor::Usual(const App& app,bool face,bool turn)
{
  View to{turn?25:yaw_,turn?8:pitch_,4.4f,{0,.92f,0}};
  if (face) {
    float head=1.55f;
    if (const auto* asset=Model(app);asset && asset->Geometry()) {
      head=0;
      for (const auto& v:asset->Geometry()->vertices) head=std::max(head,v.position.y);
      head-=.13f;
    }
    to={turn?18:yaw_,turn?3:pitch_,1.05f,{0,head,.02f}};
  }
  goal_=to;
}

void PeopleEditor::CopyPerson(App& app,const std::string& from,const std::string& name)
{
  Settle(app);
  PersonFile next;
  std::string error;
  if (!LoadPerson(from,next,error)) {message_=error;return;}
  next.name=name;
  NewPerson(app,std::move(next));
}

void PeopleEditor::NewPerson(App& app,PersonFile next)
{
  Settle(app);
  std::string error;
  const auto name=next.name;
  next.templateCharacter=false;  // a copy of the template character is a person like all others
  for (int n=2;std::any_of(people_.begin(),people_.end(),[&](const std::string& p){return NameOf(p)==next.name;});++n) next.name=name+" "+std::to_string(n);
  const auto fresh=FreePersonFile(next.name);
  if (!SavePerson(fresh,next,error)) {message_=error;return;}
  Refresh();
  Load(fresh);
  Show(app);
  nameFocus_=true;
  message_="Type a name. Everything you change is kept at once.";
}

void PeopleEditor::Delete(App& app)
{
  Settle(app);
  if (job_.valid() || people_.size()<2) {
    message_=people_.size()<2?"One person has to stay.":"This person is just being made. Try again in a moment.";
    return;
  }
  std::string error;
  if (!RetirePerson(file,error)) {message_=error;return;}
  const auto gone=file,name=person.name;
  std::erase(todo_,gone);
  std::erase_if(next_,[&](const Next& n){return n.file==gone;});
  if (app.scene.playerActor==gone) app.scene.playerActor.clear();
  std::erase_if(app.scene.actors,[&](const ActorInstance& a){return a.asset==gone;});
  std::erase_if(app.actorAssets,[&](const ActorAsset& a){return a.name==gone;});
  app.actorPaths.erase(gone);
  ++app.actorsReloaded;
  app.MarkCollisionDirty();
  deleted_=gone;
  file.clear();
  Refresh();
  LoadFirst();
  Show(app);
  message_=deletedSaid_=name+" is in assets/people/deleted now.";
}

void PeopleEditor::TopBar(App& app,ImVec2 at,ImVec2 size)
{
  const float unit=ImGui::GetFontSize();
  if (BeginPart("People",at,size)) {
    const bool typing=ImGui::GetIO().WantTextInput;
    if (ui::BarButton({.name="Back to the level",.icon=ICON_LC_ARROW_LEFT,.text="Level",.tip="Back to the level (Esc)"})) {
      Close(app);
      ImGui::End();
      return;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(unit*11);
    if (std::exchange(nameFocus_,false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY()+(unit*2-ImGui::GetFrameHeight())*.5f);
    static std::string typed,typedFor;  // an empty name is only possible while it is typed
    if (typedFor!=file || !typing) {typed=person.name;typedFor=file;}
    if (ImGui::InputTextWithHint("##Name","Name",&typed,ImGuiInputTextFlags_AutoSelectAll) && !typed.empty() && typed.size()<=64) {
      person.name=typed;
      Changed(app);
    }
    ImGui::SetItemTooltip("The name");
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY()-(unit*2-ImGui::GetFrameHeight())*.5f);
    if (ui::BarButton({.name="Undo",.icon=ICON_LC_UNDO_2,.tip="Undo (Ctrl+Z)",.dim=!history_.CanUndo()})) Step(app,true);
    ImGui::SameLine(0,0);
    if (ui::BarButton({.name="Redo",.icon=ICON_LC_REDO_2,.tip="Redo (Ctrl+Y)",.dim=!history_.CanRedo()})) Step(app,false);
    ImGui::SameLine();
    if (ui::BarButton({.name="New person",.icon=ICON_LC_USER_PLUS,.text="New person",.tip="Somebody to shape with Body and Face"})) {
      PersonFile next;
      next.name="New person";
      next.look=FirstLook();
      NewPerson(app,next);
      tool_="Body";
    }
    ImGui::SameLine(0,0);
    if (ui::BarButton({.name="Random",.icon=ICON_LC_DICES,.text="Random",
                       .tip=person.look.made?"Another body, face and clothes for this person. Ctrl+Z brings the old ones back":"Makes a new person: this one has a body from a file"})) {
      if (person.look.made) {
        person.look=RandomLook(AnySeed());
        Changed(app);
      } else {
        PersonFile next;
        next.name="New person";
        next.look=RandomLook(AnySeed());
        NewPerson(app,next);
        if (!Active() || !Active()->face) tool_="Body";
      }
    }
    ImGui::SameLine(0,0);
    if (ui::BarButton({.name="Copy",.icon=ICON_LC_COPY,.text="Copy",.tip="Another person like this one"})) CopyPerson(app,file,person.name);
    ImGui::SameLine(0,0);
    if (ui::BarButton({.name="Own model",.icon=ICON_LC_FILE_UP,.text="Own model",.tip="A model of a person from another program: GLB, VRM, FBX, .blend. Or drop the file on this window"})) own_.Choose();
    ImGui::SameLine(0,0);
    if (ui::BarButton({.name="Delete",.icon=ICON_LC_TRASH_2,.text="Delete",.tip="Asks first. The files are kept in assets/people/deleted"})) ImGui::OpenPopup("Delete this person?");
    if (ImGui::BeginPopupModal("Delete this person?",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings)) {
      const auto here=std::count_if(app.scene.actors.begin(),app.scene.actors.end(),[&](const auto& a){return a.asset==file;});
      ImGui::Text("Take %s away?",person.name.c_str());
      if (app.scene.playerActor==file) ImGui::TextUnformatted("This level then has the usual player.");
      if (here) ImGui::Text("%d of them in this level go too.",int(here));
      ImGui::TextDisabled("The files are kept in assets/people/deleted.");
      if (ImGui::Button("Take away")) {ImGui::CloseCurrentPopup();Delete(app);}
      ImGui::SameLine();
      if (ImGui::Button("Keep") || ImGui::IsKeyPressed(ImGuiKey_Escape,false)) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    ImGui::SameLine();
    const bool plays=app.scene.playerActor==file;
    const ui::BarItem player{.name="Player of this level",.icon=ICON_LC_GAMEPAD_2,.text="Player of this level",
      .tip=plays?"This is who you walk with here. Click again for the usual player":"In Play you walk through this level with this person",.active=plays};
    const ui::BarItem put{.name="Put into the level",.icon=ICON_LC_MAP_PIN,.text="Put into the level",.tip="In front of the camera, on the ground"};
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(),ImGui::GetContentRegionMax().x-ui::BarButtonWidth(player)-ui::BarButtonWidth(put)-unit*.4f));
    if (ui::BarButton(player)) {
      Settle(app);
      // The same way as in World Settings: her file is read first, and changes to the player of now are not dropped.
      if (app.options.usualPlayer.empty()) {
        if (plays) WhenMade([](App& a){a.scene.playerActor.clear();});
        else message_="--player holds for all levels in this session.";
      }
      else if (plays) WhenMade([this](App& a){message_=level_.ChoosePlayer(a,{});});
      else WhenMade([this,who=file](App& a) {
        message_=level_.ChoosePlayer(a,who);
        if (message_.empty()) message_=NameOf(who)+" is the player of this level.";
      });
    }
    ImGui::SameLine();
    if (ui::BarButton(put)) {
      Settle(app);
      WhenMade([this,who=file,name=person.name](App& a) {
        ActorAsset asset;
        std::string path,error;
        if (!MakePersonActor(who,asset,path,error)) {message_=error;return;}
        const auto* known=FindActorAsset(a.actorAssets,asset.name);
        if (known && PersonOf(*known)!=who) {message_="Another actor is called "+asset.name+". Rename one of them.";return;}
        if (!known) {
          a.actorPaths[asset.name]=path;
          a.actorAssets.push_back(asset);
          ++a.actorsReloaded;
        }
        Close(a);
        level_.PlacePerson(a,asset.name,name);
      });
    }

    // Everybody, with a picture.
    const ImVec2 tile(unit*4.6f,ImGui::GetContentRegionAvail().y-ImGui::GetStyle().ScrollbarSize*.5f);
    ImGui::BeginChild("Everybody",{0,0},0,ImGuiWindowFlags_HorizontalScrollbar|ImGuiWindowFlags_NoBackground);
    std::string wanted;
    auto* draw=ImGui::GetWindowDrawList();
    for (const auto& p:people_) {
      ImGui::PushID(p.c_str());
      const auto a=ImGui::GetCursorScreenPos();
      const ImVec2 b(a.x+tile.x,a.y+tile.y);
      const auto& name=NameOf(p);
      if (ImGui::InvisibleButton((name+"##"+p).c_str(),tile)) wanted=p;
      const bool now=p==file,over=ImGui::IsItemHovered();
      if (now && !std::exchange(revealed_,true)) ImGui::SetScrollHereX();
      draw->AddRectFilled(a,b,ImGui::GetColorU32(now?ui::Rgb(0x2a4a6e):over?ui::Rgb(0x343a42):ui::kField),unit*.35f);
      const float line=unit*1.25f,high=tile.y-line-unit*.2f,wide=high*112/128;
      const ImVec2 corner(a.x+(tile.x-wide)*.5f,a.y+unit*.15f);
      if (auto* picture=pictures_.Of(p)) draw->AddImage(picture->GetTexRef(),corner,{corner.x+wide,corner.y+high});
      else draw->AddText({a.x+tile.x*.5f-unit*.5f,a.y+high*.5f-unit*.5f},ImGui::GetColorU32(ui::kTextDim),ICON_LC_USER);
      const float text=ImGui::CalcTextSize(name.c_str()).x;
      draw->PushClipRect(a,b,true);
      draw->AddText({a.x+std::max(unit*.2f,(tile.x-text)*.5f),b.y-line},ImGui::GetColorU32(ui::kText),name.c_str());
      draw->PopClipRect();
      if (now) draw->AddRect(a,b,ImGui::GetColorU32(ui::kAccent),unit*.35f,ImDrawFlags_None,2.0f);
      ImGui::SetItemTooltip("%s",name.c_str());
      ImGui::PopID();
      ImGui::SameLine();
    }
    ImGui::EndChild();
    if (!wanted.empty() && wanted!=file) {
      Settle(app);
      message_.clear();
      Load(wanted);  // says what is wrong with her files
      Show(app);
    }
  }
  ImGui::End();
}

void PeopleEditor::ToolList(App& app,ImVec2 at,ImVec2 size)
{
  (void)app;
  const auto* active=Active();
  if (BeginPart("##peopletools",at,size)) for (const auto& t:Tools())
    if (ui::BarButton({.name=t.name,.icon=t.icon,.text=t.name,.active=active==&t,.width=ImGui::GetContentRegionAvail().x,.height=ImGui::GetFontSize()*2.3f})) tool_=t.name;
  ImGui::End();
}

void PeopleEditor::PlayBar(App& app)
{
  const auto* rig=Rig(app);
  const float unit=ImGui::GetFontSize();
  if (ui::BarButton({.name=playing?"Pause":"Play",.icon=playing?ICON_LC_PAUSE:ICON_LC_PLAY,.tip="Space"})) playing=!playing;
  ImGui::SameLine();
  ImGui::SetCursorPosY(ImGui::GetCursorPosY()+(unit*2-ImGui::GetFrameHeight())*.5f);
  ImGui::BeginGroup();
  ImGui::SetNextItemWidth(unit*9);
  if (ImGui::BeginCombo("##Move",ui::DisplayName(move.c_str()+(move.starts_with("=")?1:0)).c_str())) {
    if (rig) MoveList(*rig,move,[&](const std::string& name) {
      move=name;
      time=0;
      playing=true;
    });
    ImGui::EndCombo();
  }
  const auto* clip=rig?rig->FindClip(move):nullptr;
  float length=clip?clip->duration:1;
  ImGui::SameLine();
  ImGui::SetNextItemWidth(std::max(unit*4,ImGui::GetContentRegionAvail().x-unit*8));
  if (ImGui::SliderFloat("##Time",&time,0,length,"%.2f s",ImGuiSliderFlags_AlwaysClamp)) playing=false;
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-1);
  ImGui::SliderFloat("##Speed",&speed,.1f,2,"%.2fx",ImGuiSliderFlags_AlwaysClamp);
  ImGui::SetItemTooltip("How fast it plays here. Ctrl+click types a number.");
  ImGui::EndGroup();
}

void PeopleEditor::Middle(App& app,ImVec2 at,ImVec2 size)
{
  auto& io=ImGui::GetIO();
  auto& camera=app.showroom->camera;
  if (const auto* tool=Active();tool && tool->name!=viewedTool_) {
    const auto old=std::find_if(Tools().begin(),Tools().end(),[&](const Tool& t){return viewedTool_==t.name;});
    if (tool->face!=(old!=Tools().end() && old->face)) Usual(app,tool->face,true);
    viewedTool_=tool->name;
  }
  if (goal_) {
    const float part=1-std::exp(-9*std::min(io.DeltaTime,.1f));
    yaw_+=std::remainder(goal_->yaw-yaw_,360.f)*part;
    pitch_+=(goal_->pitch-pitch_)*part;
    distance_+=(goal_->distance-distance_)*part;
    target_+=(goal_->target-target_)*part;
    if (std::abs(goal_->distance-distance_)<.002f && glm::length(goal_->target-target_)<.001f && std::abs(goal_->yaw-yaw_)<.1f) goal_.reset();
  }
  const auto place=[&] {
    camera.yawDeg=yaw_;
    camera.pitchDeg=-pitch_;
    camera.fovDeg=32;
    camera.position=target_-camera.Forward()*distance_;
    if (camera.position.y<.05f) camera.position.y=.05f;
  };
  place();
  const auto& scale=io.DisplayFramebufferScale;
  app.SetViewRect({at.x*scale.x,at.y*scale.y,size.x*scale.x,size.y*scale.y});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
  const bool visible=BeginPart("##peoplestage",at,size,ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  if (visible) {
    ImGui::SetCursorScreenPos(at);
    const bool back=!deleted_.empty() && message_==deletedSaid_;
    if (const auto* tool=Active();back || (tool && tool->stage)) ImGui::SetNextItemAllowOverlap();  // buttons and dots come first
    ImGui::InvisibleButton("##picture",size,ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight|ImGuiButtonFlags_MouseButtonMiddle);
    if (ImGui::IsItemActive()) {
      if (io.MouseDelta.x!=0 || io.MouseDelta.y!=0) goal_.reset();
      if (ImGui::IsMouseDown(ImGuiMouseButton_Middle) || io.KeyShift) {
        const float metres=2*distance_*std::tan(glm::radians(16.f))/size.y;
        target_+=(camera.Up()*io.MouseDelta.y-camera.Right()*io.MouseDelta.x)*metres;
        target_=glm::clamp(target_,glm::vec3(-2,.05f,-2),glm::vec3(2,2.6f,2));
      } else {
        yaw_=std::remainder(yaw_-io.MouseDelta.x*.4f,360.f);
        pitch_=glm::clamp(pitch_+io.MouseDelta.y*.3f,-20.f,85.f);
      }
    }
    if (ImGui::IsItemHovered()) {
      if (io.MouseWheel!=0) {goal_.reset();distance_=glm::clamp(distance_*std::pow(.88f,io.MouseWheel),kNear,kFar);}
      if (ImGui::IsMouseDoubleClicked(0)) Usual(app,Active() && Active()->face,true);
    }
    place();
    const Stage stage{at,{at.x+size.x,at.y+size.y},camera.Projection(size.x/size.y)*camera.View(),camera.position};
    if (const auto* tool=Active();tool && tool->stage) tool->stage(app,*this,stage);

    const float unit=ImGui::GetFontSize();
    auto* draw=ImGui::GetWindowDrawList();
    const auto line=[&](float y,const std::string& text,ImVec4 color) {
      const float w=ImGui::CalcTextSize(text.c_str()).x;
      const ImVec2 a(std::floor(at.x+(size.x-w)*.5f),std::floor(y));
      draw->AddRectFilled({a.x-unit*.6f,a.y-unit*.25f},{a.x+w+unit*.6f,a.y+unit*1.45f},ImGui::GetColorU32(ui::Rgb(0x17191c,.72f)),unit*.35f);
      draw->AddText(a,ImGui::GetColorU32(color),text.c_str());
    };
    line(at.y+size.y-unit*2,"Drag: turn    Wheel: closer    Middle button: move    Double click: start view    Esc: back to the level",ui::kTextDim);
    if (!Model(app) || std::any_of(next_.begin(),next_.end(),[&](const Next& n){return n.file==file;})) line(at.y+unit,"Making "+person.name+" ...",ui::kText);
    else if (!message_.empty()) {
      line(at.y+unit,message_,ui::kText);
      if (back) {
        ImGui::SetCursorScreenPos({at.x+size.x*.5f-unit*3,at.y+unit*3});
        if (ImGui::Button("Take back")) {
          std::string error;
          const auto who=std::exchange(deleted_,{});
          if (ReturnPerson(who,error)) {
            Refresh();
            Load(who);
            Show(app);
            message_=person.name+" is back.";
          } else message_=error;
        }
      }
    }
  }
  ImGui::End();
}

void PeopleEditor::Frame(App& app)
{
  const auto* view=ImGui::GetMainViewport();
  const float unit=ImGui::GetFontSize();
  const ImVec2 at=view->Pos,all=view->Size;
  const float top=std::floor(unit*10.4f),left=std::floor(unit*9.5f);
  const auto* active=Active();
  const float strip=std::floor(std::max(unit*3.4f,(all.y-top)*(active?std::min(active->stripShare,.85f):0.f)));
  const float right=std::floor(std::clamp(all.x*.24f,unit*17,unit*24));
  const ImVec2 middle(std::max(all.x-left-right,64.f),std::max(all.y-top-strip,64.f));
  TopBar(app,at,{all.x,top});
  if (!open_) return;
  ToolList(app,{at.x,at.y+top},{left,all.y-top});
  if (BeginPart("##peoplepanel",{at.x+left+middle.x,at.y+top},{right,all.y-top})) if (const auto* tool=Active()) {
    if (ui::boldFont) ImGui::PushFont(ui::boldFont,0);
    ImGui::TextUnformatted(tool->name);
    if (ui::boldFont) ImGui::PopFont();
    ImGui::Separator();
    ui::ResetColumn resets;
    if (tool->panel) tool->panel(app,*this);
  }
  ImGui::End();
  if (!open_) return;
  if (BeginPart("##peoplestrip",{at.x+left,at.y+top+middle.y},{middle.x,strip})) {
    if (const auto* tool=Active();tool && tool->strip) tool->strip(app,*this);
    else PlayBar(app);
  }
  ImGui::End();
  Middle(app,{at.x+left,at.y+top},middle);
}

void PeopleEditor::OnEvent(App& app,const SDL_Event& e)
{
  if (e.type!=SDL_EVENT_DROP_FILE || !e.drop.data || app.CurrentMode()!=Mode::Edit) return;
  // A file is a move for the tool Moves and a person everywhere else.
  if (const auto* tool=open_?Active():nullptr;tool && std::string_view(tool->name)=="Moves") {app.dropped.push_back(e.drop.data);return;}
  if (!OwnModel::Knows(e.drop.data)) return;
  if (!open_) Open(app,"");
  own_.Take(e.drop.data);
}

void PeopleEditor::Update(App& app,float dt)
{
  if (!started_) {
    started_=true;
    if (app.options.people) Open(app,*app.options.people);
  }
  if (app.CurrentMode()!=Mode::Edit) {
    if (open_) {Settle(app);open_=false;}  // Play begins in the level
    return;
  }
  if (auto wanted=std::exchange(level_.openPerson,std::nullopt)) Open(app,*wanted);
  Poll(app);
  if (!open_) return;
  if (app.leave.Waiting() || app.lostWork) {Animate(app,dt);return;}
  const auto& io=ImGui::GetIO();
  const bool popup=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup),busy=ImGui::IsAnyItemActive() || io.WantTextInput;
  Frame(app);
  if (!open_) return;
  own_.Update(app,*this);
  if (!ImGui::IsAnyItemActive()) Settle(app);
  if (!popup && !busy) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape,false)) {
      Close(app);
      ImGui::SetKeyOwner(ImGuiKey_Escape,ImGuiKeyOwner_Any,ImGuiInputFlags_LockThisFrame);
      return;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) Step(app,!io.KeyShift);
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) Step(app,false);
    if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Space,false)) playing=!playing;
  }
  Animate(app,dt);
}

void PeopleEditor::WindowMenuItems(App& app)
{
  if (ImGui::MenuItem(ICON_LC_USERS "  People",nullptr,open_)) Open(app,"");
}

void PeopleEditor::State(App& app,std::map<std::string,std::string>& all)
{
  (void)app;
  all["people"]=open_?file:"closed";
  if (!open_) return;
  all["people.tool"]=Active()?Active()->name:"";
  all["people.move"]=move;
  all["people.follow"]=std::to_string(FollowTime());
  all["people.name"]=person.name;
  all["people.count"]=std::to_string(people_.size());
  all["people.message"]=message_;
}

std::string PeopleEditor::Working(App& app)
{
  (void)app;
  const auto* tool=open_?Active():nullptr;
  return job_.valid() || !todo_.empty() || own_.Busy() || (tool && tool->busy && tool->busy())?"a person":"";
}

}  // namespace cave
