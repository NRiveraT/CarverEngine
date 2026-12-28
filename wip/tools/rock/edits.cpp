// edits.exe level.carver.json steps seed : random edits of rock masses and shapes as in an editor session. After each, the partial rebuild
// must give exactly the chunks a full build gives. A difference shows as a crack or a step at a chunk border.
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout l; std::string error;
  if (argc<4 || !LoadLayout(argv[1],l,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  std::mt19937 rng(unsigned(std::atoi(argv[3]))); std::uniform_real_distribution<float> u(-1,1);
  CaveMesher part; part.Update(l);
  std::vector<size_t> masses; for (size_t i=0;i<l.shapes.size();++i) masses.push_back(i);
  int wrong=0, steps=std::atoi(argv[2]); size_t rebuilt=0, all=0;
  for (int s=0;s<steps && !masses.empty();++s) {
    auto& x=l.shapes[masses[rng()%masses.size()]]; const char* what="";
    switch (s%5) {
      case 0: x.pos+=glm::vec3(u(rng)*2,0,u(rng)*2); what="move"; break;
      case 1: if (x.primitives.empty() && x.terrain.depth>0) x.terrain.depth=std::max(.5f,x.terrain.depth+u(rng)); else x.pos.y+=u(rng); what="height"; break;
      case 2: if (!x.pathPoints.empty()) x.pathPoints[rng()%x.pathPoints.size()]+=glm::vec3(u(rng),0,u(rng)); else x.pos.x+=u(rng); what="point"; break;
      case 3: x.pos.y+=u(rng)*.5f; what="lift"; break;
      case 4: x.blend=std::max(0.f,x.blend+u(rng)*.5f); what="blend"; break;
    }
    const auto stats=part.Update(l); CaveMesher full; full.Update(l);
    rebuilt+=stats.chunksRebuilt; all+=full.Chunks().size();
    int bad=part.Chunks().size()!=full.Chunks().size(); float far=0; ChunkKey at{};
    for (const auto& [k,c]:full.Chunks()) {
      const auto it=part.Chunks().find(k); if (it==part.Chunks().end()) {++bad; continue;}
      const auto &a=it->second.mesh, &b=c.mesh; bool same=a.indices==b.indices && a.vertices.size()==b.vertices.size();
      for (size_t i=0;same && i<a.vertices.size();++i) same=a.vertices[i].position==b.vertices[i].position && a.vertices[i].normal==b.vertices[i].normal;
      if (!same) {++bad; at=k;}
    }
    if (bad) {++wrong; std::printf("step %d %s %s: %d chunks differ, e.g. %d %d %d (%d of %zu rebuilt)\n",s,what,x.name.c_str(),bad,at.x,at.y,at.z,stats.chunksRebuilt,full.Chunks().size());}
  }
  std::printf("%s seed %s: %d of %d edits left stale chunks, %zu of %zu chunks rebuilt\n",argv[1],argv[3],wrong,steps,rebuilt,all);
}
