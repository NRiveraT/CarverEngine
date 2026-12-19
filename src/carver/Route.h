#pragma once
// Auto-routing for new passages: A* on a 2D grid over the floor plane (XZ)
// between the two lead-ins, around every chamber and passage whose height
// range overlaps the new passage's, then Ramer-Douglas-Peucker to turn the
// grid path into a few control points. Heights are interpolated by distance
// between the two ends.

#include <carver/Layout.h>

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace cave::carver {

struct RouteResult {
  bool ok = false;               // false: no route found; the passage stays straight
  std::string message;
  std::vector<PassagePoint> points;  // control points between the two lead-ins
  float maxSlopeDeg = 0.0f;      // of the routed centre line, before smoothing
  float lengthM = 0.0f;
  double ms = 0.0;
};

struct RouteOptions {
  float cell = 1.0f;        // grid resolution, metres
  float clearance = 1.0f;   // extra space kept from obstacles, beyond the passage's half-width
  float turnPenalty = 0.6f; // per 45 degrees of turn, in cells: keeps paths smooth
  float simplify = 0.5f;    // RDP tolerance, metres
};

// Routes passage `p` (its attaches must be set) and returns its new control points.
RouteResult RoutePassage(const Layout& layout, const Passage& p, const RouteOptions& options = {});

// Ramer-Douglas-Peucker on a 2D polyline: indices of the points kept.
std::vector<size_t> SimplifyRdp(const std::vector<glm::vec2>& line, float tolerance);

}  // namespace cave::carver
