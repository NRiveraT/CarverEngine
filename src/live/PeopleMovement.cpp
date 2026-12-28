// The tools Movement and Camera of the window People. The rows are the ones of the card Tune (MovePanel.h).
#include <live/Icons.h>
#include <live/MovePanel.h>
#include <live/PeopleEditor.h>

#include <imgui.h>

namespace cave {
namespace {

SetPicker sets;

void Head(App& app, PeopleEditor& people)
{
  ImGui::TextWrapped("These are the values the person has as the player. Try them: press Play in a level, then F2.");
  if (sets.Rows(people.person.movement, people.person.camera)) people.Changed(app);
}
void Movement(App& app, PeopleEditor& people)
{
  Head(app, people);
  static const CharacterMovement usual = PersonMovement();
  if (MovementRows(people.person.movement, usual)) people.Changed(app);
}
void Camera(App& app, PeopleEditor& people)
{
  Head(app, people);
  static const PlayerCamera usual = PersonCamera();
  if (CameraRows(people.person.camera, usual)) people.Changed(app);
}

const bool added = PeopleEditor::Add({"Movement", ICON_LC_GAUGE, 80, Movement}) && PeopleEditor::Add({"Camera", ICON_LC_CAMERA, 90, Camera});

}  // namespace
}  // namespace cave
