// levels.exe level... : triangles, turned triangles, time and chunks of every level with the current switches
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <chrono>
#include <cstdio>
#include <string>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  for (int a=1;a<argc;++a) {
    Layout layout; std::string error; if (!LoadLayout(argv[a],layout,&error)) {std::printf("%s: %s\n",argv[a],error.c_str()); continue;}
    CaveMesher mesher; const auto t0=std::chrono::steady_clock::now(); mesher.Update(layout); double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
    { CaveMesher again; const auto t1=std::chrono::steady_clock::now(); again.Update(layout); ms=std::min(ms,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t1).count()); }
    size_t tris=0,all=0,any=0,verts=0; double area=0; for (const auto& [key,c]:mesher.Chunks()) { const auto& m=c.mesh; verts+=m.vertices.size(); for (size_t k=0;k+2<m.indices.size();k+=3) { ++tris; const auto &x=m.vertices[m.indices[k]],&y=m.vertices[m.indices[k+1]],&z=m.vertices[m.indices[k+2]]; const auto n=glm::cross(y.position-x.position,z.position-x.position); const float len=glm::length(n); if (len<1e-9f) continue; const float d1=glm::dot(n,x.normal),d2=glm::dot(n,y.normal),d3=glm::dot(n,z.normal); any+=std::min({d1,d2,d3})<0; if (d1+d2+d3<0) {++all; area+=len*.5;} } }
    size_t small=0; for (const auto& e:CaveSdf(layout).Elements()) { const auto s=e.bounds.max-e.bounds.min; small+=std::min({s.x,s.y,s.z})<8*layout.params.voxelSize; }
    std::string name=argv[a]; name=name.substr(name.find_last_of("/\\")+1); name=name.substr(0,name.find('.'));
    std::printf("%-16s voxel %.3f %4zu shapes, %4zu small %8zu tris %8zu points %5zu turned %7.3f m2 %6zu corners %7.0f ms\n",name.c_str(),layout.params.voxelSize,layout.shapes.size(),small,tris,verts,all,area,any,ms); std::fflush(stdout);
  }
}
