#pragma once
#include "WorldLighting.h"
#include <algorithm>
#include <cmath>

namespace cave::carver::bake {
using V=glm::vec3;
struct Emitter {
  V position, flux, direction;
  float range, outer, inner;
  bool shadows;
};

inline std::vector<Emitter> Emitters(const SurfelLighting& env)
{
  std::vector<Emitter> output;
  for (const auto& l : env.lights) {
    if (!l.enabled) continue;
    const float angle = glm::radians(std::clamp(l.spotAngleDeg,1.f,175.f)*0.5f);
    const float inner = angle * (1.f - glm::clamp(l.spotSoftness,0.f,1.f));
    output.push_back({l.position, glm::max(l.color.rgb, V(0))*std::max(l.intensity,0.f),
                      RotationMatrix(l.rotationDeg)*V(0,0,-1), std::max(l.range,0.01f),
                      l.type == LightType::Spot ? std::cos(angle) : -2.f,
                      std::cos(inner)+1e-4f, l.castShadows});
    if (output.size() == 256) break;
  }
  return output;
}

inline V SunIncident(const WorldLighting& world, V p, V n, const SurfelLighting& env,float farDistance)
{
  const float cosine = glm::dot(n,env.sunDirection);
  if (cosine > 0 && env.sunDirection.y > 0 && !world.Occluded(p,env.sunDirection,farDistance))
    return glm::max(env.sunlight,V(0))*cosine;
  return V(0);
}

inline V Incident(const WorldLighting& world, V p, V n, const SurfelLighting& env,
         const std::vector<Emitter>& lights, float farDistance, int chosen=-1,float sunWeight=1)
{
  V value=SunIncident(world,p,n,env,farDistance)*sunWeight;
  const auto begin=chosen<0 ? 0u : unsigned(chosen);
  const auto end=chosen<0 ? unsigned(lights.size()) : begin+1;
  const float inverseProbability=chosen<0 ? 1.f : float(lights.size());
  for(unsigned i=begin;i<end;++i) {
    const auto& l=lights[i];
    const V delta = l.position-p;
    const float d2 = glm::dot(delta,delta);
    if (d2 >= l.range*l.range || d2 <= 1e-8f) continue;
    const V dir = delta / std::sqrt(d2);
    const float facing = glm::dot(n,dir);
    if (facing <= 0) continue;
    const float cone = l.outer < -1 ? 1.f : glm::smoothstep(l.outer,l.inner,glm::dot(-dir,l.direction));
    float reach=std::sqrt(d2)-.0001f;
    if (cone<=0 || (l.shadows && reach>0 && world.Occluded(p,dir,reach))) continue;
    const float r2 = d2/(l.range*l.range);
    const float window = 1-r2*r2;
    value += l.flux * inverseProbability * (facing*cone*window*window/(1+d2));
  }
  return value;
}

} // namespace cave::carver::bake
