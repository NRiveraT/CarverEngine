#pragma once
// Drags a dot along a line in the level so that it stays under the mouse: the point of the line that is nearest to the
// ray through the pointer. Seen along the line that point is undefined, there up on the screen means outwards.

#include <engine/App.h>

#include <glm/glm.hpp>

#include <cmath>
#include <optional>

namespace cave {

// How far from `origin` along the unit vector `dir` the nearest point to the ray is. Empty: the ray runs along the line,
// or the point would lie behind the eye.
inline std::optional<float> NearestOnAxis(glm::vec3 origin, glm::vec3 dir, glm::vec3 eye, glm::vec3 ray)
{
  const float b = glm::dot(ray, dir), across = 1.f - b * b;
  if (across < .01f) return std::nullopt;  // less than six degrees between them
  const auto w = origin - eye;
  const float s = (b * glm::dot(ray, w) - glm::dot(dir, w)) / across;
  if (glm::dot(ray, w + dir * s) <= 0) return std::nullopt;
  return s;
}

struct AxisDrag {
  glm::vec3 origin{}, dir{0, 1, 0};
  glm::vec2 start{};
  float grip = 0, travel = 0, metresPerPixel = 0;  // metresPerPixel > 0: seen along the line

  void Begin(const App& app, glm::vec3 at, glm::vec3 along)
  {
    *this = {at, along, app.input.mousePixels};
    glm::vec3 eye, ray;
    app.CursorRay(eye, ray);
    if (const auto s = NearestOnAxis(origin, dir, eye, ray)) {
      grip = *s;
      return;
    }
    const auto side = glm::normalize(glm::cross(ray, std::abs(ray.y) < .9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
    glm::vec2 a, b;
    metresPerPixel = app.WorldToPixels(at, a) && app.WorldToPixels(at + side, b) ? 1.f / std::max(glm::distance(a, b), 1.f) : .01f;
  }
  float Travel(const App& app)
  {
    if (metresPerPixel > 0) return (start.y - app.input.mousePixels.y) * metresPerPixel;
    glm::vec3 eye, ray;
    app.CursorRay(eye, ray);
    if (const auto s = NearestOnAxis(origin, dir, eye, ray); s && std::abs(*s) < app.camera.farZ) travel = *s - grip;
    return travel;
  }
};

}  // namespace cave
