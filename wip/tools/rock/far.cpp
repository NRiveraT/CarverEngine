// Which grid triangle gets a point far away from it? far.exe level.carver.json [how many to print]
#include <cstdlib>
#include <intrin.h>
#define TURN_CLOCK
#define private public
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <carver/Turns.h>
#undef private
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error; if (!LoadLayout(argv[1],layout,&error)) return 1;
  const int show=argc>2?atoi(argv[2]):4; const CaveSdf sdf(layout); const float v=layout.params.voxelSize;
  _putenv("CL_TURN="); CaveMesher mesher; mesher.Update(layout); std::vector<ChunkKey> keys; for (const auto& [k,c]:mesher.Chunks()) keys.push_back(k);
  auto params=layout.params; params.simplify=false; params.mesher=MesherKind::SurfaceNets;
  std::atomic<size_t> next{0}; std::atomic<int> found{0}, grid{0}; TurnStats all; uint64_t reads[4]{}, rd[4]{}, wh[4]{}; std::mutex m; std::vector<std::thread> pool;
  for (int w=0;w<6;++w) pool.emplace_back([&]{ for (size_t i;(i=next++)<keys.size();) {
    auto c=BuildChunk(sdf,params,keys[i],nullptr,true); MeshData mesh=c.raw; std::vector<unsigned char> locks(mesh.vertices.size());
    const auto before=mesh; Turns t(sdf,mesh,locks,v);
    for (size_t k=0;k<mesh.vertices.size();++k) { auto& x=mesh.vertices[k]; t.phase=0; t.Ground(x); const auto g=x; t.phase=3; t.Aside(x);
      if (glm::distance(x.position,before.vertices[k].position)>2*v || !(glm::dot(x.normal,x.normal)>.9f)) { if (found++<show) { std::lock_guard l(m); std::printf("grid point %.3f %.3f %.3f n %.2f %.2f %.2f went to %.3f %.3f %.3f n %.2f %.2f %.2f then %.3f %.3f %.3f n %.2f %.2f %.2f\n",before.vertices[k].position.x,before.vertices[k].position.y,before.vertices[k].position.z,before.vertices[k].normal.x,before.vertices[k].normal.y,before.vertices[k].normal.z,g.position.x,g.position.y,g.position.z,g.normal.x,g.normal.y,g.normal.z,x.position.x,x.position.y,x.position.z,x.normal.x,x.normal.y,x.normal.z); } } }
    const auto in=mesh.indices;
    for (size_t k=0;k+2<in.size();k+=3) { ++grid;
      const auto mid=(mesh.vertices[in[k]].position+mesh.vertices[in[k+1]].position+mesh.vertices[in[k+2]].position)/3.f; const size_t had=mesh.vertices.size();
      std::vector<uint32_t> out; { t.phase=1; const auto t0=__rdtsc(); t.Between(in[k],in[k+1]); t.Between(in[k+1],in[k+2]); t.Between(in[k+2],in[k]); const auto t1=__rdtsc(); t.Triangle(in[k],in[k+1],in[k+2],out); t.whole[1]+=t1-t0; t.whole[2]+=__rdtsc()-t1; }
      for (size_t q=had;q<mesh.vertices.size();++q) if (glm::distance(mesh.vertices[q].position,mid)>3*v || !(glm::dot(mesh.vertices[q].normal,mesh.vertices[q].normal)>.9f)) {
        if (found++<show) { std::lock_guard l(m); std::printf("--- triangle near %.2f %.2f %.2f, new point %zu of %zu at %.3f %.3f %.3f\n",mid.x,mid.y,mid.z,q-had,mesh.vertices.size()-had,mesh.vertices[q].position.x,mesh.vertices[q].position.y,mesh.vertices[q].position.z);
          for (int e=0;e<3;++e) { const auto& x=mesh.vertices[in[k+e]]; std::printf("  corner %.3f %.3f %.3f n %.3f %.3f %.3f\n",x.position.x,x.position.y,x.position.z,x.normal.x,x.normal.y,x.normal.z); const auto cut=t.Between(in[k+e],in[k+(e+1)%3]); for (const auto& a:cut.at) { const auto& p=mesh.vertices[a.near]; std::printf("     cut %.3f %.3f %.3f n %.2f %.2f %.2f\n",p.position.x,p.position.y,p.position.z,p.normal.x,p.normal.y,p.normal.z); } } }
        break; }
    }
    { std::lock_guard l(m); auto& q=t.stats; all.edges+=q.edges; all.paths+=q.paths; all.sharp+=q.sharp; all.inside+=q.inside; all.left+=q.left; all.many+=q.many; all.lost+=q.lost; all.plain+=q.plain; all.tris+=q.tris; for (int r=0;r<4;++r) {reads[r]+=t.reads[r]; rd[r]+=t.inside[r]; wh[r]+=t.whole[r];} } } });
  for (auto& x:pool) x.join(); std::printf("%d grid triangles, %d far\n",int(grid),int(found)); std::printf("edges %llu paths %llu (over 12 points %llu, lost %llu) sharp points %llu | triangles %llu plain %llu | inside points %llu, given up at 16: %llu\n",all.edges,all.paths,all.many,all.lost,all.sharp,all.tris,all.plain,all.inside,all.left); std::printf("reads in millions: ground %.1f aside %.1f paths %.1f patches %.1f\n",reads[0]*1e-6,reads[3]*1e-6,reads[1]*1e-6,reads[2]*1e-6); std::printf("billions of clock ticks: paths %.1f of them reading the field %.1f | patches %.1f reading %.1f | ground reading %.1f aside reading %.1f\n",wh[1]*1e-9,rd[1]*1e-9,wh[2]*1e-9,rd[2]*1e-9,rd[0]*1e-9,rd[3]*1e-9);
}
