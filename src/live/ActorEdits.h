#pragma once
#include <game/Gameplay.h>
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>

namespace cave::actor_edits {
inline void DeleteNode(Behavior& graph,int index)
{
  if (index<0 || index>=int(graph.nodes.size())) return;
  graph.nodes.erase(graph.nodes.begin()+index);
  std::erase_if(graph.wires,[&](const Wire& w){return w.from==index || w.to==index;});
  for (auto& w:graph.wires) {
    if (w.from>index) --w.from;
    if (w.to>index) --w.to;
  }
}

// Translation uses the complete parent transform. Rotation ignores inherited
// scale so the rings stay orthogonal even below a nonuniformly scaled parent.
struct HandleFrame {
  glm::mat3 parent, parentRotation, basis;
  glm::vec3 Offset(int axis,float step) const {
    if (std::abs(glm::determinant(parent))<1e-12f) return glm::vec3(0);
    return glm::inverse(parent)*(basis[axis]*step);
  }
  glm::vec3 Rotate(glm::vec3 angles,int axis,float degrees) const {
    auto axisInParent=glm::transpose(parentRotation)*basis[axis];
    auto delta=glm::rotate(glm::mat4(1),glm::radians(degrees),axisInParent);
    return RotationDegFromMatrix(glm::mat3(delta)*RotationMatrix(angles));
  }
};

inline HandleFrame Frame(const std::vector<Component>& parts,int index,bool local)
{
  auto parent=glm::mat3(PartTransform(parts,index,false));
  auto orientation=PartRotation(parts,index,false);
  return {parent,orientation,local ? PartRotation(parts,index,true) : glm::mat3(1)};
}
} // namespace cave::actor_edits