#pragma once

namespace cave::ui {

// Small line drawings for things that can be placed (Lucide-like strokes).
enum Pictogram {
  kPicChamber, kPicPassage, kPicWallPath, kPicPassageWall,
  kPicSkylight, kPicAlcove, kPicRoom, kPicShaft, kPicPillar, kPicBoulder, kPicArch, kPicEmpty,
  kPicPointLight, kPicSpotLight, kPicBox, kPicSphere, kPicCylinder, kPicPlane,
  kPicCapsule, kPicCone, kPicEllipsoid, kPicTorus, kPicPath,
  kPicStairs, kPicBuiltRoom, kPicDoor, kPicFog, kPicProbe, kPicPlayer, kPicLand, kPicRoad, kPicMountain, kPicHills,
  kPicFlag, kPicSpring, kPicGate, kPicFire, kPicSpikedBall, kPicWater, kPicSea,
  kPicCount
};

}  // namespace cave::ui
