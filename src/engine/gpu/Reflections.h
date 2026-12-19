#pragma once
#include <glm/glm.hpp>
#include <vector>
#include <array>
#include <memory>
namespace cave {
// Four float4s per capture (position, three world-to-box rows), then
// six independent mip chains. Alpha stores distance to the first hit.
struct ReflectionField {
  static constexpr unsigned limit=12, side=32, faceSize=1365;
  static constexpr unsigned header=limit*4, stride=6*faceSize;
  static constexpr unsigned maxBytes=(header+limit*stride)*sizeof(glm::vec4);
  unsigned count=0, relocated=0;
  std::array<unsigned,limit> excludedOwner{}, probeId{}, carverHits{};
  unsigned reused=0;
  std::vector<glm::vec4> data;
  bool Valid() const {
    return count && count<=limit && data.size()==header+count*stride;
  }
};
static_assert(ReflectionField::maxBytes<2*1024*1024);
}
