// march.exe level out.bmp w h fov x y z yaw pitch [x y z yaw pitch ...] : the exact rock, read ray by ray. No grid, no triangles.
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error; if (!LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  const CaveSdf sdf(layout); const int w=atoi(argv[3]), h=atoi(argv[4]); const float fov=glm::radians(float(atof(argv[5])));
  int views=(argc-6)/5; std::vector<unsigned char> out(size_t(w)*h*views*3); std::atomic<int> next{0};
  const auto work=[&]() { for (int y;(y=next++)<h*views;) {
    const float* unused=nullptr; (void)unused; const int v=y/h, yy=y%h; const auto arg=[&](int k){return float(atof(argv[6+5*v+k]));};
    const glm::vec3 eye(arg(0),arg(1),arg(2)); const float yaw=glm::radians(arg(3)), pitch=glm::radians(arg(4));
    const glm::vec3 f(-std::sin(yaw)*std::cos(pitch),std::sin(pitch),-std::cos(yaw)*std::cos(pitch)), r(std::cos(yaw),0,-std::sin(yaw)), u=glm::cross(r,f);
    const float k=std::tan(fov/2)/(h*.5f);
    for (int x=0;x<w;++x) {
      const auto d=glm::normalize(f+r*((x+.5f-w*.5f)*k)-u*((yy+.5f-h*.5f)*k)); float t=.05f, last=sdf.Eval(eye+d*t), before=t; bool hit=last>=0; // positive inside rock
      while (!hit && t<40) { before=t; t+=std::clamp(-last*.35f,.004f,.4f); const float now=sdf.Eval(eye+d*t); if (now>=0) { float a=before,b=t; for (int i=0;i<16;++i) { const float m=.5f*(a+b); (sdf.Eval(eye+d*m)>=0 ? b : a)=m; } t=b; hit=true; } last=now; }
      glm::vec3 c(.55f,.65f,.8f);
      if (hit) { const auto p=eye+d*t; auto n=-sdf.Gradient(p,.01f); const float len=glm::length(n); n=len>1e-6f?n/len:-d; const float sun=std::max(glm::dot(n,glm::normalize(glm::vec3(.45f,.8f,.4f))),0.f), sky=.5f+.5f*n.y; c=glm::vec3(.62f,.55f,.46f)*(.25f+.35f*sky+.6f*sun); }
      unsigned char* o=&out[(size_t(y)*w+x)*3]; for (int i=0;i<3;++i) o[i]=(unsigned char)(255*std::pow(glm::clamp(c[2-i],0.f,1.f),1/1.6f));
    } } };
  std::vector<std::thread> all; for (int i=0;i<12;++i) all.emplace_back(work); for (auto& t:all) t.join();
  const int H=h*views, row=(w*3+3)&~3; std::vector<unsigned char> file(54+size_t(row)*H); auto put=[&](int at,uint32_t v){memcpy(&file[at],&v,4);};
  file[0]='B'; file[1]='M'; put(2,uint32_t(file.size())); put(10,54); put(14,40); put(18,w); put(22,H); file[26]=1; file[28]=24; put(34,row*H);
  for (int y=0;y<H;++y) memcpy(&file[54+size_t(row)*(H-1-y)],&out[size_t(y)*w*3],w*3);
  FILE* fp=fopen(argv[2],"wb"); fwrite(file.data(),1,file.size(),fp); fclose(fp);
}
