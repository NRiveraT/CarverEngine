#include "BrushProfile.h"
#include <manifold/manifold.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace cave {

BrushProfile BrushProfile::Preset(ProfileKind kind)
{
  BrushProfile p;
  p.kind = kind;
  if (kind == ProfileKind::Primitive) return p;
  p.points = {{-.5f,-.5f},{.5f,-.5f},{.5f,.5f},{-.5f,.5f}};
  if (kind == ProfileKind::Wedge) p.points.pop_back();
  if (kind == ProfileKind::Roof)
    p.points = {{-.5f,-.5f},{.5f,-.5f},{.5f,0},{0,.5f},{-.5f,0}};
  if (kind == ProfileKind::Revolve)
    p.points = {{.16f,-.5f},{.5f,-.5f},{.34f,.5f},{.16f,.5f}};
  if (kind == ProfileKind::Sweep) p.path = {{-.5f,-.5f},{-.5f,.5f},{.5f,.5f}};
  return p;
}

namespace {
using V = glm::dvec2;
using Ring = std::vector<V>;
using manifold::Manifold;

void Require(bool ok, const char* text)
{
  if (!ok) throw std::invalid_argument(text);
}

double Cross(V a, V b) { return a.x*b.y - a.y*b.x; }
V Left(V a) { return {-a.y, a.x}; }
bool Intersects(V a, V b, V c, V d)
{
  if (glm::any(glm::lessThan(glm::max(a,b),glm::min(c,d))) ||
      glm::any(glm::lessThan(glm::max(c,d),glm::min(a,b)))) return false;
  return Cross(b-a,c-a)*Cross(b-a,d-a) <= 0 && Cross(d-c,a-c)*Cross(d-c,b-c) <= 0;
}

// Reject collapsed edges and crossings before passing polygons to Manifold.
// Return the signed area so authored points can be drawn in either order.
double Check(const Ring& ring)
{
  double area = 0;
  const size_t n = ring.size();
  for (size_t i = 0; i < n; ++i) {
    const V a = ring[i], b = ring[(i+1)%n];
    Require(glm::distance(a,b) > .0001, "Separate adjacent points.");
    area += Cross(a,b);
    for (size_t j = i+2; j < n; ++j) {
      if (i == 0 && j+1 == n) continue;
      Require(!Intersects(a,b,ring[j],ring[(j+1)%n]), "The outline crosses itself.");
    }
  }
  Require(std::abs(area) > 1e-8, "The outline has no area.");
  return area * .5;
}

V Miter(V incoming, V outgoing)
{
  const V a = glm::normalize(incoming), b = glm::normalize(outgoing);
  const double denom = 1 + glm::dot(a,b);
  Require(denom > .01, "The corner is too sharp for this width.");
  return Left(a+b) / denom;
}

Ring Inset(const Ring& ring, double distance)
{
  Ring inner;
  size_t n = ring.size();
  for (size_t i = 0; i < n; ++i) {
    auto p = ring[i];
    inner.push_back(p + distance*Miter(p-ring[(i+n-1)%n],ring[(i+1)%n]-p));
  }
  // A collapsed narrow part needs a topology change. Reject it rather
  // than creating an inverted wall or filling across a concave corner.
  for (size_t i = 0; i < n; ++i) {
    size_t j = (i+1)%n;
    Require(glm::dot(inner[j]-inner[i],ring[j]-ring[i]) > 0, "Reduce the inset or wall thickness.");
    for (size_t k = 0; k < n; ++k)
      Require(!Intersects(inner[i],inner[j],ring[k],ring[(k+1)%n]), "The inner wall crosses the outline.");
  }
  Require(Check(inner) > 0, "The inset is too deep.");
  return inner;
}

manifold::SimplePolygon Polygon(const Ring& ring)
{
  manifold::SimplePolygon result;
  for (auto p : ring) result.push_back({p.x, p.y});
  return result;
}

Manifold Sweep(const manifold::Polygons& section, const BrushProfile& p, glm::dvec3 size, double width)
{
  Require(p.path.size() >= 2 && p.path.size() <= BrushProfile::maxPath, "A sweep needs 2 to 24 path points.");
  Ring line, right, corridor;
  for (V q : p.path) {
    Require(glm::all(glm::lessThanEqual(glm::abs(q), V(.5))), "Keep path points inside the grid.");
    V center = q * V(size.x-width, size.z-width);
    if (!line.empty()) Require(glm::distance(line.back(),center) > .0001, "Separate the path points.");
    line.push_back(center);
  }
  const size_t n = line.size();
  for (size_t i = 0; i < n; ++i) {
    const auto a = i ? i-1 : 0, b = std::min(i+1,n-1);
    const auto normal = i && i+1<n ? Miter(line[i]-line[a],line[b]-line[i])
                                   : Left(glm::normalize(line[b]-line[a]));
    right.push_back(-normal);
    corridor.push_back(line[i] + .5*width*right.back());
  }
  for (size_t i = n; i-- > 0;) corridor.push_back(line[i] - .5*width*right[i]);
  Check(corridor);
  for (size_t i = 1; i < n; ++i) {
    const auto delta = line[i]-line[i-1];
    Require(glm::dot(delta,delta) > .5*width*std::abs(glm::dot(delta,right[i]-right[i-1])),
            "Reduce the sweep width or spread out the bends.");
  }

  // One ring per path point. Warp a capped, triangulated extrusion into
  // matching miter planes instead of unioning overlapping path segments.
  return Manifold::Extrude(section,double(n-1),int(n)-2).Warp([&](manifold::vec3& v) {
    const auto i = std::min(n-1,size_t(std::llround(v.z)));
    const auto q = line[i] + v.x*right[i];
    v = {q.x,v.y,q.y};
  });
}
} // namespace

bool BuildProfile(const BrushProfile& p, glm::vec3 dimensions, std::string& error, Manifold* output)
{
  try {
    Require(p.kind >= ProfileKind::Extrude && p.kind <= ProfileKind::Revolve, "Unknown profile.");
    Require(p.points.size() >= 3 && p.points.size() <= BrushProfile::maxPoints, "Use 3 to 32 outline points.");
    Require(glm::all(glm::greaterThanEqual(dimensions, glm::vec3(.001f))) &&
            glm::all(glm::lessThanEqual(dimensions, glm::vec3(100000))), "Invalid brush dimensions.");
    Require(p.inset >= 0 && p.wall >= 0 && p.inset < 100000 && p.wall < 100000, "Invalid wall or inset.");
    Require(p.segments >= 3 && p.segments <= 64 && p.degrees >= 1 && p.degrees <= 360, "Invalid revolution.");
    Require(p.sweepWidth >= .01f && p.sweepWidth <= .9f && p.path.size() <= BrushProfile::maxPath, "Invalid sweep width.");
    Require(std::abs(p.clipAngle) <= 85 && std::abs(p.clipHeight) <= .5f, "Invalid clipping plane.");
    const glm::dvec3 size(dimensions);
    const bool plan = p.kind == ProfileKind::Extrude;
    const bool lathe = p.kind == ProfileKind::Revolve;
    const bool sweep = p.kind == ProfileKind::Sweep;
    const double diameter = std::min(size.x,size.z);
    const double width = sweep ? p.sweepWidth * diameter : lathe ? diameter : size.x;
    Ring outline;
    for (V q : p.points) {
      Require(glm::all(glm::lessThanEqual(glm::abs(q), V(.5))) && (!lathe || q.x >= 0), "Keep points inside the profile grid.");
      outline.push_back(q * V(width, plan ? size.z : size.y));
    }
    if (Check(outline) < 0) std::reverse(outline.begin(),outline.end());
    if (p.inset > 0) outline = Inset(outline, p.inset);
    manifold::Polygons section{Polygon(outline)};
    const bool closed = p.shell && p.wall > 0 && !sweep && !lathe;
    Ring inner;
    if (p.wall > 0) {
      inner = Inset(outline,p.wall);
      if (!closed) {
        std::reverse(inner.begin(),inner.end());
        section.push_back(Polygon(inner));
      }
    }
    Manifold solid;
    if (lathe) {
      solid = Manifold::Revolve(section,p.segments,p.degrees).Rotate(-90).Scale({size.x/diameter,1.,size.z/diameter});
    } else if (sweep) {
      solid = Sweep(section,p,size,width);
    } else {
      const double depth = plan ? size.y : size.z;
      solid = Manifold::Extrude(section,depth);
      if (closed) {
        Require(depth > p.wall*2+.0001, "Wall thickness exceeds shell depth.");
        solid -= Manifold::Extrude({Polygon(inner)},depth-2*p.wall).Translate({0.,0.,p.wall});
      }
      solid = solid.Translate({0.,0.,-.5*depth});
      if (plan) solid = solid.Rotate(-90);
    }
    if (p.clip) {
      const double angle = glm::radians(double(p.clipAngle));
      solid = solid.TrimByPlane({std::sin(angle),-std::cos(angle),0},-p.clipHeight*size.y*std::cos(angle));
    }
    if (p.mirrored) solid = solid.Mirror({1.,0.,0.});
    Require(solid.Status() == Manifold::Error::NoError && !solid.IsEmpty() && solid.Volume() > 0,
            "This profile does not produce a closed solid.");
    Require(solid.NumTri() <= 8192, "Reduce the profile points or revolution segments.");
    const auto box = solid.BoundingBox();
    for (int k = 0; k < 3; ++k)
      Require(box.min[k] >= -.5*size[k]-.00001 && box.max[k] <= .5*size[k]+.00001,
              "Reduce the sweep width or move bends away from the boundary.");
    if (output) *output = std::move(solid);
    return true;
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
}
} // namespace cave
