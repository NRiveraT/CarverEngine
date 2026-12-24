// same.exe level... : one hash per level over every rock triangle (positions, normals, order inside a tile)
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <cstdio>
#include <cstring>
#include <string>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  for (int a=1;a<argc;++a) {
    Layout layout; std::string error;
    if (!LoadLayout(argv[a],layout,&error)) {std::printf("%s: %s\n",argv[a],error.c_str()); continue;}
    CaveMesher mesher; mesher.Update(layout); uint64_t sum=0; size_t tris=0;
    for (const auto& [k,c]:mesher.Chunks()) {
      uint64_t h=1469598103934665603ull; const auto add=[&](const void* p,size_t n){const auto* b=static_cast<const unsigned char*>(p); for (size_t i=0;i<n;++i) h=(h^b[i])*1099511628211ull;};
      add(&k.x,4); add(&k.y,4); add(&k.z,4);
      for (const auto& v:c.mesh.vertices) {add(&v.position,12); add(&v.normal,12); add(&v.texcoord,sizeof v.texcoord);}
      add(c.mesh.indices.data(),c.mesh.indices.size()*4); sum+=h; tris+=c.mesh.indices.size()/3;
    }
    const std::string name=argv[a]; std::printf("%016llx %8zu %s\n",(unsigned long long)sum,tris,name.substr(name.find_last_of("/\\")+1).c_str());
  }
}
