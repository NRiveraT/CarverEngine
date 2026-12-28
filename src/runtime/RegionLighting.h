#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace cave {
class App;
namespace carver { class CaveSdf; }

// Call once while opening a standalone level, after model resolution and
// before game actors move. Returns a short status for the streaming overlay.
std::string RestoreRegionLighting(App&,const std::vector<uint8_t>&,const carver::CaveSdf*);
} // namespace cave
