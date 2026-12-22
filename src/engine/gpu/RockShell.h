#pragma once
#include <engine/scene/Material.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace cave {
// Mirrors RockShell in rock_shell.hlsli. Build once per camera, before any
// visibility or streaming decisions. Never resolve from a particular draw:
// adjacent paint runs and simplified clusters must share the same outline.
struct RockShellUniforms {
  glm::vec4 eyeLimit{0},cliff{0},snow{0};
  glm::vec4 baseUV{0},cliffUV{0},baseInfo{0},cliffInfo{0};

  static glm::vec4 Layer(const MaterialParams& p) {
    if (!(p.emission.w<0) || p.layers.z<0 || p.layers.z>=int(TexturePages::limit)) return glm::vec4(0);
    // Centre half the relief range around the mesh. This is the far mip.
    // At close range the shader sharpens to the resident 128px page.
    float depth=-p.emission.w;
    float mip=std::log2(std::max(1.f,2*depth*std::abs(p.uv.x)*TexturePages::side));
    return {.5f*depth,p.variation.y,float(p.layers.z),mip};
  }
  static RockShellUniforms Make(glm::vec3 eye,const MaterialParams& base,const CliffLayer& rock,const SnowLayer& cover) {
    RockShellUniforms r;
    r.baseUV=base.uv;
    r.baseInfo=Layer(base);
    if (rock.Enabled()) {
      r.cliff=rock.limits;
      r.cliffUV=rock.surface.params.uv;
      r.cliffInfo=Layer(rock.surface.params);
    }
    r.snow=cover.limits;
    r.eyeLimit={eye,.5f*std::max(r.baseInfo.x,r.cliffInfo.x)};
    return r;
  }
  float Pad() const {return eyeLimit.w;}
  bool operator==(const RockShellUniforms&) const = default;
};
static_assert(sizeof(RockShellUniforms)==112);
// A shadow map depends on the published topology and resident height
// pages. Streaming higher resolution shading textures is independent.
struct RockShadowState {
  RockShellUniforms shell{};
  uint64_t baseHash=0, cliffHash=0, generation=0;
  bool operator==(const RockShadowState&) const = default;

  bool Near(glm::vec3 lo,glm::vec3 hi) const {
    if(!(shell.Pad()>0)) return false;
    const glm::vec3 eye(shell.eyeLimit);
    const auto d=glm::clamp(eye,lo,hi)-eye;
    // Include the fade boundary and a little slack for float precision.
    return glm::dot(d,d)<=12.01f*12.01f;
  }
  uint64_t DirtyFaces(const RockShadowState& old,uint64_t before,uint64_t now) const {
    // A departing caster must also erase its last shadow.
    return *this==old ? (before^now) : (before|now);
  }
};
} // namespace cave
