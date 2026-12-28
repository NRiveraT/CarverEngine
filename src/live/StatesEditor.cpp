#include "StatesEditor.h"

#include <engine/scene/Content.h>
#include <engine/scene/Scene.h>
#include <game/Person.h>
#include <live/EditorUi.h>
#include <live/Icons.h>

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <algorithm>
#include <cmath>
#include <set>

namespace cave {
namespace {
constexpr float kWide=150,kHigh=138;
ImVec2 Add(ImVec2 a,ImVec2 b) { return {a.x+b.x,a.y+b.y}; }
ImVec2 Sub(ImVec2 a,ImVec2 b) { return {a.x-b.x,a.y-b.y}; }
ImVec2 Mul(ImVec2 a,float s) { return {a.x*s,a.y*s}; }
float Length(ImVec2 a) { return std::sqrt(a.x*a.x+a.y*a.y); }
ImU32 Paint(ImVec4 c,float alpha=1) { c.w*=alpha;return ImGui::ColorConvertFloat4ToU32(c); }
// Where the way from the middle of a box to `to` leaves it.
ImVec2 Border(ImVec2 lo,ImVec2 hi,ImVec2 from,ImVec2 to)
{
  const auto d=Sub(to,from);
  float t=1e9f;
  if (d.x>0) t=std::min(t,(hi.x-from.x)/d.x);
  if (d.x<0) t=std::min(t,(lo.x-from.x)/d.x);
  if (d.y>0) t=std::min(t,(hi.y-from.y)/d.y);
  if (d.y<0) t=std::min(t,(lo.y-from.y)/d.y);
  return t>1?to:Add(from,Mul(d,std::max(t,0.f)));
}
float Distance(ImVec2 p,ImVec2 a,ImVec2 b)
{
  const auto d=Sub(b,a);
  const float l=d.x*d.x+d.y*d.y;
  const float t=l>0?std::clamp(((p.x-a.x)*d.x+(p.y-a.y)*d.y)/l,0.f,1.f):0;
  return Length(Sub(p,Add(a,Mul(d,t))));
}
struct Is { const char* id; const char* text; };
constexpr Is kNumberIs[]={{"above","is above"},{"atleast","is at least"},{"below","is below"},{"atmost","is at most"},{"equals","is exactly"}};
constexpr Is kSwitchIs[]={{"yes","is on"},{"no","is off"}};
const char* IsText(const std::string& id)
{
  for (const auto& i:kNumberIs) if (id==i.id) return i.text;
  for (const auto& i:kSwitchIs) if (id==i.id) return i.text;
  return id=="sent"?"is sent":"";
}
void Row(const char* name)
{
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(name);
  ImGui::SameLine(ImGui::GetContentRegionAvail().x*.4f);
  ImGui::SetNextItemWidth(-1);
}
} // namespace

StatesEditor& BoardEditor() { static StatesEditor editor;return editor; }

// --- which set, and saving --------------------------------------------------
void StatesEditor::Set(App&,const std::string& id,const AnimBoard& set)
{
  id_=id;
  set_=set;
  history_.Reset(SaveStates(set_));
  layer_=0;state_=arrow_=-1;
  linking_.clear();
  fit_=true;
  run_={};pose_={};motion_={};
  try_.clear();
  cards_.clear();
  message_.clear();
}
void StatesEditor::Open(App& app,const std::string& id,AnimBoard fresh)
{
  open_=focus_=true;
  if (!id.empty() && id==id_) return;
  if (!id.empty()) {Set(app,id,Boards().entries.at(id));return;}
  if (fresh.name.empty()) fresh.name="New states";
  if (fresh.lockedRoot.empty()) fresh.lockedRoot="auto";
  if (fresh.layers.empty()) fresh.layers.emplace_back();
  Set(app,NewContentId(),fresh);
  Boards().Save(id_,set_);
}
void StatesEditor::Use(App& app,const std::string& id,const ModelAsset* body)
{
  if (id!=id_ && Boards().entries.contains(id)) Set(app,id,Boards().entries.at(id));
  if (shown_!=body) {run_={};pose_={};motion_={};}
  shown_=body;
}
bool StatesEditor::Settle(App&)
{
  if (id_.empty() || ImGui::IsAnyItemActive() || !linking_.empty()) return false;
  if (!history_.Commit(SaveStates(set_))) return false;
  if (!own_.empty() && IsReady(id_)) {
    id_=own_;
    for (int n=2;Boards().entries.contains(id_);++n) id_=own_+"_"+std::to_string(n);
    set_.name=ownName_;
  }
  if (Boards().Save(id_,set_)) message_.clear();
  else message_="Cannot write "+(Boards().dir/(id_+".animboard")).string();
  return true;
}
void StatesEditor::Keys()
{
  if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows|ImGuiFocusedFlags_NoPopupHierarchy) || ImGui::GetIO().WantTextInput) return;
  if (ImGui::IsKeyPressed(ImGuiKey_Delete,false)) EraseSelected();
}
void StatesEditor::Undo(bool back)
{
  if (back?!history_.CanUndo():!history_.CanRedo()) return;
  set_=LoadStates(back?history_.Undo():history_.Redo());
  layer_=std::clamp(layer_,0,std::max(0,int(set_.layers.size())-1));
  state_=arrow_=-1;
  Boards().Save(id_,set_);
}

BodyLayer* StatesEditor::Layer()
{
  layer_=std::clamp(layer_,0,std::max(0,int(set_.layers.size())-1));
  return set_.layers.empty()?nullptr:&set_.layers[layer_];
}
const Skeleton* StatesEditor::Rig() const
{
  return shown_ && shown_->Geometry()?shown_->Geometry()->skin.get():nullptr;
}
const StateRun* StatesEditor::Live(App& app) const
{
  if (app.CurrentMode()!=Mode::Play) return nullptr;
  const auto look=[&](const ActorAsset& a)->const StateRun* {
    for (const auto& c:a.components) if (const auto* m=std::get_if<MeshPart>(&c)) if (m->pose.board==id_ && !m->run.layers.empty()) return &m->run;
    return nullptr;
  };
  if (const auto* run=look(app.PlayerRef().Attachments().asset)) return run;
  for (const auto& a:app.actorWorld.Actors()) if (a.alive) if (const auto* run=look(a.asset)) return run;
  return nullptr;
}

std::vector<std::string> StatesEditor::MoveNames() const
{
  std::set<std::string> all;
  if (const auto* rig=Rig()) for (const auto& c:rig->clips) all.insert(c.name);
  for (const auto& m:Moves()) all.insert(m.name);
  return {all.begin(),all.end()};
}
bool StatesEditor::MoveCombo(const char* label,std::string& move)
{
  bool changed=false;
  if (ImGui::BeginCombo(label,move.empty()?"Choose a move":move.c_str(),ImGuiComboFlags_HeightLarge)) {
    if (ImGui::IsWindowAppearing()) {search_.clear();ImGui::SetKeyboardFocusHere();}
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##Search moves","Search",&search_);
    for (const auto& name:MoveNames()) {
      if (!search_.empty() && name.find(search_)==std::string::npos) continue;
      const bool here=!Rig() || Rig()->OwnClip(name) || HasMove(name);
      if (!here) ImGui::PushStyleColor(ImGuiCol_Text,ui::kTextDim);
      if (ImGui::Selectable(name.c_str(),name==move)) {move=name;changed=true;}
      if (!here) {ImGui::PopStyleColor();ImGui::SetItemTooltip("Not made yet. The most similar move is shown.");}
    }
    ImGui::EndCombo();
  }
  return changed;
}
bool StatesEditor::ValueCombo(const char* label,std::string& value,int kinds,const char* none)
{
  bool changed=false;
  const auto offer=[&](const std::string& name,const std::string& kind,const char* help) {
    if (!(kinds & (kind=="number"?1:kind=="switch"?2:kind=="signal"?4:8))) return;
    if (ImGui::Selectable(name.c_str(),name==value)) {value=name;changed=true;}
    if (help) ImGui::SetItemTooltip("%s",help);
  };
  if (ImGui::BeginCombo(label,value.empty()?none?none:"Choose":value.c_str(),ImGuiComboFlags_HeightLarge)) {
    if (none && ImGui::Selectable(none,value.empty())) {value.clear();changed=true;}
    if (kinds&8) {
      offer("finished","own","The move of this state is over");
      offer("time","own","Seconds since this state began");
    }
    for (const auto& v:set_.values) offer(v.name,v.kind,nullptr);
    for (const auto& v:BodyValues()) offer(v.name,v.kind,v.help);
    ImGui::EndCombo();
  }
  return changed;
}
std::string StatesEditor::FreeName(const BodyLayer& layer,std::string wanted) const
{
  if (wanted.empty() || wanted=="any") wanted="state";
  auto name=wanted;
  for (int i=2;StateAt(layer,name)>=0;++i) name=wanted+" "+std::to_string(i);
  return name;
}
void StatesEditor::Select(int state,int arrow) { state_=state;arrow_=arrow; }
void StatesEditor::AddState(const std::string& move,const StateSet*)
{
  auto* layer=Layer();
  if (!layer) return;
  BodyState s;
  if (move=="walk by speed") {
    s=MakeReady("").layers[0].states[0];
  } else if (!move.empty()) {
    s.moves.push_back({move});
    if (const auto* rig=Rig()) if (const auto* clip=NearestMove(*rig,move)) {
      s.steps=rig->GaitOf(*clip).speed>.2f && layer_==0;
      if (const auto* info=FindMove(move)) s.loop=info->loop;
    }
  }
  s.name=FreeName(*layer,move=="walk by speed"?"move":move.empty()?"nothing":move);
  // The first free place of a grid.
  for (int i=0;;++i) {
    s.x=40.f+290*(i%3);
    s.y=40.f+200*(i/3);
    if (std::none_of(layer->states.begin(),layer->states.end(),[&](auto& o){return std::abs(o.x-s.x)<kWide+30 && std::abs(o.y-s.y)<kHigh+20;})) break;
  }
  layer->states.push_back(s);
  if (layer->states.size()==1) {layer->anyX=40;layer->anyY=-110;}
  Select(int(layer->states.size())-1,-1);
  fit_=true;
}
void StatesEditor::EraseSelected()
{
  auto* layer=Layer();
  if (!layer) return;
  if (state_>=0) EraseState(*layer,state_);
  else if (arrow_>=0 && arrow_<int(layer->arrows.size())) layer->arrows.erase(layer->arrows.begin()+arrow_);
  Select(-1,-1);
  cards_.clear();
}

// --- trying it ---------------------------------------------------------------
std::vector<std::string> StatesEditor::Used() const
{
  std::vector<std::string> out;
  const auto use=[&](const std::string& v) {
    if (!v.empty() && v!="finished" && v!="time" && std::find(out.begin(),out.end(),v)==out.end()) out.push_back(v);
  };
  for (const auto& l:set_.layers) {
    for (const auto& s:l.states) {use(s.by);use(s.byY);use(s.time);}
  }
  for (const auto& l:set_.layers) {
    for (const auto& a:l.arrows) for (const auto& c:a.when) use(c.value);
    use(l.weightBy);
  }
  for (const auto& v:set_.values) use(v.name);
  return out;
}
void StatesEditor::Step(App& app,float dt)
{
  const auto* rig=Rig();
  for (auto& [_,left]:flash_) left=std::max(0.f,left-dt);
  passedAt_+=dt;
  if (!rig) return;
  if (!playing_) dt=0;
  dt*=playSpeed_;
  float speed=0;
  const auto used=Used();
  for (const auto& name:used) {
    const auto v=ValueOf(set_,name);
    if (v.kind=="signal") continue;
    if (!try_.contains(name)) try_[name]=v.start;
    run_.Set(name,try_[name]);
  }
  const auto has=[&](const char* n){return std::find(used.begin(),used.end(),n)!=used.end();};
  if (has("speed")) speed=try_["speed"];
  if (has("forward") || has("side")) speed=std::max(speed,std::hypot(has("forward")?try_["forward"]:0.f,has("side")?try_["side"]:0.f));
  run_.Set("speed",speed);
  run_.Advance(*rig,&set_,pose_,{std::min(dt,.1f),1,1,speed});
  if (!run_.marks.empty()) {
    passed_.clear();
    for (const auto& m:run_.marks) if (m.name!="marker") passed_.push_back(m.name);
    passedAt_=0;
  }
  motion_.Begin({glm::mat4(1),{},std::min(dt,.1f)});
  (void)app;
}
bool StatesEditor::Pose(std::vector<glm::mat4>& palette)
{
  const auto* rig=Rig();
  return rig && !pose_.mix.empty() && rig->Pose(pose_,palette,0,nullptr,{},&motion_);
}
// How fast she goes and where to belong together: one follows the other, as it does in the game.
void StatesEditor::Together(const std::string& name)
{
  const auto used=Used();
  const auto has=[&](const char* n){return std::find(used.begin(),used.end(),n)!=used.end();};
  const bool ahead=has("forward"),aside=has("side");
  if (!ahead && !aside) return;
  const float x=aside?try_["side"]:0,y=ahead?try_["forward"]:0,now=std::hypot(x,y);
  if (name=="speed") {
    const float speed=try_["speed"],by=now>.01f?speed/now:0;
    if (aside) try_["side"]=now>.01f || ahead?x*by:speed;
    if (ahead) try_["forward"]=now>.01f?y*by:speed;
  } else if (name=="side" || name=="forward") try_["speed"]=now;
}

void StatesEditor::Values(App& app)
{
  const auto* live=Live(app);
  std::vector<std::string> signals;
  for (const auto& name:Used()) {
    const auto v=ValueOf(set_,name);
    if (v.kind=="signal") {signals.push_back(name);continue;}
    if (!try_.contains(name)) try_[name]=v.start;
    float now=live?live->Get(name):try_[name];
    ImGui::PushID(name.c_str());
    ImGui::BeginDisabled(live!=nullptr);
    if (v.kind=="switch") {
      bool on=now>.5f;
      Row(name.c_str());
      if (ImGui::Checkbox(("##"+name).c_str(),&on)) try_[name]=on;
    } else {
      Row(name.c_str());
      if (ImGui::SliderFloat(("##"+name).c_str(),&now,v.least,v.most,"%.2f")) {try_[name]=now;Together(name);}
    }
    ImGui::EndDisabled();
    ImGui::PopID();
  }
  if (live) {ImGui::TextDisabled("The game is running: these are its values.");return;}
  bool first=true;
  for (const auto& name:signals) {
    const bool lit=flash_[name]>0;
    if (lit) ImGui::PushStyleColor(ImGuiCol_Button,ui::kAccent);
    if (ui::ButtonInRow((std::string(ICON_LC_ZAP " ")+name).c_str(),first)) {run_.Send(name);flash_[name]=.35f;}
    ImGui::SetItemTooltip("Sends the signal %s once",name.c_str());
    if (lit) ImGui::PopStyleColor();
    first=false;
  }
}

// --- pictures ----------------------------------------------------------------
void StatesEditor::Figure(ImDrawList* dl,const std::vector<glm::mat4>& palette,ImVec2 min,ImVec2 max,float yaw,ImU32 color)
{
  const auto* rig=Rig();
  if (!rig || palette.size()!=rig->joints.size()) return;
  auto& b=bones_;
  std::vector<glm::vec3> at;
  for (size_t j=0;j<palette.size();++j) at.push_back(glm::vec3(palette[j]*glm::vec4(glm::vec3(glm::inverse(rig->joints[j].inverseBind)[3]),1)));
  if (b.rig!=rig) {
    b={rig,{},glm::vec3(1e9f),glm::vec3(-1e9f)};
    std::map<uint32_t,int> joint;
    for (size_t j=0;j<rig->joints.size();++j) joint[rig->joints[j].node]=int(j);
    for (size_t j=0;j<rig->joints.size();++j) {
      const auto rest=glm::vec3(glm::inverse(rig->joints[j].inverseBind)[3])*rig->scale;
      b.lo=glm::min(b.lo,rest);
      b.hi=glm::max(b.hi,rest);
      std::string n=rig->nodes[rig->joints[j].node].name;
      for (auto& c:n) c=char(std::tolower(static_cast<unsigned char>(c)));
      const auto has=[&](std::initializer_list<const char*> words){return std::any_of(words.begin(),words.end(),[&](auto* w){return n.find(w)!=std::string::npos;});};
      if (has({"thumb","index","middle","ring","pinky","twist","ik_","eye","jaw","hair","weapon"})) continue;
      int parent=rig->nodes[rig->joints[j].node].parent;
      while (parent>=0 && !joint.contains(uint32_t(parent))) parent=rig->nodes[parent].parent;
      if (parent<0 || rig->nodes[parent].parent<0) continue;
      const float wide=has({"spine","chest"})?.24f:has({"neck","head"})?.12f:has({"clavicle","shoulder"})?.14f:has({"thigh","hip"})?.2f:has({"calf","shin"})?.14f:has({"foot","ball","toe"})?.1f:.09f;
      b.limbs.push_back({joint[uint32_t(parent)],int(j),wide});
    }
  }
  const float tall=std::max(.1f,b.hi.y-b.lo.y)*1.22f;
  const float s=(max.y-min.y)/tall;
  const float c=std::cos(glm::radians(yaw)),n=std::sin(glm::radians(yaw));
  const auto to=[&](glm::vec3 p) {return ImVec2((min.x+max.x)*.5f+(p.x*c-p.z*n)*s,max.y-(p.y-b.lo.y+.05f*tall)*s);};
  const auto deep=[&](glm::vec3 p){return p.x*n+p.z*c;};
  auto limbs=b.limbs;
  std::sort(limbs.begin(),limbs.end(),[&](auto& x,auto& y){return deep(at[x.a]+at[x.b])<deep(at[y.a]+at[y.b]);});
  const auto base=ImGui::ColorConvertU32ToFloat4(color);
  int head=-1;
  for (const auto& l:limbs) {
    const float shade=glm::clamp(.78f+1.1f*.5f*deep(at[l.a]+at[l.b]),.5f,1.f);
    const auto paint=ImGui::ColorConvertFloat4ToU32({base.x*shade,base.y*shade,base.z*shade,base.w});
    const auto p=to(at[l.a]),q=to(at[l.b]);
    const float r=.5f*l.wide*s;
    dl->AddLine(p,q,paint,2*r);
    dl->AddCircleFilled(p,r,paint,12);
    dl->AddCircleFilled(q,r*.9f,paint,12);
  }
  for (size_t j=0;j<rig->joints.size();++j) {
    std::string name=rig->nodes[rig->joints[j].node].name;
    for (auto& ch:name) ch=char(std::tolower(static_cast<unsigned char>(ch)));
    if (name=="head" || name.ends_with(":head") || name.ends_with(" head")) {head=int(j);break;}
  }
  if (head>=0) dl->AddCircleFilled(to(at[head]+glm::vec3(0,.055f*tall,0)),.062f*tall*s,color,20);
}

void StatesEditor::DrawCard(int index,const BodyState& state,ImVec2 min,ImVec2 max,float zoom,bool active,float dt)
{
  auto* dl=ImGui::GetWindowDrawList();
  const bool chosen=state_==index;
  if (active) for (int i=3;i>0;--i) dl->AddRect(Sub(min,{2.f*i,2.f*i}),Add(max,{2.f*i,2.f*i}),Paint(ui::kGood,.16f*(4-i)),10*zoom,3.f);
  dl->AddRectFilled(min,max,Paint(ui::Rgb(0x23272d)),8*zoom);
  const float title=22*zoom;
  dl->AddRectFilled(min,{max.x,min.y+title},Paint(active?ui::Rgb(0x2f6b45):index==0?ui::Rgb(0x35506e):ui::Rgb(0x343a42)),8*zoom,ImDrawFlags_RoundCornersTop);
  auto* font=ImGui::GetFont();
  const float size=ImGui::GetFontSize()*zoom;
  dl->PushClipRect(min,max,true);
  dl->AddText(font,size,{min.x+8*zoom,min.y+3*zoom},Paint(ui::kText),state.name.c_str());
  const auto* rig=Rig();
  if (state.moves.empty()) {
    dl->AddText(font,size*.9f,{min.x+8*zoom,(min.y+max.y)*.5f},Paint(ui::kTextDim),"shows nothing");
  } else if (rig) {
    // Each picture plays its own state again and again. A mix goes through its values.
    auto& card=cards_[{layer_,index}];
    StateSet only;
    only.lockedRoot=set_.lockedRoot;
    auto& s=only.layers.emplace_back().states.emplace_back(state);
    s.marks.clear();
    float reach=0;
    for (const auto& m:s.moves) reach=std::max(reach,std::hypot(m.x,m.y));
    card.clock+=dt;
    const float wave=.5f-.5f*std::cos(card.clock*.9f);
    float speed=1.4f;
    if (!s.byY.empty()) {
      card.run.Set(s.by,reach*.6f*std::sin(card.clock*.8f));
      card.run.Set(s.byY,reach*.6f*std::cos(card.clock*.8f));
      speed=reach*.6f;
    } else if (!s.by.empty()) card.run.Set(s.by,speed=reach*wave);
    if (!s.time.empty()) card.run.Set(s.time,wave);
    if (!s.loop && s.time.empty()) if (const auto* clip=NearestMove(*rig,s.moves[0].clip))
      if (card.run.layers.size() && card.run.layers[0].seconds>clip->duration+.6f) card.run.restart=true;
    card.run.Advance(*rig,&only,card.pose,{dt,1,1,speed});
    if (rig->Pose(card.pose,card.palette)) Figure(dl,card.palette,{min.x,min.y+title+2*zoom},{max.x,max.y-17*zoom},turn_,Paint(active?ui::Rgb(0xb9f0c8):ui::Rgb(0xb8c4d2)));
    std::string below=state.moves[0].clip;
    if (state.moves.size()>1) below="by "+state.by+(state.byY.empty()?"":" and "+state.byY);
    else if (!state.time.empty()) below+=", set by "+state.time;
    bool exact=true;
    for (const auto& m:state.moves) {bool e;NearestMove(*rig,m.clip,&e);exact&=e;}
    dl->AddText(font,size*.82f,{min.x+8*zoom,max.y-17*zoom},Paint(exact?ui::kTextDim:ui::kWarning),below.c_str());
  }
  dl->PopClipRect();
  dl->AddRect(min,max,Paint(active?ui::kGood:chosen?ui::kAccent:ui::kLine),8*zoom,chosen || active?2.5f:1.f);
}

void StatesEditor::Canvas(App& app,ImVec2 size)
{
  auto* layer=Layer();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
  ImGui::BeginChild("States canvas",size,ImGuiChildFlags_None,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  const auto min=ImGui::GetWindowPos(),area=ImGui::GetWindowSize();
  const auto max=Add(min,area);
  auto* dl=ImGui::GetWindowDrawList();
  const auto& io=ImGui::GetIO();
  dl->AddRectFilled(min,max,Paint(ui::Rgb(0x15171b)));
  if (!layer) {ImGui::EndChild();return;}
  if (fit_ && area.x>50 && area.y>50) {
    ImVec2 lo(layer->anyX,layer->anyY),hi=Add(lo,{110,40});
    for (const auto& s:layer->states) {
      lo={std::min(lo.x,s.x),std::min(lo.y,s.y)};
      hi={std::max(hi.x,s.x+kWide),std::max(hi.y,s.y+kHigh)};
    }
    zoom_=std::clamp(std::min((area.x-50)/(hi.x-lo.x),(area.y-50)/(hi.y-lo.y)),.35f,1.15f);
    pan_={(area.x-(hi.x+lo.x)*zoom_)*.5f,(area.y-(hi.y+lo.y)*zoom_)*.5f};
    fit_=false;
  }
  const auto to=[&](float x,float y){return ImVec2(min.x+pan_.x+x*zoom_,min.y+pan_.y+y*zoom_);};
  const auto mouse=io.MousePos;
  if (zoom_>.5f) for (float x=std::fmod(pan_.x,40*zoom_);x<area.x;x+=40*zoom_) for (float y=std::fmod(pan_.y,40*zoom_);y<area.y;y+=40*zoom_)
    dl->AddRectFilled({min.x+x,min.y+y},{min.x+x+1.5f,min.y+y+1.5f},Paint(ui::Rgb(0x2a2e35)));
  struct Box { ImVec2 lo,hi; };
  const auto boxOf=[&](const std::string& name) {
    if (name=="any") {const auto p=to(layer->anyX,layer->anyY);return Box{p,Add(p,{110*zoom_,36*zoom_})};}
    const int i=StateAt(*layer,name);
    if (i<0) return Box{};
    const auto p=to(layer->states[i].x,layer->states[i].y);
    return Box{p,Add(p,{kWide*zoom_,kHigh*zoom_})};
  };
  const auto* live=Live(app);
  const auto& run=live?*live:run_;
  const StateRun::Layer* now=layer_<int(run.layers.size())?&run.layers[layer_]:nullptr;
  // --- arrows
  struct Drawn { ImVec2 a,b; };
  std::vector<Drawn> lines;
  int over=-1;
  std::map<std::pair<std::string,std::string>,int> pairs;
  for (int i=0;i<int(layer->arrows.size());++i) {
    const auto& a=layer->arrows[i];
    const auto f=boxOf(a.from),t=boxOf(a.to);
    if (t.hi.x<=t.lo.x || f.hi.x<=f.lo.x) {lines.push_back({});continue;}
    ImVec2 p=Mul(Add(f.lo,f.hi),.5f),q=Mul(Add(t.lo,t.hi),.5f);
    const auto d=Sub(q,p);
    const float l=std::max(Length(d),1.f);
    const int n=pairs[{a.from,a.to}]++;
    const float aside=(11+16*n)*zoom_;
    const ImVec2 off{-d.y/l*aside,d.x/l*aside};
    p=Add(p,off);q=Add(q,off);
    const Drawn line{Border(f.lo,f.hi,p,q),Border(t.lo,t.hi,q,p)};
    lines.push_back(line);
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && Distance(mouse,line.a,line.b)<6) over=i;
  }
  for (int i=0;i<int(lines.size());++i) {
    const auto& [p,q]=lines[i];
    const auto d=Sub(q,p);
    const float l=Length(d);
    if (l<2) continue;
    const bool chosen=arrow_==i,near=state_>=0 && (layer->arrows[i].from==layer->states[state_].name || layer->arrows[i].to==layer->states[state_].name);
    const float taken=now && now->arrow==i && now->since<1.2f?1-now->since/1.2f:0;
    ImVec4 c=chosen?ui::kAccent:over==i?ui::kText:near?ui::Rgb(0xb9c3cf):ui::Rgb(0x69727d);
    if (taken>0) c=ImLerp(c,ui::kGood,taken);
    const float wide=(chosen || over==i?2.6f:1.7f)+3*taken;
    const ImVec2 u{d.x/l,d.y/l},n{-u.y,u.x};
    const float head=9*std::max(zoom_,.6f)+2*taken;
    dl->AddLine(p,Sub(q,Mul(u,head*.8f)),Paint(c),wide);
    dl->AddTriangleFilled(q,Add(Sub(q,Mul(u,head)),Mul(n,head*.5f)),Sub(Sub(q,Mul(u,head)),Mul(n,head*.5f)),Paint(c));
  }
  // --- cards. The dots come first so that they win over the card below them.
  bool onCard=false;
  const float dot=7*std::max(zoom_,.7f);
  const auto linkFrom=[&](const std::string& name) {
    const auto b=boxOf(name);
    const ImVec2 p{b.hi.x,(b.lo.y+b.hi.y)*.5f};
    ImGui::SetCursorScreenPos(Sub(p,{dot+3,dot+3}));
    ImGui::InvisibleButton(("arrow from "+name).c_str(),{2*dot+6,2*dot+6});
    if (ImGui::IsItemHovered()) {ImGui::SetTooltip("Drag to another state: an arrow");onCard=true;}
    if (ImGui::IsItemActivated()) linking_=name;
  };
  linkFrom("any");
  for (const auto& s:layer->states) linkFrom(s.name);
  std::string target;
  for (int i=-1;i<int(layer->states.size());++i) {
    const std::string name=i<0?"any":layer->states[i].name;
    const auto b=boxOf(name);
    float& x=i<0?layer->anyX:layer->states[i].x;
    float& y=i<0?layer->anyY:layer->states[i].y;
    ImGui::SetCursorScreenPos(b.lo);
    ImGui::InvisibleButton((name+"##card").c_str(),Sub(b.hi,b.lo));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) onCard=true;
    if (ImGui::IsMouseHoveringRect(b.lo,b.hi) && i>=0) target=name;
    if (ImGui::IsItemActivated() && i>=0) Select(i,-1);
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0,3)) {x+=io.MouseDelta.x/zoom_;y+=io.MouseDelta.y/zoom_;}
  }
  {
    const auto b=boxOf("any");
    dl->AddRectFilled(b.lo,b.hi,Paint(ui::Rgb(0x4a3f63)),18*zoom_);
    dl->AddText(ImGui::GetFont(),ImGui::GetFontSize()*zoom_,Add(b.lo,{14*zoom_,9*zoom_}),Paint(ui::kText),"any state");
  }
  const float dt=std::min(io.DeltaTime,.1f);
  for (int i=0;i<int(layer->states.size());++i) {
    const auto b=boxOf(layer->states[i].name);
    if (b.hi.x<min.x || b.hi.y<min.y || b.lo.x>max.x || b.lo.y>max.y) continue;
    DrawCard(i,layer->states[i],b.lo,b.hi,zoom_,now && now->state==i && !now->hand.on,dt);
  }
  const auto drawDot=[&](const std::string& name) {
    const auto b=boxOf(name);
    const ImVec2 p{b.hi.x,(b.lo.y+b.hi.y)*.5f};
    const bool hot=Length(Sub(mouse,p))<dot+3 || linking_==name;
    dl->AddCircleFilled(p,hot?dot+1:dot*.75f,Paint(hot?ui::kAccent:ui::Rgb(0x7d8894)));
    dl->AddCircle(p,hot?dot+1:dot*.75f,Paint(ui::Rgb(0x15171b)),0,1.5f);
  };
  drawDot("any");
  for (const auto& s:layer->states) drawDot(s.name);
  if (!linking_.empty()) {
    const auto b=boxOf(linking_);
    const ImVec2 p{b.hi.x,(b.lo.y+b.hi.y)*.5f};
    dl->AddLine(p,mouse,Paint(ui::kAccent),2.5f);
    dl->AddCircleFilled(mouse,4,Paint(ui::kAccent));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape,false)) linking_.clear();
    else if (!ImGui::IsMouseDown(0)) {
      const int to2=StateAt(*layer,target);
      if (to2>=0 && target!=linking_) {
        StateArrow a{linking_,target};
        // What such an arrow most often waits for: the end of a move that plays once.
        const int from=StateAt(*layer,linking_);
        if (from>=0 && !layer->states[from].loop) a.when={{"finished","atmost",.1f}};
        else a.when={{"speed","above",1}};
        layer->arrows.push_back(a);
        Select(-1,int(layer->arrows.size())-1);
      }
      linking_.clear();
    }
  }
  // --- the sentence of the arrow under the mouse, of the selected one and of those around the selected state
  for (int i=0;i<int(lines.size()) && i<int(layer->arrows.size());++i) {
    const auto& a=layer->arrows[i];
    const bool near=state_>=0 && state_<int(layer->states.size()) && a.from==layer->states[state_].name;
    const bool taken=now && now->arrow==i && now->since<1.2f;
    if (!(over==i || arrow_==i || near || taken) || Length(Sub(lines[i].b,lines[i].a))<2) continue;
    const auto text=Sentence(set_,a);
    const float s=ImGui::GetFontSize()*.92f;
    const auto wide=ImGui::GetFont()->CalcTextSizeA(s,1e6f,0,text.c_str());
    const auto p=Sub(Mul(Add(lines[i].a,lines[i].b),.5f),Mul(wide,.5f));
    dl->AddRectFilled(Sub(p,{6,3}),Add(Add(p,wide),{6,3}),Paint(ui::Rgb(0x101215),.94f),5);
    dl->AddRect(Sub(p,{6,3}),Add(Add(p,wide),{6,3}),Paint(taken?ui::kGood:arrow_==i?ui::kAccent:ui::kLine),5);
    dl->AddText(ImGui::GetFont(),s,p,Paint(ui::kText),text.c_str());
  }
  // --- empty ground: choose arrows, move and zoom the canvas
  ImGui::SetCursorScreenPos(min);
  ImGui::InvisibleButton("##ground",area,ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight|ImGuiButtonFlags_MouseButtonMiddle);
  const bool hovered=ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  if (ImGui::IsItemClicked(0) && !onCard) Select(-1,over);
  if (ImGui::IsItemActive() && linking_.empty() && (ImGui::IsMouseDragging(0,3) || ImGui::IsMouseDragging(1,3) || ImGui::IsMouseDragging(2,3))) pan_=Add(pan_,io.MouseDelta);
  if (hovered && io.MouseWheel!=0) {
    const float z=std::clamp(zoom_*std::pow(1.13f,io.MouseWheel),.3f,2.f);
    const auto local=Sub(mouse,min);
    pan_=Sub(local,Mul(Sub(local,pan_),z/zoom_));
    zoom_=z;
  }
  if (ImGui::BeginPopupContextItem("##canvas menu",ImGuiPopupFlags_MouseButtonRight)) {
    if (ImGui::MenuItem("New state")) AddState("idle");
    if (ImGui::MenuItem("Show everything")) fit_=true;
    if ((state_>=0 || arrow_>=0) && ImGui::MenuItem("Delete","Del")) EraseSelected();
    ImGui::EndPopup();
  }
  if (layer->states.empty()) {
    ImGui::SetCursorScreenPos(Add(min,{area.x*.5f-170,area.y*.5f+50}));
    ImGui::BeginGroup();
    ImGui::TextUnformatted("Nothing here yet. Choose a move with + State,");
    ImGui::TextUnformatted("or start from a ready set above.");
    ImGui::EndGroup();
  }
  ImGui::EndChild();
}

// --- the bar above -------------------------------------------------------------
void StatesEditor::Bar(App& app)
{
  const auto* live=Live(app);
  auto* layer=Layer();
  for (int i=0;i<int(set_.layers.size());++i) {
    if (i) ImGui::SameLine(0,3);
    ImGui::PushID(i);
    if (ui::BarButton({.name=set_.layers[i].name.c_str(),.text=set_.layers[i].name.c_str(),.tip=i?"A layer that lies over the body":"What the whole body does",.active=layer_==i})) {
      layer_=i;Select(-1,-1);fit_=true;
    }
    // A line below the layers that show a move right now.
    const auto* run=live?live:&run_;
    if (i && i<int(run->layers.size())) {
      const auto& l=run->layers[i];
      if (l.state<int(set_.layers[i].states.size()) && !set_.layers[i].states[l.state].moves.empty()) {
        const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRectFilled({a.x+6,b.y-3},{b.x-6,b.y-1},IM_COL32(110,230,130,255),1);
      }
    }
    ImGui::PopID();
  }
  ImGui::SameLine(0,3);
  if (ui::BarButton({.name="Add layer",.icon=ICON_LC_PLUS,.text="Layer",.tip="Moves for a part of the body, over what the body does"})) ImGui::OpenPopup("New layer");
  if (ImGui::BeginPopup("New layer")) {
    const auto add=[&](const char* name,const char* mask,bool top) {
      BodyLayer l;
      l.name=name;
      for (int n=2;std::any_of(set_.layers.begin(),set_.layers.end(),[&](auto& o){return o.name==l.name;});++n) l.name=std::string(name)+" "+std::to_string(n);
      l.mask=mask;
      l.add=top;
      BodyState nothing;
      nothing.name="nothing";
      nothing.x=40;nothing.y=40;
      l.anyX=40;l.anyY=-110;
      if (!top) l.states.push_back(nothing);
      set_.layers.push_back(l);
      layer_=int(set_.layers.size())-1;
      Select(-1,-1);
      fit_=true;
    };
    if (ImGui::Selectable("Upper body")) add("Upper body","upper body",false);
    if (ImGui::Selectable("Right arm")) add("Right arm","right arm",false);
    if (ImGui::Selectable("Left arm")) add("Left arm","left arm",false);
    if (ImGui::Selectable("Head")) add("Head","head",false);
    if (ImGui::Selectable("On top of everything")) add("On top","whole body",true);
    ImGui::SetItemTooltip("Adds how the move goes to what the body does: breathing, shivering");
    ImGui::EndPopup();
  }
  ImGui::SameLine(0,14);
  if (ui::BarButton({.name="State",.icon=ICON_LC_PLUS,.text="State",.tip="A new card with a move"})) {search_.clear();ImGui::OpenPopup("New state");}
  ImGui::SetNextWindowSizeConstraints({230,0},{320,420});
  if (ImGui::BeginPopup("New state")) {
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##Search moves","Search",&search_);
    std::string picked;
    bool pick=false;
    if (search_.empty() && layer_==0 && ImGui::Selectable("walk by speed")) {picked="walk by speed";pick=true;}
    if (search_.empty() && layer_>0 && ImGui::Selectable("nothing")) pick=true;
    for (const auto& name:MoveNames()) if (search_.empty() || name.find(search_)!=std::string::npos) {
      const bool here=!Rig() || Rig()->OwnClip(name) || HasMove(name);
      if (!here) ImGui::PushStyleColor(ImGuiCol_Text,ui::kTextDim);
      if (ImGui::Selectable(name.c_str())) {picked=name;pick=true;}
      if (!here) ImGui::PopStyleColor();
    }
    if (pick) AddState(picked);
    ImGui::EndPopup();
  }
  ImGui::SameLine(0,3);
  if (ui::BarButton({.name="Ready sets",.icon=ICON_LC_LAYOUT_TEMPLATE,.text="Ready sets",.tip="Start again from a set that works"})) ImGui::OpenPopup("Ready sets");
  if (ImGui::BeginPopup("Ready sets")) {
    for (const auto& r:ReadySets()) {
      if (ImGui::Selectable(r.label)) {
        const auto name=set_.name;
        const bool own=std::none_of(ReadySets().begin(),ReadySets().end(),[&](auto& o){return id_==o.file;});
        auto next=MakeReady(r.file);
        if (own) next.name=name;
        next.modelId=set_.modelId;next.modelName=set_.modelName;
        set_=next;
        layer_=0;Select(-1,-1);fit_=true;
        run_={};pose_={};cards_.clear();
      }
      ImGui::SetItemTooltip("%s",r.help);
    }
    ImGui::EndPopup();
  }
  ImGui::SameLine(0,14);
  if (ui::BarButton({.name="Undo states",.icon=ICON_LC_UNDO_2,.tip="Undo (Ctrl+Z)",.dim=!history_.CanUndo()})) Undo(true);
  ImGui::SameLine(0,3);
  if (ui::BarButton({.name="Redo states",.icon=ICON_LC_REDO_2,.tip="Redo (Ctrl+Y)",.dim=!history_.CanRedo()})) Undo(false);
  ImGui::SameLine(0,3);
  if (ui::BarButton({.name="Show all",.icon=ICON_LC_MAXIMIZE,.tip="Show everything"})) fit_=true;
  const auto problems=Problems(set_,Rig());
  if (!problems.empty() || !message_.empty()) {
    ImGui::SameLine(0,12);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ui::kWarning,ICON_LC_TRIANGLE_ALERT " %s",message_.empty()?problems.size()==1?problems[0].c_str():(std::to_string(problems.size())+" notes").c_str():message_.c_str());
    if (message_.empty() && ImGui::IsItemHovered()) {
      ImGui::BeginTooltip();
      for (const auto& p:problems) ImGui::TextUnformatted(p.c_str());
      ImGui::EndTooltip();
    }
  }
  (void)layer;
}

// --- the side ------------------------------------------------------------------
void StatesEditor::MixMap(BodyState& s)
{
  const auto* rig=Rig();
  const bool two=!s.byY.empty();
  auto* dl=ImGui::GetWindowDrawList();
  const auto x=ValueOf(set_,s.by),y=two?ValueOf(set_,s.byY):StateValue{};
  const float wide=ImGui::GetContentRegionAvail().x,high=two?std::min(wide,230.f):64.f;
  const auto lo=ImGui::GetCursorScreenPos();
  // Room for all moves and for the value itself.
  float reach=.5f;
  std::vector<ImVec2> at;
  for (const auto& m:s.moves) {
    ImVec2 p(m.x,two?m.y:0);
    if (s.own && rig) if (const auto* clip=NearestMove(*rig,m.clip)) {
      const float far=Length(p),own=rig->GaitOf(*clip).speed;
      if (far>1e-4f && own>.2f) p=Mul(p,own/far);
    }
    at.push_back(p);
    reach=std::max({reach,std::abs(p.x),std::abs(p.y)});
  }
  reach*=1.2f;
  const float x0=two?-reach:std::min(0.f,x.least),x1=reach;
  const auto to=[&](ImVec2 p){return ImVec2(lo.x+(p.x-x0)/(x1-x0)*wide,two?lo.y+(.5f-.5f*p.y/reach)*high:lo.y+30);};
  const auto back=[&](ImVec2 p){return ImVec2(x0+(p.x-lo.x)/wide*(x1-x0),two?reach*(1-2*(p.y-lo.y)/high):0.f);};
  dl->AddRectFilled(lo,Add(lo,{wide,high}),Paint(ui::Rgb(0x15171b)),6);
  if (two) {
    dl->AddLine({to({0,0}).x,lo.y},{to({0,0}).x,lo.y+high},Paint(ui::kLine));
    dl->AddLine({lo.x,to({0,0}).y},{lo.x+wide,to({0,0}).y},Paint(ui::kLine));
    dl->AddText({lo.x+wide-ImGui::CalcTextSize(s.by.c_str()).x-6,to({0,0}).y+2},Paint(ui::kTextDim),s.by.c_str());
    dl->AddText({to({0,0}).x+5,lo.y+3},Paint(ui::kTextDim),s.byY.c_str());
  } else dl->AddLine({lo.x,lo.y+30},{lo.x+wide,lo.y+30},Paint(ui::Rgb(0x59616c)),2);
  for (size_t i=0;i<s.moves.size();++i) {
    const auto p=to(at[i]);
    ImGui::SetCursorScreenPos(Sub(p,{9,9}));
    ImGui::PushID(int(i));
    ImGui::InvisibleButton((s.moves[i].clip+"##point").c_str(),{18,18});
    ImGui::PopID();
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0,2)) {
      // From here on the place is set by hand.
      if (s.own) {s.own=false;for (size_t k=0;k<at.size();++k) {s.moves[k].x=at[k].x;s.moves[k].y=at[k].y;}}
      const auto q=back(ImGui::GetIO().MousePos);
      s.moves[i].x=std::round(q.x*20)/20;
      s.moves[i].y=std::round(q.y*20)/20;
    }
    const bool hot=ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (hot) ImGui::SetTooltip("%s  %.2f%s\nDrag to move it",s.moves[i].clip.c_str(),at[i].x,two?(", "+std::to_string(at[i].y).substr(0,5)).c_str():"");
    dl->AddCircleFilled(p,hot?7.f:5.5f,Paint(hot?ui::kText:ui::kAccent));
    const auto size=ImGui::CalcTextSize(s.moves[i].clip.c_str());
    dl->AddText({std::clamp(p.x-size.x*.5f,lo.x+2,lo.x+wide-size.x-2),two?p.y+7:p.y+8+(i%2)*0.f},Paint(ui::kText),s.moves[i].clip.c_str());
  }
  // The value now: drag it to try the mix.
  if (!try_.contains(s.by)) try_[s.by]=x.start;
  if (two && !try_.contains(s.byY)) try_[s.byY]=y.start;
  const auto p=to({std::clamp(try_[s.by],x0,x1),two?std::clamp(try_[s.byY],-reach,reach):0});
  ImGui::SetCursorScreenPos(lo);
  ImGui::InvisibleButton("Try the mix",{wide,high});
  if (ImGui::IsItemActive()) {
    const auto q=back(ImGui::GetIO().MousePos);
    try_[s.by]=std::clamp(q.x,x0,x1);
    if (two) try_[s.byY]=std::clamp(q.y,-reach,reach);
    Together(s.by);
    if (two) Together(s.byY);
  }
  dl->AddCircle(p,9,Paint(ui::kGood),0,2.5f);
  dl->AddLine({p.x-13,p.y},{p.x+13,p.y},Paint(ui::kGood),1);
  dl->AddLine({p.x,p.y-13},{p.x,p.y+13},Paint(ui::kGood),1);
}

void StatesEditor::MarkStrip(BodyState& s)
{
  ImGui::SeparatorText("Marks");
  auto* dl=ImGui::GetWindowDrawList();
  const float wide=ImGui::GetContentRegionAvail().x,high=30;
  const auto lo=ImGui::GetCursorScreenPos();
  dl->AddRectFilled(lo,Add(lo,{wide,high}),Paint(ui::Rgb(0x15171b)),5);
  const auto* rig=Rig();
  if (rig && s.moves.size()) if (const auto* clip=NearestMove(*rig,s.moves.back().clip)) {
    // Where the feet stand: the two dark rows.
    const auto& down=rig->GaitOf(*clip).down;
    for (size_t i=0;i<down.size();++i) for (int f=0;f<2;++f) if (down[i]>>f&1) {
      const float a=lo.x+wide*i/down.size(),b=lo.x+wide*(i+1)/down.size()+.5f;
      dl->AddRectFilled({a,lo.y+high-9+4*f},{b,lo.y+high-6+4*f},Paint(ui::Rgb(0x4f6f8f)));
    }
  }
  int erase=-1;
  for (int i=0;i<int(s.marks.size());++i) {
    auto& m=s.marks[i];
    const float x=lo.x+wide*m.at;
    ImGui::SetCursorScreenPos({x-6,lo.y});
    ImGui::PushID(i);
    ImGui::InvisibleButton((m.name+"##mark").c_str(),{12,high});
    if (ImGui::IsItemActive()) m.at=std::clamp(m.at+ImGui::GetIO().MouseDelta.x/wide,0.f,.999f);
    ImGui::PopID();
    dl->AddLine({x,lo.y+2},{x,lo.y+high-2},Paint(ui::kWarning),2);
    dl->AddCircleFilled({x,lo.y+6},4,Paint(ui::kWarning));
    dl->AddText({x+5,lo.y},Paint(ui::kText),m.name.c_str());
  }
  if (const auto* l=layer_<int(run_.layers.size())?&run_.layers[layer_]:nullptr;l && l->state==state_ && !l->plays.empty() && rig)
    if (const auto* clip=rig->FindClip(l->plays[0].clip);clip && clip->duration>0) {
      const float t=s.loop?std::fmod(l->plays[0].time/clip->duration,1.f):std::min(1.f,l->plays[0].time/clip->duration);
      dl->AddLine({lo.x+wide*t,lo.y},{lo.x+wide*t,lo.y+high},Paint(ui::kGood),2);
    }
  ImGui::SetCursorScreenPos(Add(lo,{0,high+4}));
  for (int i=0;i<int(s.marks.size());++i) {
    ImGui::PushID(100+i);
    ImGui::SetNextItemWidth(wide*.45f);
    ImGui::InputText("##mark name",&s.marks[i].name);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(wide*.35f);
    ImGui::SliderFloat("##mark at",&s.marks[i].at,0,.999f,"at %.2f");
    ImGui::SameLine();
    if (ImGui::SmallButton(ICON_LC_X "##erase mark")) erase=i;
    ImGui::PopID();
  }
  if (erase>=0) s.marks.erase(s.marks.begin()+erase);
  if (s.moves.size()==1) if (const auto* info=FindMove(s.moves[0].clip)) for (const auto& m:info->marks) if (m.name!="step")
    ImGui::TextDisabled("%s at %.2f comes with the move",m.name.c_str(),m.at);
  if (ImGui::Button(ICON_LC_PLUS " Mark")) s.marks.push_back({"hit",.5f});
  ImGui::SetItemTooltip("A moment that boards and code hear about, such as hit. Steps are found by the feet themselves.");
}

void StatesEditor::StateDetails(App& app,BodyLayer& layer)
{
  (void)app;
  auto& s=layer.states[state_];
  ImGui::PushID(state_);
  auto name=s.name;
  Row("Name");
  if (ImGui::InputText("##State name",&name,ImGuiInputTextFlags_AutoSelectAll) && name!="any" && StateAt(layer,name)<0) RenameState(layer,state_,name);
  int erase=-1;
  for (int i=0;i<int(s.moves.size());++i) {
    ImGui::PushID(i);
    Row(i?"":s.moves.size()>1?"Moves":"Move");
    if (s.moves.size()>1 || layer_>0) ImGui::SetNextItemWidth(-ImGui::GetFrameHeight()-4);
    MoveCombo("##Move",s.moves[i].clip);
    if (s.moves.size()>1 || layer_>0) {
      ImGui::SameLine(0,4);
      if (ImGui::Button(ICON_LC_X "##erase move")) erase=i;
    }
    ImGui::PopID();
  }
  if (erase>=0) s.moves.erase(s.moves.begin()+erase);
  if (s.moves.size()<2) {s.byY.clear();if (s.moves.empty()) s.by.clear();}
  if (ImGui::Button(ICON_LC_PLUS " Move to mix")) {
    if (s.by.empty()) s.by="speed";
    const float far=s.moves.empty()?0:std::max(0.f,s.moves.back().x)+1.5f;
    s.moves.push_back({s.moves.empty()?"idle":s.moves.size()==1?"walk":"run",far});
  }
  ImGui::SetItemTooltip("Several moves in one state, mixed by a value: standing, walking and running by speed");
  if (s.moves.size()>1) {
    ImGui::SeparatorText("Mix");
    Row("Mixed by");
    ValueCombo("##Mixed by",s.by,1,nullptr);
    Row("and by");
    ValueCombo("##and by",s.byY,1,"nothing else");
    MixMap(s);
    ImGui::Checkbox("Each move at its own speed",&s.own);
    ImGui::SetItemTooltip("Puts every move to the speed at which its feet do not slide on this body");
  }
  if (!s.moves.empty()) {
    ImGui::SeparatorText("How it plays");
    ImGui::Checkbox("Again and again",&s.loop);
    ImGui::SameLine();
    ImGui::Checkbox("Feet follow the ground",&s.steps);
    ImGui::SetItemTooltip("For walks: how fast the body goes decides how fast it plays, so that no foot slides");
    Row("Speed");
    ImGui::SliderFloat("##State speed",&s.speed,.1f,3,"%.2f x");
    Row("Moment set by");
    ValueCombo("##Moment set by",s.time,3,"nothing, it runs");
    ImGui::SetItemTooltip("This value, 0 to 1, moves through the move: doors, levers");
    MarkStrip(s);
  }
  ImGui::SeparatorText("Arrows from here");
  for (int i=0;i<int(layer.arrows.size());++i) if (layer.arrows[i].from==s.name) {
    ImGui::PushID(1000+i);
    const auto text=std::string(ICON_LC_ARROW_RIGHT " ")+layer.arrows[i].to+", "+Sentence(set_,layer.arrows[i]);
    if (ImGui::Selectable(text.c_str())) {Select(-1,i);ImGui::PopID();break;}
    ImGui::SetItemTooltip("%s",text.c_str());
    ImGui::PopID();
  }
  ImGui::TextDisabled("Drag the dot of a card to another one.");
  ImGui::Spacing();
  if (state_>0 && ImGui::Button("Start here")) {std::rotate(layer.states.begin(),layer.states.begin()+state_,layer.states.begin()+state_+1);state_=0;cards_.clear();}
  if (state_>0) {ImGui::SetItemTooltip("Everybody begins in this state");ImGui::SameLine();}
  if (ImGui::Button(ICON_LC_TRASH_2 " Delete state")) EraseSelected();
  ImGui::PopID();
}

void StatesEditor::ArrowDetails(App& app,BodyLayer& layer)
{
  (void)app;
  auto& a=layer.arrows[arrow_];
  ImGui::PushID(arrow_);
  ImGui::TextColored(ui::kText,"%s  " ICON_LC_ARROW_RIGHT "  %s",a.from=="any"?"any state":a.from.c_str(),a.to.c_str());
  ImGui::PushStyleColor(ImGuiCol_Text,ui::kTextDim);
  ImGui::TextWrapped("%s",Sentence(set_,a).c_str());
  ImGui::PopStyleColor();
  ImGui::SeparatorText("When");
  int erase=-1;
  const float wide=ImGui::GetContentRegionAvail().x;
  for (int i=0;i<int(a.when.size());++i) {
    auto& c=a.when[i];
    ImGui::PushID(i);
    if (i) {
      if (ImGui::SmallButton(a.any?"or":"and")) a.any=!a.any;
      ImGui::SetItemTooltip("Click: %s",a.any?"all of them have to be true":"one of them is enough");
    }
    ImGui::SetNextItemWidth(wide*.36f);
    if (ValueCombo("##Value",c.value,15,nullptr)) {
      const auto kind=ValueOf(set_,c.value).kind;
      const bool number=c.value=="time" || c.value=="finished" || kind=="number";
      if (c.value=="finished") {c.is="atmost";c.number=.1f;}
      else if (number && std::none_of(std::begin(kNumberIs),std::end(kNumberIs),[&](auto& k){return c.is==k.id;})) {c.is="above";c.number=1;}
      else if (kind=="switch") c.is="yes";
      else if (kind=="signal") c.is="sent";
    }
    ImGui::SameLine(0,4);
    if (c.value=="finished") {
      ImGui::SetNextItemWidth(wide*.5f);
      ImGui::DragFloat("##before",&c.number,.01f,0,10,"%.2f s before the end");
    } else if (c.is=="sent") {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted("is sent");
    } else {
      const bool number=c.is!="yes" && c.is!="no";
      ImGui::SetNextItemWidth(wide*(number?.3f:.5f));
      if (ImGui::BeginCombo("##Is",IsText(c.is))) {
        if (number) {for (const auto& k:kNumberIs) if (ImGui::Selectable(k.text,c.is==k.id)) c.is=k.id;}
        else for (const auto& k:kSwitchIs) if (ImGui::Selectable(k.text,c.is==k.id)) c.is=k.id;
        ImGui::EndCombo();
      }
      if (number) {
        ImGui::SameLine(0,4);
        ImGui::SetNextItemWidth(wide*.2f);
        ImGui::DragFloat("##Number",&c.number,.02f,0,0,"%.2f");
      }
    }
    ImGui::SameLine(0,4);
    if (ImGui::SmallButton(ICON_LC_X "##erase condition")) erase=i;
    ImGui::PopID();
  }
  if (erase>=0) a.when.erase(a.when.begin()+erase);
  if (a.when.empty()) ImGui::TextDisabled("At once.");
  if (ImGui::Button(ICON_LC_PLUS " Condition")) a.when.push_back({});
  ImGui::SameLine();
  if (ImGui::Button(ICON_LC_ZAP " Signal")) ImGui::OpenPopup("Pick signal");
  ImGui::SetItemTooltip("Goes when a key, a board or code sends this word");
  if (ImGui::BeginPopup("Pick signal")) {
    for (const auto& v:set_.values) if (v.kind=="signal" && ImGui::Selectable(v.name.c_str())) a.when.push_back({v.name,"sent"});
    ImGui::SetNextItemWidth(150);
    if (ImGui::IsWindowAppearing()) {search_=StateAt(layer,a.to)>=0?a.to:"";ImGui::SetKeyboardFocusHere();}
    if (ImGui::InputTextWithHint("##New signal","A new one, then Enter",&search_,ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll) && !search_.empty()) {
      if (std::none_of(set_.values.begin(),set_.values.end(),[&](auto& v){return v.name==search_;})) set_.values.push_back({search_,"signal"});
      // The first thing an arrow is given replaces what it was born with.
      if (a.when.size()==1 && a.when[0].value=="speed") a.when.clear();
      a.when.push_back({search_,"sent"});
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::SeparatorText("How");
  Row("Change takes");
  ImGui::SliderFloat("##Change takes",&a.seconds,0,1,"%.2f s");
  ImGui::SetItemTooltip("The new move starts at once. For this long the difference to the old pose fades.");
  if (a.from=="any") {
    ImGui::Checkbox("Also while it plays",&a.again);
    ImGui::SetItemTooltip("The state begins again when it is asked for once more");
  }
  Row("Asked as number");
  int place=arrow_;
  if (ImGui::SliderInt("##Asked as number",&place,0,int(layer.arrows.size())-1,std::to_string(place+1).c_str())) {
    const auto moved=a;
    layer.arrows.erase(layer.arrows.begin()+arrow_);
    layer.arrows.insert(layer.arrows.begin()+place,moved);
    arrow_=place;
  }
  ImGui::SetItemTooltip("When two arrows could go at the same moment, the smaller number wins");
  ImGui::Spacing();
  if (ImGui::Button(ICON_LC_TRASH_2 " Delete arrow")) EraseSelected();
  ImGui::PopID();
}

void StatesEditor::LayerDetails(App& app,BodyLayer& layer)
{
  (void)app;
  ImGui::PushID(layer_);
  Row("Set");
  ImGui::InputText("##Set name",&set_.name);
  ImGui::SeparatorText("Layer");
  Row("Name");
  ImGui::InputText("##Layer name",&layer.name);
  if (layer_>0) {
    Row("Moves only");
    if (ImGui::BeginCombo("##Moves only",layer.mask.c_str())) {
      for (const auto& m:MaskNames()) if (ImGui::Selectable(m.c_str(),m==layer.mask)) layer.mask=m;
      if (const auto* rig=Rig()) {
        ImGui::Separator();
        for (const auto& n:rig->nodes) if (!n.name.empty()) {
          ImGui::PushID(&n);
          if (ImGui::Selectable(n.name.c_str(),n.name==layer.mask)) layer.mask=n.name;
          ImGui::PopID();
        }
      }
      ImGui::EndCombo();
    }
    Row("How much");
    ImGui::SliderFloat("##How much",&layer.weight,0,1,"%.2f");
    Row("times");
    ValueCombo("##times",layer.weightBy,3,"nothing else");
    ImGui::Checkbox("On top",&layer.add);
    ImGui::SetItemTooltip("Adds only how the move goes, for breathing or shivering. Off: takes the place of what is below.");
    if (ImGui::Button(ICON_LC_TRASH_2 " Delete layer")) {
      set_.layers.erase(set_.layers.begin()+layer_);
      layer_=0;Select(-1,-1);cards_.clear();fit_=true;
      ImGui::PopID();
      return;
    }
  }
  if (const auto* rig=Rig();rig && !layer_ && ImGui::TreeNode("Bones")) {
    const auto bone=[&](const char* label,const char* tip,std::string& value,std::initializer_list<std::pair<const char*,const char*>> first) {
      Row(label);
      std::string shown=value;
      for (const auto& [id,text]:first) if (value==id) shown=text;
      if (ImGui::BeginCombo((std::string("##")+label).c_str(),shown.c_str())) {
        for (const auto& [id,text]:first) if (ImGui::Selectable(text,value==id)) value=id;
        for (const auto& n:rig->nodes) if (!n.name.empty()) {
          ImGui::PushID(&n);
          if (ImGui::Selectable(n.name.c_str(),n.name==value)) value=n.name;
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      ImGui::SetItemTooltip("%s",tip);
    };
    bone("Kept in place","Moves that travel are held on the spot at this bone",set_.lockedRoot,{{"auto","found by itself"},{"","none"}});
    ImGui::Checkbox("The move carries the body",&set_.driveRoot);
    ImGui::SetItemTooltip("The way of the bone above moves the player, instead of the speed of the walk");
    bone("Looks with","Turned by Aim Pitch of the mesh",set_.aimBone,{{"","none"}});
    bone("Reaches with","This hand goes to the IK Target of the mesh",set_.ikTip,{{"","none"}});
    bone("Children hang on","Meshes and actors below this body follow the bone",set_.socket,{{"","the body itself"}});
    ImGui::TreePop();
  }
  ImGui::SeparatorText("Own values and signals");
  int erase=-1;
  const float wide=ImGui::GetContentRegionAvail().x;
  for (int i=0;i<int(set_.values.size());++i) {
    auto& v=set_.values[i];
    ImGui::PushID(200+i);
    auto name=v.name;
    ImGui::SetNextItemWidth(wide*.4f);
    if (ImGui::InputText("##Value name",&name) && !name.empty()) {
      // Whoever asks for it goes on asking for it.
      for (auto& l:set_.layers) {
        for (auto& s:l.states) for (auto* use:{&s.by,&s.byY,&s.time}) if (*use==v.name) *use=name;
        for (auto& a:l.arrows) for (auto& c:a.when) if (c.value==v.name) c.value=name;
        if (l.weightBy==v.name) l.weightBy=name;
      }
      v.name=name;
    }
    ImGui::SameLine(0,4);
    ImGui::SetNextItemWidth(wide*.3f);
    if (ImGui::BeginCombo("##Kind",v.kind.c_str())) {
      for (const char* k:{"number","switch","signal"}) if (ImGui::Selectable(k,v.kind==k)) v.kind=k;
      ImGui::EndCombo();
    }
    if (v.kind=="number") {
      ImGui::SameLine(0,4);
      ImGui::SetNextItemWidth(wide*.2f);
      ImGui::DragFloat("##Most",&v.most,.05f,0,0,"to %.3g");
    }
    ImGui::SameLine(0,4);
    if (ImGui::SmallButton(ICON_LC_X "##erase value")) erase=i;
    ImGui::PopID();
  }
  if (erase>=0) {try_.erase(set_.values[erase].name);set_.values.erase(set_.values.begin()+erase);}
  if (ImGui::Button(ICON_LC_PLUS " Value")) set_.values.push_back({"value "+std::to_string(set_.values.size()+1)});
  ImGui::SameLine();
  if (ImGui::Button(ICON_LC_PLUS " Signal")) set_.values.push_back({"signal "+std::to_string(set_.values.size()+1),"signal"});
  ImGui::Spacing();
  ImGui::PushStyleColor(ImGuiCol_Text,ui::kTextDim);
  ImGui::TextWrapped("A key of the player with the same name sends a signal and holds a switch by itself. Speed, falling and crouch come from the body.");
  ImGui::PopStyleColor();
  ImGui::PopID();
}
void StatesEditor::Details(App& app)
{
  auto* layer=Layer();
  if (!layer) return;
  if (state_>=int(layer->states.size())) state_=-1;
  if (arrow_>=int(layer->arrows.size())) arrow_=-1;
  if (state_>=0) StateDetails(app,*layer);
  else if (arrow_>=0) ArrowDetails(app,*layer);
  else LayerDetails(app,*layer);
}

// --- the own window --------------------------------------------------------------
bool StatesEditor::Picture(App& app,ImVec2 size)
{
  const auto lo=ImGui::GetCursorScreenPos(),hi=Add(lo,size);
  auto* dl=ImGui::GetWindowDrawList();
  dl->AddRectFilled(lo,hi,Paint(ui::Rgb(0x13171d)),6);
  ImGui::InvisibleButton("##person",size);
  if (ImGui::IsItemActive()) turn_-=ImGui::GetIO().MouseDelta.x*.5f;
  std::vector<glm::mat4> palette;
  if (!Pose(palette)) return false;
  const auto* mesh=shown_->Geometry();
  glm::vec3 a(1e9f),b(-1e9f);
  for (const auto& v:mesh->vertices) {a=glm::min(a,v.position);b=glm::max(b,v.position);}
  const float tall=std::max(.1f,b.y-a.y);
  const auto rot=RotationMatrix({-6,0,0})*RotationMatrix({0,-turn_,0});
  const float scale=2/(tall*1.25f);
  glm::mat4 vp(rot);
  vp[3]=glm::vec4(-rot*glm::vec3(0,(a.y+b.y)*.5f,0),1);
  const auto shrink=glm::vec4(scale*size.y/size.x,scale,-.02f,1);
  for (int i=0;i<4;++i) vp[i]*=shrink;
  vp[3].z+=.5f;
  if (auto* texture=app.gpu.PosePreview(ImGui::GetFrameCount(),*shown_,palette,vp,glm::mat4(rot),glm::vec4(.7f,.75f,.82f,1)))
    dl->AddImage((ImTextureID)(intptr_t)texture,lo,hi);
  else Figure(dl,palette,Add(lo,{0,12}),Sub(hi,{0,8}),turn_,Paint(ui::Rgb(0xb8c4d2)));
  // What was passed just now: steps and marks.
  if (passedAt_<.35f) {
    std::string text;
    for (const auto& p:passed_) text+=(text.empty()?"":", ")+p;
    dl->AddText({lo.x+10,hi.y-24},Paint(ui::kWarning,1-passedAt_/.35f),(ICON_LC_FLAG " "+text).c_str());
  }
  return true;
}

void StatesEditor::Draw(App& app)
{
  keys_=false;
  if (!open_) return;
  own_.clear();
  // A person to try it on: the one of the set, or any.
  if (!body_ || (!set_.modelId.empty() && body_->assetId!=set_.modelId)) {
    try {
      if (!set_.modelId.empty()) body_=std::make_unique<ModelAsset>(ReadContent(set_.modelId).model);
      else if (const auto all=PersonFiles();!all.empty()) {
        if (std::find(all.begin(),all.end(),who_)==all.end()) who_=all.front();
        std::string error;
        if (ImportPerson(who_,error)) body_=std::make_unique<ModelAsset>(ReadContent(PersonId(who_)).model);
        else message_=error;
      }
    } catch (const std::exception& e) {message_=e.what();}
    if (!body_) body_=std::make_unique<ModelAsset>();
  }
  Use(app,id_,body_.get());
  if (std::exchange(focus_,false)) ImGui::SetNextWindowFocus();
  const auto* view=ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({view->WorkPos.x+view->WorkSize.x*.06f,view->WorkPos.y+view->WorkSize.y*.1f},ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize({view->WorkSize.x*.88f,view->WorkSize.y*.84f},ImGuiCond_FirstUseEver);
  if (ImGui::Begin((set_.name+" - States###States").c_str(),&open_,ImGuiWindowFlags_NoCollapse)) {
    keys_=ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows|ImGuiFocusedFlags_NoPopupHierarchy);
    if (keys_ && !ImGui::GetIO().WantTextInput) {
      if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) Undo(!ImGui::GetIO().KeyShift);
      if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) Undo(false);
      if (ImGui::IsKeyPressed(ImGuiKey_Delete,false)) EraseSelected();
    }
    Bar(app);
    Step(app,ImGui::GetIO().DeltaTime);
    const auto space=ImGui::GetContentRegionAvail();
    const float left=std::min(270.f,space.x*.25f),right=std::min(320.f,space.x*.3f);
    ImGui::BeginChild("Try",{left,space.y});
    ImGui::SetNextItemWidth(-1);
    if (set_.modelId.empty() && ImGui::BeginCombo("##Shown on",who_.c_str())) {
      for (const auto& p:PersonFiles()) if (ImGui::Selectable(p.c_str(),p==who_)) {who_=p;body_.reset();shown_=nullptr;bones_={};cards_.clear();}
      ImGui::EndCombo();
    }
    if (body_) Picture(app,{left,std::min(space.y*.5f,left*1.35f)});
    if (ImGui::Button(playing_?ICON_LC_PAUSE "##Pause states":ICON_LC_PLAY "##Play states")) playing_=!playing_;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##Watch speed",&playSpeed_,.1f,1.5f,"watch at %.2f x");
    Values(app);
    ImGui::EndChild();
    ImGui::SameLine(0,8);
    Canvas(app,{space.x-left-right-16,space.y});
    ImGui::SameLine(0,8);
    ImGui::BeginChild("Selected",{right,space.y});
    Details(app);
    ImGui::EndChild();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape,false) && keys_ && linking_.empty() && !ImGui::GetIO().WantTextInput) {
      if (state_>=0 || arrow_>=0) Select(-1,-1);
      else open_=false;
    }
  }
  ImGui::End();
  Settle(app);
  if (!open_) keys_=false;
}

void StatesEditor::DrawLive(App& app)
{
  if (ImGui::IsKeyPressed(ImGuiKey_F3,false)) live_=!live_;
  if (!live_ && !open_) return;
  // The set of the player, or the one that is open when somebody else plays it.
  for (const auto& c:app.PlayerRef().Attachments().asset.components) if (const auto* m=std::get_if<MeshPart>(&c);m && !m->model.empty()) {
    const auto* model=FindModel(app.scene,m->model);
    if (!model || !BoardFor(*model,m->pose) || (id_==m->pose.board && shown_ && shown_->assetId==model->assetId)) continue;
    auto next=std::make_unique<ModelAsset>(*model);
    Use(app,m->pose.board,next.get());
    body_=std::move(next);
    break;
  }
  const auto* live=Live(app);
  if (!live) return;
  // The layer where something happened last is shown.
  int latest=0;
  for (int i=1;i<int(live->layers.size()) && i<int(set_.layers.size());++i) if (live->layers[i].weight>0) latest=i;
  if (layer_!=latest) {layer_=latest;fit_=true;}
  Select(-1,-1);
  const auto* view=ImGui::GetMainViewport();
  const ImVec2 size{view->WorkSize.x*.42f,view->WorkSize.y*.42f};
  ImGui::SetNextWindowPos({view->WorkPos.x+view->WorkSize.x-size.x-12,view->WorkPos.y+12});
  ImGui::SetNextWindowSize(size);
  ImGui::SetNextWindowBgAlpha(.8f);
  if (ImGui::Begin("##live states",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_NoSavedSettings)) {
    std::string now;
    for (size_t i=0;i<live->layers.size() && i<set_.layers.size();++i) {
      const auto& l=set_.layers[i];
      const int s=live->layers[i].state;
      if (s<int(l.states.size())) now+=(i?"     ":"")+l.name+": "+l.states[s].name;
    }
    ImGui::Text("%s     speed %.1f",now.c_str(),live->Get("speed"));
    Canvas(app,ImGui::GetContentRegionAvail());
  }
  ImGui::End();
}

void StatesEditor::State(std::map<std::string,std::string>& all) const
{
  if (id_.empty()) return;
  all["states"]=open_?set_.name:"";
  std::string now;
  for (size_t i=0;i<run_.layers.size() && i<set_.layers.size();++i)
    now+=(i?"/":"")+(run_.layers[i].state<int(set_.layers[i].states.size())?set_.layers[i].states[run_.layers[i].state].name:"?");
  all["states.now"]=now;
  int count=0,arrows=0;
  for (const auto& l:set_.layers) {count+=int(l.states.size());arrows+=int(l.arrows.size());}
  all["states.count"]=std::to_string(count);
  all["states.arrows"]=std::to_string(arrows);
}
} // namespace cave
