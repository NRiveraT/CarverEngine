// The tool Life of the window People: what a person does besides her moves. The same rows stand on the card Tune.
#include <live/Icons.h>
#include <live/MovePanel.h>
#include <live/PeopleEditor.h>

#include <imgui.h>

namespace cave {
namespace {

void Life(App& app, PeopleEditor& people)
{
  ImGui::TextWrapped("The person in the picture looks at you: turn the picture and the eyes follow. Feet on stairs and slopes show in Play.");
  if (people.move != "idle" && ImGui::Button("Let the person stand")) people.move = "idle";
  static const LifeSettings usual;
  if (LifeRows(people.person.life, usual)) people.Changed(app);
}

const bool added = PeopleEditor::Add({.name = "Life", .icon = ICON_LC_HEART_PULSE, .order = 100, .panel = Life, .life = true, .face = true});

}  // namespace
}  // namespace cave
