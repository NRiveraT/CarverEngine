#pragma once
#include <string>

namespace cave {
class App;
namespace carver { class RegionCook; class CaveSdf; }

// Call once while opening a standalone level, after model resolution and
// before game actors move. Returns a short status for the streaming overlay.
std::string RestoreRegionLighting(App&,const carver::RegionCook&,const carver::CaveSdf*);
} // namespace cave
