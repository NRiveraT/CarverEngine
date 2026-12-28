#pragma once
// The quick way for sliders: the person in the window People follows a value of her look while the mouse is down, without
// a new import. Same points and triangles, new places, normals and joints. When the mouse goes up, the tool calls
// people.Changed(app) and the finished person is made in the background.
#include <live/PeopleEditor.h>

namespace cave {
// In every frame in which a value of people.person.look changed. Does nothing when the model on screen has other parts,
// for example while clothes that were just put on are still being made.
void FollowLook(App& app,PeopleEditor& people);
// Milliseconds the last one took, for checks.
float FollowTime();
} // namespace cave
