#include "Layout.h"

#include <carver/Exterior.h>
#include <carver/PassageGeometry.h>
#include <carver/Shapes.h>
#include <carver/Surface.h>
#include <engine/core/Files.h>

#include <algorithm>
#include <cmath>

namespace cave::carver {

Chamber* Layout::FindChamber(uint32_t id)
{
  for (Chamber& c : chambers)
    if (c.id == id) return &c;
  return nullptr;
}

const Chamber* Layout::FindChamber(uint32_t id) const
{
  for (const Chamber& c : chambers)
    if (c.id == id) return &c;
  return nullptr;
}

const Passage* Layout::FindPassage(uint32_t id) const
{
  for (const Passage& p : passages)
    if (p.id == id) return &p;
  return nullptr;
}

Shape* Layout::FindShape(uint32_t id)
{
  for (Shape& s : shapes)
    if (s.id == id) return &s;
  return nullptr;
}

const Shape* Layout::FindShape(uint32_t id) const
{
  for (const Shape& s : shapes)
    if (s.id == id) return &s;
  return nullptr;
}

void ChamberBasis(const glm::vec3& upIn, float yawDeg, glm::vec3& x, glm::vec3& z)
{
  const glm::vec3 up = glm::normalize(upIn);
  const glm::vec3 ref = std::abs(up.z) < 0.9f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
  const glm::vec3 x0 = glm::normalize(glm::cross(up, ref));  // up = +Y gives x = +X
  const glm::vec3 z0 = glm::cross(x0, up);                    // and z = +Z
  const float a = glm::radians(yawDeg), c = std::cos(a), s = std::sin(a);
  x = x0 * c + z0 * s;
  z = glm::cross(x, up);
}

glm::vec3 FootprintToWorld(const Chamber& c, const glm::vec2& f)
{
  glm::vec3 x, z;
  ChamberBasis(c, x, z);
  return c.pos + x * f.x + z * f.y;
}

glm::vec2 WorldToFootprint(const Chamber& c, const glm::vec3& w)
{
  glm::vec3 x, z;
  ChamberBasis(c, x, z);
  return {glm::dot(w - c.pos, x), glm::dot(w - c.pos, z)};
}

float EffectiveDomeStart(const Layout& layout, const Chamber& c)
{
  float ds = c.domeStart;
  if (c.autoDomeStart) {
    ds = 0.0f;
    const glm::vec3 up = glm::normalize(c.up);
    for (const Passage& p : layout.passages) {
      const bool atFrom = p.fromAttach.kind == AttachKind::Chamber ? p.fromAttach.id == c.id
                                                                    : (p.fromAttach.kind == AttachKind::None && p.from == c.id);
      const bool atTo = p.toAttach.kind == AttachKind::Chamber ? p.toAttach.id == c.id
                                                                : (p.toAttach.kind == AttachKind::None && p.to == c.id);
      if (!atFrom && !atTo) continue;
      const std::vector<PassagePoint> path = PassagePath(layout, p);
      if (path.empty()) continue;
      auto opening = [&](const PassagePoint& end) {
        ds = std::max(ds, glm::dot(end.pos - c.pos, up) + end.height + layout.params.domeClearance);
      };
      if (atFrom) opening(path.front());
      if (atTo) opening(path.back());
    }
  }
  return glm::clamp(ds, 0.0f, std::max(c.height - 0.5f, 0.0f));
}

void FootprintToPoints(Chamber& c, int n)
{
  c.footprint.clear();
  for (int i = 0; i < n; ++i) {
    const float a = 6.28318530718f * static_cast<float>(i) / static_cast<float>(n);
    c.footprint.push_back(glm::vec2(std::cos(a), std::sin(a)) * c.radius);
  }
}

Passage MakePassage(Layout& layout, const Chamber& a, const Chamber& b)
{
  Passage p;
  p.id = layout.NewId();
  p.name = a.name + " - " + b.name;
  p.from = a.id;
  p.to = b.id;
  p.fromAttach = {AttachKind::Chamber, a.id, FacingS(a, b.pos), 0.0f};
  p.toAttach = {AttachKind::Chamber, b.id, FacingS(b, a.pos), 0.0f};
  return p;
}

Layout MakeSpikeLayout()
{
  Layout l;
  Chamber a;
  a.id = l.NewId();
  a.name = "A";
  Chamber b = a;
  b.id = l.NewId();
  b.name = "B";
  b.pos = {34.0f, 0.0f, -12.0f};  // 36 m apart: 20 m of passage between the walls
  l.chambers = {a, b};
  Passage p = MakePassage(l, a, b);
  // A middle point between the lead-ins, raised 1 m, so the passage climbs and descends.
  const std::vector<PassagePoint> path = PassagePath(l, p);
  const PassagePoint mid{(path[1].pos + path[path.size() - 2].pos) * 0.5f + glm::vec3(0, 1, 0), 2.5f, 2.8f};
  p.points.push_back(mid);
  l.passages.push_back(p);
  return l;
}

namespace {

// A rotation whose y axis is `dir`.
glm::mat3 RotationWithY(const glm::vec3& dir)
{
  const glm::vec3 y = glm::normalize(dir);
  const glm::vec3 ref = std::abs(y.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
  const glm::vec3 x = glm::normalize(glm::cross(y, ref));
  return glm::mat3(x, y, glm::cross(x, y));
}

// Version 1 holes (a tube of `radius` from a surface point through bends and
// on out of the rock until it reached the ground, 1 m past each end) become
// carve shapes without a floor cut: the same tube, as a chain of capsules in
// the frame of the surface they were attached to.
void MigrateHoles(const json& j, Layout& l)
{
  auto it = j.find("holes");
  if (it == j.end() || !it->is_array() || it->empty()) return;
  TerrainGrid terrain;
  terrain.Build(l);
  for (const json& jh : *it) {
    Shape s;
    s.id = jh.value("id", 0u);
    s.name = jh.value("name", std::string("Hole"));
    s.floorCut = false;
    s.blend = l.params.blend;
    s.alignToNormal = true;
    if (jh.contains("attach")) cave::from_json(jh["attach"], s.attach);
    s.aroundDeg = jh.value("aroundDeg", 90.0f);
    glm::vec3 pos(0.0f), dirIn(0, 1, 0);
    if (jh.contains("pos")) jh["pos"].get_to(pos);
    if (jh.contains("dir")) jh["dir"].get_to(dirIn);
    const bool autoDir = jh.value("autoDir", true);
    const float radius = std::max(jh.value("radius", 1.5f), 0.1f);
    std::vector<glm::vec3> bends;
    if (jh.contains("points")) jh["points"].get_to(bends);
    if (s.id == 0) s.id = l.NewId();
    l.nextId = std::max(l.nextId, s.id + 1);

    glm::vec3 surface = pos, normal = glm::length(dirIn) > 1e-4f ? glm::normalize(dirIn) : glm::vec3(0, 1, 0);
    if (s.attach.kind != AttachKind::None && !SurfacePoint(l, s.attach, s.aroundDeg, surface, normal)) s.attach = {};
    glm::vec3 dir = autoDir || s.attach.kind == AttachKind::None ? normal : (glm::length(dirIn) > 1e-4f ? glm::normalize(dirIn) : normal);
    std::vector<glm::vec3> pts{surface};
    for (const glm::vec3& b : bends)
      if (glm::distance(b, pts.back()) > 0.05f) pts.push_back(b);
    const glm::vec3 first = pts.size() > 1 ? glm::normalize(pts[1] - pts[0]) : dir;
    if (pts.size() > 1 && autoDir && s.attach.kind != AttachKind::None) dir = glm::normalize(pts.back() - pts[pts.size() - 2]);
    float length = l.exterior.rockThickness;
    for (float t = 0.0f; t <= 300.0f; t += 0.25f)
      if (const glm::vec3 q = pts.back() + dir * t; q.y > terrain.Height(q.x, q.z)) {
        length = t;
        break;
      }
    std::vector<glm::vec3> path{surface - first * 1.0f};
    path.insert(path.end(), pts.begin(), pts.end());
    path.push_back(pts.back() + dir * (length + 1.0f));

    ShapeFrame frame;
    if (s.attach.kind == AttachKind::None) {
      s.pos = surface;
      s.rotationDeg = EulerDegFromRotation(RotationWithY(normal));
    }
    ShapeFrameOf(l, s, frame);
    for (size_t i = 0; i + 1 < path.size(); ++i) {
      const glm::vec3 seg = path[i + 1] - path[i];
      if (glm::length(seg) < 1e-3f) continue;
      Primitive p;
      p.kind = PrimitiveKind::Capsule;
      p.smooth = 0.0f;
      p.pos = frame.ToLocal(0.5f * (path[i] + path[i + 1]));
      p.rotationDeg = EulerDegFromRotation(glm::transpose(frame.rot) * RotationWithY(seg));
      p.size = glm::vec3(radius, 0.5f * glm::length(seg), radius);
      s.primitives.push_back(p);
    }
    l.shapes.push_back(std::move(s));
  }
}

}  // namespace

bool LoadLayout(const std::string& path, Layout& out, std::string* error)
{
  auto text = ReadTextFile(path);
  if (!text) {
    if (error) *error = "cannot read " + path;
    return false;
  }
  try {
    Layout l;
    const json j = json::parse(*text);
    j.get_to(l);
    MigrateLayout(l);  // files from before attach points
    if (j.value("version", 1) < 2) MigrateHoles(j, l);
    if (j.value("version",1)<4) {
      l.version=3;
      l.background=Background::Legacy;
    } else if (l.version!=4 || !j.contains("background") ||
               (j["background"]!="Legacy" && j["background"]!="Empty" && j["background"]!="Rock")) {
      throw std::runtime_error("Unsupported Carver layout version or background");
    }
    for (auto& s:l.shapes) for (auto& p:s.primitives) p.stretch=PrimitiveStretch(p);
    out = std::move(l);
    return true;
  } catch (const std::exception& e) {
    if (error) *error = e.what();
    return false;
  }
}

bool SaveLayout(const std::string& path, const Layout& layout, std::string* error)
{
  json data=layout;
  data["version"]=4;
  if (!WriteFileAtomic(path, data.dump(2))) {
    if (error) *error = "cannot write " + path;
    return false;
  }
  return true;
}

}  // namespace cave::carver
