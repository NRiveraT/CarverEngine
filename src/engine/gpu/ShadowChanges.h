#pragma once
#include "Frustum.h"
#include "LocalShadows.h"

namespace cave {
// Keep the original atlas indices. Only remove work after all consumers
// have registered their bounds, including glass, bounce donors and fog.
struct LocalReceivers {
  std::array<bool,LocalShadows::Capacity> needed{};
  void Include(int first,bool cube,glm::vec4 sphere,glm::vec3 lo,glm::vec3 hi,float padding) {
    if(first<0) return;
    lo-=glm::vec3(padding+.002f);
    hi+=glm::vec3(padding+.002f);
    const glm::vec3 center(sphere);
    const auto delta=glm::clamp(center,lo,hi)-center;
    if(glm::dot(delta,delta)>sphere.w*sphere.w) return;
    if(!cube) {needed[first]=true;return;}
    // A ray chooses a face if its signed major component can dominate
    // both other axes. Include seam ties and all possible PCSS directions.
    const float reach=.051f+.08f*(sphere.w+.05f);
    const auto a=lo-center-reach, b=hi-center+reach;
    const auto nearest=glm::max(glm::max(a,-b),glm::vec3(0));
    for(int k=0;k<3;++k) {
      const float limit=std::max(nearest[(k+1)%3],nearest[(k+2)%3]);
      if(b[k]>=limit) needed[first+2*k]=true;
      if(-a[k]>=limit) needed[first+2*k+1]=true;
    }
  }
  int Prune(LocalShadows& atlas) const {
    int skipped=0;
    for(int i=0;i<LocalShadows::Capacity;++i) {
      if(needed[i] || !atlas.faces[i].tile.z) continue;
      atlas.faces[i].tile.z=0;
      if(i<LocalShadows::Large) --atlas.spots;
      else --atlas.small;
      ++skipped;
    }
    return skipped;
  }
};

// The upper row holds two spots. The lower half holds eight small views.
// Reserve hits first so filling one slot never evicts another current user.
struct StaticTiles {
  static constexpr int side=1024, count=10;
  std::array<int,count> owner{};
  std::array<bool,count> busy{};
  StaticTiles() { owner.fill(-1); }
  static glm::ivec2 Origin(int slot) {
    return slot<2 ? glm::ivec2(slot*512,0) :
      glm::ivec2((slot-2)%4*256,512+(slot-2)/4*256);
  }
  int Reserve(int face,bool hit) {
    const bool large=face<LocalShadows::Large;
    for(int s=large?0:2;s<(large?2:count);++s) {
      if(busy[s] || (hit && owner[s]!=face)) continue;
      busy[s]=true;
      owner[s]=face;
      return s;
    }
    return -1;
  }
};

// Skinning overwrites the mesh bounds in place. Keep local bounds from the
// last successful atlas update, in dynamic caster order (including masks).
// Excess casters remain renderable and force a refresh on revision changes.
struct DynamicShadowBounds {
  struct Box { glm::vec3 lo{},hi{}; };
  std::array<Box,128> boxes{};
  size_t count=0;
  void Capture(glm::vec3 lo,glm::vec3 hi) {
    if(count<boxes.size()) boxes[count++]={lo,hi};
  }
};

// One conservative world-space union, independent of the number of lights.
// Both the vacated and occupied regions can change a cached tile.
struct ShadowChanges {
  glm::vec3 lo{},hi{};
  bool changed=false,unknown=false;
  static bool Valid(glm::vec3 a,glm::vec3 b) {
    return glm::all(glm::lessThanEqual(a,b)) &&
           glm::all(glm::lessThan(glm::abs(a),glm::vec3(1e20f))) &&
           glm::all(glm::lessThan(glm::abs(b),glm::vec3(1e20f)));
  }
  void IncludeBox(glm::vec3 a,glm::vec3 b,const glm::mat4& matrix) {
    if (!Valid(a,b)) { unknown=true; return; }
    glm::vec3 l,h;
    TransformAabb(matrix,a,b,l,h);
    if (!Valid(l,h)) { unknown=true; return; }
    lo=changed ? glm::min(lo,l) : l;
    hi=changed ? glm::max(hi,h) : h;
    changed=true;
  }
  void Include(glm::vec3 a,glm::vec3 b,const glm::mat4& previous,const glm::mat4& current) {
    IncludeBox(a,b,previous);
    IncludeBox(a,b,current);
  }
  void IncludeRevision(const DynamicShadowBounds& prior,size_t slot,bool fixed,
                       glm::vec3 a,glm::vec3 b,const glm::mat4& previous,const glm::mat4& current) {
    if (fixed || slot>=prior.count) { unknown=true; return; }
    const auto& old=prior.boxes[slot];
    IncludeBox(old.lo,old.hi,previous);
    IncludeBox(a,b,current);
  }
  bool Touches(const glm::mat4& projection) const {
    return unknown || (changed && Frustum::FromViewProjection(projection).Intersects(lo-.001f,hi+.001f));
  }
};
} // namespace cave
