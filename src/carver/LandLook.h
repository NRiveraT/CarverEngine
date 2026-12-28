#pragma once
#include "LandShape.h"

namespace cave::carver {

// A look: rock, relief, cover and plants of finished land, and the outline a new one starts with.
struct LandLook {
  const char* name;
  const char* help;
  std::vector<glm::vec2> outline;  // of a new one, metres around the click
  float rise = 0, below = 1;       // its top above the clicked ground, and how far it goes on below it
  RockPattern pattern = RockPattern::None;
  float tilt = 8;
  float edges = 0, join = 0;       // metres. Rock with a set takes both from the size of its blocks instead
  float base = 0;                  // metres that its foot is wider
  float noise = 0, frequency = .12f;
  MountainRelief relief;
  const char* top = "";
  PlantCover plants;
};
// The first entry uses the existing plain Landmass tool, including its dimensions.
// A look sets ordinary editable fields. No preset index is stored in a level.
const std::vector<LandLook>& LandLooks();
bool CanUseLandLook(const Shape&);
int LookOf(const Shape&,float voxel); // -1 for a custom combination or a solved mountain
const char* LandLookName(const Shape&,float voxel);

// A new shape for the placement preview. Only committing placement adds materials.
Shape MakeLand(const LandLook&,glm::vec3 ground,float voxel);
// Apply to an existing outline, preserving its transform, footprint, depth, strokes,
// per-point overrides and identity. Return the reason on failure, leaving both inputs intact.
std::string SetLandLook(Scene&,const Layout&,Shape&,const LandLook&);

} // namespace cave::carver
