// The tool Rig of the window People: which bone of a model from another program is which, how she stands, how tall she is,
// and the points of a model that came without bones.
#include <engine/App.h>
#include <engine/scene/BodyRig.h>
#include <engine/scene/Skeleton.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/PeopleEditor.h>

#include <imgui_internal.h>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace cave {
namespace {
struct Row { const char* bone; const char* label; };
constexpr Row kBody[]={
  {"head","Head"},{"neck_01","Neck"},{"spine_03","Chest"},{"spine_02","Back"},{"spine_01","Lower back"},{"pelvis","Hips"},
  {"clavicle_l","Left collar"},{"upperarm_l","Left upper arm"},{"lowerarm_l","Left forearm"},{"hand_l","Left hand"},
  {"clavicle_r","Right collar"},{"upperarm_r","Right upper arm"},{"lowerarm_r","Right forearm"},{"hand_r","Right hand"},
  {"thigh_l","Left thigh"},{"calf_l","Left shin"},{"foot_l","Left foot"},{"ball_l","Left toes"},
  {"thigh_r","Right thigh"},{"calf_r","Right shin"},{"foot_r","Right foot"},{"ball_r","Right toes"}};
constexpr const char* kFingers[]={"thumb","index","middle","ring","pinky"};
const std::map<std::string,const char*> kPointNames{{"chin","Chin"},{"hips","Hips"},{"elbow_l","Left elbow"},{"elbow_r","Right elbow"},{"wrist_l","Left wrist"},{"wrist_r","Right wrist"},
  {"knee_l","Left knee"},{"knee_r","Right knee"},{"ankle_l","Left ankle"},{"ankle_r","Right ankle"}};

struct State {
  std::string person;      // whose values these are
  BodyReport found;
  int seen=-1;             // read again when she was made again
  std::string bone;        // the row that is chosen, by our name
  std::string over;        // the row under the mouse
  bool still=true;         // she stands still, so that the dots do not run away
  bool rings=false,mirror=true;
  int axis=-1;             // the ring that is dragged
  float from=0,angle=0;
  std::string point;       // the point that is dragged
  std::map<std::string,glm::vec3> points;
} s;

bool Finger(const std::string& bone) { return std::any_of(std::begin(kFingers),std::end(kFingers),[&](auto* f){return bone.starts_with(f);}); }
std::string LabelOf(const std::string& bone)
{
  for (const auto& r:kBody) if (bone==r.bone) return r.label;
  if (Finger(bone)) {
    const auto cut=bone.find('_');
    return std::string(bone.back()=='l'?"Left ":"Right ")+bone.substr(0,cut)+" "+bone[cut+2];
  }
  return bone;
}

void Refresh(PeopleEditor& people)
{
  if (s.person!=people.file) {
    s={};
    s.person=people.file;
    if (people.person.rig.own) people.Look(0,4,4.2f);
  }
  if (s.seen!=people.Version()) {
    s.seen=people.Version();
    s.found=PersonBody(people.file);
    s.points.clear();
    s.angle=0;
  }
}

// Where each bone of the finished skeleton is, in the picture as it is now.
std::vector<glm::mat4> Bones(const Skeleton& rig,const std::vector<glm::mat4>* palette)
{
  std::vector<glm::mat4> world;
  for (const auto& n:rig.nodes) world.push_back(n.parent<0?n.local:world[n.parent]*n.local);
  if (palette && palette->size()==rig.joints.size())
    for (size_t j=0;j<rig.joints.size();++j) world[rig.joints[j].node]=(*palette)[j]*glm::inverse(rig.joints[j].inverseBind);
  for (auto& m:world) m[3]=glm::vec4(glm::vec3(m[3])*rig.scale,1);
  return world;
}
int NodeOf(const Skeleton& rig,const std::string& name)
{
  for (size_t i=0;i<rig.nodes.size();++i) if (rig.nodes[i].name==name) return int(i);
  return -1;
}
glm::vec3 Axis(int k) { glm::vec3 a(0);a[std::max(k,0)]=1;return a; }

// At rest, with the turn that is being dragged.
bool Pose(App&,PeopleEditor&,const Skeleton& rig,std::vector<glm::mat4>& palette)
{
  if (!s.still) return false;
  std::vector<glm::mat4> world;
  const int bent=s.angle!=0?NodeOf(rig,s.bone):-1;
  for (size_t i=0;i<rig.nodes.size();++i) {
    const auto& n=rig.nodes[i];
    world.push_back(n.parent<0?n.local:world[n.parent]*n.local);
    if (int(i)==bent) {
      const glm::vec3 at(world[i][3]);
      world[i]=glm::translate(glm::mat4(1),at)*glm::mat4_cast(glm::angleAxis(s.angle,Axis(s.axis)))*glm::translate(glm::mat4(1),-at)*world[i];
    }
  }
  palette.clear();
  for (const auto& j:rig.joints) palette.push_back(world[j.node]*j.inverseBind);
  return true;
}

void Assign(App& app,PeopleEditor& people,const std::string& theirs)
{
  auto& bones=people.person.rig.bones;
  std::string before;
  for (const auto& b:s.found.bones) if (b.ours==s.bone) before=b.name;
  if (before==theirs) return;
  // One bone has one meaning. Who had it before gets what this one had.
  if (!theirs.empty()) for (const auto& b:s.found.bones) if (b.name==theirs && !b.ours.empty()) bones[b.ours]=before.empty()?"-":before;
  bones[s.bone]=theirs.empty()?"-":theirs;
  people.Say(LabelOf(s.bone)+": "+(theirs.empty()?"none":theirs));
  people.Changed(app);
}

void BoneRow(App& app,PeopleEditor& people,const std::string& bone,const std::string& label)
{
  std::string theirs;
  for (const auto& b:s.found.bones) if (b.ours==bone) theirs=b.name;
  const bool lost=std::find(s.found.lacks.begin(),s.found.lacks.end(),bone)!=s.found.lacks.end();
  const float right=ImGui::GetContentRegionMax().x,unit=ImGui::GetFontSize();
  if (ImGui::Selectable(label.c_str(),s.bone==bone,ImGuiSelectableFlags_AllowOverlap,{0,unit*1.3f})) {
    s.bone=s.bone==bone?"":bone;
    s.still=true;
  }
  if (ImGui::IsItemHovered()) s.over=bone;
  ImGui::SameLine(unit*8.6f);
  const bool byHand=people.person.rig.bones.contains(bone);
  std::string shown=theirs.empty()?(lost?"not found":"made by Carver"):theirs;
  if (const auto colon=shown.rfind(':');colon!=std::string::npos) shown=shown.substr(colon+1);
  const ImVec2 at=ImGui::GetCursorScreenPos();
  ImGui::PushClipRect(at,{ImGui::GetWindowPos().x+right-unit*1.6f,at.y+unit*2},true);
  ImGui::TextColored(lost?ui::kError:theirs.empty()?ui::kWarning:byHand?ui::kText:ui::kTextDim,"%s",shown.c_str());
  ImGui::PopClipRect();
  if (byHand) {
    ImGui::SameLine(right-unit*1.5f);
    if (ImGui::SmallButton((ICON_LC_UNDO_2 "##"+bone).c_str())) {people.person.rig.bones.erase(bone);people.Changed(app);}
    ImGui::SetItemTooltip("As Carver found it");
  }
}

// The points belong to the stance of the file.
bool AsMade(const RigSettings& rig) { return rig.stance.empty() && rig.turns.empty(); }

void SizeRows(App& app,PeopleEditor& people)
{
  auto& rig=people.person.rig;
  ImGui::SeparatorText("Size and place");
  float height=rig.height>0?rig.height:std::round(s.found.made*10)/10;
  if (ImGui::DragFloat(ui::Label("Height"),&height,.5f,30,400,"%.1f cm",ImGuiSliderFlags_AlwaysClamp)) {rig.height=height;people.Changed(app);}
  if (ui::ResetButton(rig.height>0,"As the file says")) {rig.height=0;people.Changed(app);}
  if (ImGui::DragFloat(ui::Label("Foot height"),&rig.foot,.05f,-30,30,"%.1f cm",ImGuiSliderFlags_AlwaysClamp)) people.Changed(app);
  if (ui::ResetButton(rig.foot!=0,"Soles on the ground")) {rig.foot=0;people.Changed(app);}
  if (ImGui::DragFloat(ui::Label("Front"),&rig.front,1,-180,180,"%.0f deg",ImGuiSliderFlags_AlwaysClamp)) {rig.points.clear();people.Changed(app);}
  if (ui::ResetButton(rig.front!=0,"As Carver found it")) {rig.front=0;rig.points.clear();people.Changed(app);}
  if (ImGui::Button("Turn a quarter")) {
    rig.front=std::remainder(rig.front+90,360.f);
    rig.points.clear();
    people.Changed(app);
  }
  ImGui::SetItemTooltip("Until the person looks at you when the view is from the front");
}

void Check(PeopleEditor& people)
{
  ImGui::SeparatorText("Try it");
  const std::pair<const char*,const char*> tries[]={{"Stand still",""},{"Stand","idle"},{"Walk","walk"},{"Run","run"},{"Wave","wave"},{"Crouch","crouch_idle"},{"Jump","jump"}};
  bool first=true;
  for (const auto& [label,move]:tries) {
    const bool on=*move?!s.still && people.move==move:s.still;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button,ui::kSelectedRow);
    if (ui::ButtonInRow(label,first)) {
      s.still=!*move;
      if (*move) {people.move=move;people.time=0;people.playing=true;}
    }
    if (on) ImGui::PopStyleColor();
    first=false;
  }
}

void Panel(App& app,PeopleEditor& people)
{
  Refresh(people);
  auto& rig=people.person.rig;
  s.over.clear();
  ImGui::PushTextWrapPos(0);
  if (!rig.own) {
    ImGui::TextUnformatted("This person has Carver's own skeleton. There is nothing to set.");
    ImGui::Spacing();
    ImGui::TextDisabled("For a model from another program, drop the file on this window or press Own model at the top.");
    ImGui::PopTextWrapPos();
    Check(people);
    return;
  }
  if (people.Making()) ImGui::TextDisabled("One moment ...");
  else if (!s.found.skeleton) ImGui::TextUnformatted(AsMade(rig)?"The model came without bones. Drag the dots in the picture to the middle of each joint.":"Choose As made to move the points of the joints.");
  else if (!s.found.lacks.empty()) ImGui::TextColored(ui::kWarning,"%d arm or leg bones were not found. Click one in the list, then the right bone in the picture.",int(s.found.lacks.size()));
  else if (!s.bone.empty() && !s.rings) ImGui::Text("%s: now click the right bone in the picture.",LabelOf(s.bone).c_str());
  else ImGui::TextDisabled("Something bends in the wrong place? Click it in the list, then the right bone in the picture.");
  ImGui::PopTextWrapPos();
  Check(people);
  if (s.found.bones.empty() && s.found.points.empty()) return;  // it is made for the first time

  if (!s.found.skeleton) {
    ImGui::SeparatorText("Points");
    ImGui::Checkbox("Both sides alike",&s.mirror);
    ImGui::SameLine();
    ImGui::BeginDisabled(rig.points.empty());
    if (ImGui::Button("Guess again")) {rig.points.clear();people.Changed(app);}
    ImGui::EndDisabled();
  } else {
    ImGui::SeparatorText("Bones");
    ui::PushSelectionColors();
    for (const auto& r:kBody) BoneRow(app,people,r.bone,r.label);
    if (ImGui::Checkbox("Fingers",&rig.fingers)) people.Changed(app);
    ImGui::SetItemTooltip("Off: the hands stay as they were made");
    if (rig.fingers && ImGui::TreeNode("Finger bones")) {
      for (const char* side:{"_l","_r"}) for (const char* f:kFingers) for (int k=1;k<4;++k) {
        const auto bone=std::string(f)+"_0"+std::to_string(k)+side;
        BoneRow(app,people,bone,LabelOf(bone));
      }
      ImGui::TreePop();
    }
    if (!s.bone.empty()) {
      ImGui::SetNextItemWidth(-1);
      if (ImGui::BeginCombo("##Bone by name",("Choose the "+LabelOf(s.bone)+" by name").c_str())) {
        if (ImGui::Selectable("None of them")) Assign(app,people,"");
        for (const auto& b:s.found.bones) if (ImGui::Selectable(b.name.c_str(),b.ours==s.bone)) Assign(app,people,b.name);
        ImGui::EndCombo();
      }
    }
    if (!rig.bones.empty() && ImGui::Button("All as Carver found them")) {rig.bones.clear();people.Changed(app);}
    ui::PopSelectionColors();
  }

  ImGui::SeparatorText("Stance");
  ImGui::TextDisabled("The file has %s.",s.found.stance=="own"?"a stance of its own":(s.found.stance+" stance").c_str());
  const std::pair<const char*,const char*> stances[]={{"As made",""},{"Straight A","A"},{"Straight T","T"}};
  bool first=true;
  for (const auto& [label,value]:stances) {
    const bool on=rig.stance==value;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button,ui::kSelectedRow);
    if (ui::ButtonInRow(label,std::exchange(first,false)) && !on) {rig.stance=value;s.still=true;people.Changed(app);}
    if (on) ImGui::PopStyleColor();
  }
  if (ImGui::Checkbox("Correct with rings",&s.rings) && s.rings) {
    s.still=true;
    if (s.bone.empty()) s.bone="upperarm_l";
  }
  ImGui::SetItemTooltip("Choose a bone in the list, then drag a ring in the picture");
  if (s.rings && s.found.skeleton==false) {
    // Without bones of the file there is no list above.
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##Bone to turn",LabelOf(s.bone).c_str())) {
      for (const auto& r:kBody) if (ImGui::Selectable(r.label,s.bone==r.bone)) s.bone=r.bone;
      ImGui::EndCombo();
    }
  }
  if (!rig.turns.empty() && ImGui::Button("Take all turns back")) {rig.turns.clear();people.Changed(app);}
  SizeRows(app,people);
}

void Picture(App& app,PeopleEditor& people,const PeopleEditor::Stage& stage)
{
  Refresh(people);
  const auto* rig=people.Rig(app);
  if (!rig) return;
  const auto world=Bones(*rig,app.showroom?app.showroom->pose.solved.get():nullptr);
  auto* draw=ImGui::GetWindowDrawList();
  const float unit=ImGui::GetFontSize();
  const auto at=[&](int n){return glm::vec3(world[n][3]);};
  const auto& io=ImGui::GetIO();
  const bool own=people.person.rig.own;
  const bool fingers=!s.bone.empty() && (Finger(s.bone) || s.bone.starts_with("hand"));
  draw->PushClipRect(stage.min,stage.max,true);

  // Her skeleton as Carver uses it.
  for (const auto& b:BodyBones()) if (b.parent>0 && (fingers || !Finger(b.name))) {
    const int n=NodeOf(*rig,b.name),up=NodeOf(*rig,BodyBones()[b.parent].name);
    ImVec2 p,q;
    if (n<0 || up<0 || !stage.Point(at(n),p) || !stage.Point(at(up),q)) continue;
    draw->AddLine(p,q,IM_COL32(0,0,0,130),5);
    draw->AddLine(p,q,s.bone==BodyBones()[b.parent].name?IM_COL32(255,200,60,255):IM_COL32(120,190,255,230),2.5f);
  }

  // The bones of the file as dots. All of them while one is looked for, else the ones that are used.
  if (own && s.found.skeleton && !s.rings && s.still) {
    std::string pick;
    for (const auto& b:s.found.bones) {
      const bool ours=!b.ours.empty();
      if (!ours && s.bone.empty() && s.found.lacks.empty()) continue;
      if (ours && Finger(b.ours) && !fingers) continue;
      const int n=ours?NodeOf(*rig,b.ours):-1;
      ImVec2 p;
      if (!stage.Point(n>=0?at(n):b.at,p)) continue;
      const float r=unit*(ours && Finger(b.ours)?.28f:.42f);
      ImGui::SetCursorScreenPos({p.x-r,p.y-r});
      const bool hit=ImGui::InvisibleButton((b.name+"##dot").c_str(),{2*r,2*r}),over=ImGui::IsItemHovered();
      if (over) ImGui::SetTooltip("%s%s%s",b.name.c_str(),ours?"\n":"",ours?LabelOf(b.ours).c_str():"");
      const bool lit=over || (ours && (s.bone==b.ours || s.over==b.ours));
      draw->AddCircleFilled(p,r*.72f,lit?IM_COL32(255,200,60,255):ours?IM_COL32(70,150,240,255):IM_COL32(150,155,165,220));
      draw->AddCircle(p,r*.72f,IM_COL32(15,18,22,255),0,1.5f);
      if (hit) pick=b.name;
    }
    if (!pick.empty()) {
      if (s.bone.empty()) {for (const auto& b:s.found.bones) if (b.name==pick) s.bone=b.ours;}
      else {Assign(app,people,pick);s.bone.clear();}
    }
  }

  // The points of a model that came without bones.
  if (own && !s.found.points.empty() && !s.found.skeleton && s.still && !s.rings && AsMade(people.person.rig)) {
    if (s.points.empty()) s.points=s.found.points;
    for (auto& [name,place]:s.points) {
      ImVec2 p;
      if (!kPointNames.contains(name) || !stage.Point(place,p)) continue;
      const float r=unit*.55f;
      ImGui::SetCursorScreenPos({p.x-r,p.y-r});
      ImGui::InvisibleButton((std::string(kPointNames.at(name))+"##point").c_str(),{2*r,2*r});
      const bool held=ImGui::IsItemActive(),over=ImGui::IsItemHovered();
      if (over || held) ImGui::SetTooltip("%s",kPointNames.at(name));
      const bool front=std::abs(stage.eye.z)>=std::abs(stage.eye.x);
      if (held && (io.MouseDelta.x!=0 || io.MouseDelta.y!=0)) {
        // Along the picture, at the depth it has.
        glm::vec3 from,way;
        stage.Ray(io.MousePos,from,way);
        const glm::vec3 facing=front?glm::vec3(0,0,1):glm::vec3(1,0,0);
        if (const float d=glm::dot(way,facing);std::abs(d)>1e-4f) place=from+way*(glm::dot(place-from,facing)/d);
        s.point=name;
      }
      if (s.point==name && ImGui::IsItemDeactivated()) {
        const float tall=std::max(s.found.height/100,.01f);
        if (const auto* model=people.Model(app);front && model && model->Geometry()) place=InsideBody(*model->Geometry(),place,tall);
        auto& points=people.person.rig.points;
        points[name]=place/tall;
        if (s.mirror && name[name.size()-2]=='_') {
          auto other=name;
          other.back()=name.back()=='l'?'r':'l';
          points[other]=glm::vec3(-place.x,place.y,place.z)/tall;
        }
        s.point.clear();
        people.Changed(app);
      }
      draw->AddCircleFilled(p,r*.72f,held || over?IM_COL32(255,200,60,255):IM_COL32(255,120,60,255));
      draw->AddCircle(p,r*.72f,IM_COL32_WHITE,0,1.8f);
    }
    if (s.mirror && s.point.size()>2 && s.point[s.point.size()-2]=='_') {
      auto other=s.point;
      other.back()=s.point.back()=='l'?'r':'l';
      const auto p=s.points.at(s.point);
      s.points[other]={-p.x,p.y,p.z};
    }
  }

  // Three rings about the chosen bone.
  if (const int n=own && s.rings && s.still?NodeOf(*rig,s.bone):-1;n>=0) {
    const auto centre=at(n);
    constexpr float radius=.17f;
    constexpr int pieces=48;
    const ImU32 colours[]={IM_COL32(240,80,80,255),IM_COL32(110,210,90,255),IM_COL32(80,140,255,255)};
    ImVec2 middle;
    stage.Point(centre,middle);
    float nearest=unit*.7f;
    int over=-1;
    for (int k=0;k<3;++k) {
      ImVec2 line[pieces+1];
      bool all=true;
      for (int i=0;i<=pieces;++i) {
        const float a=6.2831853f*float(i)/pieces;
        glm::vec3 p(0);
        p[(k+1)%3]=std::cos(a)*radius;
        p[(k+2)%3]=std::sin(a)*radius;
        all&=stage.Point(centre+p,line[i]);
      }
      if (!all) continue;
      for (int i=0;i<pieces && s.axis<0;++i) {
        const auto c=ImLineClosestPoint(line[i],line[i+1],io.MousePos);
        if (const float d=std::hypot(c.x-io.MousePos.x,c.y-io.MousePos.y);d<nearest) {nearest=d;over=k;}
      }
      draw->AddPolyline(line,pieces+1,colours[k],0,s.axis==k?4.f:2.f);
    }
    if (over>=0 || s.axis>=0) {
      const float mouse=std::atan2(io.MousePos.y-middle.y,io.MousePos.x-middle.x);
      ImGui::SetCursorScreenPos({io.MousePos.x-4,io.MousePos.y-4});
      ImGui::InvisibleButton("ring##ring",{8,8});
      if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (ImGui::IsItemActivated()) {s.axis=over;s.from=mouse;s.angle=0;}
      if (s.axis>=0 && ImGui::IsItemActive()) {
        // Seen from behind, a ring turns the other way.
        s.angle=(glm::dot(stage.eye-centre,Axis(s.axis))>=0?-1.f:1.f)*std::remainder(mouse-s.from,6.2831853f);
        if (io.KeyShift) s.angle=glm::radians(std::round(glm::degrees(s.angle)/5)*5);
        ImGui::SetTooltip("%.0f deg",glm::degrees(s.angle));
      }
      if (s.axis>=0 && ImGui::IsItemDeactivated()) {
        if (s.angle!=0) {
          auto& turn=people.person.rig.turns[s.bone];
          turn=glm::degrees(glm::eulerAngles(glm::normalize(glm::angleAxis(s.angle,Axis(s.axis))*glm::quat(glm::radians(turn)))));
          people.Changed(app);  // the angle stays in the picture until she is made again
        }
        s.from=0;
      }
    }
    if (!ImGui::IsMouseDown(0) && s.angle==0) s.axis=-1;
  }
  draw->PopClipRect();
}
const bool added=PeopleEditor::Add({"Rig",ICON_LC_BONE,50,Panel,Picture,nullptr,Pose});
} // namespace
} // namespace cave
