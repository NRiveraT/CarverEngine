// Included by Scene.cpp. No GPU resources are owned by a skeleton.
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
namespace cave {
static bool ValidBone(const glm::mat4& m)
{
  for (int i=0;i<4;++i)
    if (!glm::all(glm::lessThan(glm::abs(m[i]),glm::vec4(1e8f))) ||
        std::abs(m[i].w-(i==3?1.f:0.f))>.0001f) return false;
  return true;
}

bool Skeleton::Palette(std::span<const glm::mat4> locals,std::vector<glm::mat4>& out) const
{
  if (nodes.empty() || nodes.size()>maxNodes || joints.empty() || joints.size()>maxJoints ||
      (!locals.empty() && locals.size()!=nodes.size())) return false;
  std::vector<glm::mat4> world(nodes.size());
  for (size_t i=0;i<nodes.size();++i) {
    const auto& n=nodes[i];
    if (n.parent < -1 || n.parent>=int(i)) return false;
    auto m=locals.empty()?n.local:locals[i];
    if (!ValidBone(m)) return false;
    world[i]=n.parent<0 ? m : world[n.parent]*m;
    if (!ValidBone(world[i])) return false;
  }
  out.resize(joints.size());
  for (size_t i=0;i<joints.size();++i) {
    const auto& j=joints[i];
    if (j.node>=world.size() || !ValidBone(j.inverseBind)) return false;
    out[i]=world[j.node]*j.inverseBind;
    if (!ValidBone(out[i])) return false;
  }
  return true;
}

#include "Animation.inl"

bool Skeleton::Deform(size_t i,std::span<const glm::mat4> palette,Vertex& v) const
{
  if (i>=source.size() || i>=influences.size()) return false;
  const auto& f=influences[i];
  v=source[i];
  glm::mat4 blend(0);
  unsigned sum=0;
  for (int k=0;k<4;++k) if (f.weight[k]) {
    if (f.joint[k]>=palette.size()) return false;
    sum+=f.weight[k];
    blend+=palette[f.joint[k]]*float(f.weight[k]);
  }
  if (!sum) return true;
  blend/=float(sum);
  v.position=scale*glm::vec3(blend*glm::vec4(v.position,1));
  const auto linear=glm::mat3(blend);
  auto n=std::abs(glm::determinant(linear))>1e-12f ?
      glm::transpose(glm::inverse(linear))*v.normal : linear*v.normal;
  float len=glm::dot(n,n);
  v.normal=len>1e-18f ? n/std::sqrt(len) : v.normal;
  return std::isfinite(len) && glm::all(glm::lessThan(glm::abs(v.position),glm::vec3(1e6f)));
}

bool Skeleton::Apply(std::span<const glm::mat4> palette,std::vector<Vertex>& vertices) const
{
  if (source.size()>maxVertices || source.size()!=influences.size() || palette.size()!=joints.size()) return false;
  vertices.resize(source.size());
  for (size_t i=0;i<source.size();++i) if (!Deform(i,palette,vertices[i])) return false;
  return true;
}
} // namespace cave
