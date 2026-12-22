#include "LocalShadows.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace cave {

int LocalShadows::Add(const Light& light)
{
  if (!light.enabled || !light.castShadows || light.intensity <= 0 || light.range <= 0) return 0;
  const bool spot = light.type == LightType::Spot;
  const int count = spot ? 1 : 6;
  const bool large = spot && spots < Large;
  if (!large && Large + small + count > Capacity) {
    ++skipped;
    return 0;
  }
  const int first = large ? spots : Large + small;
  if (large) ++spots;
  else small += count;

  // Two guard texels protect the filter across cube seams and cone edges.
  const int pixels = large ? 512 : 256;
  const float halfAngle = spot ? glm::radians(std::clamp(light.spotAngleDeg, 1.f, LightSettings::maxSpotAngle) * .5f)
                               : glm::radians(45.f);
  const float slope = std::tan(halfAngle) * pixels / (pixels - 4);
  const float range = std::max(light.range, .01f);
  const auto projection = glm::perspectiveRH_ZO(2.f * std::atan(slope), 1.f, std::min(.025f, range * .01f), range);
  // Matches the dominant-axis selection in mesh.hlsl.
  constexpr glm::vec3 axes[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};
  const auto rotation = RotationMatrix(light.rotationDeg);
  for (int i = 0; i < count; ++i) {
    const auto direction = spot ? -rotation[2] : axes[i];
    const auto up = spot ? rotation[1] : (i == 2 || i == 3 ? glm::vec3(0,0,1) : glm::vec3(0,1,0));
    auto& face = faces[first + i];
    const auto view = glm::lookAtRH(glm::vec3(0), direction, up);
    face.projection = projection * glm::translate(view, -light.position);
    const int slot = first + i - Large;
    const int x = large ? first * pixels : (slot % 8) * pixels;
    const int y = large ? 0 : 512 + (slot / 8) * pixels;
    face.tile = glm::vec4(x, y, pixels, 2.f * slope / pixels);
  }
  return first + 1;
}
}  // namespace cave
