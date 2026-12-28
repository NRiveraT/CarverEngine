#include "SkinLevels.h"
#include <meshoptimizer.h>
#include <algorithm>
#include <numeric>

namespace cave {
std::vector<JointBox> JointBoxes(const Skeleton& rig)
{
  std::vector<JointBox> boxes(rig.joints.size()+1);
  for (size_t i=0;i<rig.source.size() && i<rig.influences.size();++i) {
    const auto p=rig.source[i].position;
    const auto& f=rig.influences[i];
    bool held=false;
    const auto add=[&](size_t j) {
      boxes[j].lo=glm::min(boxes[j].lo,p);
      boxes[j].hi=glm::max(boxes[j].hi,p);
    };
    for (int k=0;k<4;++k) if (f.weight[k] && f.joint[k]<rig.joints.size()) {add(f.joint[k]);held=true;}
    if (!held) add(rig.joints.size());
  }
  return boxes;
}

bool PosedBounds(const Skeleton& rig,std::span<const JointBox> boxes,std::span<const glm::mat4> palette,glm::vec3& lo,glm::vec3& hi)
{
  if (boxes.size()!=palette.size()+1) return false;
  lo=glm::vec3(1e30f);
  hi=glm::vec3(-1e30f);
  for (size_t j=0;j<palette.size();++j) if (!boxes[j].Empty()) {
    const auto& m=palette[j];
    const auto middle=(boxes[j].lo+boxes[j].hi)*.5f,half=(boxes[j].hi-boxes[j].lo)*.5f;
    const auto at=glm::vec3(m*glm::vec4(middle,1));
    const auto reach=glm::abs(glm::vec3(m[0]))*half.x+glm::abs(glm::vec3(m[1]))*half.y+glm::abs(glm::vec3(m[2]))*half.z;
    lo=glm::min(lo,(at-reach)*rig.scale);
    hi=glm::max(hi,(at+reach)*rig.scale);
  }
  if (const auto& still=boxes.back();!still.Empty()) {lo=glm::min(lo,still.lo);hi=glm::max(hi,still.hi);}
  return lo.x<=hi.x && glm::all(glm::lessThan(glm::max(glm::abs(lo),glm::abs(hi)),glm::vec3(1e6f)));
}

int PickLevel(std::span<const SkinLevel> levels,float scale,int now)
{
  const auto coarsest=[&](float allowed) {
    int level=0;
    for (int i=1;i<int(levels.size());++i) if (levels[i].error*scale<=allowed) level=i;
    return level;
  };
  const int least=coarsest(.75f),most=coarsest(1.f);
  return now<0 ? least : std::clamp(now,least,most);
}

std::vector<SkinLevel> MakeSkinLevels(const Skeleton& rig,std::span<const uint32_t> indices,std::span<const uint32_t> counts)
{
  std::vector<SkinLevel> out(1);
  out[0].counts.assign(counts.begin(),counts.end());
  const auto& points=rig.source;
  if (points.empty() || rig.influences.size()!=points.size() || std::accumulate(counts.begin(),counts.end(),size_t(0))!=indices.size()) return out;

  // What a copy may not lose besides the shape: the light, and how the bones share a point. The mean place of the joints
  // that hold it, by weight, changes along the skin exactly where the weights change.
  struct Kept {glm::vec3 normal,held;};
  std::vector<glm::vec3> joints(rig.joints.size());
  for (size_t j=0;j<joints.size();++j) joints[j]=glm::vec3(glm::inverse(rig.joints[j].inverseBind)[3]);
  std::vector<Kept> kept(points.size());
  for (size_t i=0;i<points.size();++i) {
    kept[i].normal=points[i].normal;
    float sum=0;
    glm::vec3 at(0);
    for (int k=0;k<4;++k) if (const float w=rig.influences[i].weight[k];w>0 && rig.influences[i].joint[k]<joints.size()) {
      at+=joints[rig.influences[i].joint[k]]*w;
      sum+=w;
    }
    kept[i].held=sum>0 ? at/sum : points[i].position;
  }
  const float size=meshopt_simplifyScale(&points[0].position.x,points.size(),sizeof(Vertex));
  if (!(size>0)) return out;
  // A normal that is wrong by 60 degrees counts as a centimetre, a weight that is wrong by a whole bone of 40 cm as four.
  const float unit=.01f/(rig.scale*size),bend=.1f/size;
  const float weights[]={unit,unit,unit,bend,bend,bend};

  std::vector<uint32_t> before(indices.begin(),indices.end());
  std::vector<uint32_t> parts(counts.begin(),counts.end());
  for (float allowed:{.002f,.005f,.012f,.03f,.07f}) {
    SkinLevel next;
    next.error=out.back().error+allowed; // it is made from the copy before it
    std::vector<uint32_t> to(indices.size());
    size_t first=0;
    for (size_t s=0;s<parts.size();first+=parts[s++]) {
      if (!parts[s]) {next.counts.push_back(0);continue;}
      const auto n=meshopt_simplifyWithAttributes(to.data(),before.data()+first,parts[s],&points[0].position.x,points.size(),sizeof(Vertex),
        &kept[0].normal.x,sizeof(Kept),weights,6,nullptr,0,allowed/rig.scale,
        meshopt_SimplifySparse|meshopt_SimplifyErrorAbsolute|meshopt_SimplifyPrune,nullptr);
      next.indices.insert(next.indices.end(),to.begin(),to.begin()+n);
      next.counts.push_back(uint32_t(n)); // nothing is left of eyelashes that are smaller than the error
    }
    // Hardly simpler is not worth another copy in memory.
    if (next.indices.empty() || next.indices.size()*5>before.size()*4) continue;
    before=next.indices;
    parts=next.counts;
    std::vector<uint32_t> place(points.size());
    const auto used=meshopt_optimizeVertexFetchRemap(place.data(),next.indices.data(),next.indices.size(),points.size());
    next.points.resize(used);
    next.influences.resize(used);
    for (size_t i=0;i<points.size();++i) if (place[i]!=UINT32_MAX) {
      next.points[place[i]]=points[i];
      next.influences[place[i]]=rig.influences[i];
    }
    for (auto& i:next.indices) i=place[i];
    out.push_back(std::move(next));
  }
  return out;
}
} // namespace cave
