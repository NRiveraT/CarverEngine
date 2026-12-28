// field.exe level x0,y0,z0 x1,y1,z1 steps : value, slope and owner of the field along a line
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <carver/CaveMesh.h>
#include <cstdio>
#include <string>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error; if (argc<5 || !LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  glm::vec3 a,b; std::sscanf(argv[2],"%f,%f,%f",&a.x,&a.y,&a.z); std::sscanf(argv[3],"%f,%f,%f",&b.x,&b.y,&b.z); const int n=std::atoi(argv[4]);
  const CaveSdf sdf(layout);
  for (int i=0;i<=n;++i) { const auto p=glm::mix(a,b,float(i)/n); const auto g=sdf.Gradient(p,.003f); std::printf("%.4f %.4f %.4f  f %.6f  g %.3f %.3f %.3f  owner %u drawn %d\n",p.x,p.y,p.z,sdf.Eval(p),g.x,g.y,g.z,sdf.ElementAt(p),int(sdf.Drawn(p))); }
}
