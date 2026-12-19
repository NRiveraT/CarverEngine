#pragma once
// Small described value types shared by scene data and the editors.

#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>

namespace cave {

// A colour edited with a colour picker (a plain vec3 gets drag fields).
struct Color3 {
  glm::vec3 rgb{1.0f};
};
BOOST_DESCRIBE_STRUCT(Color3, (), (rgb))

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
