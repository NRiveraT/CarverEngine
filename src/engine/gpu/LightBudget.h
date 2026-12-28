#pragma once
#include "Frustum.h"
#include <engine/scene/Light.h>
#include <algorithm>
#include <cfloat>
#include <span>
#include <vector>

namespace cave {
// Which lamps to keep when a level has more than one frame can hold. The list
// is only a mask, so the caller keeps its order. Player lamps always stay.
struct LightBudget {
  // Brightness the lamp can still deliver at the eye or, if it reaches the
  // view, at the nearest visible surface it could touch.
  static float Importance(const Light& l,glm::vec3 eye,const Frustum& view) {
    const auto& c=l.color.rgb;
    const float power=l.intensity*std::max({c.x,c.y,c.z,0.f});
    if (!l.enabled || !(power>0) || !(l.range>0)) return 0;
    const float away=glm::distance(eye,l.position),gap=std::max(away-l.range,0.f),part=away/l.range;
    bool seen=true;
    for (const auto& p:view.planes) seen&=glm::dot(glm::vec3(p),l.position)+p.w>=-l.range;
    // Off screen a lamp only adds bounce light.
    // Within its range a nearer lamp still ranks higher, so equal lamps differ.
    return power*l.range*l.range/((1+gap*gap)*(1+part*part))*(seen ? 1.f : .01f);
  }
  // The strength of each lamp's shadow, from 0 to 1. The faces go to the largest
  // values. If some are left without, the strength of a lamp falls to zero before
  // another takes its faces, so nothing pops. "without" counts lamps at zero.
  static std::vector<float> Share(std::span<const float> values,std::span<const int> faces,int limit,int& without) {
    std::vector<int> order;
    for (size_t i=0;i<values.size();++i) if (values[i]>0 && faces[i]>0) order.push_back(int(i));
    std::stable_sort(order.begin(),order.end(),[&](int a,int b) {return values[size_t(a)]>values[size_t(b)];});
    size_t kept=0;
    for (int used=0;kept<order.size() && (used+=faces[size_t(order[kept])])<=limit;) ++kept;
    const float first=kept<order.size() ? values[size_t(order[kept])] : 0.f;
    std::vector<float> share(values.size());
    without=int(order.size());
    for (size_t i=0;i<kept;++i) {
      auto& s=share[size_t(order[i])];
      s=first>0 ? std::min((values[size_t(order[i])]/first-1)*4,1.f) : 1.f;
      without-=s>0;
    }
    return share;
  }
  // Up to three lamps get contact shadows from the depth image. The strength
  // of each falls to zero before another takes its place, so nothing pops.
  struct Contacts {
    glm::ivec4 lamps{-1,-1,-1,0}; // index into the ranked list, count
    glm::vec4 strength{0};
  };
  static Contacts ChooseContacts(std::span<const float> values,int most) {
    Contacts c;
    float top[4]{};
    int from[4]{-1,-1,-1,-1};
    for (size_t i=0;i<values.size();++i) {
      if (!(values[i]>top[3])) continue;
      int at=3;
      for (;at>0 && values[i]>top[at-1];--at) {top[at]=top[at-1]; from[at]=from[at-1];}
      top[at]=values[i];
      from[at]=int(i);
    }
    most=std::clamp(most,0,3);
    for (int i=0;i<most && from[i]>=0;++i) {
      const float strength=top[most]>0 ? std::min((top[i]/top[most]-1)*4,1.f) : 1.f;
      if (!(strength>0)) break;
      c.lamps[i]=from[i];
      c.strength[i]=strength;
      ++c.lamps.w;
    }
    return c;
  }
  // Lamps whose shadows get a pass of their own, four to an image layer:
  // the largest values above zero in order, then -1.
  static constexpr int maskLayers=3;
  using Masked=std::array<glm::ivec4,maskLayers>;
  static Masked Strongest(std::span<const float> values) {
    std::vector<int> order;
    for (size_t i=0;i<values.size();++i) if (values[i]>0) order.push_back(int(i));
    const size_t kept=std::min(order.size(),size_t(4*maskLayers));
    std::partial_sort(order.begin(),order.begin()+kept,order.end(),[&](int a,int b) {
      return values[size_t(a)]!=values[size_t(b)] ? values[size_t(a)]>values[size_t(b)] : a<b;
    });
    Masked best;
    best.fill(glm::ivec4(-1));
    for (size_t i=0;i<kept;++i) best[i/4][int(i%4)]=order[i];
    return best;
  }
  // Where the image has a lamp, 4*layer+channel, or -1.
  static int Channel(const Masked& masked,int lamp) {
    for (int i=0;i<4*maskLayers;++i) if (lamp>=0 && masked[size_t(i/4)][i%4]==lamp) return i;
    return -1;
  }
  // Fade is each lamp's distance fade. Skipped counts lamps that had light to give.
  static std::vector<bool> Choose(std::span<const Light* const> lights,std::span<const float> fade,size_t players,size_t limit,
                                  glm::vec3 eye,const Frustum& view,unsigned& skipped) {
    struct Rank {float value; size_t index;};
    std::vector<Rank> ranks;
    std::vector<bool> keep(lights.size());
    for (size_t i=0;i<lights.size();++i) {
      const float value=Importance(*lights[i],eye,view)*fade[i];
      if (value>0) ranks.push_back({i<players ? FLT_MAX : value,i});
    }
    skipped=0;
    if (ranks.size()>limit) {
      skipped=unsigned(ranks.size()-limit);
      std::nth_element(ranks.begin(),ranks.begin()+limit,ranks.end(),[](const Rank& a,const Rank& b) {
        return a.value!=b.value ? a.value>b.value : a.index<b.index;
      });
      ranks.resize(limit);
    }
    for (const auto& r:ranks) keep[r.index]=true;
    return keep;
  }
};
}
