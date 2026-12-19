#pragma once
#include <cmath>
#include <cstdint>
namespace cave::sun {
inline constexpr uint32_t farSize=1024, tile=2048, tintSize=512;
inline constexpr uint64_t depthBytes=4ull*(farSize*farSize+2*tile*tile);
inline constexpr uint64_t tintBytes=2ull*(8+4)*tintSize*tintSize;
static_assert(depthBytes+tintBytes<=44ull*1024*1024);
inline constexpr float inner=16.f, middle=54.f;
inline float Snap(float value,float half) {
  const float pitch=2*half/tile;
  return std::round(value/pitch)*pitch;
}
} // namespace cave::sun
