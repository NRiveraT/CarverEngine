#pragma once
// What water a place has, for the game: who swims, what floats, what a board asks. The same waves as the picture shows
// (gpu/WaterPass.inl), computed on the processor from the same amplitudes. Left out are ripples shorter than a hand and
// the waves that break on a shore, which only the graphics card knows.

#include <engine/gpu/WaterSpectrum.h>
#include <engine/scene/Water.h>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace cave {

// The roughest water of a level shapes the waves of all of them.
WaveShape SharedWaves(const LevelWater& water);
// Made once per shape and kept: it takes some hundredths of a second.
std::shared_ptr<const WaterSpectrum> SpectrumOf(const WaveShape& shape);

struct WaterHere {
  int body=-1;                // of LevelWater::bodies, -1: no water here
  uint32_t id=0;              // WaterBody::id
  float surface=0;            // height of the waves at this place
  float depth=0;              // metres of water above the place, below 0: the place is above the water
  float bed=0;                // metres from the surface to the ground
  glm::vec2 rest{0};          // x z of the water that the waves brought here, when it lies still
  glm::vec3 flow{0};          // metres per second of the water at the surface: the waves, and where they slowly drift to
  explicit operator bool() const {return body>=0;}
};

// Somebody or something got into water or out of it, for sounds and splashes.
struct WaterTouch {
  int64_t who=-1;             // instance of an actor, -1 the player
  bool in=false;
  float speed=0;              // metres per second, how hard
  glm::vec3 at{0};            // on the surface
};

class WaterField {
public:
  // Height of the ground below a place, at most so many metres down.
  using Ground=std::function<std::optional<float>(glm::vec3 from,float down)>;

  // The water at this moment. Costs nothing until somebody asks for a place that has some.
  void Set(const LevelWater& water,float seconds);
  void Clear() {*this={};}

  // The water a place is in, or the one at most `above` metres below it.
  WaterHere At(glm::vec3 place,const Ground& ground={},float above=0) const;

  // Sideways x, height and sideways z of the waves, for one band. For tests.
  glm::vec3 Shift(int band,glm::vec2 at) const {Move(); return Sample(now_,band,at);}

  static constexpr int side=64;  // holds every wave of the two larger bands

private:
  struct Moment {
    float seconds=-1e9f;
    std::array<std::vector<glm::vec4>,WaterSpectrum::bands> shift;  // sideways x, height, sideways z
  };
  void Move() const;  // brings the waves to the moment that was set
  static glm::vec3 Sample(const Moment& moment,int band,glm::vec2 at);
  void Fill(Moment& moment) const;

  LevelWater water_;
  std::vector<glm::vec3> gains_,drift_;
  float seconds_=0;
  WaveShape shape_;
  // Worked out when it is first asked for.
  struct Wave {int cell; glm::vec2 k; glm::vec4 start; float omega;};
  mutable std::array<std::vector<Wave>,WaterSpectrum::bands> waves_;
  mutable WaveShape wavesOf_;
  mutable bool made_=false;
  mutable Moment now_,before_;
};

}  // namespace cave
