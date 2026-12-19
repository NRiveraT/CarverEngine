#pragma once
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

namespace cave {
// Device preferences only. These limits never raise the authored quality.
struct RenderQuality {
  int divisor=2;
  int maxSteps=64;
  bool croppedGlass=true;
  bool nearSun=true;
  bool coloredSun=true;
  bool detail=true;
  int detailPages=22;
  bool occlusion=true;
  bool operator==(const RenderQuality&) const = default;

  static RenderQuality Balanced() { return {3,12,true,true,true,true,12}; }
  static RenderQuality Laptop() { return {4,8,true,true,false,true,6}; }
  void Sanitize() {
    detailPages=std::clamp(detailPages,1,22);
    divisor=std::clamp(divisor,2,4);
    maxSteps=std::clamp(maxSteps,4,64);
  }
  glm::ivec2 ScreenSize(int w,int h) const {
    return {(w+divisor-1)/divisor,(h+divisor-1)/divisor};
  }
};

// Half-open XY bounds in the existing 120 x 68 translucent fog grid.
// Every visible pane contributes. Clip-plane crossings use the full grid.
struct PaneRegion {
  static constexpr int width=120,height=68;
  glm::ivec2 lo{width,height},hi{0};
  static PaneRegion Full() {return {{0,0},{width,height}};}
  glm::ivec4 Rect() const {
    if (hi.x<=lo.x || hi.y<=lo.y) return {0,0,width,height};
    return {lo,hi};
  }
  void Include(const glm::mat4& vp,glm::vec3 a,glm::vec3 b) {
    glm::vec2 lower(1),upper(0);
    for(int i=0;i<8;++i) {
      auto q=vp*glm::vec4(i&1 ? b.x:a.x,i&2 ? b.y:a.y,i&4 ? b.z:a.z,1);
      if (!(q.w>.0001f) || !std::isfinite(q.x+q.y+q.w)) { *this=Full(); return; }
      auto uv=glm::clamp(glm::vec2(q)/q.w*glm::vec2(.5f,-.5f)+.5f,0.f,1.f);
      lower=glm::min(lower,uv);
      upper=glm::max(upper,uv);
    }
    // Pad for trilinear reconstruction and the integration cross filter.
    glm::vec2 size(width,height);
    lo=glm::min(lo,glm::max(glm::ivec2(0),glm::ivec2(glm::floor(lower*size))-2));
    hi=glm::max(hi,glm::min(glm::ivec2(width,height),glm::ivec2(glm::ceil(upper*size))+2));
  }
};
}
