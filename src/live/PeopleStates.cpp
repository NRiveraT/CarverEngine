// The tool States in the window People: which move she plays when. The canvas is the one of StatesEditor.h.
#include "PeopleEditor.h"
#include "StatesEditor.h"

#include <live/EditorUi.h>
#include <live/Icons.h>

namespace cave {
namespace {
// Her set, on her body. What is changed in a ready set becomes her own one, the ready set stays for all others.
bool Ready(App& app,PeopleEditor& people)
{
  const auto* model=people.Model(app);
  if (!model || !model->Geometry() || !model->Geometry()->skin) return false;
  if (!Boards().entries.contains(people.person.states)) return false;
  auto& editor=BoardEditor();
  editor.OwnAs(people.file+"_states",people.person.name+" states");
  editor.Use(app,people.person.states,model);
  return true;
}

void Panel(App& app,PeopleEditor& people)
{
  auto& states=people.person.states;
  const auto known=Boards().entries.find(states);
  ImGui::SetNextItemWidth(-1);
  if (ImGui::BeginCombo("##Her states",known==Boards().entries.end()?"Choose states":known->second.name.c_str())) {
    const auto offer=[&](bool ready) {
      for (const auto& [id,set]:Boards().entries) {
        if (IsReady(id)!=ready || !set.modelId.empty()) continue;
        ImGui::PushID(id.c_str());
        if (ImGui::Selectable(set.name.c_str(),id==states) && id!=states) {states=id;people.Changed(app);}
        ImGui::PopID();
      }
    };
    ImGui::TextDisabled("Ready sets");
    offer(true);
    ImGui::Separator();
    ImGui::TextDisabled("Own ones");
    offer(false);
    ImGui::EndCombo();
  }
  ImGui::SetItemTooltip("Which move she plays when. Change a ready set below and it becomes her own.");
  if (!Ready(app,people)) {
    ImGui::TextWrapped(known==Boards().entries.end()?"Her states are not there. Choose others.":"She is just being made.");
    return;
  }
  ImGui::SeparatorText("Try it");
  BoardEditor().Values(app);
  const bool there=people.OpenActor(app,true);
  ImGui::BeginDisabled(!there);
  if (ImGui::Button(ICON_LC_KEYBOARD " Keys and logic")) people.OpenActor(app);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(there?"Opens her window: which key sends a signal, and her logic board (Play Move, On Mark)"
                           :"Make her the player of this level or put her into the level first");
  ImGui::SeparatorText("Change it");
  BoardEditor().Details(app);
}

void Strip(App& app,PeopleEditor& people)
{
  if (!Ready(app,people)) return;
  auto& editor=BoardEditor();
  editor.Bar(app);
  editor.Canvas(app,ImGui::GetContentRegionAvail());
  editor.Keys();
  if (editor.Settle(app) && editor.Id()!=people.person.states) {
    people.person.states=editor.Id();
    people.Changed(app);
  }
}

bool Pose(App& app,PeopleEditor& people,const Skeleton&,std::vector<glm::mat4>& palette)
{
  if (!Ready(app,people)) return false;
  BoardEditor().Playing(people.playing);
  BoardEditor().Step(app,ImGui::GetIO().DeltaTime);
  return BoardEditor().Pose(palette);
}

const bool added=PeopleEditor::Add({"States",ICON_LC_WORKFLOW,70,Panel,nullptr,Strip,Pose,.5f});
}  // namespace
}  // namespace cave
