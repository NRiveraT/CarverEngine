#pragma once
// The exact signed distance to a closed triangle mesh, for cuts of buildings that have no simple formula. The nearest
// triangle comes from a box tree. Its sign comes from the angle-weighted normal of the nearest corner, edge or face
// (Baerentzen and Aanaes, Signed distance computation using the angle weighted pseudonormal, 2005).

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cave::carver {

class SolidMesh {
public:
  // `source` says what the solid was made from. A key that has to hold in another run or on another machine is made
  // from it: the points themselves can differ there in their last digit.
  SolidMesh(const std::vector<glm::vec3>& points, const std::vector<uint32_t>& triangles, std::string source);
  float Distance(glm::vec3 p) const;  // negative inside
  uint64_t Key() const { return key_; }  // of its points, within this run
  const std::string& Source() const { return source_; }

private:
  struct Face {
    std::array<glm::vec3, 3> at;
    std::array<glm::vec3, 7> normals;  // face, the edges ab bc ca, the corners a b c
  };
  struct Node {
    glm::vec3 min, max;
    uint32_t first, count, right;  // count 0: children are the next node and `right`
  };
  uint32_t Build(uint32_t first, uint32_t count);
  std::vector<Face> faces_;
  std::vector<Node> nodes_;
  uint64_t key_ = 0;
  std::string source_;
};

}  // namespace cave::carver
