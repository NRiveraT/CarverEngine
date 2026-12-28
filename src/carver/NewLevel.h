#pragma once
// What a level begins with when somebody makes a new one.
#include <string>

namespace cave {
struct Scene;
namespace carver {
struct Layout;

enum class NewLevel { Yard, Empty };

// The level that new levels are copies of. It is an ordinary level: whoever changes and saves it changes what new ones begin with.
std::string TemplateLevel();  // full path of levels/Template, without its endings

// Yard: the copy. Empty: a floor of 40 x 40 m with a line every metre, sun and sky. `player` is who walks there, the name of a player
// or person as in Scene::playerActor. Empty: the usual player of the project.
// When the test yard cannot be read, the level is an empty one, and the text that comes back says so.
std::string MakeNewLevel(NewLevel kind, const std::string& player, Scene& scene, Layout& layout, const std::string& yard = TemplateLevel());
}  // namespace carver
}  // namespace cave
