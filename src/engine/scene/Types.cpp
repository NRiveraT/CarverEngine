#include "Types.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>

namespace cave {

glm::mat3 RotationMatrix(const glm::vec3& rotationDeg)
{
  const glm::vec3 r = glm::radians(rotationDeg);
  return glm::mat3(glm::eulerAngleYXZ(r.y, r.x, r.z));
}

glm::vec3 RotationDegFromMatrix(const glm::mat3& r)
{
  float yaw = 0, pitch = 0, roll = 0;
  glm::extractEulerAngleYXZ(glm::mat4(r), yaw, pitch, roll);
  return glm::degrees(glm::vec3(pitch, yaw, roll));
}

glm::mat4 ToMatrix(const Transform& t)
{
  glm::mat4 m = glm::mat4(RotationMatrix(t.rotationDeg));
  m[0] *= t.scale.x;
  m[1] *= t.scale.y;
  m[2] *= t.scale.z;
  m[3] = glm::vec4(t.position, 1.0f);
  return m;
}

}  // namespace cave
