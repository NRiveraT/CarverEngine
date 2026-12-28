// What grows on the land: the places for it, kept in step with the finished rock, and its controls.
#include "CarverEditor.h"
#include <engine/App.h>
#include <live/EditorUi.h>
#include <imgui.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_timer.h>

namespace cave {
using namespace carver;

namespace {
// One click for a preset, then the few numbers people change. Everything else is under one fold.
void PlantControls(PlantCover& c,bool level)
{
  ImGui::PushID("plants");
  const float gap=ImGui::GetStyle().ItemInnerSpacing.x,room=ImGui::GetContentRegionAvail().x;
  constexpr int columns=3;
  const float wide=std::floor((room-gap*(columns-1))/columns);
  int at=0;
  const auto choice=[&](const char* name,const char* value,const char* hint) {
    if (at++%columns) ImGui::SameLine(0,gap);
    const bool on=c.preset==value;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button,ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(name,{wide,0})) c.preset=value;
    if (on) ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s",hint);
  };
  if (!level) choice("As the level","","Grow what World Settings > Plants says for the whole level");
  choice("None",level ? "" : "None","Bare ground");
  for (const auto& p:PlantPresets()) choice(p.name,p.name,p.hint);
  if (const auto* preset=PlantCover::Find(c.preset)) {
    const auto look=preset->look;
    float amount=c.amount*100,flowers=c.flowers*100,metres=look.height*c.height;
    if (ImGui::SliderFloat("Amount",&amount,10,200,"%.0f %%",ImGuiSliderFlags_AlwaysClamp)) c.amount=amount/100;
    if (ImGui::SliderFloat("Height",&metres,look.height*.3f,look.height*3,"%.2f m",ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_Logarithmic)) c.height=metres/look.height;
    if (ImGui::SliderFloat("Flowers",&flowers,0,300,"%.0f %%",ImGuiSliderFlags_AlwaysClamp)) c.flowers=flowers/100;
    // What the slider shows is the look itself, what is saved is the difference to the preset.
    float wild=std::clamp(look.wild+c.wild,0.f,1.f),dry=c.dry;
    if (ImGui::SliderFloat("Wildness",&wild,0,1,wild<.15f ? "even as a lawn" : wild>.85f ? "wild bunches" : "%.2f",ImGuiSliderFlags_AlwaysClamp)) c.wild=wild-look.wild;
    if (ImGui::SliderFloat("Season",&dry,-1,1,dry<-.3f ? "fresh green" : dry>.3f ? "dry" : "as the preset",ImGuiSliderFlags_AlwaysClamp)) c.dry=dry;
    if (ImGui::TreeNode("Where they grow")) {
      float steepest=c.steepest>0 ? c.steepest : look.slope.y;
      if (ImGui::SliderFloat("Steepest ground",&steepest,5,80,"%.0f deg",ImGuiSliderFlags_AlwaysClamp)) c.steepest=steepest;
      ImGui::SetItemTooltip("Nothing grows on ground steeper than this. Up to 14 degrees less it gets thinner.");
      float lowest=c.heights.x,highest=c.heights.y;
      if (ImGui::DragFloat("Lowest height",&lowest,.1f,-10000,highest,lowest<=-10000 ? "no limit" : "%.1f m",ImGuiSliderFlags_AlwaysClamp)) c.heights.x=lowest<=-9999 ? -10000 : lowest;
      if (ImGui::DragFloat("Highest height",&highest,.1f,lowest,10000,highest>=10000 ? "no limit" : "%.1f m",ImGuiSliderFlags_AlwaysClamp)) c.heights.y=highest>=9999 ? 10000 : highest;
      ImGui::SetItemTooltip("Heights in the level. Ctrl+click to type one.");
      if (ImGui::Button("Another pattern")) ++c.seed;
      ImGui::SetItemTooltip("The same plants in other places");
      ImGui::TreePop();
    }
    if (c.amount!=1 || c.height!=1 || c.flowers!=1 || c.wild!=0 || c.dry!=0 || c.steepest!=0) {
      if (ImGui::Button("Back to the preset")) {
        const auto before=c;
        c={};
        c.preset=before.preset;
        c.seed=before.seed;
        c.heights=before.heights;
      }
      ImGui::SetItemTooltip("Undo every change to %s",preset->name);
    }
  }
  ImGui::PopID();
}
} // namespace

void CarverEditor::LandPlants(Shape& land)
{
  if (ImGui::CollapsingHeader("Plants",ImGuiTreeNodeFlags_DefaultOpen)) PlantControls(land.terrain.plants,false);
}

void CarverEditor::LevelPlants(App& app)
{
  if (!ImGui::CollapsingHeader("Plants",ImGuiTreeNodeFlags_DefaultOpen)) return;
  auto& plants=app.scene.render.plants;
  ImGui::TextWrapped("For all land that does not choose its own in its details.");
  PlantControls(plants.cover,true);
  ImGui::SeparatorText("Wind");
  ImGui::PushID("wind");
  ImGui::SliderFloat("Blows to",&plants.windDeg,0,360,"%.0f deg",ImGuiSliderFlags_AlwaysClamp);
  ImGui::SetItemTooltip("0 is +Z, 90 is +X");
  ImGui::SliderFloat("Speed",&plants.windSpeed,0,15,plants.windSpeed<.05f ? "calm" : "%.1f m/s",ImGuiSliderFlags_AlwaysClamp);
  ImGui::SliderFloat("Gusts",&plants.gusts,0,1,"%.2f",ImGuiSliderFlags_AlwaysClamp);
  ImGui::SetItemTooltip("How uneven the wind is");
  ImGui::PopID();
}

void CarverEditor::UpdatePlants(App& app)
{
  PlantPlaces::World world;
  world.layout=&layout_;
  world.scene=&app.scene;
  world.field=mesher_.LastSdf();
  world.revision=rockBuilds_;
  world.eye=app.camera.position;
  world.rock=[&](std::vector<PlantPlaces::Rock>& all) {
    for (const auto& [key,chunk]:mesher_.Chunks()) all.push_back({key,&chunk,rockRevision_[key]});
  };
  // As with the rock itself: a run of a few frames cannot wait for work in the background.
  if (app.options.offscreenSize.x || app.options.tileCheck>=0) {
    const auto made=plants_->Made();
    const auto begin=SDL_GetTicksNS();
    plants_->Finish(world);
    if (plants_->Made()!=made) SDL_Log("Plants found their places on %zu squares in %.0f ms, %.1f ms of work each",
                                       plants_->Made()-made,double(SDL_GetTicksNS()-begin)*1e-6,plants_->Milliseconds());
  }
  else plants_->Update(world);
  app.renderer.plants.ground=plants_->Ground();
}

} // namespace cave
