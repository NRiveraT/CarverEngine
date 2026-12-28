#pragma once
// What a body does besides its move: feet that find the ground, a head and eyes that look at something, breathing,
// blinking and small shifts of weight. The block `life` of a person file. BodyMotion applies it to the finished move.
#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>

namespace cave {

struct LifeSettings {
  bool feet=true;            // feet stand on steps and slopes
  float feetReach=.45f;      // m, how far a foot goes up or down for that
  bool look=true;            // looks at the player who comes near. The player looks where the camera looks
  float lookDistance=4;      // m
  float lookHead=60;         // degrees the head turns to the side
  float lookSpeed=1;         // 1: as people do, 2: twice as quick
  bool blink=true;
  float blinkSeconds=4;      // about, between two
  float breathing=1;         // 0: none, 1: calm, 2: deep
  float shift=1;             // how much the weight goes from leg to leg while standing
  bool operator==(const LifeSettings&) const = default;
};
BOOST_DESCRIBE_STRUCT(LifeSettings,(),(feet,feetReach,look,lookDistance,lookHead,lookSpeed,blink,blinkSeconds,breathing,shift))

} // namespace cave
