// slow.exe level.carver.json : how long each chunk takes to build, the slowest first. A chunk is built on one thread, so the slowest one decides how long a level waits.
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error; if (argc<2 || !LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  using C=std::chrono::steady_clock; const auto ms=[](auto a,auto b){return std::chrono::duration<double,std::milli>(b-a).count();};
  const auto a=C::now(); CaveMesher mesher; mesher.Update(layout); const auto b=C::now();
  struct One { ChunkKey key; double ms; size_t tris; uint32_t raw; RegenStats s; uint64_t hash=0; }; std::vector<One> all;
  for (const auto& [k,c]:mesher.Chunks()) all.push_back({k,0,c.mesh.indices.size()/3,c.rawTriangles,{}});
  const bool detail=argc>2;
  std::atomic<size_t> next{0}; std::vector<std::thread> t; const int n=std::getenv("T")?std::atoi(std::getenv("T")):12;
  for (int i=0;i<n;++i) t.emplace_back([&]{ for (size_t j;(j=next++)<all.size();) { const auto x=C::now(); const auto c=BuildChunk(*mesher.LastSdf(),layout.params,all[j].key,&all[j].s,false,true,detail); all[j].ms=ms(x,C::now());
    uint64_t h=1469598103934665603ull^(uint64_t(uint32_t(all[j].key.x*73856093^all[j].key.y*19349663^all[j].key.z*83492791))); const auto add=[&](const void* d,size_t n){ const auto* b=static_cast<const unsigned char*>(d); for (size_t q=0;q<n;++q) h=(h^b[q])*1099511628211ull; };
    for (const auto& w:c.mesh.vertices) { add(&w.position,12); add(&w.normal,12); add(&w.texcoord,sizeof w.texcoord); } add(c.mesh.indices.data(),c.mesh.indices.size()*4); add(c.collisionIndices.data(),c.collisionIndices.size()*4); all[j].hash=h; } });
  for (auto& x:t) x.join();
  std::sort(all.begin(),all.end(),[](const One& x,const One& y){return x.ms>y.ms;}); double sum=0; uint64_t hash=0; for (const auto& x:all) { sum+=x.ms; hash^=x.hash; }
  std::printf("%s: whole build %.0f ms, %zu chunks, sum %.0f ms, slowest %.0f ms, hash %016llx\n",argv[1],ms(a,b),all.size(),sum,all.empty()?0.:all[0].ms,(unsigned long long)hash);
  for (size_t i=0;i<all.size() && i<6;++i) std::printf("  chunk %d %d %d: %.0f ms (sdf %.0f, extract %.0f, simplify %.0f), %u raw, %zu finished triangles\n",all[i].key.x,all[i].key.y,all[i].key.z,all[i].ms,all[i].s.sdfMs,all[i].s.extractMs,all[i].s.simplifyMs,all[i].raw,all[i].tris);
}
