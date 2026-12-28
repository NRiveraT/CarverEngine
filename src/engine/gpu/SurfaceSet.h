#pragma once
#include <array>

struct SDL_GPUGraphicsPipeline;

namespace cave {
// Every pipeline that shades a surface, and the only place that chooses one.
//
// Forward shaders filter lamp shadows themselves. Image shaders read the result
// of Renderer::RunLampMask, which follows a complete depth prepass. Once that
// image exists, solid and cutout draws take it however their geometry arrives.
// Glass is not in the depth image, so it always filters for itself.
struct SurfaceSet {
  using Pipeline=SDL_GPUGraphicsPipeline*;
  enum Kind {Solid,Cutout,Glass,Kinds};
  // One draw with its own uniforms, one draw from scene records, or a whole run.
  enum Source {Single,Record,Run,Sources};
  // General draws inspection views too. Lit and Probe are faster versions.
  enum View {General,Lit,Probe,Views};
  using Table=std::array<std::array<std::array<Pipeline,Views>,Sources>,Kinds>;
  Table forward{},image{};

  struct Choice {
    Pipeline pipeline=nullptr;
    bool filters=false; // runs the shadow filter in the surface shader
    bool probe=false;
  };
  Choice Pick(bool imageReady,Kind kind,Source source,View view) const {
    if (imageReady && kind!=Glass)
      if (const auto found=Best(image[kind][source],view,false); found.pipeline) return found;
    return Best(forward[kind][source],view,true);
  }
  // Runs exist only over the depth prepass, so they have no forward version.
  bool ForwardReady() const {
    return forward[Solid][Single][General] && forward[Cutout][Single][General] && forward[Glass][Single][General];
  }
  bool ImageReady() const {
    for (int source=0;source<Sources;++source) if (!image[Solid][source][General]) return false;
    return image[Cutout][Single][Lit]!=nullptr;
  }
  template<class F> void Each(F use) {
    for (auto* table:{&forward,&image}) for (auto& kind:*table) for (auto& source:kind) for (auto& pipeline:source)
      if (pipeline) use(pipeline);
  }

private:
  // A faster version may be missing or still compiling.
  static Choice Best(const std::array<Pipeline,Views>& versions,View view,bool filters) {
    for (int v=view;v>=General;--v) if (versions[v]) return {versions[v],filters,v==Probe};
    return {nullptr,filters,false};
  }
};
}
