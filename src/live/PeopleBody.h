#pragma once
// The tools Body and Face of the window People, for people made of values (game/PersonLook.h). The sliders come from
// LookValues, so a new one shows up by itself.
#include <game/PersonLook.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cave {
// Ready adults to begin with.
struct LookStart { std::string id,says; PersonLook look; };
const std::vector<LookStart>& LookStarts();
// Who stands there after New person.
PersonLook FirstLook();
uint32_t AnySeed();
} // namespace cave
