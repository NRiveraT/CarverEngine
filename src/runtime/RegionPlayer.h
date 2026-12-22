#pragma once
#include <engine/App.h>
#include <carver/Layout.h>

namespace cave {
// Create this layer only for a standalone streamed session. The ordinary
// editor owns the source layout and never needs a region sidecar.
std::unique_ptr<RuntimeTerrain> MakeRegionPlayer(carver::Layout&& layout);
}
