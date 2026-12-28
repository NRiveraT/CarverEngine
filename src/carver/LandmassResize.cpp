#include <carver/LandmassResize.h>

#include <cmath>

namespace cave::carver {

LandmassFootprint MeasureLandmass(const Shape& s)
{
  if (s.terrain.kind != TerrainKind::Landmass || s.pathPoints.empty()) return {};
  auto lo = s.pathPoints.front(), hi = lo;
  for (const auto& p : s.pathPoints) {
    lo = glm::min(lo, p);
    hi = glm::max(hi, p);
  }
  return {{(lo.x + hi.x) * .5f, 0, (lo.z + hi.z) * .5f}, {hi.x - lo.x, s.terrain.depth, hi.z - lo.z}};
}

const char* ResizeLandmass(Shape& s, glm::vec3 size, glm::ivec3 moving)
{
  if (!s.Editable()) return "This layer is hidden or locked.";
  if (s.terrain.kind != TerrainKind::Landmass || s.attach.kind != AttachKind::None || s.pathPoints.size() < 3)
    return "Select a free Landmass with a closed outline.";
  const auto old = MeasureLandmass(s);
  if (!(size.x > 0 && size.z > 0 && old.size.x > 0 && old.size.z > 0))
    return "Width and length must be positive.";
  if (!(size.y >= TerrainField::minDepth && size.y <= TerrainField::maxDepth))
    return "Depth must be between 0.25 and 256 m.";

  const auto rotation = RotationFromEulerDeg(s.rotationDeg);
  const glm::vec3 scale(size.x / old.size.x, 1, size.z / old.size.z);
  const bool planar = scale != glm::vec3(1);
  const auto anchor = old.center - .5f * glm::vec3(moving.x, 0, moving.z) * old.size;
  auto origin = s.pos + rotation * (anchor - scale * anchor);
  if (moving.y > 0) origin.y += size.y - old.size.y;

  // Use the cooker's existing geometric tolerances. Never silently shorten a
  // request to fit a scale preset or write an unbuildable partial edit.
  auto& terrain = s.terrain;
  if (planar) {
    if (!TerrainField::ValidScale(terrain.domainScale * scale))
      return "Outside the terrain sampling scale range.";
    if (!(std::abs(rotation[1].y) > TerrainField::minPlanDeterminant))
      return "The footprint is edge-on to the ground.";
    for (const auto& o : terrain.overrides)
      if (o.bezier && !(TerrainField::ValidTangent(o.incoming * scale) && TerrainField::ValidTangent(o.outgoing * scale)))
        return "The resize would exceed the path tangent range.";
  }
  auto previous = origin + rotation * (s.pathPoints.back() * scale);
  for (const auto& p : s.pathPoints) {
    const auto world = origin + rotation * (p * scale);
    if (!glm::all(glm::lessThan(glm::abs(world), glm::vec3(TerrainField::worldLimit))))
      return "The outline would leave the terrain coordinate range.";
    if (!(world.y - terrain.noise * terrain.domainScale.y > origin.y - size.y + TerrainField::minGap))
      return "Increase depth below the lowest point of the outline.";
    if (glm::length(glm::vec2(world.x - previous.x, world.z - previous.z)) <= TerrainField::minGap)
      return "Adjacent outline points must remain more than 1 cm apart.";
    previous = world;
  }

  if (size == old.size) return nullptr;
  // Keep the original procedural domain and transform the sculpt grid once.
  // Vertical depth is a base parameter, independent of the relief amplitude.
  if (planar) {
    if (!s.sculpt.Scale(scale)) return "The sculpt grid cannot represent this scale.";
    terrain.LockDomain(s.pos, s.rotationDeg);
    terrain.domainScale *= scale;
    for (auto& p : s.pathPoints) p *= scale;
    for (auto& o : terrain.overrides) {
      o.incoming *= scale;
      o.outgoing *= scale;
    }
  }
  terrain.depth = size.y;
  s.pos = origin;
  return nullptr;
}

} // namespace cave::carver
