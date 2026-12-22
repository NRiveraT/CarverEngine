#pragma once
// Small described value types shared by scene data and the editors.

#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>
#include <string>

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

struct JointPose {
  std::string joint;
  glm::vec3 rotationDeg{};
  std::string clip,blendClip;
  float blend=0,speed=1;
  bool loop=true;
  std::string lockedRoot,board;
  // Evaluated per instance. Never serialize the playback cursor.
  bool stride=false;
  float cycle=0;
  int state=0,previousState=0;
  float fade=1,fadeSeconds=0,previousCursor=-1;
  uint64_t stream=0;
  float cursor=-1,travel=0,aim=0,layerWeight=0;
  std::string layerClip,layerBone,aimBone,ikTip;
  glm::vec3 ikTarget{};
  float ikWeight=0;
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
