// Mountains that are solved from drawn lines and a few values (src/land): placing one, its values, and what the solver is doing.
#include "CarverEditor.h"

#include <carver/LandLook.h>
#include <carver/LandStore.h>
#include <carver/Mountain.h>
#include <engine/InputScript.h>
#include <land/LandPlan.h>
#include <live/EditorUi.h>
#include <live/LiveEditor.h>

#include <SDL3/SDL_misc.h>
#include <imgui.h>
#include <im3d.h>

#include <filesystem>

namespace cave {

using namespace carver;

namespace {
constexpr const char* kMountain = "cave.mountain.";
}

const land::Preset* CarverEditor::MountainFromId(const std::string& id)
{
  if (!id.starts_with(kMountain)) return nullptr;
  const size_t i = size_t(std::atoi(id.c_str() + std::string_view(kMountain).size()));
  return i < land::Presets().size() ? &land::Presets()[i] : nullptr;
}

std::string CarverEditor::MountainId(const land::Preset& preset) { return kMountain + std::to_string(&preset - land::Presets().data()); }

void CarverEditor::Say(std::string text)
{
  if (precisionEditor_) precisionEditor_->status_ = text;
  status_ = std::move(text);
}

// Where a new mountain stands: on the ground under the mouse, or level with the world in front of the camera, but not around it.
glm::vec3 CarverEditor::MountainSpot(const App& app, float size, bool hit, glm::vec3 at) const
{
  if (hit) return at;
  auto ahead = app.camera.Forward();
  ahead.y = 0;
  ahead = glm::dot(ahead, ahead) > 1e-6f ? glm::normalize(ahead) : glm::vec3(0, 0, -1);
  const auto p = app.camera.position + ahead * (size * .8f);
  return {std::round(p.x), 0, std::round(p.z)};
}

void CarverEditor::AddMountain(App& app, const land::Preset& preset, glm::vec3 at)
{
  if (!layout_.CanAddBrushes(1, 0)) { status_ = "Carver layer or primitive limit reached."; return; }
  const auto news = DressLevel(app.scene, layout_, preset);
  AddShape(app, MakeMountain(preset, at));
  LandStore::Name(layout_, app.options.scenePath);
  ViewMountain(app, preset, at);
  if (!news.empty()) Say(news);
}

void CarverEditor::ViewMountain(App& app, const land::Preset& preset, glm::vec3 at)
{
  if (app.camera.Orthographic()) return;
  // Step back until all of it is in view, keeping the direction.
  const float size = land::LandPlan::Read(preset.text).size;
  auto ahead = app.camera.Forward();
  ahead.y = 0;
  if (glm::dot(ahead, ahead) > 1e-6f) app.camera.position = at - glm::normalize(ahead) * (size * .95f) + glm::vec3(0, size * .42f, 0);
  app.camera.pitchDeg = -20;
}

// "Shape" of a landmass in Details: which land it is, and the lands it can become.
bool CarverEditor::LandShapeRow(App& app, Shape& s)
{
  const auto& all = LandChoices();
  const int now = ChoiceOf(s);
  const LandChoice* chosen = nullptr;
  if (ImGui::BeginCombo("Shape", now < 0 ? "Own lines" : all[size_t(now)].name)) {
    for (const auto& choice : all) {
      const bool is = now >= 0 && &choice == &all[size_t(now)];
      if (ImGui::Selectable(choice.name, is) && !is) chosen = &choice;
      ImGui::SetItemTooltip("%s.", choice.help);
    }
    ImGui::EndCombo();
  }
  ScriptItems::Note("Shape");
  // What a choice replaces is said before it is made: the heights and what they are made from, nothing else of the
  // land, and what a mountain brings to its level.
  ImGui::SetItemTooltip("%s\nA mountain may also give the whole level coarser steps of rock, its rock and its snow. The status line says what, "
                        "and Ctrl+Z takes that back too.",
                        now < 0  ? "A mountain solved from lines of its own, in its text file.\nAnother shape replaces them. Everything else of "
                                   "the land stays. Ctrl+Z brings them back."
                        : now > 0 ? "How the heights of this land come about.\nDrawn outline takes the mountain away and keeps its square. Another "
                                    "mountain replaces this one. Everything else of the land stays. Ctrl+Z brings it back."
                                  : "How the heights of this land come about.\nA ready mountain replaces the outline, the edges of its points and "
                                    "the ridge with its own. Everything else of the land stays. Ctrl+Z brings them back.");
  if (!chosen) return false;
  std::string news;
  if (auto reason = SetLandShape(app.scene, layout_, s, *chosen, news); !reason.empty()) {
    Say(std::move(reason));
    return false;
  }
  pathPoint_ = -1;
  if (chosen->solved) {
    LandStore::Name(layout_, app.options.scenePath);  // a mountain has files of its own
    ViewMountain(app, *chosen->solved, s.pos);
  }
  // What changed for the whole level comes first: the line may be longer than the bar.
  std::string text = news.empty() ? std::string() : news + " ";
  text += s.name + (chosen->solved ? std::string(" is ") + chosen->name + " now. Ctrl+Z brings back what it was."
                                   : std::string(" is drawn land now, on the square of the mountain. Ctrl+Z brings the mountain back."));
  Say(std::move(text));
  return true;
}

int CarverEditor::LandLookCombo(const char* label,int current,bool placing)
{
  const auto& looks=LandLooks();
  const char* hint=placing
      ? "Sets the starting outline, depth, rock, relief and plants for new drawn land."
      : "Replaces rock, edges, join, base expansion, noise, relief, detail, material and plants. Keeps dimensions, outline and sculpt strokes.";
  int chosen=current;
  if (ImGui::BeginCombo(label,current<0 ? "Custom" : looks[size_t(current)].name)) {
    for (size_t i=0;i<looks.size();++i) {
      const auto& look=looks[i];
      if (ImGui::Selectable(look.name,current==int(i))) chosen=int(i);
      ImGui::SetItemTooltip("%s.\n%s",look.help,hint);
    }
    ImGui::EndCombo();
  }
  ScriptItems::Note("Look");
  ImGui::SetItemTooltip("%s",hint);
  return chosen;
}

bool CarverEditor::LandLookRow(App& app,Shape& s)
{
  if (!CanUseLandLook(s)) return false;
  const int current=LookOf(s,layout_.params.voxelSize);
  const int chosen=LandLookCombo("Look",current,false);
  if (chosen==current) return false;
  const auto& look=LandLooks()[size_t(chosen)];
  if (auto reason=SetLandLook(app.scene,layout_,s,look); !reason.empty()) {
    Say(std::move(reason));
    return false;
  }
  Say(s.name+" uses "+look.name+". Ctrl+Z restores its previous settings.");
  return true;
}

void CarverEditor::UpdateMountains(App& app, bool dragging)
{
  if (std::any_of(layout_.shapes.begin(), layout_.shapes.end(), [](const Shape& s) { return !s.terrain.relief.plan.empty(); }))
    LandStore::Name(layout_, app.options.scenePath);  // a copy of a mountain needs files of its own
  if (landWork_.Update(layout_, dragging)) ++layoutRevision_;
  if (!landWork_.message.empty()) status_ = std::exchange(landWork_.message, {});
}

void CarverEditor::MountainSection(App& app, Shape& s)
{
  auto& r = s.terrain.relief;
  ImGui::SeparatorText("Mountain");
  const auto state = landWork_.Of(r);
  using State = LandWork::Status;
  switch (state.state) {
  case State::Running:
  case State::Waiting:
    ImGui::ProgressBar(state.done, ImVec2(-ImGui::CalcTextSize("Stop").x - 4 * ImGui::GetStyle().FramePadding.x, 0), state.text.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Stop")) landWork_.Cancel();
    ImGui::SetItemTooltip("Keep the mountain as it looks now.");
    break;
  case State::Stopped:
    ImGui::TextWrapped("Stopped. The rock does not follow the values yet.");
    if (ImGui::Button("Go on")) landWork_.Resume();
    break;
  case State::Broken:
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, .58f, .18f, 1));
    ImGui::TextWrapped("%s", state.text.c_str());
    ImGui::PopStyleColor();
    break;
  case State::Done:
    if (const auto* check = landWork_.Measured(r)) {
      ImGui::TextDisabled("Highest point %.0f m. Made in %.0f s.", check->highest, check->seconds);
      for (const auto& p : check->Problems()) ImGui::TextWrapped("%s", p.c_str());
    } else ImGui::TextDisabled("Highest point %.0f m.", LandStore::For(r)->highest);
  }

  land::LandPlan plan;
  try { plan = land::LandPlan::Read(r.plan); }
  catch (const std::invalid_argument&) { return; }  // said above
  const auto before = plan;
  const auto value = [&](const char* label, const char* name) {
    for (const auto& v : land::LandPlan::Values()) {
      if (std::string_view(v.name) != name) continue;
      if (v.whole) ImGui::DragInt(label, &(plan.*v.whole), 1, int(v.low), int(v.high), "%d", ImGuiSliderFlags_AlwaysClamp);
      else ImGui::SliderFloat(label, &(plan.*v.number), v.low, v.high, "%.2f", ImGuiSliderFlags_AlwaysClamp);
      std::string help = v.help;
      help[0] = char(std::toupper(help[0]));
      ImGui::SetItemTooltip("%s.", help.c_str());
    }
  };
  value("Rain", "rain");
  value("Crumble", "crumble");
  value("Settle", "settle");
  value("Patchy", "patchy");
  value("Layers", "layers");
  if (ImGui::TreeNode("More##mountain")) {
    value("Round", "round");
    value("Seed", "seed");
    value("Layer height", "layerheight");
    value("Tilt", "tilt");
    value("Border", "edge");
    ImGui::TreePop();
  }
  if (!(plan == before)) r.plan = plan.Write(r.plan);

  const auto file = LandStore::TextFile(r);
  const auto name = std::filesystem::path(file).filename().string();
  if (ImGui::Button("Open text file")) {
    std::string error;
    // The editor brings the file up to date first, but not while the level on screen is another one than its files
    // hold: opened from its backup, or with a text that has a mistake. Then the file is the only copy of what it holds.
    const bool ours = levelMessage_.empty() || !std::filesystem::exists(file);
    if (ours && !LandStore::SaveText(r, error)) status_ = error;
    // A scripted run starts no program on the desk of whoever works at this machine.
    else if (app.options.offscreen || app.options.exitAfterFrames) status_ = "A scripted run opens no program for " + name + ".";
    else if (!SDL_OpenURL(("file:///" + std::filesystem::path(file).generic_string()).c_str())) status_ = "No program opens " + file + ".";
  }
  ImGui::SetItemTooltip("%s\nLines and values as text. Save it there and the mountain here follows.", name.c_str());
}

}  // namespace cave
