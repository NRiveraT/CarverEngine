#include "SolidMesh.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace cave::carver {
namespace {

// The nearest point of a triangle and the part it lies on: 0 the face, 1 to 3 an edge, 4 to 6 a corner
// (Ericson, Real-Time Collision Detection, 5.1.5).
glm::vec3 Nearest(const std::array<glm::vec3, 3>& t, glm::vec3 p, int& part)
{
  const auto a = t[0], b = t[1], c = t[2], ab = b - a, ac = c - a;
  const auto ap = p - a, bp = p - b, cp = p - c;
  const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap), d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp), d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
  if (d1 <= 0 && d2 <= 0) { part = 4; return a; }
  if (d3 >= 0 && d4 <= d3) { part = 5; return b; }
  const float vc = d1 * d4 - d3 * d2;
  if (vc <= 0 && d1 >= 0 && d3 <= 0) { part = 1; return a + ab * (d1 / (d1 - d3)); }
  if (d6 >= 0 && d5 <= d6) { part = 6; return c; }
  const float vb = d5 * d2 - d1 * d6;
  if (vb <= 0 && d2 >= 0 && d6 <= 0) { part = 3; return a + ac * (d2 / (d2 - d6)); }
  const float va = d3 * d6 - d5 * d4;
  if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) { part = 2; return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6))); }
  const float scale = 1 / (va + vb + vc);
  part = 0;
  return a + ab * (vb * scale) + ac * (vc * scale);
}

}  // namespace

SolidMesh::SolidMesh(const std::vector<glm::vec3>& points, const std::vector<uint32_t>& triangles, std::string source)
    : source_(std::move(source))
{
  struct Less {
    bool operator()(const glm::vec3& a, const glm::vec3& b) const { return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z; }
  };
  std::map<glm::vec3, uint32_t, Less> corners;
  std::vector<glm::vec3> cornerNormals;
  std::map<std::pair<uint32_t, uint32_t>, glm::vec3> edgeNormals;
  std::vector<std::array<uint32_t, 3>> names;
  key_ = 1469598103934665603ull;
  for (size_t i = 0; i + 2 < triangles.size(); i += 3) {
    Face f;
    std::array<uint32_t, 3> name;
    for (int k = 0; k < 3; ++k) {
      f.at[k] = points[triangles[i + k]];
      const auto [it, fresh] = corners.try_emplace(f.at[k], uint32_t(corners.size()));
      if (fresh) cornerNormals.emplace_back(0);
      name[k] = it->second;
      for (int axis = 0; axis < 3; ++axis) key_ = (key_ ^ std::hash<float>{}(f.at[k][axis])) * 1099511628211ull;
    }
    const auto cross = glm::cross(f.at[1] - f.at[0], f.at[2] - f.at[0]);
    if (!(glm::dot(cross, cross) > 0)) continue;
    f.normals[0] = glm::normalize(cross);
    for (int k = 0; k < 3; ++k) {
      const auto a = glm::normalize(f.at[(k + 1) % 3] - f.at[k]), b = glm::normalize(f.at[(k + 2) % 3] - f.at[k]);
      cornerNormals[name[k]] += f.normals[0] * std::acos(glm::clamp(glm::dot(a, b), -1.f, 1.f));
      edgeNormals[std::minmax(name[k], name[(k + 1) % 3])] += f.normals[0];
    }
    faces_.push_back(f);
    names.push_back(name);
  }
  for (size_t i = 0; i < faces_.size(); ++i)
    for (int k = 0; k < 3; ++k) {
      faces_[i].normals[1 + k] = edgeNormals.at(std::minmax(names[i][k], names[i][(k + 1) % 3]));
      faces_[i].normals[4 + k] = cornerNormals[names[i][k]];
    }
  if (!faces_.empty()) Build(0, uint32_t(faces_.size()));
}

uint32_t SolidMesh::Build(uint32_t first, uint32_t count)
{
  const auto index = uint32_t(nodes_.size());
  Node node{glm::vec3(1e30f), glm::vec3(-1e30f), first, count, 0};
  for (uint32_t i = first; i < first + count; ++i)
    for (const auto& p : faces_[i].at) { node.min = glm::min(node.min, p); node.max = glm::max(node.max, p); }
  nodes_.push_back(node);
  if (count <= 4) return index;
  const auto size = node.max - node.min;
  const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
  const auto middle = [axis](const Face& f) { return f.at[0][axis] + f.at[1][axis] + f.at[2][axis]; };
  std::nth_element(faces_.begin() + first, faces_.begin() + first + count / 2, faces_.begin() + first + count,
                   [&](const Face& a, const Face& b) { return middle(a) < middle(b); });
  Build(first, count / 2);
  const auto right = Build(first + count / 2, count - count / 2);
  nodes_[index].count = 0;
  nodes_[index].right = right;
  return index;
}

float SolidMesh::Distance(glm::vec3 p) const
{
  if (nodes_.empty()) return 1e9f;
  const auto away = [&](uint32_t n) {
    const auto d = glm::max(glm::max(nodes_[n].min - p, p - nodes_[n].max), glm::vec3(0));
    return glm::dot(d, d);
  };
  float best = 1e30f, sign = 1;
  std::array<uint32_t, 64> stack;
  int top = 0;
  stack[top++] = 0;
  while (top) {
    const auto n = stack[--top];
    if (away(n) >= best) continue;
    const auto& node = nodes_[n];
    if (!node.count) {
      const auto left = n + 1, right = node.right;
      const bool swap = away(left) > away(right);  // the nearer one is read first
      stack[top++] = swap ? left : right;
      stack[top++] = swap ? right : left;
      continue;
    }
    for (auto i = node.first; i < node.first + node.count; ++i) {
      int part = 0;
      const auto out = p - Nearest(faces_[i].at, p, part);
      const float d = glm::dot(out, out);
      if (d >= best) continue;
      best = d;
      sign = glm::dot(out, faces_[i].normals[part]) < 0 ? -1.f : 1.f;
    }
  }
  return sign * std::sqrt(best);
}

}  // namespace cave::carver
