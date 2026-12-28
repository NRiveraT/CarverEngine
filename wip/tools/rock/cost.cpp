// What does one field read cost, and which part of it? cost.exe level.carver.json
#include <cstdlib>
#include <intrin.h>
#define private public
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#undef private
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <algorithm>
#include <vector>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error; if (!LoadLayout(argv[1],layout,&error)) return 1;
  const CaveSdf sdf(layout); const float v=layout.params.voxelSize;
  CaveMesher mesher; mesher.Update(layout); std::vector<ChunkKey> keys; for (const auto& [k,c]:mesher.Chunks()) keys.push_back(k);
  float bx[6]={-1e9f,-1e9f,-1e9f,1e9f,1e9f,1e9f}; if (const char* b=std::getenv("BOX")) std::sscanf(b,"%f,%f,%f,%f,%f,%f",bx,bx+1,bx+2,bx+3,bx+4,bx+5);
  using C=std::chrono::steady_clock; const auto ns=[](C::duration d){return std::chrono::duration<double,std::nano>(d).count();};
  double all=0,land=0,brush=0,none=0; size_t reads=0,chunks=0,shapes=0,lands=0; float sink=0; std::map<uint32_t,std::pair<double,size_t>> form,shape;
  for (const auto& k:keys) {
    const auto box=ChunkBounds(k,v); if (box.max.x<bx[0]||box.max.y<bx[1]||box.max.z<bx[2]||box.min.x>bx[3]||box.min.y>bx[4]||box.min.z>bx[5]) continue;
    const auto it=mesher.Chunks().find(k); const auto& mesh=it->second.mesh; if (mesh.indices.empty()) continue;
    std::vector<glm::vec3> at; for (size_t i=0;i+2<mesh.indices.size();i+=3) at.push_back((mesh.vertices[mesh.indices[i]].position+mesh.vertices[mesh.indices[i+1]].position+mesh.vertices[mesh.indices[i+2]].position)/3.f);
    const size_t step=std::max<size_t>(1,at.size()/60); Near near=sdf.NearBox(box.Inflated(2*v),20*v); Near::current=&near; ++chunks; shapes+=near.shapes.size(); lands+=near.lands.size();
    std::vector<glm::vec3> p; for (size_t i=0;i<at.size();i+=step) p.push_back(at[i]);
    reads+=p.size();
    { const auto t=C::now(); for (const auto& q:p) sink+=sdf.Eval(q); all+=ns(C::now()-t); }
    { Near::current=nullptr; const auto t=C::now(); for (const auto& q:p) sink+=sdf.Eval(q); none+=ns(C::now()-t); Near::current=&near; }
    if (sdf.Land()) { const auto t=C::now(); for (const auto& q:p) sink+=sdf.Land()->Land(q); land+=ns(C::now()-t);
      for (auto i:near.lands) { const auto& f=sdf.Land()->Forms()[i]; const auto t0=C::now(); size_t n=0; for (const auto& q:p) if (f.bounds.Distance(q)<=std::max(2.f,f.join)) { sink+=f.Rock(q); ++n; } auto& s=form[f.id]; s.first+=ns(C::now()-t0); s.second+=n; } }
    for (auto i:near.shapes) { const auto& c=sdf.shapes_[i]; const auto t0=C::now(); size_t n=0; for (const auto& q:p) if (sdf.elements_[c.element].inflated.Distance(q)<=0) { sink+=EvalShape(c.frame,c.prims,c.floorCut,q); ++n; } auto& s=shape[c.id]; s.first+=ns(C::now()-t0); s.second+=n; }
  }
  Near::current=nullptr;
  std::printf("%zu chunks, %zu reads. One read %.0f ns with the list, %.0f ns without; land part %.0f ns. Listed per chunk: %.1f shapes, %.1f lands (%g)\n",chunks,reads,all/reads,none/reads,land/reads,double(shapes)/chunks,double(lands)/chunks,sink);
  for (const auto& [id,s]:form) { const auto* f=sdf.Land()->Find(id); std::printf("  land %u: %.0f ns each, %zu reads, %zu outline sides, edge %.2f, mountain %d noise %.2f\n",id,s.second?s.first/s.second:0,s.second,f->outline.size(),f->edge,int(!f->mountain.heights.empty()),f->settings.noise); }
  std::vector<std::pair<double,uint32_t>> order; for (const auto& [id,s]:shape) order.push_back({s.first,id}); std::sort(order.rbegin(),order.rend());
  for (size_t i=0;i<std::min<size_t>(order.size(),8);++i) { const auto& s=shape[order[i].second]; std::printf("  shape %u: %.0f ns each, %zu reads\n",order[i].second,s.second?s.first/s.second:0,s.second); }
}
