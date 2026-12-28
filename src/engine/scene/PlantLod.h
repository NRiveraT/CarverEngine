#pragma once
#include <glm/glm.hpp>

// shaders/plant_lod.hlsli as C++, so the CPU plans with the numbers the graphics card uses.
namespace cave::plant {
using uint=unsigned;
using float2=glm::vec2;
using float3=glm::vec3;
using float4=glm::vec4;
using glm::clamp;
using glm::floor;
using glm::max;
using glm::min;
#include "../../../shaders/plant_lod.hlsli"
}
