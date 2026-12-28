#include "Swimming.h"

#include <algorithm>
#include <cmath>

namespace cave {

float SwimBody::From(const WaterSection& s, float height, float eyes)
{
  // Never deeper than the body floats, or it would stand and swim in turns.
  return std::clamp(s.from, 0.2f, 1.0f) * std::min(height, Line(s, eyes) / 0.85f);
}

bool SwimBody::Look(const WaterSection& s, const WaterHere& water, float height, float eyes, glm::vec3 speed, bool stands, float dt)
{
  since += dt;
  deep = water ? std::max(water.depth, 0.0f) : 0.0f;
  under = deep > eyes + (under ? 0.05f : 0.2f);
  const float from = From(s, height, eyes);
  // A wave that comes and goes at the shore does not lift the body off its feet each time.
  const bool calm = since > 0.3f;
  if (!swims && s.swims && deep >= from && calm) {
    swims = true;
    since = 0.0f;
    velocity = speed;
    carried = water.flow;
  } else if (swims && (!s.swims || deep <= 0.0f || (calm && (stands ? deep < from - 0.08f : deep < 0.45f * from)))) {
    swims = false;
    since = 0.0f;
  }
  return swims;
}

float SwimBody::Wading(const WaterSection& s, float height, float eyes) const
{
  const float from = From(s, height, eyes);
  return glm::mix(1.0f, std::clamp(s.wade, 0.05f, 1.0f), std::clamp((deep - 0.05f) / (from - 0.05f), 0.0f, 1.0f));
}

glm::vec3 SwimBody::Stroke(const WaterSection& s, const WaterHere& water, float eyes, glm::vec3 wish, float rise, float dt)
{
  const float way = glm::length(wish);
  dives = rise < 0.0f || (under && (dives || wish.y < -0.3f * way));
  // Above 0: the body is higher in the water than it floats.
  const float out = Line(s, eyes) - deep;
  // The water carries the body along, up and down with each wave, less so further down. All else is how the body moves in it.
  const glm::vec3 carries = water.flow * std::exp(0.25f * std::min(out, 0.0f));
  glm::vec3 moves = velocity - carried, to(wish.x, -5.0f * out, wish.z);
  if (rise > 0.0f) to.y = std::min(to.y, s.upDown);
  else if (rise < 0.0f) to.y = -s.upDown;
  else if (under && way > 1e-3f) to.y = std::min(to.y, dives ? wish.y : std::max(wish.y, s.rise));  // who dives stays at that depth
  else to.y = std::min(to.y, s.rise);
  to.y = std::max(to.y, -std::max(s.upDown, 2.5f));
  // Slow water resistance is a setting. What falls in fast is braked by the square of its speed, as bodies in water are.
  const float rate = std::max(s.drag, 0.1f) + 0.6f * glm::length(moves - to);
  moves += (to - moves) * (1.0f - std::exp(-rate * dt));
  carried = carries;
  velocity = moves + carries;
  return velocity;
}

void SwimBody::Settle(glm::vec3 real)
{
  if (glm::length(real) < 0.98f * glm::length(velocity)) velocity = glm::mix(velocity, real, 0.3f);
}

}  // namespace cave
