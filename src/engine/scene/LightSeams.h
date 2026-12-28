#pragma once
#include <engine/scene/MeshData.h>
#include <meshoptimizer.h>
#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace cave {
// Lines of equal light beside a turn, such as the start of a rounding, become seams: each side gets its own copy
// of the points. The simplifier keeps seams in place and may only shorten them along their length. Without them
// it would average a thin rounding into the large flat triangle next to it. "origin" leads from a copy to its point.
inline void SplitLightSeams(std::vector<Vertex>& vertices, std::vector<uint32_t>& index, std::vector<uint32_t>& origin)
{
  const size_t n=vertices.size();
  origin.resize(n);
  for (size_t i=0;i<n;++i) origin[i]=uint32_t(i);
  std::vector<uint32_t> first(n+1);
  for (const auto x:index) ++first[x+1];
  for (size_t i=1;i<=n;++i) first[i]+=first[i-1];
  std::vector<uint32_t> around(index.size()), at=first;
  for (uint32_t c=0;c<index.size();++c) around[at[index[c]]++]=c;
  const auto light=[&](uint32_t a, uint32_t b) { return glm::dot(vertices[a].normal,vertices[b].normal); };
  auto renamed=index;
  std::vector<int> group;
  std::vector<std::pair<int,uint32_t>> copy;
  for (uint32_t x=0;x<n;++x) {
    const uint32_t* fan=around.data()+first[x];
    const int count=int(first[x+1]-first[x]);
    const auto next=[&](int k) { const auto c=fan[k]; return index[c/3*3+(c%3+1)%3]; };
    const auto last=[&](int k) { const auto c=fan[k]; return index[c/3*3+(c%3+2)%3]; };
    bool turns=false;
    for (int k=0;k<count;++k) turns|=light(x,next(k))<.99f || light(x,last(k))<.99f || light(next(k),last(k))<.99f;
    if (!turns) continue;
    group.resize(count);
    for (int k=0;k<count;++k) group[k]=k;
    const auto root=[&](int k) { while (group[k]!=k) k=group[k]; return k; };
    for (int k=0;k<count;++k)
      for (int m=0;m<count;++m) {
        const auto y=last(k);
        if (next(m)!=y) continue;
        const auto s=next(k), t=last(m);
        const float across=1-std::min({light(s,x),light(s,y),light(t,x),light(t,y)});
        const bool seam=across>.01f && 1-light(x,y)<.12f*across;
        if (!seam) group[root(k)]=root(m);
      }
    copy.clear();
    for (int k=0;k<count;++k) {
      const int g=root(k);
      uint32_t use=UINT32_MAX;
      for (const auto& c:copy) if (c.first==g) use=c.second;
      if (use==UINT32_MAX) {
        use=x;
        if (!copy.empty()) {
          const auto twin=vertices[x];
          vertices.push_back(twin);
          origin.push_back(x);
          use=uint32_t(vertices.size()-1);
        }
        copy.push_back({g,use});
      }
      renamed[fan[k]]=use;
    }
  }
  index=std::move(renamed);
}

// The simplifier looks at places and light, not at whether the two fit together. Where a simplified triangle faces away from
// its own light, all source points in its reach are locked. Returns those points: none means the result is sound.
inline std::vector<uint32_t> LockFolds(const std::vector<Vertex>& at, std::span<const uint32_t> source, std::span<const uint32_t> simple,
                                       std::vector<unsigned char>& lock)
{
  std::vector<uint32_t> kept;
  for (size_t k=0;k+2<simple.size();k+=3) {
    const auto &a=at[simple[k]], &b=at[simple[k+1]], &c=at[simple[k+2]];
    const auto n=glm::cross(b.position-a.position,c.position-a.position);
    if (std::min({glm::dot(n,a.normal),glm::dot(n,b.normal),glm::dot(n,c.normal)})>=0) continue;
    const auto middle=(a.position+b.position+c.position)/3.f;
    const float reach=1.01f*std::max({glm::distance(a.position,middle),glm::distance(b.position,middle),glm::distance(c.position,middle)});
    lock.resize(at.size());
    for (const auto i:source)
      if (!(lock[i]&meshopt_SimplifyVertex_Lock) && glm::distance(at[i].position,middle)<=reach) { lock[i]|=meshopt_SimplifyVertex_Lock; kept.push_back(i); }
  }
  return kept;
}
} // namespace cave
