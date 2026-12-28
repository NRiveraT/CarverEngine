#pragma once
// The point of a cell in dual contouring: Ju, Losasso, Schaefer and Warren 2002, "Dual Contouring of Hermite Data",
// https://www.cs.rice.edu/~jwarren/papers/dualcontour.pdf, sections 2.2 and 2.3.
// Every place where the surface crosses an edge of the cell gives a plane. The point is where these planes meet: on an
// edge or a corner of the rock if the cell holds one. The planes are kept as the triangular matrix of a QR decomposition,
// which is what makes the solution stable, and small singular values are cut off as the paper does.

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace cave::carver {

struct CellPlanes {
  // Rows of (A b), relative to "origin", turned into an upper triangle by Givens rotations. What would be a fourth row is
  // only the error that is left.
  glm::vec3 origin;
  float row[3][4]{};

  explicit CellPlanes(glm::vec3 origin) : origin(origin) {}

  void Add(glm::vec3 p, glm::vec3 n)
  {
    float in[4] = {n.x, n.y, n.z, glm::dot(n, p - origin)};
    for (int i = 0; i < 3; ++i) {
      if (in[i] == 0) continue;
      const float r = std::hypot(row[i][i], in[i]), c = row[i][i] / r, s = in[i] / r;
      for (int k = i; k < 4; ++k) {
        const float a = row[i][k], b = in[k];
        row[i][k] = c * a + s * b;
        in[k] = c * b - s * a;
      }
    }
  }

  struct Point {
    glm::vec3 p;
    // 0 on a flat surface, up to 1 where the cell holds an edge, more than 1 at a corner.
    float turn;
    // Where the planes meet if that is outside the cell: a corner or the line of an edge. The next cell may not know it.
    glm::vec3 beyond[2];
    int count = 0;
  };

  // The point nearest to "origin" that lies on the planes as well as possible, inside the cell.
  Point Solve(glm::vec3 lo, glm::vec3 hi) const
  {
    // Singular values of the triangle by one-sided Jacobi rotations (Hestenes 1958): its columns become orthogonal.
    glm::vec3 u[3], v[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int k = 0; k < 3; ++k) u[k] = {row[0][k], row[1][k], row[2][k]};
    for (int sweep = 0; sweep < 8; ++sweep) {
      bool done = true;
      for (const auto [i, j] : {std::pair{0, 1}, std::pair{0, 2}, std::pair{1, 2}}) {
        const float a = glm::dot(u[i], u[i]), b = glm::dot(u[j], u[j]), c = glm::dot(u[i], u[j]);
        if (std::abs(c) <= 1e-7f * std::sqrt(a * b)) continue;
        done = false;
        const float z = (b - a) / (2 * c), t = (z < 0 ? -1.f : 1.f) / (std::abs(z) + std::sqrt(1 + z * z));
        const float cosine = 1 / std::sqrt(1 + t * t), sine = cosine * t;
        const auto turn = [&](glm::vec3& x, glm::vec3& y) { const auto old = x; x = cosine * x - sine * y; y = sine * old + cosine * y; };
        turn(u[i], u[j]);
        turn(v[i], v[j]);
      }
      if (done) break;
    }
    float size[3];
    for (int k = 0; k < 3; ++k) size[k] = glm::length(u[k]);
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&](int a, int b) { return size[a] > size[b]; });
    const glm::vec3 rhs(row[0][3], row[1][3], row[2][3]);
    const auto part = [&](int k) { return v[k] * (glm::dot(u[k], rhs) / (size[k] * size[k])); };

    constexpr float small = .1f; // the paper's
    int rank = 0;
    while (rank < 3 && size[order[rank]] >= small) ++rank;
    Point out{origin, 0};
    if (!rank) return out;
    if (rank > 1) out.turn = size[order[1]] / size[order[0]] + (rank == 3 ? 1.f : 0.f);
    const auto inside = [&](glm::vec3 p) { return glm::all(glm::greaterThanEqual(p, lo)) && glm::all(glm::lessThanEqual(p, hi)); };
    glm::vec3 p[4] = {origin};
    for (int k = 0; k < rank; ++k) p[k + 1] = p[k] + part(order[k]);
    if (rank == 3) {
      if (inside(p[3])) { out.p = p[3]; return out; }
      out.beyond[out.count++] = p[3];
    }
    if (rank > 1) {
      // On the line of an edge, as far as it has to go to be in the cell. A corner outside belongs to another cell.
      const auto line = v[order[2]];
      float from = -1e9f, to = 1e9f;
      for (int k = 0; k < 3; ++k) {
        if (std::abs(line[k]) < 1e-6f) {
          if (p[2][k] < lo[k] || p[2][k] > hi[k]) to = -2e9f;
          continue;
        }
        const float a = (lo[k] - p[2][k]) / line[k], b = (hi[k] - p[2][k]) / line[k];
        from = std::max(from, std::min(a, b));
        to = std::min(to, std::max(a, b));
      }
      if (from <= to) { out.p = glm::clamp(p[2] + line * glm::clamp(0.f, from, to), lo, hi); return out; }
      out.beyond[out.count++] = p[2];
      out.turn = 0; // two slightly different slopes that meet elsewhere are no edge
      out.p = Within(lo, hi);
      return out;
    }
    out.p = inside(p[1]) ? p[1] : Within(lo, hi);
    return out;
  }

  // The point of the cell with the smallest error: one coordinate after the other (projected Gauss-Seidel).
  glm::vec3 Within(glm::vec3 lo, glm::vec3 hi) const
  {
    constexpr float middle = 1e-3f; // a weak pull to "origin" where the planes leave a choice
    float a[3][3], b[3];
    for (int i = 0; i < 3; ++i) {
      b[i] = 0;
      for (int k = 0; k < 3; ++k) b[i] += row[k][i] * row[k][3];
      for (int j = 0; j < 3; ++j) {
        a[i][j] = i == j ? middle : 0;
        for (int k = 0; k < 3; ++k) a[i][j] += row[k][i] * row[k][j];
      }
    }
    lo -= origin, hi -= origin;
    glm::vec3 x(0);
    for (int round = 0; round < 24; ++round)
      for (int i = 0; i < 3; ++i) x[i] = glm::clamp((b[i] - a[i][(i + 1) % 3] * x[(i + 1) % 3] - a[i][(i + 2) % 3] * x[(i + 2) % 3]) / a[i][i], lo[i], hi[i]);
    return origin + x;
  }
};

} // namespace cave::carver
