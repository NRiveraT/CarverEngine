#pragma once
// Small helpers of the land solver. No powers, logarithms or sines from the C library: its results depend on the processor.
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <functional>
#include <thread>
#include <vector>

namespace cave::land {

inline float Mix(float a, float b, float t) { return a + (b - a) * t; }
inline float Smooth(float a, float b, float x)
{
  x = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return x * x * (3 - 2 * x);
}
inline float Length(float x, float y) { return std::sqrt(x * x + y * y); }

inline float Log2(float x)  // for x > 0, error about 1e-4
{
  const uint32_t b = std::bit_cast<uint32_t>(x);
  const float e = float(int(b >> 23) - 127), m = std::bit_cast<float>((b & 0x7fffffu) | 0x3f800000u);
  const float s = (m - 1.41421356f) / (m + 1.41421356f), s2 = s * s;
  return e + .5f + s * (2.88539008f + s2 * (.96179669f + s2 * .59897f));
}
inline float Exp2(float y)
{
  y = std::clamp(y, -126.f, 127.f);
  const float f = std::floor(y), r = y - f;
  const float q = 1 + r * (.69314718f + r * (.24022651f + r * (.05550411f + r * (.00961813f + r * .00133336f))));
  return std::bit_cast<float>(uint32_t(int32_t(std::bit_cast<uint32_t>(q)) + (int32_t(f) << 23)));
}
inline float Pow(float x, float p) { return x > 0 ? Exp2(Log2(x) * p) : 0; }
inline float Exp(float x) { return Exp2(x * 1.44269504f); }

inline uint32_t Hash(int x, int y, uint32_t s)
{
  uint32_t h = uint32_t(x) * 0x8da6b343u ^ uint32_t(y) * 0xd8163841u ^ s * 0xcb1ab31fu;
  h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15; h *= 0x2c1b3c6du;
  return h ^ (h >> 12);
}

inline float Noise(float x, float y, uint32_t s)  // gradient noise, about -1..1
{
  static constexpr float d[16][2] = {{1, 0}, {.92f, .38f}, {.71f, .71f}, {.38f, .92f}, {0, 1}, {-.38f, .92f}, {-.71f, .71f}, {-.92f, .38f},
                                     {-1, 0}, {-.92f, -.38f}, {-.71f, -.71f}, {-.38f, -.92f}, {0, -1}, {.38f, -.92f}, {.71f, -.71f}, {.92f, -.38f}};
  const int ix = int(std::floor(x)), iy = int(std::floor(y));
  const float fx = x - ix, fy = y - iy;
  const auto g = [&](int i, int j) {
    const auto& v = d[Hash(ix + i, iy + j, s) & 15];
    return v[0] * (fx - i) + v[1] * (fy - j);
  };
  const float u = fx * fx * fx * (fx * (fx * 6 - 15) + 10), v = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
  return 1.5f * Mix(Mix(g(0, 0), g(1, 0), u), Mix(g(0, 1), g(1, 1), u), v);
}
inline float Fbm(float x, float y, uint32_t s, int octaves)
{
  float a = 1, r = 0, n = 0;
  for (int i = 0; i < octaves; ++i) {
    r += a * Noise(x, y, s + i);
    n += a;
    a *= .5f;
    x = x * 2 + 17.3f;
    y = y * 2 - 9.1f;
  }
  return r / n;
}

// Workers that stay alive during one solve. The rows of one call never depend on each other, so the number of threads never changes the result.
class Rows {
public:
  explicit Rows(int threads, void (*begin)() = nullptr)
  {
    for (int i = 1; i < threads; ++i) workers_.emplace_back([this, begin] {
      if (begin) begin();
      for (uint32_t seen = 0;;) {
        for (int spin = 0; spin < 300 && turn_.load(std::memory_order_acquire) == seen; ++spin) std::this_thread::yield();
        turn_.wait(seen);
        seen = turn_.load();
        if (stop_) return;
        Work();
        busy_.fetch_sub(1);
      }
    });
  }
  ~Rows()
  {
    stop_ = true;
    turn_.fetch_add(1);
    turn_.notify_all();
    for (auto& w : workers_) w.join();
  }
  Rows(const Rows&) = delete;
  Rows& operator=(const Rows&) = delete;

  void operator()(int count, const std::function<void(int)>& row)
  {
    if (workers_.empty() || count < 48) {
      for (int i = 0; i < count; ++i) row(i);
      return;
    }
    row_ = &row;
    count_ = count;
    block_ = std::max(1, count / (int(workers_.size() + 1) * 4));
    next_ = 0;
    busy_ = int(workers_.size());
    turn_.fetch_add(1);
    turn_.notify_all();
    Work();
    while (busy_.load() > 0) std::this_thread::yield();
  }

private:
  void Work()
  {
    for (int a; (a = next_.fetch_add(block_)) < count_;)
      for (int i = a; i < std::min(count_, a + block_); ++i) (*row_)(i);
  }
  std::vector<std::thread> workers_;
  std::atomic<uint32_t> turn_{0};
  std::atomic<int> next_{0}, busy_{0};
  std::atomic<bool> stop_{false};
  const std::function<void(int)>* row_ = nullptr;
  int count_ = 0, block_ = 1;
};

}  // namespace cave::land
