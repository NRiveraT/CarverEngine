#pragma once
// What a level says about its mountains. The land itself lies in a file beside the level (Peaks.h).
#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>

#include <string>

namespace cave::peaks {
using cave::from_json;
using cave::to_json;

struct Place {
  bool operator==(const Place&) const = default;
  std::string file;       // beside the level, for example "Alps.peaks". Empty: the level has none
  glm::vec3 centre{0};    // the middle of the land in the level. Its heights count from centre.y
  float turnDeg = 0;      // around the vertical, like Object::rotationDeg.y
  bool enabled = true;
};
BOOST_DESCRIBE_STRUCT(Place, (), (file, centre, turnDeg, enabled))

}  // namespace cave::peaks
