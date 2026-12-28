#include "OwnModel.h"

#include <engine/App.h>
#include <engine/Paths.h>
#include <engine/scene/Content.h>
#include <game/Person.h>
#include <live/EditorUi.h>
#include <live/Icons.h>
#include <live/PeopleEditor.h>
#include <live/PersonPicture.h>

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_timer.h>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>

namespace cave {
namespace {
namespace fs=std::filesystem;
constexpr int kWide=224,kHigh=336;

std::string Kind(const fs::path& path)
{
  auto kind=path.extension().string();
  for (auto& c:kind) c=char(std::tolower((unsigned char)c));
  return kind;
}
bool Direct(const fs::path& path) { const auto k=Kind(path); return k==".glb" || k==".vrm"; }

// The dialog answers on another thread.
struct { std::mutex mutex; std::string path; } chosen;
void SDLCALL Chosen(void*,const char* const* files,int)
{
  std::lock_guard lock(chosen.mutex);
  if (files && files[0]) chosen.path=files[0];
}
} // namespace

fs::path FindBlender()
{
  std::error_code ec;
  if (const char* named=std::getenv("BLENDER");named && fs::is_regular_file(named,ec)) return named;
  std::pair<std::vector<int>,fs::path> best;
  for (const char* root:{std::getenv("ProgramFiles"),std::getenv("ProgramW6432")}) if (root)
    for (fs::directory_iterator it(fs::path(root)/"Blender Foundation",ec),end;!ec && it!=end;it.increment(ec)) {
      const auto exe=it->path()/"blender.exe";
      std::error_code none;
      if (!fs::is_regular_file(exe,none)) continue;
      std::vector<int> version;
      const auto name=it->path().filename().string();
      for (size_t i=0;i<name.size();++i) if (std::isdigit((unsigned char)name[i])) {
        version.push_back(std::atoi(name.c_str()+i));
        while (i<name.size() && std::isdigit((unsigned char)name[i])) ++i;
      }
      if (version>best.first) best={version,exe};
    }
  if (!best.second.empty()) return best.second;
  if (const char* root=std::getenv("ProgramFiles(x86)")) if (const auto exe=fs::path(root)/"Steam/steamapps/common/Blender/blender.exe";fs::is_regular_file(exe,ec)) return exe;
  if (const char* all=std::getenv("PATH")) {
    std::istringstream in(all);
    for (std::string part;std::getline(in,part,';');) if (const auto exe=fs::path(part)/"blender.exe";!part.empty() && fs::is_regular_file(exe,ec)) return exe;
  }
  return {};
}

bool RunBlender(const std::string& script,const std::vector<std::string>& arguments,const std::string& proof,std::string& error,std::atomic<bool>* cancel)
{
  const auto blender=FindBlender();
  if (blender.empty()) {error="Blender is not on this computer.";return false;}
  std::vector<std::string> words{blender.string(),"-b","--factory-startup","--disable-autoexec","--python-exit-code","1","-P",
                                 (ProjectRoot()/"tools"/"characters"/script).string(),"--"};
  words.insert(words.end(),arguments.begin(),arguments.end());
  std::vector<const char*> line;
  for (const auto& w:words) line.push_back(w.c_str());
  line.push_back(nullptr);
  const auto setup=SDL_CreateProperties();
  SDL_SetPointerProperty(setup,SDL_PROP_PROCESS_CREATE_ARGS_POINTER,line.data());
  SDL_SetNumberProperty(setup,SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,SDL_PROCESS_STDIO_NULL);
  SDL_SetNumberProperty(setup,SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,SDL_PROCESS_STDIO_APP);
  SDL_SetBooleanProperty(setup,SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN,true);  // no black window, but no exit code either
  SDL_SetBooleanProperty(setup,SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN,true);
  auto* process=SDL_CreateProcessWithProperties(setup);
  SDL_DestroyProperties(setup);
  if (!process) {error=std::string("Blender does not start: ")+SDL_GetError();return false;}
  std::string said;
  int code=-1;
  auto* out=SDL_GetProcessOutput(process);
  const auto start=SDL_GetTicks();
  char text[4096];
  bool stopped=false;
  for (;;) {
    size_t n=0;
    while (out && (n=SDL_ReadIO(out,text,sizeof(text)))>0) said.append(text,n);
    if (SDL_WaitProcess(process,false,&code)) break;
    if ((cancel && cancel->load()) || SDL_GetTicks()-start>300000) {SDL_KillProcess(process,true);SDL_WaitProcess(process,true,&code);stopped=true;break;}
    SDL_Delay(30);
  }
  while (out) {const size_t n=SDL_ReadIO(out,text,sizeof(text));if (!n) break;said.append(text,n);}
  SDL_DestroyProcess(process);
  if (stopped) {error=cancel && cancel->load()?"Stopped.":"Blender needed more than five minutes.";return false;}
  if (said.starts_with(proof) || said.find("\n"+proof)!=std::string::npos) return true;
  // The last line that says something.
  error="Blender could not do it.";
  std::istringstream in(said);
  for (std::string row;std::getline(in,row);) if (row.find("Error")!=std::string::npos || row.starts_with("CANNOT") || row.starts_with("NO MESH") || row.starts_with("REFUSED")) error="Blender says: "+row;
  SDL_Log("%s",said.c_str());
  return false;
}

OwnModel::~OwnModel()
{
  if (stop_) *stop_=true;
  if (job_.valid()) job_.wait();
}

bool OwnModel::Knows(const std::string& path)
{
  const auto k=Kind(path);
  return Direct(path) || k==".fbx" || k==".blend" || k==".gltf" || k==".obj" || k==".dae";
}

void OwnModel::Choose()
{
  static const SDL_DialogFileFilter types[]={{"Model of a person","glb;vrm;fbx;blend;gltf;obj;dae"}};
  SDL_ShowOpenFileDialog(Chosen,nullptr,nullptr,types,1,nullptr,false);
}

void OwnModel::Take(const std::string& path)
{
  if (job_.valid() || asking_) return;
  source_=path;
  name_=fs::path(path).stem().string();
  std::replace(name_.begin(),name_.end(),'_',' ');
  if (name_.empty()) name_="New person";
  if (name_.size()>40) name_.resize(40);
  name_[0]=char(std::toupper((unsigned char)name_[0]));
  seen_={};
  asking_=true;
  opened_=false;
  blender_=!Direct(path);
  stop_=std::make_shared<std::atomic<bool>>(false);
  if (blender_ && FindBlender().empty()) {
    seen_.error=Kind(path)+" files need Blender, which is free, from blender.org. Or open the file in the program it comes from and export it as GLB (glTF binary), then drop that file here.";
    return;
  }
  job_=std::async(std::launch::async,[path,stop=stop_] {
    Seen out;
    try {
      out.glb=path;
      if (!Direct(path)) {
        const auto folder=ProjectRoot()/"assets"/"catalog"/"incoming";
        fs::create_directories(folder);
        out.glb=folder/(fs::path(path).stem().string()+".glb");
        if (!RunBlender("to_glb.py",{path,out.glb.string()},"CONVERTED",out.error,stop.get())) return out;
      }
      ImportProgress progress;
      const auto body=ConvertPerson(out.glb,"Preview","1",{true},out.report,progress);
      out.error=body.error;
      if (out.error.empty()) out.picture=DrawPerson(body.asset,kWide,kHigh,0);
    } catch (const std::exception& e) {out.error=e.what();}
    return out;
  });
}

void OwnModel::Paint(const std::vector<unsigned char>& pixels)
{
  if (pixels.size()!=size_t(kWide*kHigh*4)) return;
  if (picture_) picture_->SetStatus(ImTextureStatus_WantDestroy),picture_->WantDestroyNextFrame=true;
  picture_=IM_NEW(ImTextureData)();
  picture_->Create(ImTextureFormat_RGBA32,kWide,kHigh);
  picture_->UseColors=true;
  std::copy(pixels.begin(),pixels.end(),picture_->Pixels);
  picture_->SetStatus(ImTextureStatus_WantCreate);
  ImGui::RegisterUserTexture(picture_);
}

void OwnModel::Accept(App& app,PeopleEditor& people)
{
  PersonFile person;
  person.name=name_;
  person.rig.own=true;
  const auto file=FreePersonFile(name_);
  try {
    const auto folder=ProjectRoot()/"assets"/"people"/file;
    fs::create_directories(folder);
    fs::copy_file(seen_.glb,folder/(file+".glb"),fs::copy_options::overwrite_existing);
    person.body=file+"/"+file+".glb";
    std::string error;
    if (!SavePerson(file,person,error)) {seen_.error=error;return;}
  } catch (const std::exception& e) {seen_.error=e.what();return;}
  asking_=false;
  people.Open(app,file);
  people.Choose("Rig");
  people.move="walk";
}

void OwnModel::Update(App& app,PeopleEditor& people)
{
  {
    std::string path;
    {std::lock_guard lock(chosen.mutex);path.swap(chosen.path);}
    if (!path.empty()) Take(path);
  }
  if (!asking_) return;
  if (job_.valid() && job_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
    seen_=job_.get();
    Paint(seen_.picture);
  }
  constexpr const char* title="New person from a file";
  if (!std::exchange(opened_,true)) ImGui::OpenPopup(title);
  const float unit=ImGui::GetFontSize();
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),ImGuiCond_Always,{.5f,.5f});
  ImGui::SetNextWindowSize({unit*42,0});
  if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoMove)) {asking_=false;return;}
  const ImVec2 size(unit*15,unit*22.5f),at=ImGui::GetCursorScreenPos();
  auto* draw=ImGui::GetWindowDrawList();
  draw->AddRectFilled(at,{at.x+size.x,at.y+size.y},ImGui::GetColorU32(ui::kField),unit*.35f);
  ImGui::Dummy(size);
  if (!seen_.picture.empty() && picture_) draw->AddImage(picture_->GetTexRef(),at,{at.x+size.x,at.y+size.y});
  else if (job_.valid()) {
    const char* text=blender_?"Blender reads the file ...":"Looking ...";
    const auto w=ImGui::CalcTextSize(text);
    draw->AddText({at.x+(size.x-w.x)*.5f,at.y+size.y*.5f},ImGui::GetColorU32(ui::kTextDim),text);
  }
  ImGui::SameLine(0,unit);
  ImGui::BeginGroup();
  ImGui::PushTextWrapPos(0);
  ImGui::TextDisabled("%s",fs::path(source_).filename().string().c_str());
  ImGui::Spacing();
  const bool seen=!job_.valid() && seen_.error.empty();
  if (job_.valid()) ImGui::TextUnformatted("One moment. You can go on as soon as the picture is there.");
  else if (!seen) {
    ImGui::TextColored(ui::kWarning,"This file cannot become a person.");
    ImGui::Spacing();
    ImGui::TextUnformatted(seen_.error.c_str());
  } else {
    const auto& r=seen_.report;
    if (ui::boldFont) ImGui::PushFont(ui::boldFont,0);
    ImGui::TextUnformatted("Is this a person?");
    if (ui::boldFont) ImGui::PopFont();
    ImGui::Spacing();
    ImGui::TextUnformatted("Name");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##Name of the person",&name_);
    ImGui::Spacing();
    if (!r.skeleton) ImGui::TextUnformatted("The model has no skeleton. Carver makes one and guesses where chin, elbows, wrists, hips, knees and ankles are. You can put the points right afterwards.");
    else if (!r.lacks.empty()) ImGui::TextUnformatted("Some arm or leg bones were not recognised. Carver uses bones of its own until you show the right ones in the tool Rig.");
    else ImGui::Text("%d bones, recognised by %s. Every move of the library plays on them.",int(r.bones.size()),r.named?"their names":"the shape of the skeleton");
    ImGui::Spacing();
    ImGui::Text("Height %.0f cm. Size, front and stance can be changed in the tool Rig.",r.height);
  }
  ImGui::PopTextWrapPos();
  ImGui::Dummy({0,unit});
  bool close=false;
  if (seen) {
    ImGui::BeginDisabled(name_.empty());
    ImGui::PushStyleColor(ImGuiCol_Button,ui::kSelectedRow);
    if (ImGui::Button("This is a person",{unit*10,unit*2.2f})) Accept(app,people);
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    ImGui::SameLine();
  }
  if (ImGui::Button(seen?"No, leave it":job_.valid()?"Stop":"Close",{unit*8,unit*2.2f}) || ImGui::IsKeyPressed(ImGuiKey_Escape,false)) close=true;
  ImGui::EndGroup();
  if (close) {if (stop_) *stop_=true;asking_=false;}
  if (!asking_) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}
} // namespace cave
