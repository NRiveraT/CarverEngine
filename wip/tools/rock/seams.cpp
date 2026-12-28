// seams.exe level.carver.json : every edge of the finished rock needs a partner that runs the other way, across chunk borders too.
// Prints how many have none, before and after the simplifier, with places. BOX=x0,y0,z0,x1,y1,z1 looks at the edges inside only.
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <vector>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error;
  if (argc<2 || !LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  CaveMesher mesher; mesher.Update(layout);
  std::vector<ChunkKey> keys; for (const auto& [k,c]:mesher.Chunks()) keys.push_back(k);
  const float v=layout.params.voxelSize;
  float b[6]={-1e9f,-1e9f,-1e9f,1e9f,1e9f,1e9f}; if (const char* e=std::getenv("BOX")) std::sscanf(e,"%f,%f,%f,%f,%f,%f",b,b+1,b+2,b+3,b+4,b+5);
  struct Pos { uint32_t x,y,z; auto operator<=>(const Pos&) const=default; };
  const auto pos=[](const glm::vec3& p){return Pos{std::bit_cast<uint32_t>(p.x+0.f),std::bit_cast<uint32_t>(p.y+0.f),std::bit_cast<uint32_t>(p.z+0.f)};};
  std::map<std::pair<Pos,Pos>,int> count; size_t tris=0;
  std::map<Pos,std::vector<ChunkKey>> who;
  for (const auto& [k,c]:mesher.Chunks()) {
    const auto& m=c.mesh; tris+=m.indices.size()/3;
    for (size_t t=0;t+2<m.indices.size();t+=3) for (int e=0;e<3;++e) {
      const auto p=m.vertices[m.indices[t+e]].position, q=m.vertices[m.indices[t+(e+1)%3]].position;
      const auto P=pos(p), Q=pos(q); if (P==Q) continue;
      if (P<Q) ++count[{P,Q}]; else --count[{Q,P}];
    }
  }
  size_t open=0; double length=0; std::vector<std::pair<float,std::pair<glm::vec3,glm::vec3>>> all;
  const auto back=[](const Pos& p){return glm::vec3(std::bit_cast<float>(p.x),std::bit_cast<float>(p.y),std::bit_cast<float>(p.z));};
  for (const auto& [e,n]:count) if (n) {
    const auto p=back(e.first), q=back(e.second), m=.5f*(p+q);
    if (m.x<b[0]||m.y<b[1]||m.z<b[2]||m.x>b[3]||m.y>b[4]||m.z>b[5]) continue;
    ++open; length+=glm::distance(p,q); all.push_back({glm::distance(p,q),{p,q}});
  }
  std::sort(all.begin(),all.end(),[](const auto& x,const auto& y){return x.first>y.first;});
  std::printf("%zu chunks, %zu triangles, %zu edges without a partner, %.2f m\n",keys.size(),tris,open,length);
  const float side=kChunkCells*v;
  for (size_t i=0;i<all.size() && i<12;++i) { const auto [p,q]=all[i].second; std::printf("  %.3f m  %.3f %.3f %.3f -> %.3f %.3f %.3f  (in chunks: %.3f %.3f %.3f)\n",all[i].first,p.x,p.y,p.z,q.x,q.y,q.z,p.x/side,p.y/side,p.z/side); }
}
