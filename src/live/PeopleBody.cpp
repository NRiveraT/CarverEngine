#include "PeopleBody.h"

#include <engine/Paths.h>
#include <engine/scene/Content.h>
#include <engine/scene/Skeleton.h>
#include <game/PersonWear.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/Inspector.h>
#include <live/PeopleEditor.h>
#include <live/PeopleLook.h>
#include <live/PersonPicture.h>

#include <SDL3/SDL_surface.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <future>
#include <map>
#include <random>

namespace cave {
namespace {
namespace fs=std::filesystem;

LookStart Start(const char* id,const char* says,float female,float age,float height,float weight,float muscle,glm::vec3 shares,float tone,
                glm::vec3 eyes,std::map<std::string,float> shape)
{
  LookStart s{id,says,{}};
  auto& l=s.look;
  l.made=true;
  l.female=female;l.age=age;l.height=height;l.weight=weight;l.muscle=muscle;l.proportions=.7f;
  l.african=shares.x;l.asian=shares.y;l.european=shares.z;
  l.tone=tone;l.eyes=eyes;l.shape=std::move(shape);
  return s;
}

constexpr glm::vec3 kBrown{.20f,.10f,.045f},kDark{.07f,.035f,.02f},kBlue{.16f,.30f,.45f},kGreen{.18f,.28f,.13f},kGrey{.28f,.32f,.35f},kAmber{.38f,.20f,.05f};
struct Named { const char* name; glm::vec3 colour; };
constexpr Named kEyes[]={{"Dark brown",kDark},{"Brown",kBrown},{"Amber",kAmber},{"Green",kGreen},{"Grey",kGrey},{"Blue",kBlue}};
} // namespace

const std::vector<LookStart>& LookStarts()
{
  static const std::vector<LookStart> all{
    Start("woman_average","Woman, 32, average build",1,32,168,.5f,.5f,{0,0,1},25,kBlue,{}),
    Start("man_average","Man, 35, average build",0,35,180,.5f,.55f,{0,0,1},30,kGrey,{}),
    Start("woman_sporty","Woman, 26, sporty",1,26,176,.4f,.85f,{1,0,0},78,kDark,{{"shoulders",.2f},{"jaw",.15f}}),
    Start("man_strong","Man, 30, very strong",0,30,188,.65f,1,{1,0,0},85,kDark,{{"shoulders",.4f},{"neck",.3f}}),
    Start("woman_small","Woman, 29, small and slim",1,29,155,.3f,.45f,{0,1,0},28,kDark,{}),
    Start("man_slim","Man, 24, tall and thin",0,24,186,.2f,.4f,{0,1,0},32,kDark,{{"face_full",-.3f}}),
    Start("woman_round","Woman, 44, round",1,44,163,.9f,.4f,{.2f,0,.8f},35,kGreen,{{"face_full",.3f}}),
    Start("man_heavy","Man, 50, heavy",0,50,178,.95f,.5f,{0,.3f,.7f},38,kBrown,{{"belly",.4f},{"face_full",.3f}}),
    Start("woman_old","Woman, 72",1,72,160,.5f,.3f,{0,0,1},22,kGrey,{{"face_age",.4f}}),
    Start("man_old","Man, 75",0,75,172,.4f,.3f,{.8f,0,.2f},72,kBrown,{{"face_age",.4f}}),
    Start("woman_middle","Woman, 48, tall",1,48,179,.55f,.55f,{0,.5f,.5f},45,kBrown,{{"cheekbones",.3f}}),
    Start("man_stocky","Man, 41, short and broad",0,41,166,.7f,.75f,{.3f,.3f,.4f},55,kAmber,{{"shoulders",.3f},{"jaw",.3f}}),
  };
  return all;
}
PersonLook FirstLook() { return LookStarts().front().look; }
uint32_t AnySeed() { static std::random_device any; return any(); }

namespace {
// ---- pictures of the starts ----------------------------------------------------------------------------------------
// They lie in assets/people/starts. One that is missing is made in the background and kept there.
constexpr int kWide=96,kHigh=184;
struct StartPictures {
  std::map<std::string,ImTextureData*> pictures; // null: could not be made. Belong to Dear ImGui until the end of the session
  std::future<std::vector<unsigned char>> job;
  std::string at;

  static fs::path File(const std::string& id) { return ProjectRoot()/"assets"/"people"/"starts"/(id+".png"); }
  static std::vector<unsigned char> Read(const fs::path& path) {
    std::vector<unsigned char> out;
    std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> raw(SDL_LoadPNG(path.string().c_str()),SDL_DestroySurface);
    std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> s(raw?SDL_ConvertSurface(raw.get(),SDL_PIXELFORMAT_RGBA32):nullptr,SDL_DestroySurface);
    if (!s || s->w!=kWide || s->h!=kHigh) return out;
    for (int y=0;y<s->h;++y) {
      const auto* row=static_cast<const unsigned char*>(s->pixels)+size_t(y)*size_t(s->pitch);
      out.insert(out.end(),row,row+size_t(4*kWide));
    }
    return out;
  }
  static std::vector<unsigned char> Make(const LookStart& start) {
    std::vector<unsigned char> out;
    std::error_code ec;
    const auto glb=ProjectRoot()/"assets"/"imported"/("start_"+start.id+".glb");
    fs::create_directories(glb.parent_path(),ec);
    std::string error;
    if (!WriteLook(start.look,glb.string(),error)) return out;
    ImportProgress progress;
    const auto body=ConvertContent(glb,"Start",1,"1",false,progress,-1,true);
    if (body.error.empty()) out=DrawPerson(body.asset,kWide,kHigh,-1);
    fs::remove(glb,ec);
    if (out.empty()) return out;
    fs::create_directories(File(start.id).parent_path(),ec);
    std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> s(SDL_CreateSurfaceFrom(kWide,kHigh,SDL_PIXELFORMAT_RGBA32,out.data(),4*kWide),SDL_DestroySurface);
    if (s) SDL_SavePNG(s.get(),File(start.id).string().c_str());
    return out;
  }
  void Keep(const std::string& id,const std::vector<unsigned char>& pixels) {
    auto& texture=pictures[id];
    if (pixels.size()!=size_t(4*kWide*kHigh)) return;
    texture=IM_NEW(ImTextureData)();
    texture->Create(ImTextureFormat_RGBA32,kWide,kHigh);
    texture->UseColors=true;
    std::copy(pixels.begin(),pixels.end(),texture->Pixels);
    texture->SetStatus(ImTextureStatus_WantCreate);
    ImGui::RegisterUserTexture(texture);
  }
  ImTextureData* Of(const LookStart& start) {
    if (job.valid() && job.wait_for(std::chrono::seconds(0))==std::future_status::ready) Keep(at,job.get());
    if (const auto it=pictures.find(start.id);it!=pictures.end()) return it->second;
    std::error_code ec;
    if (fs::exists(File(start.id),ec)) if (const auto pixels=Read(File(start.id));!pixels.empty()) {Keep(start.id,pixels);return pictures[start.id];}
    if (!job.valid()) {
      at=start.id;
      job=std::async(std::launch::async,[&start]{try {return Make(start);} catch (const std::exception&) {return std::vector<unsigned char>{};}});
    }
    return nullptr;
  }
};

// ---- rows ----------------------------------------------------------------------------------------------------------
void Moved(App& app,PeopleEditor& people)
{
  FollowLook(app,people);
  people.Changed(app);
}

void Row(App& app,PeopleEditor& people,const LookValue& v)
{
  ImGui::PushID(v.id.c_str());
  ui::Label(v.label.c_str());
  float x=LookGet(people.person.look,v.id);
  const char* format=v.unit=="cm"?"%.0f cm":v.unit=="years"?"%.0f years":v.high-v.low>10?"%.0f":"%.2f";
  bool changed=ImGui::SliderFloat(("##"+v.label).c_str(),&x,v.low,v.high,format,ImGuiSliderFlags_AlwaysClamp);
  if (!v.tip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s",v.tip.c_str());
  changed|=inspect::Reset(x,v.usual);
  ImGui::PopID();
  if (!changed) return;
  LookSet(people.person.look,v.id,x);
  Moved(app,people);
}

// One group at a time, so that there are only a few sliders on screen.
void Chips(const std::vector<std::string>& names,std::string& chosen)
{
  if (std::find(names.begin(),names.end(),chosen)==names.end() && !names.empty()) chosen=names.front();
  bool first=true;
  for (const auto& n:names) {
    const bool on=n==chosen;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button,ui::kSelectedRow);
    if (ui::ButtonInRow(n.c_str(),std::exchange(first,false))) chosen=n;
    if (on) ImGui::PopStyleColor();
  }
  ImGui::Spacing();
}
std::vector<std::string> Groups(const std::string& tool)
{
  std::vector<std::string> out;
  for (const auto& v:LookValues()) if (v.tool==tool && std::find(out.begin(),out.end(),v.group)==out.end()) out.push_back(v.group);
  return out;
}
void Rows(App& app,PeopleEditor& people,const std::string& tool,const std::string& group)
{
  for (const auto& v:LookValues()) if (v.tool==tool && v.group==group) Row(app,people,v);
}

void Starts(App& app,PeopleEditor& people)
{
  static StartPictures pictures;
  const float gap=ImGui::GetFontSize()*.3f;
  const int columns=6;
  const float wide=std::floor((ImGui::GetContentRegionAvail().x-gap*(columns-1))/columns),high=std::floor(wide*kHigh/kWide);
  auto* draw=ImGui::GetWindowDrawList();
  int n=0;
  for (const auto& start:LookStarts()) {
    if (n++%columns) ImGui::SameLine(0,gap);
    const auto a=ImGui::GetCursorScreenPos();
    const ImVec2 b(a.x+wide,a.y+high);
    const bool pressed=ImGui::InvisibleButton(start.id.c_str(),{wide,high});
    draw->AddRectFilled(a,b,ImGui::GetColorU32(ImGui::IsItemHovered()?ui::Rgb(0x343a42):ui::kField),gap);
    if (auto* picture=pictures.Of(start)) draw->AddImage(picture->GetTexRef(),a,b);
    else draw->AddText({a.x+wide*.5f-ImGui::GetFontSize()*.5f,a.y+high*.4f},ImGui::GetColorU32(ui::kTextDim),ICON_LC_USER);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s",start.says.c_str());
    if (!pressed) continue;
    if (people.person.look.made) {
      auto worn=std::move(people.person.look.worn); // she keeps her clothes
      people.person.look=start.look;
      people.person.look.worn=std::move(worn);
      people.Changed(app);
    } else {
      PersonFile next;
      next.name="New person";
      next.look=start.look;
      people.NewPerson(app,std::move(next));
    }
  }
}

// People whose body comes from a file cannot be shaped, only somebody new can.
bool Shapeable(App& app,PeopleEditor& people)
{
  if (people.person.look.made) return true;
  ImGui::TextWrapped("%s has a body from a file. Body and Face shape people who are made here. Click somebody to begin a new person:",people.person.name.c_str());
  ImGui::Spacing();
  Starts(app,people);
  return false;
}

void Body(App& app,PeopleEditor& people)
{
  if (!Shapeable(app,people)) return;
  if (ImGui::CollapsingHeader("Begin with",ImGuiTreeNodeFlags_DefaultOpen)) Starts(app,people);
  ImGui::Spacing();
  auto groups=Groups("Body");
  if (groups.empty()) return;
  Rows(app,people,"Body",groups.front()); // sex, age, height, weight ... always there
  groups.erase(groups.begin());
  ImGui::Separator();
  static std::string group;
  Chips(groups,group);
  Rows(app,people,"Body",group);
}

const char* const kSkin="Skin and eyes";

void Wear(App& app,PeopleEditor& people,const char* label,const std::string& place)
{
  auto& look=people.person.look;
  const auto& items=WearItems();
  if (std::none_of(items.begin(),items.end(),[&](const WearItem& i){return i.place==place;})) return;
  WornItem* worn=nullptr;
  for (auto& w:look.worn) if (const auto* i=FindWear(w.item);i && i->place==place) worn=&w;
  ImGui::PushID(label);
  ui::Label(label);
  if (ImGui::BeginCombo((std::string("##")+label).c_str(),worn?FindWear(worn->item)->name.c_str():"Usual")) {
    for (const auto& i:items) if (i.place==place && ImGui::Selectable(i.name.c_str(),worn && worn->item==i.id)) {
      PutOn(look,i.id,worn?worn->colour:glm::vec3(1));
      people.Changed(app);
    }
    ImGui::EndCombo();
  }
  ImGui::PopID();
}

void SkinAndEyes(App& app,PeopleEditor& people)
{
  auto& look=people.person.look;
  for (const auto& v:LookValues()) if (v.id=="tone") Row(app,people,v);
  if (const auto& skins=LookSkins();!skins.empty()) {
    ui::Label("Skin");
    const char* self="By age and sex";
    if (ImGui::BeginCombo("##Skin",look.skin.empty()?self:ui::DisplayName(look.skin.c_str()).c_str())) {
      if (ImGui::Selectable(self,look.skin.empty())) {look.skin.clear();people.Changed(app);}
      for (const auto& s:skins) if (ImGui::Selectable(ui::DisplayName(s.c_str()).c_str(),look.skin==s)) {look.skin=s;people.Changed(app);}
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("The picture of the skin: pores, spots and lines. The tone goes over it.");
  }
  ImGui::SeparatorText("Eyes");
  bool first=true;
  for (const auto& e:kEyes) {
    if (!std::exchange(first,false)) ImGui::SameLine();
    const float size=ImGui::GetFrameHeight()*1.2f;
    if (ImGui::ColorButton(e.name,{e.colour.r,e.colour.g,e.colour.b,1},ImGuiColorEditFlags_NoTooltip|ImGuiColorEditFlags_NoDragDrop,{size,size})) {
      look.eyes=e.colour;
      Moved(app,people);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s",e.name);
  }
  if (ui::ColorRow("Eye colour",&look.eyes.x)) Moved(app,people);
  if (inspect::Reset(look.eyes,PersonLook{}.eyes)) Moved(app,people);
  Wear(app,people,"Brows","brows");
  Wear(app,people,"Lashes","lashes");
}

void Face(App& app,PeopleEditor& people)
{
  if (!Shapeable(app,people)) return;
  auto& look=people.person.look;
  static float strength=.6f;
  if (ImGui::Button(ICON_LC_DICES " Random face")) {
    look=RandomFace(look,AnySeed(),strength);
    people.Changed(app);
  }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Another face, the body stays. Ctrl+Z brings the old one back.");
  ImGui::SameLine();
  if (ImGui::Button("Plain face")) {
    for (const auto& v:LookValues()) if (v.tool=="Face") LookSet(look,v.id,v.usual);
    people.Changed(app);
  }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("All sliders of the face back to the middle.");
  ui::Label("Strength");
  ImGui::SliderFloat("##Strength",&strength,.05f,1,"%.2f",ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("How far a random face is from the average one.");
  ImGui::Separator();
  auto groups=Groups("Face");
  groups.push_back(kSkin);
  static std::string group;
  Chips(groups,group);
  if (group==kSkin) SkinAndEyes(app,people);
  else Rows(app,people,"Face",group);
}

// ---- dragging in the picture ---------------------------------------------------------------------------------------
struct Grip {
  const char* name;
  const char* value;
  const char* bone;
  glm::vec3 at;        // where it rests
  float gain;          // of the value for one metre
  bool up;
};
// Crown, shoulders, waist and hips of the body as it is now.
std::vector<Grip> Grips(const MeshData& mesh)
{
  const auto& rig=*mesh.skin;
  std::map<std::string,glm::vec3> joint;
  std::vector<bool> trunk;
  for (const auto& j:rig.joints) {
    const auto& name=rig.nodes[j.node].name;
    joint[name]=glm::vec3(glm::inverse(j.inverseBind)[3]);
    trunk.push_back(name=="pelvis" || name.starts_with("spine") || name.starts_with("thigh"));
  }
  if (!joint.contains("upperarm_l") || !joint.contains("pelvis") || !joint.contains("spine_03") || !joint.contains("thigh_l")) return {};
  const float hips=joint["thigh_l"].y-.02f,waist=glm::mix(joint["pelvis"].y,joint["spine_03"].y,.45f);
  float top=0,atHips=.1f,atWaist=.1f;
  for (size_t i=0;i<mesh.vertices.size() && i<rig.influences.size();++i) {
    const auto p=mesh.vertices[i].position;
    top=std::max(top,p.y);
    const auto& in=rig.influences[i];
    const int most=int(std::max_element(in.weight,in.weight+4)-in.weight);
    if (in.joint[most]>=trunk.size() || !trunk[in.joint[most]]) continue;
    if (std::abs(p.y-hips)<.025f) atHips=std::max(atHips,p.x);
    if (std::abs(p.y-waist)<.025f) atWaist=std::max(atWaist,p.x);
  }
  const auto shoulder=joint["upperarm_l"];
  return {{"Drag height","height","head",{0,top,joint["head"].z},100,true},
          {"Drag shoulders","shoulders","clavicle_l",shoulder+glm::vec3(.045f,.02f,0),18,false},
          {"Drag waist","waist","spine_01",{atWaist,waist,joint["spine_01"].z},14,false},
          {"Drag hips","hips","pelvis",{atHips,hips,joint["pelvis"].z},25,false}};
}

void Drag(App& app,PeopleEditor& people,const PeopleEditor::Stage& stage)
{
  const auto* model=people.Model(app);
  const auto* mesh=model?model->Geometry():nullptr;
  if (!people.person.look.made || !mesh || !mesh->skin) return;
  auto& look=people.person.look;
  auto* draw=ImGui::GetWindowDrawList();
  const auto& io=ImGui::GetIO();
  const float unit=ImGui::GetFontSize();
  const bool near=ImGui::IsMouseHoveringRect(stage.min,stage.max,false);
  static float before=0,from=0;
  for (const auto& g:Grips(*mesh)) for (int side=0;side<(g.up?1:2);++side) {
    auto rest=g.at;
    std::string bone=g.bone;
    if (side) {
      rest.x=-rest.x;
      if (bone.ends_with("_l")) bone.back()='r';
    }
    glm::vec3 at;
    ImVec2 p,out;
    if (!people.Posed(app,bone.c_str(),rest,at)) continue;
    const glm::vec3 way=g.up?glm::vec3(0,1,0):glm::vec3(side?-1:1,0,0);
    if (!stage.Point(at,p) || !stage.Point(at+way*.1f,out)) continue;
    const float metre=g.up?(p.y-out.y)*10:(out.x-p.x)*10; // pixels, with the sign of outward
    if (std::abs(metre)<unit*4) continue;                 // seen from the side
    if (p.x<stage.min.x+unit || p.x>stage.max.x-unit || p.y<stage.min.y+unit || p.y>stage.max.y-unit) continue;
    if (g.up) p.y-=unit*.9f;
    ImGui::PushID(side);
    ImGui::SetCursorScreenPos({p.x-unit*.6f,p.y-unit*.6f});
    ImGui::InvisibleButton(g.name,{unit*1.2f,unit*1.2f});
    const bool held=ImGui::IsItemActive(),over=held || ImGui::IsItemHovered();
    if (ImGui::IsItemActivated()) {before=LookGet(look,g.value);from=g.up?io.MousePos.y:io.MousePos.x;}
    if (held) {
      float to=before+(g.up?from-io.MousePos.y:io.MousePos.x-from)/metre*g.gain;
      if (ImGui::IsKeyPressed(ImGuiKey_Escape,false)) {to=before;ImGui::ClearActiveID();}
      if (g.up) to=std::round(to);
      const float now=LookGet(look,g.value);
      LookSet(look,g.value,to);
      if (LookGet(look,g.value)!=now) Moved(app,people);
    }
    ImGui::PopID();
    if (over) ImGui::SetMouseCursor(g.up?ImGuiMouseCursor_ResizeNS:ImGuiMouseCursor_ResizeEW);
    if (!near && !held) continue;
    const auto colour=ImGui::GetColorU32(over?ui::kAccent:ui::Rgb(0xdfe3e8,.75f));
    draw->AddCircleFilled(p,unit*(over?.42f:.3f),colour);
    draw->AddCircle(p,unit*(over?.42f:.3f),ImGui::GetColorU32(ui::Rgb(0x17191c,.8f)),0,1.5f);
    if (!over) continue;
    char text[64];
    const float v=LookGet(look,g.value);
    if (g.up) std::snprintf(text,sizeof(text),"Height %.0f cm",v);
    else std::snprintf(text,sizeof(text),"%s %.2f",g.name+5,v);
    const ImVec2 a(p.x+unit,p.y-unit*.7f);
    const auto size=ImGui::CalcTextSize(text);
    draw->AddRectFilled({a.x-unit*.3f,a.y-unit*.15f},{a.x+size.x+unit*.3f,a.y+size.y+unit*.15f},ImGui::GetColorU32(ui::Rgb(0x17191c,.85f)),unit*.3f);
    draw->AddText(a,ImGui::GetColorU32(ui::kText),text);
  }
}

const bool added=PeopleEditor::Add({.name="Body",.icon=ICON_LC_PERSON_STANDING,.order=10,.panel=Body,.stage=Drag}) &&
                 PeopleEditor::Add({.name="Face",.icon=ICON_LC_SMILE,.order=20,.panel=Face,.face=true});
} // namespace
} // namespace cave
