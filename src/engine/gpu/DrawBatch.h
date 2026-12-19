#pragma once
#include "Renderer.h"

namespace cave {
// Only consecutive ranges on one mesh can share a draw without rebuilding
// indices. Keep transparent order, owner-based GI and cutout bindings intact.
struct DrawBatch {
  const DrawItem* first;
  uint32_t count;

  bool AppendOpaque(const DrawItem& next) {
    const auto& a=*first;
    if (a.mesh!=next.mesh || a.firstIndex+count!=next.firstIndex ||
        !next.IndexCount() || count%3 || next.IndexCount()%3 ||
        a.wireframe || next.wireframe || a.model!=next.model ||
        a.materialName!=next.materialName || a.albedo!=next.albedo ||
        a.projection!=next.projection || a.primitive!=next.primitive ||
        a.surfaceOwner!=next.surfaceOwner || a.cover!=next.cover ||
        a.grid!=next.grid || a.unlit!=next.unlit || a.sealedRock!=next.sealedRock ||
        a.staticSurface!=next.staticSurface || a.solidBehind!=next.solidBehind) return false;
    count+=next.IndexCount();
    return true;
  }
};
}
