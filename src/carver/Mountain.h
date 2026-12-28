#pragma once
// A ready-made mountain as a landmass, and what a level needs so that it looks like one.
#include "Layout.h"
#include <land/LandPlan.h>
#include <string>

namespace cave { struct Scene; }

namespace cave::carver {

// Its middle stands on `centre`. The heights are solved later, see LandWork.
Shape MakeMountain(const land::Preset&, glm::vec3 centre);
// Metres between two rock samples that a land of this width needs. Finer costs memory and time and shows little more.
float MountainVoxel(float size);
// Install only missing definitions. Existing materials and the world layers stay as authored.
inline constexpr const char* kLandRock="Mountain rock", *kLandGrass="Mountain grass", *kLandScree="Mountain scree";
void AddLandMaterials(Scene&,float width);
inline constexpr const char* kMeadowRock="Meadow rock";
void AddLandSurface(Scene&,const std::string& material);
// Before the mountain is added: its materials, the snow line, and a voxel size that fits its width. Says what changed for the rest of the level.
// `becoming`: a land of the level that turns into this mountain. It does not count as land that was there before.
std::string DressLevel(Scene&, Layout&, const land::Preset&, const Shape* becoming = nullptr);

} // namespace cave::carver
