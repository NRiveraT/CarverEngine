#pragma once
// Small described value types shared by scene data and the editors.

#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>

namespace cave {

enum class Mobility { Static, Stationary, Movable };
BOOST_DESCRIBE_ENUM(Mobility, Static, Stationary, Movable)

constexpr Mobility InheritMobility(Mobility parent, Mobility local)
{
  return parent > local ? parent : local;
}

// A colour edited with a colour picker (a plain vec3 gets drag fields).
struct Color3 {
  glm::vec3 rgb{1.0f};
  bool operator==(const Color3&) const = default;
};
BOOST_DESCRIBE_STRUCT(Color3, (), (rgb))

// One clip that takes part in a pose, at its own moment.
struct MovePlay {
  std::string clip;
  float time=0,step=0;   // seconds in the clip, and how far it went in this picture
  float weight=1;        // of all plays of a layer together 1
  bool loop=true;
  bool walks=false;      // its moment is `StateRun::Layer::cycle` of a step
  float shift=0;         // so that the same foot lands at the same part of a step in every clip
  bool operator==(const MovePlay&) const = default;
};
// Plays that are mixed with each other and laid over the layers before.
struct PoseLayer {
  std::vector<MovePlay> plays;
  std::string mask;      // MaskOf in States.h
  float weight=1;
  bool add=false;
  bool operator==(const PoseLayer&) const = default;
};
struct JointPose {
  std::string joint;
  glm::vec3 rotationDeg{};
  std::string clip,blendClip;
  float blend=0,speed=1;
  bool loop=true;
  std::string lockedRoot,board;
  // Evaluated per instance. Never serialize the playback cursor.
  std::vector<PoseLayer> mix;   // what a running body plays, instead of clip and blendClip
  int state=0;                  // of the body
  float fadeSeconds=0;          // how long the present change of move takes
  int changes=0;                // counts every change of move: the running body takes up the next one without a jump
  uint64_t stream=0;
  float cursor=-1,travel=0,aim=0,layerWeight=0;
  // Where a walking body goes, seen from itself, where its states do not say so. Set by the running actor.
  float warp=0;        // degrees the hips turn to the right, so that the legs walk where the body goes
  float sink=0;        // metres the hips go down, for states without crouching
  bool backwards=false;  // the walk runs backwards
  std::string layerClip,layerBone,aimBone,ikTip;
  glm::vec3 ikTarget{};
  float ikWeight=0;
  std::shared_ptr<const std::vector<glm::mat4>> solved;  // the finished bones of a running body, drawn as they are
  bool operator==(const JointPose&) const = default;
};
BOOST_DESCRIBE_STRUCT(JointPose, (), (joint,rotationDeg,clip,blendClip,blend,speed,loop,lockedRoot,board))

struct Transform {
  glm::vec3 position{0.0f};
  glm::vec3 rotationDeg{0.0f};  // x = pitch, y = yaw, z = roll; applied Y, then X, then Z
  glm::vec3 scale{1.0f};
};
BOOST_DESCRIBE_STRUCT(Transform, (), (position, rotationDeg, scale))

glm::mat4 ToMatrix(const Transform& t);
glm::mat3 RotationMatrix(const glm::vec3& rotationDeg);
glm::vec3 RotationDegFromMatrix(const glm::mat3& r);

}  // namespace cave
