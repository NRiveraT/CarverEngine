#pragma once
#include <engine/App.h>
#include <carver/Layout.h>

namespace cave {
// Standalone Play builds the full saved layout in memory. Only explicit
// streaming reads a region package. Editor Play keeps its editable source.
std::unique_ptr<RuntimeTerrain> MakeLevelPlayer(carver::Layout&& layout);
std::unique_ptr<RuntimeTerrain> MakeRegionPlayer(carver::Layout&& layout);
}
