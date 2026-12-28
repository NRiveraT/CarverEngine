// pick.exe level x y z yaw pitch px py [px py...] : what a picture point (of 192 x 120) of view.exe shows in the exact rock
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <cmath>
#include <cstdio>
#include <string>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) { Layout layout; std::string error; if (!LoadLayout(argv[1],layout,&error)) return 1; const CaveSdf sdf(layout); const auto A=[&](int i){return float(atof(argv[i]));}; const glm::vec3 e(A(2),A(3),A(4)); const float y=glm::radians(A(5)),q=glm::radians(A(6)),k=std::tan(glm::radians(30.f))/60.f;
  const glm::vec3 f(-std::sin(y)*std::cos(q),std::sin(q),-std::cos(y)*std::cos(q)),r(std::cos(y),0,-std::sin(y)),u=glm::cross(r,f);
  for (int i=7;i+1<argc;i+=2) { const auto d=glm::normalize(f+r*((A(i)+.5f-96)*k)-u*((A(i+1)+.5f-60)*k)); float t=.03f; while (t<60 && sdf.Eval(e+d*t)<0) t+=std::clamp(-sdf.Eval(e+d*t)*.4f,.004f,.4f); const auto p=e+d*t; const auto g=-sdf.Gradient(p,.004f); const auto n=g/std::max(glm::length(g),1e-9f); const auto id=sdf.ElementAt(p); std::string name="?"; for (const auto& s:layout.shapes) if (s.id==id) name=s.name; std::printf("%s,%s: %.3f %.3f %.3f, %.2f m away, faces %.2f %.2f %.2f, steep %.2f, part %u %s, drawn %d\n",argv[i],argv[i+1],p.x,p.y,p.z,t,n.x,n.y,n.z,glm::length(g),id,name.c_str(),int(sdf.Drawn(p))); } }
