#pragma once
// Where new water goes when it is put down at a place: a hollow is filled as far as it holds water, open ground gets a
// shallow pond. The editor's Water tool asks this (live/WaterEditor.inl).

#include <glm/glm.hpp>

#include <functional>
#include <optional>

namespace cave {

struct WaterSpot {
  glm::vec3 middle{0};  // of the surface, y is its level
  glm::vec2 size{0};    // metres along x and z
  bool hollow=false;    // the ground holds it on all sides
};

// What the search asks of the level.
struct WaterGround {
  struct Surface {
    float height=0;
    bool inside=false;  // met from within the thing it belongs to: its underside, or a ceiling seen from the rock
  };
  // The first surface straight below a point, at most so far down.
  std::function<std::optional<Surface>(glm::vec3 from,float reach)> below;
  // Whether a point is in something solid.
  std::function<bool(glm::vec3 at)> solid;
};

class Physics;
// The ground of a level as the search asks for it: everything that stands still and collides, as Play has it. A
// surface met from its back is met from within the thing it belongs to. Lives no longer than `level`.
WaterGround CollidingGround(const Physics& level);

struct WaterSpotRules {
  float shallow=.3f;    // metres of water on open ground
  float pond=8;         // metres across on open ground
  float freeboard=.1f;  // metres from the water up to the lowest place of a hollow's rim
  float reach=10;       // a rim higher above the place than this is a wall: no click fills a level that deep
};

// A hollow is filled to a little below the lowest place of its rim, other ground gets a pond.
// The ground is read at points 25 cm apart within 8 m of the place, half a metre apart within 16 m and so on, twice
// as far apart each time, up to 4 m apart within 128 m. Every point counts for itself. A rim holds the water where it
// is thicker than the points are apart there, a thinner one only where a point happens to stand on it. A way out
// narrower than the points are apart may not be seen: the hollow is then filled although it runs out there.
WaterSpot FindWaterSpot(glm::vec3 place,const WaterGround& ground,const WaterSpotRules& rules={});

// What water covers around a place on its surface, for a body that is already there: its middle and size along axes
// turned by `turnDeg` (WaterBody::Axis). Empty: there is ground at that place, not water, or no ground under it at all.
// `hollow` says whether a shore was found on all sides: beyond 128 m from the place it is not looked for.
std::optional<WaterSpot> FindShore(glm::vec3 place,float turnDeg,const WaterGround& ground);

}  // namespace cave
