#pragma once
// Water in a level: flat surfaces with waves on them. The ground decides where
// water ends, so a sea, a lake, a pool and a puddle are the same thing with
// other numbers. Saved with the level's render settings.

#include <engine/reflect/Reflect.h>
#include <engine/scene/Types.h>

#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cave {

struct WaterBody {
  static constexpr float maxSpan=20000.f;  // same limit for editing and loading finite bodies
  uint32_t id=0;
  std::string name="Water";
  bool enabled=true;
  glm::vec3 position{0};   // centre of the surface, y is its height at rest
  float turnDeg=0;
  glm::vec2 size{0};       // metres along x and z, 0 has no end: a sea
  float waveHeight=.5f;    // trough to crest of the larger waves, metres
  float waveLength=0;      // metres between the larger crests, 0 follows from height and size
  float choppiness=1;      // 0 round waves, 1 sharp crests
  float clarity=6;         // metres one can look into it
  Color3 color{{.012f,.060f,.078f}}; // of deep water, as a share of the light that falls on it
  float foam=1;            // 0 none, 1 as much as the waves make

  bool Endless() const {return size.x<=0 || size.y<=0;}
  // Metres the wind has blown over the water.
  float Reach() const {return Endless() ? 40000.f : std::clamp(std::max(size.x,size.y),2.f,40000.f);}
  // Metres above the surface at rest that no wave gets over.
  float Crest() const {return 1.2f*waveHeight+.12f;}
  // Below this depth a shore makes its own waves, and only where there are waves at all.
  float ShoreDepth() const {return .35f+1.3f*waveHeight;}
  bool ShoreRuns() const {return waveHeight>=.04f;}
  bool Covers(glm::vec2 at) const {
    if (Endless()) return true;
    const glm::vec2 d=at-glm::vec2(position.x,position.z);
    const float turn=glm::radians(turnDeg),c=std::cos(turn),s=std::sin(turn);
    return std::abs(c*d.x-s*d.y)<=.5f*size.x && std::abs(s*d.x+c*d.y)<=.5f*size.y;
  }
  // Where its own x (0) or z (1) points in the level.
  glm::vec3 Axis(int which) const {
    const float turn=glm::radians(turnDeg),c=std::cos(turn),s=std::sin(turn);
    return which ? glm::vec3(s,0,c) : glm::vec3(c,0,-s);
  }
  // Turns it so that its own x points this way, as far as a level surface can.
  void PointAlong(glm::vec3 x) {
    if (glm::length(glm::vec2(x.x,x.z))>1e-4f) turnDeg=glm::degrees(std::atan2(-x.z,x.x));
  }
  // The corners of its surface at rest, around it. A sea has none: these are then a square of this size around its place.
  std::array<glm::vec3,4> Corners(float ofSea=8) const {
    const glm::vec3 x=.5f*(Endless() ? ofSea : size.x)*Axis(0),z=.5f*(Endless() ? ofSea : size.y)*Axis(1);
    return {position-x-z,position+x-z,position+x+z,position-x+z};
  }
  void Clamp() {
    size=glm::clamp(size,glm::vec2(0),glm::vec2(maxSpan));
    waveHeight=std::clamp(waveHeight,0.f,12.f);
    waveLength=std::clamp(waveLength,0.f,400.f);
    choppiness=std::clamp(choppiness,0.f,1.5f);
    clarity=std::clamp(clarity,.05f,60.f);
    foam=std::clamp(foam,0.f,3.f);
    color.rgb=glm::clamp(color.rgb,glm::vec3(.0005f),glm::vec3(.9f));
  }
};
BOOST_DESCRIBE_STRUCT(WaterBody, (), (id,name,enabled,position,turnDeg,size,waveHeight,waveLength,choppiness,clarity,color,foam))

struct LevelWater {
  float windDeg=0;         // where the waves run to, 0 is +z and 90 is +x
  std::vector<WaterBody> bodies;

  WaterBody* Find(uint32_t id) {
    for (auto& body:bodies) if (body.id==id) return &body;
    return nullptr;
  }
  // One more than the highest number there is. Where that is the last number there can be, the lowest that is free.
  uint32_t NewId() const {
    uint32_t id=0;
    for (const auto& body:bodies) id=std::max(id,body.id);
    if (++id) return id;
    do ++id; while (std::any_of(bodies.begin(),bodies.end(),[&](const WaterBody& b) {return b.id==id;}));
    return id;
  }
  // The level's things are found by their numbers (LevelKey): every body gets one of its own. Levels written by hand
  // may lack them. New water takes its number from the level (Scene::NewId), like everything else in it.
  void Settle() {
    for (size_t i=0;i<bodies.size();++i) {
      const auto taken=[&](uint32_t id) {
        return std::any_of(bodies.begin(),bodies.begin()+std::ptrdiff_t(i),[&](const WaterBody& b) {return b.id==id;});
      };
      if (!bodies[i].id || taken(bodies[i].id)) bodies[i].id=NewId();
    }
  }
};
BOOST_DESCRIBE_STRUCT(LevelWater, (), (windDeg,bodies))

// What one body did to the water since the last frame. Rings, wakes and splashes come from it (shaders/water_ripple.hlsl).
struct WaterStir {
  glm::vec2 from{0},to{0}; // x z, of the water at rest
  float radius=.3f;
  float before=0,now=0;    // metres of the body that push water aside
  float foam=0;            // how much air it beats into the water, 0 to 1
};

// Follows one body from frame to frame.
class WaterTrail {
public:
  static constexpr float felt=.12f; // metres. Short waves notice only what is close below the surface.

  // deep: metres from the surface down to the lowest point of the body, tall: its height. push: the part of that which
  // moves the water now, arms and legs do so by turns. Nothing when the water did not notice.
  std::optional<WaterStir> Follow(glm::vec2 at,float radius,float deep,float tall,float foam,float push=1) {
    const float now=push*std::clamp(std::min(deep,felt)-std::max(deep-tall,0.f),0.f,felt);
    const WaterStir stir{last_.now>0 ? last_.to : at,now>0 ? at : last_.to,radius,last_.now,now,now>0 ? foam : 0.f};
    if (stir.foam<.01f && std::abs(stir.now-stir.before)<1e-3f && (now<=0 || glm::distance(stir.from,stir.to)<1e-3f)) return {};
    last_=stir;
    return stir;
  }

private:
  WaterStir last_;
};

}  // namespace cave
