#pragma once
#include <carver/Checks.h>
#include <carver/CaveMesh.h>

namespace cave {
struct Scene;
namespace carver {
// Snapshot of the most recent manual check. The caller supplies the
// successfully compiled SDF for the same revision of the authored level.
std::vector<CheckIssue> CheckWorld(const Scene&,const Layout&,const CaveSdf*,const PlayerDims&,const ChunkMap* chunks=nullptr);
}
}
