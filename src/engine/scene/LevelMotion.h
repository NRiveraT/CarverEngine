#pragma once
#include "LevelKey.h"
#include "Light.h"
#include "Object.h"
#include <map>
#include <set>
#include <vector>

namespace cave {
struct Scene;
struct Object;

// TRS convention shared with the Logic Board. Axes scale independently,
// without introducing a shear matrix into a child transform.
inline glm::vec3 SafeDivide(glm::vec3 x,glm::vec3 y)
{
  for (int k=0;k<3;++k) x[k] = std::abs(y[k]) > 1e-6f ? x[k]/y[k] : 0;
  return x;
}
inline Transform Compose(const Transform& parent,const Transform& child)
{
  const auto r = RotationMatrix(parent.rotationDeg);
  return {parent.position+r*(parent.scale*child.position),
          RotationDegFromMatrix(r*RotationMatrix(child.rotationDeg)),parent.scale*child.scale};
}
inline Transform Relative(const Transform& parent,const Transform& world)
{
  const auto inv = glm::transpose(RotationMatrix(parent.rotationDeg));
  return {SafeDivide(inv*(world.position-parent.position),parent.scale),
          RotationDegFromMatrix(inv*RotationMatrix(world.rotationDeg)),SafeDivide(world.scale,parent.scale)};
}

inline bool UsableFrame(const Transform& t) {
  for (auto v:{t.position,t.rotationDeg,t.scale})
    if (!glm::all(glm::lessThan(glm::abs(v),glm::vec3(1.e7f)))) return false;
  return glm::all(glm::greaterThan(glm::abs(t.scale),glm::vec3(1.e-6f)));
}
void ValidateLevelLinks(std::vector<LevelLink>& links,const std::set<LevelKey>& valid);

// A box that moves without forces, under a name that stays with it: whatever else comes and goes, physics
// knows it again and gives it its own velocity.
struct MovingBox {
  LevelKey owner;
  uint64_t part=0;  // of an actor: the component
  glm::mat4 world{1};
  PrimitiveShape shape=PrimitiveShape::Box;
};

struct MotionNode {
  LevelKey parent;
  Transform pose,offset;
  int slot=-1,component=-1;
  bool movable=false, dynamic=false, blocked=false, simulatedBranch=false;
  bool player=false;
  bool Attached() const {return player || bool(parent);}
};

// Indexed once at Play entry. Only linked items and actor roots need nodes.
// Disk transforms and geometry caches are never used as scratch storage.
struct LevelMotion {
  using Nodes=std::map<LevelKey,MotionNode>;
  bool runtime=false;
  Nodes nodes;
  std::vector<LevelKey> order;
  std::vector<std::pair<LevelKey,Transform>> colliders;
  void Build(const Scene& scene);
  void Sort();
  bool Moving(LevelKey key) const;
  Transform World(LevelKey key,const Transform& authored) const;
  void AppendLights(const std::vector<Light>& placed,std::vector<Light>& out,bool dynamic) const;
  void AppendBoxes(std::vector<MovingBox>& out) const;
  void ApplyFog(struct RenderSettings& settings) const;
};
} // namespace cave
