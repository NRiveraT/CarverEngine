#pragma once
// The one landmass: the shape of land it has, and what gives it another one. Nothing of this is stored in a level: the
// shape follows from what a land holds.
#include "Layout.h"
#include <land/LandPlan.h>

#include <string>
#include <vector>

namespace cave { struct Scene; }

namespace cave::carver {

// How the heights of a landmass come about. A land that holds the plan of the solver is solved.
enum class LandShape { Drawn, Solved };
inline LandShape ShapeOf(const TerrainSettings& t) { return t.relief.plan.empty() ? LandShape::Drawn : LandShape::Solved; }

// What "Shape" offers: the outline you draw, then the lands of the solver by their names.
struct LandChoice {
  const char* name;
  const char* help;
  const land::Preset* solved = nullptr;  // null: drawn
};
const std::vector<LandChoice>& LandChoices();
// Which of them a land is, or -1: solved from lines of its own.
int ChoiceOf(const Shape& land);

// Gives a land another shape. A shape says how the heights of a land come about, so this replaces what the heights are
// made from and nothing else. The land keeps its number, name, layer, order, place, turn, depth, material, plants,
// rock set, base, join, noise, fine detail and strokes.
// - A ready mountain: the outline becomes the square of that mountain around the middle of the outline the land had,
//   in the land's own frame, so that the mountain is turned as the land is. The edges that hung on the old points go
//   with them, and the relief is the mountain's. A mountain keeps its files. The level gets what placing that mountain
//   in it without this land would have given it, and `news` says what that changed for the rest of the level.
// - The drawn outline: the land keeps its outline and loses its mountain. The level keeps what the mountain brought.
// A land that has the shape already stays as it is. Returns the reason when the land cannot take the shape, and then
// nothing has changed, or an empty text.
std::string SetLandShape(Scene&, Layout&, Shape& land, const LandChoice&, std::string& news);

} // namespace cave::carver
