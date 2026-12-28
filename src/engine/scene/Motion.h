#pragma once
// One moving person from picture to picture. Two things need the past:
// - a new move takes over at once, and what the old pose differed from it dies away (inertial blending,
//   D. Bollo, "Inertialization", GDC 2018; the decay is the critically damped spring of D. Holden, "Spring-It-On", 2021)
// - a foot that stands on the ground stays there until the move lifts it
// - steps and slopes: every foot stands on the ground below it and the hips come down to reach it
// - the life of a body (BodyLife.h): breathing, looking, blinking
// Skeleton::Pose calls them when it is given a BodyMotion. Without one it gives the plain pose, as in the editor.
#include "BodyLife.h"
#include "Skeleton.h"
#include "Types.h"
#include <functional>
#include <vector>

namespace cave {

// What is below a place: from `up` metres above it to `down` metres below.
using FloorBelow=std::function<bool(glm::vec3 at,float up,float down,float& height,glm::vec3& normal)>;

// Something that is still off by `x` and comes back to nothing: half of it is gone after `halflife` seconds.
struct Decay {
  glm::vec3 x{},v{};
  void Step(float halflife,float dt);
  // The same towards a place that is not nothing.
  void Follow(glm::vec3 goal,float halflife,float dt) {x-=goal;Step(halflife,dt);x+=goal;}
};

class BodyMotion {
public:
  // What the world gives for one picture. `place` takes model space to the world.
  struct Now {
    glm::mat4 place{1};
    glm::vec3 carry{};   // way the ground itself went in this picture, a lift or a platform
    float dt=0;
    bool ground=false;   // feet may hold on to the ground
    bool standing=false; // stays where it is: a foot that is out of place makes a small step
    const FloorBelow* floor=nullptr;  // none: the ground is flat
    const LifeSettings* life=nullptr; // none: only the move
    bool looks=false;                 // at `look`, a place in the world
    glm::vec3 look{};
    float effort=0;                   // 0 calm, 1 out of breath
  };
  void Begin(const Now& now);
  const Now& Frame() const { return now_; }

  bool Changed(const JointPose& pose) const { return !shown_.empty() && pose.changes!=changes_ && now_.dt>0; }
  // `earlier` is the new move one picture ago, only needed when Changed().
  void Blend(const JointPose& pose,std::vector<Skeleton::Bone>& bones,const std::vector<Skeleton::Bone>& earlier);
  // Breathing, looking, blinking, laid over the move.
  void Live(const Skeleton& rig,std::vector<glm::mat4>& local,std::vector<glm::mat4>& world);
  // Where the eyes are, metres in the world, and how far the look has to turn. For checks.
  glm::vec3 Eyes() const { return eyes_; }
  float LookYaw() const { return glm::degrees(chest_.x.x+head_.x.x+eye_.x.x); }
  // Holds standing feet. `world` belongs to `local` and is overwritten.
  void Plant(const Skeleton& rig,int down,std::vector<glm::mat4>& local,std::vector<glm::mat4>& world);

  struct Foot {
    bool locked=false,wasDown=false;
    glm::vec3 at{};      // where the ball of the foot stands
    float atYaw=0;
    Decay fix,turn;      // way from the plain pose to the shown one: metres, and radians in turn.x.y
    glm::vec3 shown{};   // ball of the foot as drawn
    float step=-1;       // 0..1 while it makes a small step
    glm::vec3 from{};
    float fromTurn=0;
    float slid=0;        // metres since it was put down
    Decay ground;        // height of the ground below it in the world (y), and how it leans (x and z of the normal)
    glm::vec3 wanted{};  // the same as last found
    bool found=false;
  };
  const Foot& Side(int i) const { return feet_[i]; }
  // Feet that were put down in the last picture, bits as in Gait::down.
  int Landed() const { return landed_; }
  // Largest way a standing foot went on the ground so far, metres. For checks and films.
  float Slide() const { return slide_; }

private:
  Now now_;
  int changes_=0;
  float beforeDt_=0,halflife_=.05f;
  std::vector<Skeleton::Bone> shown_,before_;
  std::vector<Decay> move_,turn_;
  bool blending_=false;
  Foot feet_[2];
  bool placed_=false;
  glm::vec3 body_{};
  Decay sink_;
  float slide_=0;
  int landed_=0;

  // The life of the body.
  struct Bones {
    const Skeleton* rig=nullptr;
    size_t count=0;
    std::vector<int> spine,eyes,lids;  // lids: upper left, upper right, lower left, lower right, -1 for none
    int hips=-1,neck=-1,head=-1,shoulders[2]={-1,-1};
    std::vector<glm::mat4> rest;       // world of the resting body
  } bones_;
  void Know(const Skeleton& rig);
  Decay chest_,head_,eye_;             // radians: x to the left, y upwards
  glm::vec3 eyes_{};
  float clock_=0,breath_=0,sway_=0,effort_=0,still_=0;
  float nextBlink_=1.5f,blink_=-1,nextGlance_=1;
  glm::vec2 glance_{};
  unsigned dice_=0;
  float Dice();
};

} // namespace cave
