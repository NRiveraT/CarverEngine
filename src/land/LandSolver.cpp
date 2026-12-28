#include "LandSolver.h"

#include "LandKernels.h"
#include "LandMath.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <queue>
#ifdef _WIN32
#include <windows.h>
#endif

namespace cave::land {
namespace {

using std::max;
using std::min;
using Field = std::vector<float>;

constexpr int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1}, DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr float DL[8] = {1, 1.41421356f, 1, 1.41421356f, 1, 1.41421356f, 1, 1.41421356f};

// Loose rock rests at 35 degrees. Between two of the eight directions the slope can be 8 % larger, 37 degrees.
constexpr float kRest = .70f, kSteep = .7813f;  // tan 35, tan 38

struct Cancelled {};

void GiveWay()
{
#ifdef _WIN32
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
}

struct Grid {
  int n = 0;
  float dx = 0;
  Field v;
  Grid() = default;
  Grid(int points, float size, float value = 0) : n(points), dx(size / (points - 1)), v(size_t(points) * points, value) {}
  float& operator()(int x, int y) { return v[size_t(y) * n + x]; }
  float operator()(int x, int y) const { return v[size_t(y) * n + x]; }
};

double Volume(const Grid& g)
{
  double s = 0;
  for (const float h : g.v) s += h;
  return s * g.dx * g.dx;
}

float Spline(const Grid& g, float x, float y)  // cubic B-spline: two smooth derivatives
{
  const float u = std::clamp(x / g.dx, 0.f, g.n - 1.001f), v = std::clamp(y / g.dx, 0.f, g.n - 1.001f);
  const int ix = int(u), iy = int(v);
  const auto weights = [](float t, float* o) {
    o[0] = (1 - t) * (1 - t) * (1 - t) / 6;
    o[1] = (3 * t * t * t - 6 * t * t + 4) / 6;
    o[2] = (-3 * t * t * t + 3 * t * t + 3 * t + 1) / 6;
    o[3] = t * t * t / 6;
  };
  float wx[4], wy[4], r = 0;
  weights(u - ix, wx);
  weights(v - iy, wy);
  for (int j = 0; j < 4; ++j)
    for (int i = 0; i < 4; ++i) r += wx[i] * wy[j] * g(std::clamp(ix + i - 1, 0, g.n - 1), std::clamp(iy + j - 1, 0, g.n - 1));
  return r;
}

struct Near { float distance, z; };

struct Water { std::vector<int> order; Field full, area, share; };  // order: from the outlets upward

class Solver {
public:
  Solver(const LandPlan& plan, const SolveOptions& options)
      : plan_(plan), options_(options), size_(plan.size), unit_(plan.Feature() / 512), up_(10000 / plan.Feature()),
        rows_(options.threads > 0 ? options.threads : max(1, int(std::thread::hardware_concurrency()) - 2), options.background ? GiveWay : nullptr),
        kernels_(!options.plain && HasAvx2() ? Avx2Kernels() : PlainKernels())
  {
    if (options.background) GiveWay();  // Solve has a thread of its own then
    for (const Line& l : plan.lines) {
      if (l.kind == Line::Crest) crests_.push_back(Curve(l));
      if (l.kind == Line::River) rivers_.push_back(Curve(l));
      if (l.kind == Line::Road) roads_.push_back(Curve(l));
      if (l.kind == Line::Flat) flats_.push_back(l);
    }
    Layers();
  }

  Solved Run()
  {
    const auto begin = std::chrono::steady_clock::now();
    Show("Lines", LinesOnly(), {});
    Grid h = Range();
    Hold(h);
    Show("Rough heights", h, {});
    // Steps of cutting and breaking per size, after PredefinedErosion() of Schott 2024. Rounds: how often the rivers lay down what they carry.
    struct Stage { int points, cut, rounds; float from, to; };
    static constexpr Stage stages[] = {{256, 3000, 16, .06f, .2f}, {512, 1500, 10, .2f, .45f}, {1024, 700, 6, .45f, .94f}, {2048, 400, 4, .94f, .95f}};
    rock_ = std::move(h);
    loose_ = Grid(rock_.n, size_);
    for (const Stage& a : stages) {
      if (a.points > plan_.points) break;
      const float to = a.points == plan_.points ? .94f : a.to;
      const auto part = [&](float t) { return Mix(a.from, to, t); };
      Refine(a.points);
      Softness();
      Rivers(int(a.cut * plan_.rain), max(1, int(8 * a.cut / 3000.f + .5f)), a.points, part(0), part(.35f));
      Creep();
      Break(a.points, part(.5f));
      Settle(a.rounds, a.points, part(.75f), part(1));
      Hold(rock_);
    }
    Say("Holding the lines", .94f);
    Finish();
    Solved r;
    Say("Maps", .97f);
    Maps(r.land);
    Measure(r);
    r.check.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    Say("Done", 1);
    return r;
  }

private:
  // ---- lines ------------------------------------------------------------------------------------------------------------

  static Line Curve(const Line& l)  // Catmull-Rom through the drawn points, heights go straight from point to point
  {
    Line r = l;
    r.points.clear();
    const auto& p = l.points;
    const int n = int(p.size());
    for (int i = 0; i + 1 < n; ++i) {
      const Point a = p[max(0, i - 1)], b = p[i], c = p[i + 1], d = p[min(n - 1, i + 2)];
      for (int k = 0; k < 8; ++k) {
        const float t = k / 8.f, t2 = t * t, t3 = t2 * t;
        const auto f = [&](float a, float b, float c, float d) {
          return n < 3 ? Mix(b, c, t) : .5f * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t2 + (3 * b - a - 3 * c + d) * t3);
        };
        r.points.push_back({f(a.x, b.x, c.x, d.x), f(a.y, b.y, c.y, d.y), Mix(b.z, c.z, t)});
      }
    }
    r.points.push_back(p.back());
    return r;
  }

  static Near Nearest(const std::vector<Line>& lines, float x, float y)
  {
    Near best{1e9f, 0};
    for (const Line& l : lines)
      for (size_t k = 0; k + 1 < l.points.size(); ++k) {
        const Point &a = l.points[k], &b = l.points[k + 1];
        const float ax = b.x - a.x, ay = b.y - a.y, q = ax * ax + ay * ay;
        const float t = q > 0 ? std::clamp(((x - a.x) * ax + (y - a.y) * ay) / q, 0.f, 1.f) : 0;
        const float d = Length(x - a.x - ax * t, y - a.y - ay * t) - (l.kind == Line::Road ? l.width * .5f : 0);
        if (d < best.distance) best = {d, Mix(a.z, b.z, t)};
      }
    return best;
  }

  float Border(float x, float y) const { return min(min(x, y), min(size_ - x, size_ - y)); }
  float RoundBorder(float x, float y) const  // the same with rounded corners
  {
    const float r = .24f * size_, a = max(0.f, std::fabs(x - size_ / 2) - size_ / 2 + r), b = max(0.f, std::fabs(y - size_ / 2) - size_ / 2 + r);
    return min(r - Length(a, b), Border(x, y));
  }

  enum : uint8_t { Free, Low, Crest };  // Low: rivers and the ground around the mountain

  void Mark(int n)
  {
    kind_.assign(size_t(n) * n, Free);
    pin_.assign(kind_.size(), 0);
    const float dx = size_ / (n - 1), u = unit_, reach = Mix(1.45f, 2.3f, plan_.round);
    rows_(n, [&](int y) {
      for (int x = 0; x < n; ++x) {
        const size_t i = size_t(y) * n + x;
        const float X = x * dx, Y = y * dx;
        const Near c = Nearest(crests_, X, Y);
        // A crest shapes the land within a radius that grows with its height (constraint radius of Hnaidi 2010)
        const float edge = plan_.edge * (.6f + .5f * Noise(X / (70 * u), Y / (70 * u), plan_.seed + 9) + .2f * Noise(X / (25 * u), Y / (25 * u), plan_.seed + 13));
        if (RoundBorder(X, Y) <= max(edge, dx * .5f) || c.distance > reach * c.z * (1 + .35f * Noise(X / (70 * u), Y / (70 * u), plan_.seed + 10)) + 14 * u) {
          kind_[i] = Low;
          continue;
        }
        if (c.distance < dx * .71f) { kind_[i] = Crest; pin_[i] = max(.5f, c.z); }
        if (!rivers_.empty())
          if (const Near r = Nearest(rivers_, X, Y); r.distance < dx * .71f) { kind_[i] = Low; pin_[i] = r.z; }
      }
    });
  }

  // Built ground keeps its height. Beside it a bank up or down, gentle where little is missing and a wall in steep rock: an even slope
  // would never meet a slope that is steeper, and take or bury the whole mountain side. A road waits for the grid that can show its
  // width: on a coarser one it would be a broad ramp, and the water would carve the mountain around that.
  void Build()
  {
    fixed_.assign(rock_.v.size(), 0);
    std::vector<Line> roads;
    for (const Line& r : roads_) if (r.width >= 4 * rock_.dx) roads.push_back(r);
    if (flats_.empty() && roads.empty()) return;
    rows_(rock_.n, [&](int y) {
      for (int x = 0; x < rock_.n; ++x) {
        const float X = x * rock_.dx, Y = y * rock_.dx, rim = rock_.dx * 1.5f;
        Near b = Nearest(roads, X, Y);
        for (const Line& f : flats_)
          if (const float d = Length(X - f.points[0].x, Y - f.points[0].y) - f.width; d < b.distance) b = {d, f.points[0].z};
        const size_t i = size_t(y) * rock_.n + x;
        float &r = rock_.v[i], &l = loose_.v[i];
        if (b.distance < rim) { carried_.v[i] += l; r = b.z; l = 0; fixed_[i] = 1; }
        else if (b.distance < 80) {
          const float e = (b.distance - rim) * 1.1f, high = b.z + e + .5f * e * e, low = b.z - e * .8f - .5f * e * e, h = r + l;
          if (h > high) { const float take = min(l, h - high); l -= take; carried_.v[i] += take; r = high - l; }
          else if (h < low) r = low - l;
        }
      }
    });
  }

  // ---- layers of hard and soft rock ---------------------------------------------------------------------------------------

  void Layers()  // uneven thickness, softness per quarter of a metre of depth
  {
    if (plan_.layers <= 0) return;
    Field tops;
    float z = -60;
    for (int i = 0; z < 900; ++i) {
      z += plan_.layerheight * (.45f + 1.1f * ((Hash(i, 7, plan_.seed) & 1023) / 1023.f));
      tops.push_back(z);
    }
    layer_.assign(3800, 1.f);
    const float soft = min(.8f, plan_.layerheight * .06f);
    for (int j = 0; j < 3800; ++j) {
      const float t = j * .25f - 60;
      const size_t i = std::lower_bound(tops.begin(), tops.end(), t) - tops.begin();
      if (i == 0 || i >= tops.size()) continue;
      const float mid = tops[i - 1] + .5f * (tops[i] - tops[i - 1]);
      layer_[j] = Exp(plan_.layers * Mix(1.f, -2.f, Smooth(0, soft, tops[i] - t) * Smooth(mid, mid + soft, t)));
    }
  }
  float Layer(float x, float y, float z) const
  {
    if (layer_.empty()) return 1;
    const float t = 60 + plan_.tilt * (.8f * (x - size_ / 2) + .6f * (y - size_ / 2)) + 2.5f * unit_ * Noise(x / (80 * unit_), y / (80 * unit_), plan_.seed + 70);
    return layer_[std::clamp(int((z + t) * 4), 0, 3799)];
  }

  // Hard and soft rock: a map that multiplies the strength of the rivers, as noiseBuffer in spe_shader.glsl of Schott 2023
  void Softness()
  {
    patches_ = rest_ = Grid(rock_.n, size_);
    rows_(rock_.n, [&](int y) {
      for (int x = 0; x < rock_.n; ++x)
        patches_(x, y) = Exp(1.92f * plan_.patchy * Fbm(x * rock_.dx / (50 * unit_), y * rock_.dx / (50 * unit_), plan_.seed + 400, 5));
    });
    rows_(rock_.n, [&](int y) {
      for (int x = 0; x < rock_.n; ++x) rest_(x, y) = kRest * (.92f + .16f * std::min(.5f, .5f * std::fabs(Fbm(x * rock_.dx / (9 * unit_), y * rock_.dx / (9 * unit_), plan_.seed + 600, 3)) * 2));
    });
  }

  // ---- values between lines ----------------------------------------------------------------------------------------------

  Grid Resize(const Grid& g, int n)
  {
    Grid r(n, size_);
    rows_(n, [&](int y) { for (int x = 0; x < n; ++x) r(x, y) = Spline(g, x * r.dx, y * r.dx); });
    return r;
  }

  Grid Double(const Grid& g, int n)  // Catmull-Rom through the points, the bicubic doubling of Schott 2024
  {
    Grid r(n, size_);
    const auto cubic = [](float a, float b, float c, float d, float t) { return b + .5f * t * ((c - a) + t * ((2 * (a - b) + 3 * (c - b) - (d - b)) + t * (3 * (b - c) + (d - a)))); };
    rows_(n, [&](int y) {
      for (int x = 0; x < n; ++x) {
        const float u = min(x * r.dx / g.dx, g.n - 1.001f), v = min(y * r.dx / g.dx, g.n - 1.001f);
        const int ix = int(u), iy = int(v);
        float q[4];
        for (int j = 0; j < 4; ++j) {
          const int Y = std::clamp(iy + j - 1, 0, g.n - 1);
          q[j] = cubic(g(max(ix - 1, 0), Y), g(ix, Y), g(ix + 1, Y), g(min(ix + 2, g.n - 1), Y), u - ix);
        }
        r(x, y) = cubic(q[0], q[1], q[2], q[3], v - iy);
      }
    });
    return r;
  }

  void Blur(Grid& g, float metres)  // three box passes in each direction
  {
    const int r = int(metres / g.dx + .5f), n = g.n;
    if (r < 1) return;
    Grid t = g;
    for (int k = 0; k < 3; ++k) {
      rows_(n, [&](int y) {
        double s = 0;
        for (int i = -r; i <= r; ++i) s += g(std::clamp(i, 0, n - 1), y);
        for (int x = 0; x < n; ++x) { t(x, y) = float(s / (2 * r + 1)); s += g(min(n - 1, x + r + 1), y) - g(max(0, x - r), y); }
      });
      rows_(n, [&](int x) {
        double s = 0;
        for (int i = -r; i <= r; ++i) s += t(x, std::clamp(i, 0, n - 1));
        for (int y = 0; y < n; ++y) { g(x, y) = float(s / (2 * r + 1)); s += t(x, min(n - 1, y + r + 1)) - t(x, max(0, y - r)); }
      });
    }
  }

  // Values known at some points, spread over all others: summed up on coarser and coarser grids and filled from there (pull and push,
  // Gortler and others 1996). exact: the known points keep their value and the rest is relaxed to the smoothest surface between them,
  // which is the diffusion of Hnaidi and others 2010, section 5.2, written from the paper.
  Grid Spread(const Grid& values, const Field& known, bool exact)
  {
    struct Level { Grid sum; Field weight; };
    std::vector<Level> levels{{values, known}};
    for (size_t i = 0; i < known.size(); ++i) levels[0].sum.v[i] *= known[i];
    while (levels.back().sum.n > 4) {
      const Level& a = levels.back();
      const int m = (a.sum.n + 1) / 2;
      Level b{Grid(m, size_), Field(size_t(m) * m)};
      rows_(m, [&](int y) {
        for (int x = 0; x < m; ++x) {
          float s = 0, q = 0;
          for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
              const int X = 2 * x + i, Y = 2 * y + j;
              if (X < 0 || Y < 0 || X >= a.sum.n || Y >= a.sum.n) continue;
              const float k = (i ? .5f : 1.f) * (j ? .5f : 1.f);
              s += k * a.sum(X, Y);
              q += k * a.weight[size_t(Y) * a.sum.n + X];
            }
          b.sum(x, y) = s;
          b.weight[size_t(y) * m + x] = q;
        }
      });
      levels.push_back(std::move(b));
    }
    Grid up = levels.back().sum;
    for (size_t i = 0; i < up.v.size(); ++i) up.v[i] /= max(1e-6f, levels.back().weight[i]);
    for (int k = int(levels.size()) - 2; k >= 0; --k) {
      const Level& l = levels[k];
      Grid r = Resize(up, l.sum.n);
      const int n = r.n;
      for (size_t i = 0; i < r.v.size(); ++i)
        if (l.weight[i] > 0) r.v[i] = Mix(r.v[i], l.sum.v[i] / l.weight[i], exact ? 1 : min(1.f, l.weight[i]));
      if (exact) {
        Grid t = r;
        for (int round = 0; round < 5 * (k + 1); ++round) {
          rows_(n, [&](int y) {
            for (int x = 0; x < n; ++x)
              if (const size_t i = size_t(y) * n + x; l.weight[i] <= 0)
                t.v[i] = .25f * (r(max(0, x - 1), y) + r(min(n - 1, x + 1), y) + r(x, max(0, y - 1)) + r(x, min(n - 1, y + 1)));
          });
          std::swap(r.v, t.v);
        }
      }
      up = std::move(r);
    }
    return up;
  }

  // Brings the drawn lines back to their height after erosion, on a grid of 8 m, so that the notches in a crest stay. This is the
  // uplift that goes on while a mountain wears down (Schott 2023 adds it in every step).
  void Hold(Grid& g)
  {
    constexpr int m = 65;
    Grid miss(m, size_);
    Field known(size_t(m) * m, 0.f);
    const bool own = &g == &rock_ && loose_.n == g.n;
    const auto top = [&](int x, int y) { return g(x, y) + (own ? loose_(x, y) : 0.f); };
    const int r = int(4 * size_ / 512 / g.dx + .5f);
    for (int y = 0; y < g.n; ++y)
      for (int x = 0; x < g.n; ++x) {
        const size_t i = size_t(y) * g.n + x;
        if (!kind_[i]) continue;
        const size_t o = size_t(int(y * g.dx / miss.dx + .5f)) * m + int(x * g.dx / miss.dx + .5f);
        known[o] += 1;
        if (kind_[i] == Low && pin_[i] == 0) continue;  // the ground around the mountain does not rise with it
        float now = top(x, y);
        if (kind_[i] == Crest)  // a crest may wander that far beside its line
          for (int b = max(0, y - r); b <= min(g.n - 1, y + r); ++b)
            for (int a = max(0, x - r); a <= min(g.n - 1, x + r); ++a) now = max(now, top(a, b));
        miss.v[o] += pin_[i] - now;
      }
    for (int y = 0; y < m; ++y)
      for (int x = 0; x < m; ++x) {
        const size_t o = size_t(y) * m + x;
        if (known[o] > 0) { miss.v[o] /= known[o]; known[o] = 1; }
        else if (RoundBorder(x * miss.dx, y * miss.dx) < miss.dx * 1.5f) known[o] = 1;
      }
    const Grid lift = Spread(miss, known, false);
    rows_(g.n, [&](int y) { for (int x = 0; x < g.n; ++x) g(x, y) += Spline(lift, x * g.dx, y * g.dx); });
  }

  // ---- water ---------------------------------------------------------------------------------------------------------------

  // Priority-Flood with a small rise (Barnes, Lehman, Mulla 2014), written from the paper: from the lowest outlet upward, pits filled
  // until they spill. Then multiple flow (Freeman 1991): water goes to every lower neighbour, weighted with slope^1.3 as in Schott 2024.
  Water Flow(const Grid& g, const std::vector<uint8_t>& outlet, float rise, bool crestsShed)
  {
    const int n = g.n;
    const size_t N = g.v.size();
    Water w;
    w.order.reserve(N);
    w.full = g.v;
    std::vector<uint8_t> seen(N, 0);
    const auto key = [&](int i) {  // the bits of a float in the order of its value
      const uint32_t b = std::bit_cast<uint32_t>(w.full[i]);
      return (uint64_t(b >> 31 ? ~b : b | 0x80000000u) << 32) | uint32_t(i);
    };
    std::priority_queue<uint64_t, std::vector<uint64_t>, std::greater<uint64_t>> queue;
    for (int i = 0; i < int(N); ++i)
      if (outlet[i] == Low) { seen[i] = 1; queue.push(key(i)); }
    while (!queue.empty()) {
      const int i = int(uint32_t(queue.top())), x = i % n, y = i / n;
      queue.pop();
      w.order.push_back(i);
      for (int k = 0; k < 8; ++k) {
        const int X = x + DX[k], Y = y + DY[k];
        if (X < 0 || Y < 0 || X >= n || Y >= n) continue;
        const int j = Y * n + X;
        if (seen[j]) continue;
        seen[j] = 1;
        w.full[j] = max(w.full[j], w.full[i] + rise * DL[k]);
        queue.push(key(j));
      }
    }
    w.share.assign(N * 8, 0.f);
    rows_(n, [&](int y) {
      for (int x = 0; x < n; ++x) {
        const int i = y * n + x;
        if (outlet[i] == Low) continue;
        float s[8], sum = 0;
        for (int pass = 0; pass < 2 && sum <= 0; ++pass)
          for (int k = 0; k < 8; ++k) {
            s[k] = 0;
            const int X = x + DX[k], Y = y + DY[k];
            if (X < 0 || Y < 0 || X >= n || Y >= n) continue;
            const int j = Y * n + X;
            if (!pass && crestsShed && outlet[j] == Crest && outlet[i] != Crest) continue;  // drawn crests take no water from their sides
            if (const float d = w.full[i] - w.full[j]; d > 0) sum += s[k] = Pow(d / (DL[k] * g.dx), 1.3f);
          }
        if (sum > 0) for (int k = 0; k < 8; ++k) w.share[size_t(i) * 8 + k] = s[k] / sum;
      }
    });
    w.area.assign(N, g.dx * g.dx);
    for (size_t o = N; o-- > 0;) {
      const int i = w.order[o];
      for (int k = 0; k < 8; ++k)
        if (const float q = w.share[size_t(i) * 8 + k]; q > 0) w.area[size_t(i) + DY[k] * n + DX[k]] += w.area[i] * q;
    }
    return w;
  }

  static std::vector<uint8_t> Rim(int n)
  {
    std::vector<uint8_t> rim(size_t(n) * n, Free);
    for (int i = 0; i < n; ++i) rim[i] = rim[size_t(n - 1) * n + i] = rim[size_t(i) * n] = rim[size_t(i) * n + n - 1] = Low;
    return rim;
  }

  // ---- 1. the range --------------------------------------------------------------------------------------------------------

  // Steady river profiles solved from the outlets upward: height = height below + uplift x travel time (Steer 2021, after
  // github.com/philippesteer/Saleve, MIT), here on water that splits over several neighbours, because one alone gives straight lines on
  // a grid. m = 0.4, the exponent of Schott 2024 halved. Below the area A0 loose rock instead of rivers sets the slope (debris term of
  // Schott 2023), which gives straight upper slopes. The uplift comes from the drawn crests: (drawn height - height of the mouth) /
  // travel time (chi of Perron and Royden 2013), spread between the lines.
  Grid Range()
  {
    const float A0 = Pow(Mix(250.f, 1200.f, plan_.round) * unit_ * unit_, .4f), u = unit_;
    Grid h, lift;
    for (int n = 64; n <= 256; n *= 2) {
      Mark(n);
      const size_t N = size_t(n) * n;
      const float dx = size_ / (n - 1);
      if (n == 64) {
        h = Grid(n, size_);
        Field known(N, 0.f);
        for (size_t i = 0; i < N; ++i) if (kind_[i]) { known[i] = 1; h.v[i] = pin_[i]; }
        h = Spread(h, known, false);
        lift = Grid(n, size_, 1);
      } else {
        h = Resize(h, n);
        lift = Resize(lift, n);
      }
      rows_(n, [&](int y) {
        for (int x = 0; x < n; ++x) h(x, y) += (n == 64 ? 6 : 1) * dx * .18f * Fbm(x * dx / (60 * u) * n / 64, y * dx / (60 * u) * n / 64, plan_.seed + n, 4);
      });
      for (int round = 0, rounds = n == 64 ? 40 : n == 128 ? 20 : 10; round < rounds; ++round) {
        Say("Rivers and crests", .06f * (n == 64 ? .2f * round / rounds : n == 128 ? .2f + .3f * round / rounds : .5f + .5f * round / rounds));
        for (size_t i = 0; i < N; ++i) if (kind_[i]) h.v[i] = pin_[i];
        const Water w = Flow(h, kind_, .0006f, true);
        Field chi(N, 0.f), foot(N, 0.f);
        for (const int i : w.order) {
          if (kind_[i] == Low) { h.v[i] = foot[i] = pin_[i]; continue; }
          float z = 0, base = 0, time = 0, way = 0;
          for (int k = 0; k < 8; ++k)
            if (const float q = w.share[size_t(i) * 8 + k]; q > 0) {
              const size_t j = size_t(i) + DY[k] * n + DX[k];
              z += q * h.v[j];
              base += q * foot[j];
              time += q * chi[j];
              way += q * DL[k] * dx;
            }
          const float travel = way / (Pow(w.area[i], .4f) + A0);
          chi[i] = time + travel;
          foot[i] = base;
          h.v[i] = z + lift.v[i] * travel;
        }
        Grid want(n, size_);
        Field known(N, 0.f);
        for (size_t i = 0; i < N; ++i)
          if (kind_[i] == Crest && chi[i] > 0) { want.v[i] = std::clamp((pin_[i] - foot[i]) / chi[i], 0.f, 400.f); known[i] = 1; }
        const Grid spread = Spread(want, known, false);
        for (size_t i = 0; i < N; ++i) lift.v[i] = Mix(lift.v[i], spread.v[i], round ? .5f : 1.f);
      }
    }
    if (plan_.round > 0) Blur(h, 3 * plan_.round * unit_);
    return h;
  }

  // ---- 2. erosion ------------------------------------------------------------------------------------------------------------
  // rock_ and loose_ are the two layers of the ground, carried_ is what the rivers hold. Rock moves between the three and over the
  // border, it never appears or vanishes (as in Jain, Benes, Cordonnier 2024).

  void Refine(int n)
  {
    if (n > rock_.n) {
      const double had = Volume(loose_);
      rock_ = Double(rock_, n);
      loose_ = Double(loose_, n);
      for (float& v : loose_.v) v = max(0.f, v);
      if (const double now = Volume(loose_); now > 0) for (float& v : loose_.v) v = float(v * (had / now));
      const double held = Volume(carried_);
      carried_ = Resize(carried_, n);
      if (const double now = Volume(carried_); now > 0) for (float& v : carried_.v) v = float(v * (held / now));
    } else carried_ = Grid(n, size_);
    Mark(n);
    Build();
    // The outermost points and everything built stay as they are
    open_.assign(rock_.v.size(), 1);
    for (size_t i = 0; i < open_.size(); ++i) open_[i] = 1 - fixed_[i];
    for (int i = 0; i < n; ++i) open_[i] = open_[size_t(n - 1) * n + i] = open_[size_t(i) * n] = open_[size_t(i) * n + n - 1] = 0;
  }

  Grid Ground() const
  {
    Grid h = rock_;
    for (size_t i = 0; i < h.v.size(); ++i) h.v[i] += loose_.v[i];
    return h;
  }

  // The padded copy the kernels work on, in metres of Schott 2024: the width "feature" counts as 10 km.
  struct Work {
    KernelGrid g;
    ptrdiff_t stride = 0;
    Field height, next, water, soft, open, flux[8];
    size_t At(int x, int y) const { return size_t(y + 1) * stride + x + 8; }
  };
  Work Start(bool water)
  {
    Work w;
    const int n = w.g.n = rock_.n;
    w.stride = n + 16;
    w.g.cell = rock_.dx * up_;
    const size_t S = size_t(w.stride) * (n + 2);
    w.height.assign(S, 1e30f);
    w.open.assign(S, 0);
    w.soft.assign(S, 1);
    if (water) { w.water.assign(S, 0); for (auto& f : w.flux) f.assign(S, 0); }
    for (int k = 0; k < 8; ++k) { w.g.off[k] = DY[k] * w.stride + DX[k]; w.g.inv[k] = 1 / (DL[k] * w.g.cell); }
    for (int y = 0; y < n; ++y)
      for (int x = 0; x < n; ++x) {
        const size_t i = size_t(y) * n + x, o = w.At(x, y);
        w.height[o] = (rock_.v[i] + loose_.v[i]) * up_;
        w.open[o] = open_[i];
      }
    w.next = w.height;
    return w;
  }
  // Brings the two layers to the height of the work copy. What went away was loose first, then rock. What was added is loose.
  void Take(const Work& w, bool carry)
  {
    const double before = Volume(rock_);
    rows_(rock_.n, [&](int y) {
      for (int x = 0; x < rock_.n; ++x) {
        const size_t i = size_t(y) * rock_.n + x;
        if (open_[i] <= 0) continue;
        float &r = rock_.v[i], &l = loose_.v[i];
        const float d = w.height[w.At(x, y)] / up_ - (r + l);
        if (std::fabs(d) < 2e-5f) continue;
        if (d > 0) { l += d; if (carry) carried_.v[i] -= d; continue; }
        const float take = min(l, -d);
        l -= take;
        r -= -d - take;
        if (carry) carried_.v[i] += -d;
      }
    });
    cut_ += before - Volume(rock_);
  }

  void Rivers(int steps, int turns, int points, float from, float to)
  {
    Work w = Start(true);
    const float strength = .0005f;
    for (int t = 0; t < turns; ++t) {
      rows_(w.g.n, [&](int y) {
        for (int x = 0; x < w.g.n; ++x) { const size_t o = w.At(x, y); w.soft[o] = patches_(x, y) * Layer(x * rock_.dx, y * rock_.dx, w.height[o] / up_); }
      });
      float* flux[8];
      for (int k = 0; k < 8; ++k) flux[k] = w.flux[k].data();
      for (int s = 0; s < steps / turns; ++s) {
        if (s % 16 == 0) Say(points == 256 ? "Rivers cut in" : "Streams cut in", Mix(from, to, (t + float(s * turns) / max(1, steps)) / turns));
        rows_(w.g.n, [&](int y) { kernels_.share(w.g, w.height.data(), w.water.data(), flux, w.At(0, y)); });
        rows_(w.g.n, [&](int y) { kernels_.cut(w.g, w.height.data(), w.next.data(), w.water.data(), flux, w.soft.data(), w.open.data(), strength, w.At(0, y)); });
        std::swap(w.height, w.next);
      }
      Take(w, true);
      if (t + 1 < turns) {  // the land rises again between two turns
        Hold(rock_);
        for (int y = 0; y < w.g.n; ++y)
          for (int x = 0; x < w.g.n; ++x)
            if (const size_t i = size_t(y) * w.g.n + x; open_[i] > 0) w.height[w.At(x, y)] = (rock_.v[i] + loose_.v[i]) * up_;
      }
    }
    if (points == 256) Show("Rivers cut in", rock_, loose_);
  }

  // Creep of the soil on old hills: diffusion, the hillslope term of Schott 2023
  void Creep()
  {
    if (plan_.round <= 0) return;
    Work w = Start(false);
    Grid h = Ground();
    Blur(h, 1.6f * plan_.round * unit_);
    for (int y = 0; y < h.n; ++y) for (int x = 0; x < h.n; ++x) if (open_[size_t(y) * h.n + x] > 0) w.height[w.At(x, y)] = h(x, y) * up_;
    const double had = Volume(rock_) + Volume(loose_);
    Take(w, false);
    left_ += had - Volume(rock_) - Volume(loose_);  // a blur keeps the volume but for a little at fixed points
  }

  template <class F> void Around(int i, F&& f) const  // every neighbour and the distance to it
  {
    const int n = rock_.n, x = i % n, y = i / n;
    for (int k = 0; k < 8; ++k) {
      const int X = x + DX[k], Y = y + DY[k];
      if (X >= 0 && Y >= 0 && X < n && Y < n) f(Y * n + X, DL[k] * rock_.dx);
    }
  }

  // The highest surface below h on which no point stands steeper above a neighbour than it can hold, found exactly: from the low points
  // upward, like a Priority-Flood with a slope instead of a level. limit(point, height of the neighbour) gives the slope or a negative
  // number for a point that must not move, floor the height it cannot fall below. slide_ receives what lay above.
  template <class Limit> double Lower(Grid& h, const Limit& limit, const Grid* floor)
  {
    using Item = std::pair<float, int>;
    const int n = h.n;
    std::vector<uint8_t> flag(h.v.size());
    const auto target = [&](int i, int j, float distance) {
      const float s = limit(j, h.v[i]);
      return s < 0 ? h.v[j] : max(floor ? floor->v[j] : -1e9f, h.v[i] + s * distance);
    };
    rows_(n, [&](int y) {
      for (int i = y * n; i < (y + 1) * n; ++i) Around(i, [&](int j, float d) { if (h.v[j] > h.v[i]) flag[i] |= h.v[j] > target(i, j, d) + 1e-4f; });
    });
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> low;
    for (int i = 0; i < n * n; ++i) if (flag[i]) low.push({h.v[i], i});
    double moving = 0;
    while (!low.empty()) {
      const auto [z, i] = low.top();
      low.pop();
      if (z != h.v[i]) continue;
      Around(i, [&](int j, float d) {
        if (h.v[j] <= z) return;
        const float to = target(i, j, d);
        if (h.v[j] <= to + 1e-4f) return;
        slide_.v[j] += h.v[j] - to;
        moving += h.v[j] - to;
        h.v[j] = to;
        low.push({to, j});
      });
    }
    return moving;
  }

  // What broke off slides downhill, splits over all lower neighbours, and stops where the ground is flat enough to hold it (the debris of
  // Jain 2024: all of it settles where the slope falls below the threshold). settle false: the streams take it where it lies.
  void Slide(Grid& h, bool settle)
  {
    std::priority_queue<std::pair<float, int>> high;
    std::vector<uint8_t> waiting(h.v.size(), 0);
    for (int i = 0; i < int(h.v.size()); ++i) {
      if (slide_.v[i] <= 0) continue;
      if (settle) { waiting[i] = 1; high.push({h.v[i], i}); }
      else { carried_.v[i] += slide_.v[i]; slide_.v[i] = 0; }
    }
    while (!high.empty()) {
      const auto [z, i] = high.top();
      high.pop();
      float q = slide_.v[i];
      slide_.v[i] = 0;
      waiting[i] = 0;
      if (q <= 0) continue;
      const float wash = q * Smooth(1000, 10000, area_[i] / (unit_ * unit_));  // a stream takes what reaches it
      carried_.v[i] += wash;
      q -= wash;
      float room = 1e9f, w[8]{}, sum = 0, steep = 0;
      int k = 0, to[8];
      Around(i, [&](int j, float d) {
        room = min(room, h.v[j] + rest_.v[i] * d - z);
        to[k] = j;
        const float down = (z - h.v[j]) / d;
        if (down > 0) sum += w[k] = Pow(down, 1.3f);
        steep = max(steep, down);
        ++k;
      });
      if (open_[i] > 0)
        if (const float lay = sum > 0 ? min(q, max(0.f, (steep > .3f ? .5f : 1.f) * room)) : q; lay > 0) {
          loose_.v[i] += lay;
          h.v[i] = rock_.v[i] + loose_.v[i];
          q -= lay;
        }
      if (q <= 1e-7f || sum <= 0) { carried_.v[i] += max(0.f, q); continue; }
      for (int a = 0; a < k; ++a) {
        if (w[a] <= 0) continue;
        slide_.v[to[a]] += q * w[a] / sum;
        if (!waiting[to[a]]) { waiting[to[a]] = 1; high.push({h.v[to[a]], to[a]}); }
      }
    }
  }

  // The surface without what is thinner than a line in every direction: the highest of the openings with line segments of 8 directions
  // (Soille and Talbot 2001). A tower is gone, a ridge stays, because a segment along it fits inside.
  Grid WithoutTowers(const Grid& h, float width)
  {
    const int n = h.n, r = max(1, int(width / (2 * h.dx) + .5f));
    Grid most(n, size_), low(n, size_), open(n, size_);
    std::fill(most.v.begin(), most.v.end(), -1e9f);
    static constexpr float X[]{1, .9238795f, .7071068f, .3826834f, 0, -.3826834f, -.7071068f, -.9238795f}, Y[]{0, .3826834f, .7071068f, .9238795f, 1, .9238795f, .7071068f, .3826834f};
    for (int k = 0; k < 8; ++k) {
      std::vector<std::pair<int, int>> line;
      for (int s = -r; s <= r; ++s) line.push_back({int(std::floor(s * X[k] + .5f)), int(std::floor(s * Y[k] + .5f))});
      const auto along = [&](const Grid& from, Grid& to, bool lowest) {
        rows_(n, [&](int y) {
          for (int x = 0; x < n; ++x) {
            float v = from(x, y);
            for (const auto& [a, b] : line) {
              const int i = x + (lowest ? a : -a), j = y + (lowest ? b : -b);
              if (i >= 0 && j >= 0 && i < n && j < n) v = lowest ? min(v, from(i, j)) : max(v, from(i, j));
            }
            to(x, y) = v;
          }
        });
      };
      along(h, low, true);
      along(low, open, false);
      for (size_t i = 0; i < most.v.size(); ++i) most.v[i] = max(most.v[i], open.v[i]);
    }
    return most;
  }

  // Steep rock breaks off. How steep it can stand depends on its layer and changes from place to place: hard rock three times as steep.
  void Break(int points, float at)
  {
    area_ = Flow(Ground(), Rim(rock_.n), .0002f, false).area;
    if (plan_.crumble > 0) {
      Say(points == 256 ? "Slopes break off" : "Rock falls", at);
      const float f = .0023f * rock_.dx * up_, ease = 2 / (1 + plan_.crumble);
      Grid firm(rock_.n, size_);
      rows_(rock_.n, [&](int y) {
        for (int x = 0; x < rock_.n; ++x) firm(x, y) = ease * std::clamp(1.6f + .9f * Fbm(x * f, y * f, plan_.seed + 500, 6), .8f, 2.2f);
      });
      const double before = Volume(rock_);
      Grid h = Ground();
      slide_ = Grid(rock_.n, size_);
      // A tower that stands free on all sides does not last: only a tooth of it is left
      const Grid whole = WithoutTowers(h, 10 * unit_);
      for (size_t i = 0; i < h.v.size(); ++i)
        if (const float to = whole.v[i] + 1.5f * unit_ * ease; open_[i] > 0 && h.v[i] > to) { slide_.v[i] = h.v[i] - to; h.v[i] = to; }
      Lower(h, [&](int j, float z) {
        if (open_[j] <= 0) return -1.f;
        const float soft = patches_.v[j] * Layer(j % rock_.n * rock_.dx, j / rock_.n * rock_.dx, z);
        return firm.v[j] * Mix(2.5f, .7f, Smooth(.15f, 2.2f, soft));
      }, nullptr);
      for (size_t i = 0; i < h.v.size(); ++i) {
        const float off = rock_.v[i] + loose_.v[i] - h.v[i];
        if (off <= 0) continue;
        const float take = min(off, loose_.v[i]);
        loose_.v[i] -= take;
        rock_.v[i] -= off - take;
      }
      cut_ += before - Volume(rock_);
      Slide(h, true);
    }
    Say("Loose rock rests", -1);
    Rest();
    if (points == 256) Show("Slopes break off", rock_, loose_);
  }

  // Loose rock comes to rest at its angle: lowered and slid on until nothing moves.
  void Rest()
  {
    slide_ = Grid(rock_.n, size_);
    for (int round = 0; round < 80; ++round) {
      Say(nullptr, -1);
      Grid h = Ground();
      const double moving = Lower(h, [&](int j, float) { return open_[j] > 0 && loose_.v[j] > 0 ? rest_.v[j] : -1.f; }, &rock_);
      for (size_t i = 0; i < h.v.size(); ++i) if (slide_.v[i] > 0) loose_.v[i] = max(0.f, h.v[i] - rock_.v[i]);
      const bool last = moving * rock_.dx * rock_.dx < 1e-5 * size_ * size_ || round == 79;
      Slide(h, !last);
      if (last) break;
    }
  }

  // Rivers lay down what they carry where they get too flat to move it. A river that moves Q through the area A needs the slope
  // S = Q / (K A^(m+1)) (Hergarten 2020, equation 11 with n = 1). Where the bed is flatter, it rises towards that slope. Lakes fill up
  // to their outflow. What reaches the border has left the land.
  void Settle(int rounds, int points, float from, float to)
  {
    const int n = rock_.n;
    const auto rim = Rim(n);
    for (int round = 0; round < rounds; ++round) {
      Say(points == 256 ? "Valleys fill" : "Sand and stones settle", Mix(from, to, float(round) / rounds));
      const Grid h = Ground();
      const Water w = Flow(h, rim, .0002f, false);
      const float part = 1.f / (rounds - round);
      double total = 0;
      for (float& c : carried_.v) total += c;
      const float mean = max(1e-6f, float(total * part / double(h.v.size())));
      Field load(h.v.size());
      for (size_t i = 0; i < load.size(); ++i) { load[i] = carried_.v[i] * part; carried_.v[i] -= load[i]; }
      for (size_t o = w.order.size(); o-- > 0;) {
        const int i = w.order[o];
        if (rim[i]) { left_ += double(load[i]) * h.dx * h.dx; continue; }
        float z = 0, way = 0;
        for (int k = 0; k < 8; ++k)
          if (const float q = w.share[size_t(i) * 8 + k]; q > 0) { z += q * h.v[size_t(i) + DY[k] * n + DX[k]]; way += q * DL[k] * h.dx; }
        if (open_[i] > 0 && load[i] > 0) {
          const float cells = w.area[i] / (h.dx * h.dx), thick = load[i] / cells / mean;
          const float slope = min(.5f, 3 * plan_.settle * min(thick, 3.f) * Pow(max(200.f, w.area[i] / (unit_ * unit_)), -.4f));
          float bed = max(z + slope * way, w.full[i]);
          bed = min(bed, .06f * Border(i % n * h.dx, i / n * h.dx));  // the land ends flat
          if (const float lay = min(load[i], .5f * (bed - h.v[i])); lay > 0) {
            loose_.v[i] += lay;
            load[i] -= lay;
          }
        }
        for (int k = 0; k < 8; ++k)
          if (const float q = w.share[size_t(i) * 8 + k]; q > 0) load[size_t(i) + DY[k] * n + DX[k]] += load[i] * q;
      }
    }
    Soil(12);
    Say("Loose rock rests", -1);
    Rest();
    Show(points == 256 ? "Valleys fill" : points == 512 ? "Finer streams" : "Loose rock rests", rock_, loose_);
  }

  // Soil creeps from every point to its lower neighbours in proportion to the slope (the hillslope term k_h of Jain 2024 and Schott 2023),
  // as an exchange between two points, so that nothing is lost. It takes the grain of the grid out of sand and scree.
  void Soil(int steps)
  {
    const int n = rock_.n;
    Field out(rock_.v.size() * 4);
    static constexpr int side[4] = {0, 2, 4, 6};
    for (int s = 0; s < steps; ++s) {
      const Grid h = Ground();
      rows_(n, [&](int y) {
        for (int x = 0; x < n; ++x) {
          const size_t i = size_t(y) * n + x;
          float sum = 0;
          for (int k = 0; k < 4; ++k) {
            const int X = x + DX[side[k]], Y = y + DY[side[k]];
            float& f = out[i * 4 + k] = 0;
            if (X < 0 || Y < 0 || X >= n || Y >= n || open_[i] <= 0 || open_[size_t(Y) * n + X] <= 0) continue;
            sum += f = .2f * max(0.f, h.v[i] - h(X, Y));
          }
          if (sum > loose_.v[i]) for (int k = 0; k < 4; ++k) out[i * 4 + k] *= loose_.v[i] / sum;
        }
      });
      rows_(n, [&](int y) {
        for (int x = 0; x < n; ++x) {
          const size_t i = size_t(y) * n + x;
          float d = 0;
          for (int k = 0; k < 4; ++k) {
            d -= out[i * 4 + k];
            const int X = x - DX[side[k]], Y = y - DY[side[k]];
            if (X >= 0 && Y >= 0 && X < n && Y < n) d += out[(size_t(Y) * n + X) * 4 + k];
          }
          loose_.v[i] = max(0.f, loose_.v[i] + d);
        }
      });
    }
  }

  // ---- 3. the end ------------------------------------------------------------------------------------------------------------

  void Finish()
  {
    const int n = rock_.n;
    const size_t N = rock_.v.size();
    {  // the drawn points exactly (Hnaidi 2010), the rest follows smoothly
      Grid miss(n, size_);
      Field known(N, 0.f);
      for (size_t i = 0; i < N; ++i)
        if (kind_[i]) { known[i] = 1; miss.v[i] = kind_[i] == Low && pin_[i] == 0 ? 0 : pin_[i] - rock_.v[i] - loose_.v[i]; }
      const Grid lift = Spread(miss, known, true);
      for (size_t i = 0; i < N; ++i) if (open_[i] > 0) rock_.v[i] += lift.v[i];
    }
    {  // where the drawn line met a notch, lifting it left a tower
      const Grid h = Ground(), whole = WithoutTowers(h, 10 * unit_);
      for (size_t i = 0; i < N; ++i) {
        const float off = open_[i] > 0 ? h.v[i] - whole.v[i] - 1.5f * unit_ : 0;
        if (off <= 0) continue;
        const float take = min(off, loose_.v[i]);
        loose_.v[i] -= take;
        rock_.v[i] -= off - take;
        cut_ += double(off - take) * h.dx * h.dx;
        carried_.v[i] += off;
      }
    }
    rows_(n, [&](int y) {  // the outermost metres run out to level ground
      for (int x = 0; x < n; ++x) {
        const float d = Border(x * rock_.dx, y * rock_.dx), high = .35f * d + .02f * d * d;
        const size_t i = size_t(y) * n + x;
        if (fixed_[i] > 0 || rock_.v[i] + loose_.v[i] <= high) continue;
        const float take = min(loose_.v[i], rock_.v[i] + loose_.v[i] - high);
        loose_.v[i] -= take;
        carried_.v[i] += take;
        rock_.v[i] = high - loose_.v[i];
      }
    });
    Build();
    Rest();
    for (int round = 0; round < 3; ++round) {  // a small rise of a pit's floor can make the next one
      const Grid h = Ground();
      const Water w = Flow(h, Rim(n), .0005f, false);
      size_t filled = 0;
      for (size_t i = 0; i < N; ++i)
        if (open_[i] > 0 && w.full[i] > h.v[i]) {
          loose_.v[i] = w.full[i] - rock_.v[i];
          left_ -= double(w.full[i] - h.v[i]) * h.dx * h.dx;  // the rivers drop it here instead of carrying it away
          ++filled;
        }
      if (!filled) break;
    }
    for (const float c : carried_.v) left_ += double(c) * rock_.dx * rock_.dx;
  }

  void Maps(Land& land)
  {
    const int n = rock_.n;
    const size_t N = rock_.v.size();
    Grid h = Ground();
    const auto rim = Rim(n);
    water_ = Flow(h, rim, .0001f, false);
    Grid stream(n, size_), around = h;
    for (const int i : water_.order) {
      if (rim[i] || water_.area[i] > 1200 * unit_ * unit_) continue;
      float z = 0;
      for (int k = 0; k < 8; ++k)
        if (const float q = water_.share[size_t(i) * 8 + k]; q > 0) {
          const size_t j = size_t(i) + DY[k] * n + DX[k];
          z += q * (stream.v[j] + max(0.f, h.v[i] - h.v[j]));
        }
      stream.v[i] = z;
    }
    Blur(around, 14 * unit_);
    for (size_t i = 0; i < N; ++i) around.v[i] = max(0.f, around.v[i] - h.v[i]);
    land.points = n;
    land.step = h.dx;
    land.feature = plan_.Feature();
    land.height = std::move(h.v);
    land.flow = water_.area;
    land.loose = loose_.v;
    land.wear = std::move(around.v);
    land.stream = std::move(stream.v);
    land.road.assign(N, 0);
    if (!roads_.empty())
      rows_(n, [&](int y) {
        for (int x = 0; x < n; ++x) land.road[size_t(y) * n + x] = std::clamp(.5f - Nearest(roads_, x * land.step, y * land.step).distance / .8f, 0.f, 1.f);
      });
  }

  void Measure(Solved& r)
  {
    const Land& a = r.land;
    Check& c = r.check;
    const int n = a.points;
    const size_t N = a.height.size();
    const float dx = a.step;
    c.cut = cut_;
    c.left = left_;
    c.settled = Volume(loose_);
    c.missing = cut_ > 0 ? std::fabs(cut_ - c.settled - left_) / cut_ : 0;
    size_t scree = 0, steep = 0, rivers = 0;
    std::map<int, Field> slopes;
    const auto down = [&](int i, float& drop) {  // the steepest way down
      int best = -1;
      drop = 0;
      for (int k = 0; k < 8; ++k) {
        const int x = i % n + DX[k], y = i / n + DY[k];
        if (x < 0 || y < 0 || x >= n || y >= n) continue;
        if (const float d = (a.height[i] - a.height[size_t(y) * n + x]) / (DL[k] * dx); d > drop) { drop = d; best = y * n + x; }
      }
      return best;
    };
    for (int y = 1; y < n - 1; ++y)
      for (int x = 1; x < n - 1; ++x) {
        const int i = y * n + x;
        c.highest = max(c.highest, a.height[i]);
        float drop;
        const int next = down(i, drop);
        if (next < 0 && fixed_[i] <= 0) ++c.pits;
        if (a.loose[i] > .3f) { ++scree; steep += drop > kSteep; }
        if (a.flow[i] > 300 * unit_ * unit_ && a.height[i] > 4 * unit_ && fixed_[i] <= 0) {
          int main = -1;
          float most = 0;
          for (int k = 0; k < 8; ++k) if (const float q = water_.share[size_t(i) * 8 + k]; q > most) { most = q; main = i + DY[k] * n + DX[k]; }
          ++rivers;
          if (main >= 0 && a.height[main] > a.height[i] + .01f) ++c.uphill;
          int j = i;
          float way = 0;
          for (int k = 0; k < 16 && j >= 0; ++k) {
            const int q = down(j, drop);
            if (q < 0) break;
            way += Length(float(q % n - j % n), float(q / n - j / n)) * dx;
            j = q;
          }
          if (way > 4 * dx && a.height[i] > a.height[j]) slopes[int(std::floor(Log2(a.flow[i]) * 2))].push_back((a.height[i] - a.height[j]) / way);
        }
      }
    c.steepScree = scree ? float(steep) / scree : 0;
    double sx = 0, sy = 0, xx = 0, xy = 0, m = 0;
    for (auto& [k, v] : slopes)
      if (v.size() > 60) {
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        const double X = (k + .5) / 2, Y = Log2(v[v.size() / 2]);
        sx += X; sy += Y; xx += X * X; xy += X * Y; ++m;
      }

    if (m > 1) c.concavity = float(-(m * xy - sx * sy) / (m * xx - sx * sx));
    int count = 0;
    for (const Line& l : crests_)
      for (size_t k = 0; k < l.points.size(); k += 8) {
        const Point p = l.points[k];
        const int x = std::clamp(int(p.x / dx + .5f), 0, n - 1), y = std::clamp(int(p.y / dx + .5f), 0, n - 1);
        if (fixed_[size_t(y) * n + x] > 0) continue;  // a road or a flat place was drawn across the crest
        const float d = std::fabs(a.height[size_t(y) * n + x] - p.z);
        c.crestMean += d;
        c.crestWorst = max(c.crestWorst, d);
        ++count;
      }
    if (count) c.crestMean /= count;
  }

  // ---- telling others --------------------------------------------------------------------------------------------------------

  void Say(const char* step, float done)
  {
    if (!options_.progress) return;
    if (options_.progress->cancel) throw Cancelled{};
    if (step) options_.progress->step = step;
    if (done >= 0) options_.progress->done = done;
  }
  Grid LinesOnly()
  {
    Grid g(256, size_);
    rows_(g.n, [&](int y) {
      for (int x = 0; x < g.n; ++x) {
        const Near c = Nearest(crests_, x * g.dx, y * g.dx);
        if (c.distance < g.dx) g(x, y) = c.z;
      }
    });
    return g;
  }
  void Show(const char* step, const Grid& rock, const Grid& loose)
  {
    if (!options_.show) return;
    Land a;
    a.points = rock.n;
    a.step = rock.dx;
    a.feature = plan_.Feature();
    a.height = rock.v;
    a.loose = loose.v;
    a.loose.resize(rock.v.size(), 0.f);
    for (size_t i = 0; i < a.loose.size(); ++i) a.height[i] += a.loose[i];
    a.flow.assign(a.height.size(), 0);
    a.wear = a.stream = a.road = a.flow;
    options_.show(step, a);
  }

  const LandPlan& plan_;
  const SolveOptions& options_;
  const float size_;   // width of the land, metres
  const float unit_;   // lengths below are given for a range 512 m wide
  const float up_;     // metres of the paper per metre
  Rows rows_;
  const Kernels& kernels_;
  std::vector<Line> crests_, rivers_, roads_, flats_;
  Field layer_, pin_, fixed_, open_, area_;
  std::vector<uint8_t> kind_;
  Grid rock_, loose_, carried_, slide_, patches_, rest_;
  Water water_;
  double cut_ = 0, left_ = 0;
};

}  // namespace

uint64_t Land::Hash() const
{
  uint64_t h = 1469598103934665603ull;
  const auto add = [&](const Field& f) {
    for (const float v : f) h = (h ^ std::bit_cast<uint32_t>(v)) * 1099511628211ull;
  };
  add({step, feature, float(points)});
  for (const Field* f : {&height, &flow, &loose, &wear, &stream, &road}) add(*f);
  return h ? h : 1;
}

std::vector<std::string> Check::Problems() const
{
  std::vector<std::string> r;
  char s[200];
  const auto say = [&](const char* format, auto... v) { std::snprintf(s, sizeof s, format, v...); r.push_back(s); };
  if (pits) say("%zu points have no way out for the water.", pits);
  if (uphill) say("The water runs uphill at %zu points.", uphill);
  if (steepScree > .01f) say("%.1f %% of the loose rock is steeper than 38 degrees and would slide.", 100 * steepScree);
  if (missing > .01) say("%.1f %% of the cut rock is unaccounted for.", 100 * missing);
  if (crestWorst > 2) say("One point of a crest misses its drawn height by %.1f m.", crestWorst);
  return r;
}

std::string Check::Report() const
{
  char s[700];
  std::snprintf(s, sizeof s,
                "Highest point %.1f m. Drawn crest points missed by %.2f m on average, %.2f m at worst.\n"
                "Rock cut %.0f m3, settled %.0f m3, left the land %.0f m3, unaccounted for %.3f %%.\n"
                "Loose rock steeper than 38 degrees: %.2f %%. Pits outside of flats and roads: %zu. River steps uphill: %zu. Rivers get flatter downstream by %.2f (nature: 0.3 to 0.7).\n",
                highest, crestMean, crestWorst, cut, settled, left, 100 * missing, 100 * steepScree, pits, uphill, concavity);
  std::string text = s;
  for (const auto& p : Problems()) text += "Problem: " + p + "\n";
  return text;
}

std::optional<Solved> Solve(const LandPlan& plan, const SolveOptions& options)
{
  try {
    return Solver(plan, options).Run();
  } catch (const Cancelled&) {
    return std::nullopt;
  }
}

}  // namespace cave::land
