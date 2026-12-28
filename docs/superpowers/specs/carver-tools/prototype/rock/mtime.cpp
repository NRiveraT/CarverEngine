// How long does the rock take to build, and how many triangles come out? mtime.exe level.carver.json [mesher]
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error;
  if (argc<2 || !LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  if (argc>2) layout.params.mesher=argv[2][0]=='d' ? MesherKind::DualContouring : MesherKind::SurfaceNets;
  for (int n=0;n<(std::getenv("REPEAT")?atoi(std::getenv("REPEAT")):3);++n) {
    CaveMesher mesher; const auto s=mesher.Update(layout); size_t verts=0,tris=0,bytes=0;
    for (const auto& [k,c]:mesher.Chunks()) {verts+=c.mesh.vertices.size(); tris+=c.mesh.indices.size()/3;}
    if (s.chunksRebuilt==0) std::printf("NOTHING BUILT: %s\n",mesher.Error().c_str()); std::printf("%s: wall %.0f ms (threads summed: field %.0f, surface %.0f, reduce %.0f)  chunks %d  raw %llu  final %zu triangles, %zu vertices\n",argc>2?argv[2]:"level",s.wallMs,s.sdfMs,s.extractMs,s.simplifyMs,s.chunksRebuilt,(unsigned long long)s.rawTriangles,tris,verts);
  }
}
