#pragma once
// What water does to somebody who walks: it slows the legs, carries the body where it is deep enough, and lets go of it at
// the shore. Only the rules, without keys, pictures or walls (Player::Swim has those), so that they can be tested.
#include <engine/scene/WaterField.h>
#include <game/ActorAsset.h>

namespace cave {

struct SwimBody {
  bool swims = false;        // the water carries the body
  bool under = false;        // the head is under water
  bool dives = false;        // and wants to be there. Whom a wave or a fall took under comes up again
  float deep = 0.0f;         // metres of water above the feet, 0 on dry land
  glm::vec3 velocity{0.0f};  // m/s while it swims

  // Metres from the feet up to the surface when the body floats, and from where on it swims.
  static float Line(const WaterSection& s, float eyes) { return std::max(eyes - s.eyesOut, 0.1f); }
  static float From(const WaterSection& s, float height, float eyes);

  // Once per step: `water` at the feet, `speed` how the body moves now, `stands`: the feet are on something. True while it swims.
  bool Look(const WaterSection& s, const WaterHere& water, float height, float eyes, glm::vec3 speed, bool stands, float dt);
  // The part of the walking speed that is left in water this deep.
  float Wading(const WaterSection& s, float height, float eyes) const;
  // The next velocity. `wish`: where to and how fast, up and down only under water. `rise`: 1 up, -1 down, 0 no key.
  glm::vec3 Stroke(const WaterSection& s, const WaterHere& water, float eyes, glm::vec3 wish, float rise, float dt);
  // After the step: what stopped the body takes the speed away.
  void Settle(glm::vec3 real);
  void Leave() { swims = under = dives = false; velocity = carried = glm::vec3(0.0f); since = 0.0f; }

  glm::vec3 carried{0.0f};   // the part of the velocity that is the water's own
  float since = 10.0f;       // seconds since it began or stopped to swim
};

}  // namespace cave
