#pragma once
#include <glm/glm.hpp>
#include <limits>
#include <span>

// shaders/depth_pyramid.hlsli as C++. The renderer sizes its buffer with it and the tests
// run the whole culling decision.
namespace cave::pyramid {
using uint=unsigned;
using uint2=glm::uvec2;
using float2=glm::vec2;
using float3=glm::vec3;
using float4=glm::vec4;
using float4x4=glm::mat4;
using glm::all;
using glm::max;
using glm::min;
inline float4 mul(const float4x4& m,const float4& v) {return m*v;}
inline glm::bvec4 isfinite(const float4& v) {return glm::lessThanEqual(glm::abs(v),float4(std::numeric_limits<float>::max()));}
struct PyramidCells {
  std::span<const float> values;
  mutable unsigned reads=0;
  // A cell that does not exist is as far as can be, so a wrong read hides nothing.
  float operator[](uint i) const {
    ++reads;
    return i<values.size() ? values[i] : 0.f;
  }
};
#include "../../../shaders/depth_pyramid.hlsli"
}
